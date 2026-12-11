const byId = id => document.getElementById(id);
let sending = false;
let lastCommandNotice = '';

async function refreshDashboard() {
  try {
    const response = await fetch('/api/status', {cache: 'no-store'});
    if (!response.ok) throw new Error('MySQL connection unavailable');
    const data = await response.json();

    const live = data.serial_connected && data.telemetry_fresh;
    byId('connection').textContent = !data.serial_connected
      ? 'Master Arduino USB disconnected — historical readings shown below.'
      : !data.telemetry_fresh
        ? 'Arduino connected, but no recent sensor/status telemetry — controls disabled.'
        : 'Master Arduino connected · live telemetry received · MySQL available.';
    byId('connection').className = 'connection ' + (live ? 'online' : 'offline');

    byId('distance').textContent = data.sensor ? `${data.sensor.distance_cm} cm` : '-- cm';
    byId('sensorTime').textContent = data.sensor ? `Stored: ${data.sensor.timestamp}` : 'No readings yet';
    byId('hatch').textContent = data.hatch ? data.hatch.status : 'UNKNOWN';
    byId('hatchTime').textContent = data.hatch ? `Last reported: ${data.hatch.timestamp}` : 'No hatch events yet';
    const hatchCard = document.querySelector('.hatch-card');
    hatchCard.classList.toggle('state-opened', data.hatch?.status === 'OPENED');
    hatchCard.classList.toggle('state-closed', data.hatch?.status === 'CLOSED');

    const rows = byId('history');
    rows.replaceChildren();
    for (const reading of data.history) {
      const tr = document.createElement('tr');
      for (const value of [reading.timestamp, reading.distance_cm]) {
        const td = document.createElement('td');
        td.textContent = value;
        tr.appendChild(td);
      }
      rows.appendChild(tr);
    }
    if (!data.history.length) {
      const tr = document.createElement('tr');
      const td = document.createElement('td');
      td.colSpan = 2;
      td.textContent = 'No saved readings';
      tr.appendChild(td);
      rows.appendChild(tr);
    }

    const feedback = document.querySelector('.command-feedback');
    feedback.classList.toggle('is-pending', !!data.command_pending);
    feedback.classList.toggle('is-success', !data.command_pending && data.command?.status === 'CONFIRMED');
    feedback.classList.toggle('is-error', !data.command_pending && ['FAILED', 'TIMEOUT'].includes(data.command?.status));

    const enabled = live && !data.command_pending && !sending;
    byId('openButton').disabled = !enabled;
    byId('closeButton').disabled = !enabled;

    if (data.command_pending) {
      byId('commandStatus').textContent = 'Command pending: waiting for the Slave acknowledgement...';
    } else if (data.command) {
      const cmd = data.command;
      const detail = cmd.error_message ? ` (${cmd.error_message})` : '';
      const text = `${cmd.command} — ${cmd.status}${detail}`;
      if (!sending) byId('commandStatus').textContent = text;
      lastCommandNotice = text;
    } else if (!live) {
      byId('commandStatus').textContent = 'Controls disabled until Arduino telemetry is received.';
    }
  } catch (error) {
    byId('connection').className = 'connection offline';
    byId('connection').textContent = `Unable to load dashboard: ${error.message}`;
    byId('openButton').disabled = true;
    byId('closeButton').disabled = true;
  }
}

async function sendHatchCommand(command) {
  if (sending) return;
  const message = command === 'OPEN' ? 'open' : 'close';
  if (!confirm(`Send ${command} to the physical hatch?`)) return;
  sending = true;
  byId('openButton').disabled = true;
  byId('closeButton').disabled = true;
  byId('commandStatus').textContent = `Submitting ${message} command...`;
  try {
    const response = await fetch('/api/hatch', {
      method: 'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({command})
    });
    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Command rejected');
    byId('commandStatus').textContent = `${command} queued. Waiting for acknowledgement...`;
  } catch (error) {
    byId('commandStatus').textContent = `Command not sent: ${error.message}`;
  } finally {
    sending = false;
    refreshDashboard();
  }
}

byId('openButton').addEventListener('click', () => sendHatchCommand('OPEN'));
byId('closeButton').addEventListener('click', () => sendHatchCommand('CLOSE'));
refreshDashboard();
setInterval(refreshDashboard, 2000);
