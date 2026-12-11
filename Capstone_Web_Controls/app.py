"""Water Drop Module: one Flask process owns the Master's USB serial port.

Local prototype only. Don't expose this unauthenticated control API to the internet.
"""
import logging
import os
import queue
import threading
import time
from datetime import datetime

import mysql.connector
import serial
from dotenv import load_dotenv
from flask import Flask, jsonify, render_template, request

load_dotenv()

app = Flask(__name__)
logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")

SERIAL_PORT = os.getenv("ARDUINO_PORT", "COM3")
SERIAL_BAUD = int(os.getenv("ARDUINO_BAUD", "115200"))
DB_CONFIG = {
    "host": os.getenv("DB_HOST", "127.0.0.1"),
    "port": int(os.getenv("DB_PORT", "3306")),
    "user": os.getenv("DB_USER", "capstone_app"),
    "password": os.getenv("DB_PASSWORD", ""),
    "database": os.getenv("DB_NAME", "capstone_db"),
    "connection_timeout": 5,
}

# Only one thread (serial_worker) reads/writes USB serial. Routes enqueue commands.
command_queue = queue.Queue()
state_lock = threading.Lock()
state = {
    "serial_connected": False,
    "last_message_at": None,
    "last_telemetry_monotonic": None,
    "last_sensor_cm": None,
    "last_hatch": None,
    "active_command": None,  # {id, command, sent_at}
    "last_command": None,
}


def query_db(sql, params=(), fetch=None):
    """Open a short-lived connection per operation; safe across Flask and serial threads."""
    conn = mysql.connector.connect(**DB_CONFIG)
    cur = None
    try:
        cur = conn.cursor(dictionary=(fetch is not None))
        cur.execute(sql, params)
        if fetch == "one":
            return cur.fetchone()
        if fetch == "all":
            return cur.fetchall()
        conn.commit()
        return cur.lastrowid
    finally:
        if cur is not None:
            cur.close()
        conn.close()


def update_command(command_id, status, error=None):
    try:
        query_db("""
            UPDATE hatch_commands
            SET status = %s, error_message = %s,
                completed_at = CASE WHEN %s IN ('CONFIRMED', 'TIMEOUT', 'FAILED')
                                    THEN NOW() ELSE NULL END
            WHERE id = %s
        """, (status, error, status, command_id))
    except mysql.connector.Error:
        logging.exception("Unable to update command #%s in MySQL", command_id)


def complete_active(status, explanation=None):
    with state_lock:
        active = state["active_command"]
        if active is None:
            return
        state["active_command"] = None
        state["last_command"] = {
            "id": active["id"], "command": active["command"],
            "status": status, "detail": explanation,
        }
    update_command(active["id"], status, explanation)
    logging.info("Command #%s %s (%s)", active["id"], status, explanation)


def process_serial_message(line):
    """Process messages produced by the updated Master Mega sketch."""
    line = line.strip()
    if not line:
        return
    logging.info("Arduino: %s", line)
    with state_lock:
        state["last_message_at"] = datetime.now().isoformat(timespec="seconds")

    if line.startswith("SENSOR,"):
        try:
            cm = float(line.split(",", 1)[1])
            if not 0 <= cm <= 400:
                return
        except ValueError:
            return
        with state_lock:
            state["last_sensor_cm"] = cm
            state["last_telemetry_monotonic"] = time.monotonic()
        try:
            query_db("INSERT INTO sensor_readings (distance_cm) VALUES (%s)", (cm,))
        except mysql.connector.Error:
            logging.exception("Failed to save sensor reading")

    elif line.startswith("HATCH,"):
        status = line.split(",", 1)[1].strip()
        if status not in ("OPENED", "CLOSED"):
            return
        with state_lock:
            state["last_hatch"] = status
            state["last_telemetry_monotonic"] = time.monotonic()
            active = state["active_command"]
        try:
            query_db("INSERT INTO hatch_events (status) VALUES (%s)", (status,))
        except mysql.connector.Error:
            logging.exception("Failed to save hatch event")
        # The Master reports the Slave's response; only matching responses confirm.
        if active and active["sent_at"] is not None and status == ("OPENED" if active["command"] == "OPEN" else "CLOSED"):
            complete_active("CONFIRMED")

    elif line == "ERROR,HATCH_TIMEOUT":
        with state_lock:
            active = state["active_command"]
        if active and active["sent_at"] is not None:
            complete_active("TIMEOUT", "Master reported hatch acknowledgement timeout")

    elif line.startswith("ERROR,"):
        # Arduino can return BUSY / ALREADY_OPEN / ALREADY_CLOSED.
        if line in ("ERROR,BUSY", "ERROR,ALREADY_OPEN", "ERROR,ALREADY_CLOSED"):
            with state_lock:
                active = state["active_command"]
            if active and active["sent_at"] is not None:
                complete_active("FAILED", line)


def serial_worker():
    while True:
        try:
            logging.info("Opening Arduino port %s at %s", SERIAL_PORT, SERIAL_BAUD)
            with serial.Serial(SERIAL_PORT, SERIAL_BAUD, timeout=0.25, write_timeout=1) as board:
                with state_lock:
                    state["serial_connected"] = True
                    state["last_telemetry_monotonic"] = None
                    state["last_hatch"] = None
                # Arduino Mega may reset on serial open; allow startup to settle.
                time.sleep(2)
                while True:
                    # A web command is placed in the queue only after DB logging.
                    try:
                        pending = command_queue.get_nowait()
                    except queue.Empty:
                        pending = None
                    if pending is not None:
                        with state_lock:
                            active = state["active_command"]
                            if active and active["id"] == pending["id"]:
                                active["sent_at"] = time.monotonic()
                        try:
                            board.write((pending["command"] + "\n").encode("ascii"))
                            board.flush()
                            update_command(pending["id"], "SENT")
                        except serial.SerialException:
                            complete_active("FAILED", "USB serial write failed")
                            raise

                    raw = board.readline()
                    if raw:
                        process_serial_message(raw.decode("utf-8", errors="replace"))

                    with state_lock:
                        active = state["active_command"]
                        timed_out = (active is not None and active["sent_at"] is not None
                                     and time.monotonic() - active["sent_at"] > 12)
                    if timed_out:
                        complete_active("TIMEOUT", "No matching Slave acknowledgement after 12 seconds")

        except (serial.SerialException, OSError):
            logging.exception("Arduino USB serial disconnected or unavailable")
        finally:
            with state_lock:
                state["serial_connected"] = False
                state["last_telemetry_monotonic"] = None
            complete_active("FAILED", "Arduino serial connection lost")
            # A queued command must never be replayed on reconnect.
            while True:
                try:
                    command_queue.get_nowait()
                except queue.Empty:
                    break
        time.sleep(3)


@app.get("/")
def home():
    return render_template("index.html")


@app.get("/api/status")
def api_status():
    try:
        sensor = query_db("""
            SELECT distance_cm, timestamp FROM sensor_readings
            ORDER BY id DESC LIMIT 1
        """, fetch="one")
        hatch = query_db("""
            SELECT status, timestamp FROM hatch_events
            ORDER BY id DESC LIMIT 1
        """, fetch="one")
        history = query_db("""
            SELECT distance_cm, timestamp FROM sensor_readings
            ORDER BY id DESC LIMIT 10
        """, fetch="all")
        last_command_db = query_db("""
            SELECT id, command, status, requested_at, completed_at, error_message
            FROM hatch_commands ORDER BY id DESC LIMIT 1
        """, fetch="one")
    except mysql.connector.Error:
        logging.exception("Could not retrieve dashboard data from MySQL")
        return jsonify({"error": "Database unavailable"}), 503

    def serialize(row):
        if row is None:
            return None
        return {k: v.isoformat(sep=" ", timespec="seconds") if isinstance(v, datetime) else v
                for k, v in row.items()}

    with state_lock:
        connected = state["serial_connected"]
        last_at = state["last_telemetry_monotonic"]
        fresh = connected and last_at is not None and time.monotonic() - last_at < 30
        active = dict(state["active_command"]) if state["active_command"] else None

    return jsonify({
        "sensor": serialize(sensor), "hatch": serialize(hatch),
        "history": [serialize(r) for r in history],
        "command": serialize(last_command_db),
        "serial_connected": connected,
        "telemetry_fresh": fresh,
        "command_pending": active is not None,
    })


@app.post("/api/hatch")
def api_hatch():
    payload = request.get_json(silent=True) or {}
    command = payload.get("command")
    if command not in ("OPEN", "CLOSE"):
        return jsonify({"error": "Command must be OPEN or CLOSE"}), 400

    with state_lock:
        age = state["last_telemetry_monotonic"]
        if not state["serial_connected"] or age is None or time.monotonic() - age >= 30:
            return jsonify({"error": "No recent Arduino telemetry; hatch controls disabled"}), 503
        if state["active_command"] is not None:
            return jsonify({"error": "Another hatch command is awaiting confirmation"}), 409
        # Lock serializes simultaneous web requests while the DB insert happens.
        try:
            command_id = query_db(
                "INSERT INTO hatch_commands (command, status) VALUES (%s, 'QUEUED')",
                (command,),
            )
        except mysql.connector.Error:
            logging.exception("Could not log hatch command")
            return jsonify({"error": "Database unavailable; command not sent"}), 503
        state["active_command"] = {"id": command_id, "command": command, "sent_at": None}
    command_queue.put({"id": command_id, "command": command})
    return jsonify({"id": command_id, "status": "QUEUED", "command": command}), 202


if __name__ == "__main__":
    if not DB_CONFIG["password"]:
        raise SystemExit("Set DB_PASSWORD in your .env file before starting")
    threading.Thread(target=serial_worker, daemon=True, name="arduino-serial").start()
    # Disable the reloader: it would start a second serial worker/COM-port owner.
    app.run(host="127.0.0.1", port=5000, debug=False, use_reloader=False, threaded=True)
