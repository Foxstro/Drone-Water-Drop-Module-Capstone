
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

Adafruit_SSD1306 display(
  SCREEN_WIDTH,
  SCREEN_HEIGHT,
  &Wire,
  -1
);

const int hatchButton = 2;
const int red = 3;
const int green = 4;

const unsigned long SENSOR_INTERVAL = 10000;
const unsigned long DISPLAY_INTERVAL = 200;
const unsigned long DEBOUNCE_INTERVAL = 50;
const unsigned long COMMAND_TIMEOUT = 8000;

unsigned long lastSensorTime = 0;
unsigned long lastDisplayTime = 0;
unsigned long lastDebounceTime = 0;
unsigned long commandSentTime = 0;


int hatchStatus = 0;

String screen = "CLOSED";
String dist = "--";



String loraBuffer = "";
String usbBuffer = "";

const unsigned int MAX_LORA_LENGTH = 140;
const unsigned int MAX_USB_LENGTH = 40;

const bool DEBUG_LORA = false;

int lastButtonReading = LOW;
int stableButtonState = LOW;


bool commandPending = false;
String expectedResponse = "";

void sendToSlave(String payload) {

  Serial1.print("AT+SEND=2,");
  Serial1.print(payload.length());
  Serial1.print(",");
  Serial1.println(payload);

  if (DEBUG_LORA) {
    Serial.print("DEBUG,TX_LORA,");
    Serial.println(payload);
  }
}

void requestHatch(String command) {

  if (commandPending) {
    Serial.println("ERROR,BUSY");
    return;
  }

  if (command == "OPEN" && hatchStatus == 1) {
    Serial.println("ERROR,ALREADY_OPEN");
    return;
  }

  if (command == "CLOSE" && hatchStatus == 0) {
    Serial.println("ERROR,ALREADY_CLOSED");
    return;
  }

  sendToSlave(command);

  commandPending = true;
  commandSentTime = millis();

  lastSensorTime = millis();

  if (command == "OPEN") {
    expectedResponse = "OPENED";
  }
  else {
    expectedResponse = "CLOSED";
  }

  Serial.print("COMMAND,");
  Serial.print(command);
  Serial.println("_SENT");
}


void processPayload(String readings) {

  readings.trim();

  if (readings == "OPENED") {

    hatchStatus = 1;
    screen = "OPENED";

    if (commandPending &&
        expectedResponse == "OPENED") {

      commandPending = false;
      expectedResponse = "";
    }

    Serial.println("HATCH,OPENED");
  }
  else if (readings == "CLOSED") {

    hatchStatus = 0;
    screen = "CLOSED";

    if (commandPending &&
        expectedResponse == "CLOSED") {

      commandPending = false;
      expectedResponse = "";
    }

    Serial.println("HATCH,CLOSED");
  }

  else if (readings.startsWith("U")) {

    String distance = readings.substring(1);
    distance.trim();

    bool valid = distance.length() > 0;

    for (unsigned int i = 0; i < distance.length(); i++) {

      if (distance[i] < '0' ||
          distance[i] > '9') {

        valid = false;
        break;
      }
    }

    if (valid) {

      long value = distance.toInt();

      if (value >= 0 && value <= 400) {

        dist = distance;

        // Send sensor measurement to Python
        Serial.print("SENSOR,");
        Serial.println(dist);
      }
    }
  }
}


void processLoRaLine(String message) {

  message.trim();

  if (DEBUG_LORA) {
    Serial.print("DEBUG,RX_LORA,");
    Serial.println(message);
  }

  if (!message.startsWith("+RCV=")) {
    return;
  }

  int comma1 = message.indexOf(',');
  int comma2 = message.indexOf(',', comma1 + 1);

  if (comma1 < 0 || comma2 < 0) {
    return;
  }

  int payloadLength = message.substring(
    comma1 + 1,
    comma2
  ).toInt();

  int payloadStart = comma2 + 1;
  int payloadEnd = payloadStart + payloadLength;

  if (payloadLength <= 0 ||
      payloadLength > 60 ||
      payloadEnd >= message.length()) {

    return;
  }

  if (message.charAt(payloadEnd) != ',') {
    return;
  }

  String readings = message.substring(
    payloadStart,
    payloadEnd
  );

  processPayload(readings);
}

void readLoRa() {

  while (Serial2.available()) {

    char incoming = Serial2.read();

    if (incoming == '\n') {

      processLoRaLine(loraBuffer);

      loraBuffer = "";
    }

    else if (incoming != '\r') {

      if (loraBuffer.length() < MAX_LORA_LENGTH) {
        loraBuffer += incoming;
      }
      else {
        loraBuffer = "";
      }
    }
  }
}

void processUSBCommand(String command) {

  command.trim();
  command.toUpperCase();

  if (command == "OPEN" ||
      command == "CLOSE") {

    requestHatch(command);
  }

  else if (command == "SONIC") {

    if (commandPending) {
      Serial.println("ERROR,BUSY");
    }
    else {
      sendToSlave("SONIC");
      lastSensorTime = millis();
      Serial.println("COMMAND,SONIC_SENT");
    }
  }

  else if (command.length() > 0) {
    Serial.println("ERROR,UNKNOWN_COMMAND");
  }
}

void readUSB() {

  while (Serial.available()) {

    char incoming = Serial.read();

    if (incoming == '\n') {

      processUSBCommand(usbBuffer);
      usbBuffer = "";
    }

    else if (incoming != '\r') {

      if (usbBuffer.length() < MAX_USB_LENGTH) {
        usbBuffer += incoming;
      }
      else {
        usbBuffer = "";
      }
    }
  }
}


void readButton() {

  int buttonReading = digitalRead(hatchButton);

  if (buttonReading != lastButtonReading) {
    lastDebounceTime = millis();
  }

  if (millis() - lastDebounceTime >
      DEBOUNCE_INTERVAL) {

    if (buttonReading != stableButtonState) {

      stableButtonState = buttonReading;

      if (stableButtonState == HIGH) {

        if (hatchStatus == 0) {
          requestHatch("OPEN");
        }
        else {
          requestHatch("CLOSE");
        }
      }
    }
  }

  lastButtonReading = buttonReading;
}


void updateLEDs() {

  if (hatchStatus == 0) {

    digitalWrite(red, HIGH);
    digitalWrite(green, LOW);
  }

  else {

    digitalWrite(red, LOW);
    digitalWrite(green, HIGH);
  }
}


void updateDisplay() {

  if (millis() - lastDisplayTime <
      DISPLAY_INTERVAL) {

    return;
  }

  lastDisplayTime = millis();

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Hatch status
  display.setCursor(0, 0);

  display.print("Hatch: ");
  display.println(screen);

  // Water measurement
  display.setCursor(0, 25);
  display.println("Water Level:");

  display.setCursor(0, 40);
  display.print(dist);
  display.println(" cm");

  display.display();
}


void checkCommandTimeout() {

  if (commandPending &&
      millis() - commandSentTime >=
      COMMAND_TIMEOUT) {

    commandPending = false;
    expectedResponse = "";

    Serial.println("ERROR,HATCH_TIMEOUT");
  }
}


void requestSensorData() {

  if (commandPending) {
    return;
  }

  if (millis() - lastSensorTime >=
      SENSOR_INTERVAL) {

    sendToSlave("SONIC");

    lastSensorTime = millis();
  }
}

void setup() {

  Serial.begin(115200);

  // LoRa transmitter
  Serial1.begin(115200);

  // LoRa receiver
  Serial2.begin(115200);

  pinMode(hatchButton, INPUT);

  // LEDs
  pinMode(red, OUTPUT);
  pinMode(green, OUTPUT);

  digitalWrite(red, HIGH);
  digitalWrite(green, LOW);

  // Initialize OLED
  if (!display.begin(
      SSD1306_SWITCHCAPVCC, 0x3C)) {

    Serial.println("ERROR,OLED_INIT");
    while (1);
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  screen = "CLOSED";
  dist = "--";

  display.setCursor(0, 0);
  display.println("Water Drop Module");
  display.println("Initializing...");
  display.display();

  delay(500);

  Serial.println("SYSTEM,READY");
}

void loop() {

  readLoRa();

  readUSB();

  readButton();

  updateLEDs();

  checkCommandTimeout();

  requestSensorData();

  while (Serial1.available()) {
    Serial1.read();
  }

  updateDisplay();
}
