#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <math.h>

// --- Wi-Fi, GSM & Google Sheets Settings ---
const char* WIFI_SSID  = "YOUR_WIFI_SSID";
const char* WIFI_PASS  = "YOUR_WIFI_PASSWORD";
const char* GSHEET_URL = "YOUR_GOOGLE_APPS_SCRIPT_WEB_APP_URL";
const char* ALERT_NO   = "+91XXXXXXXXXX";

// --- Pin Definitions ---
const int PIN_VOLT_ADC = 34;
const int PIN_CURR_ADC = 35;
const int PIN_RELAY    = 26;
const int PIN_BUTTON   = 27;
const int PIN_LED_GRN  = 25;   // Red LED is wired to 5V via 220R resistor

// --- Hardware Instances ---
WebServer server(80);
LiquidCrystal_I2C lcd(0x27, 16, 2);
HardwareSerial gsm(2); // RX2 = 16, TX2 = 17

// --- Runtime Variables ---
bool relayOn = false;
int lastBtnReading = HIGH;
int stableBtnState = HIGH;
unsigned long lastDebounceMs = 0;
unsigned long lastTelemetryMs = 0;

float voltageRMS = 0.0;
float currentRMS = 0.0;
float powerWatts = 0.0;
float energyKWh  = 0.0;

// --- Calibration Multipliers (Adjust using meter readings) ---
const float VOLT_SCALE = 610.0;
const float CURR_SCALE = 30.0;

void sendSMS(String msg) {
  gsm.println("AT+CMGF=1");
  delay(250);
  gsm.print("AT+CMGS=\"");
  gsm.print(ALERT_NO);
  gsm.println("\"");
  delay(250);
  gsm.print(msg);
  delay(250);
  gsm.write(26); // CTRL+Z
  delay(1500);
}

void setLoadState(bool turnOn, String source) {
  relayOn = turnOn;
  // Active-LOW relay: LOW = ON, HIGH = OFF
  digitalWrite(PIN_RELAY, relayOn ? LOW : HIGH);
  digitalWrite(PIN_LED_GRN, relayOn ? HIGH : LOW);

  sendSMS("Smart Meter: Load is now " + String(relayOn ? "ON" : "OFF") + " (" + source + ")");
}

float measurePinRMS(int pin) {
  const unsigned long sampleWindowMs = 100;
  unsigned long tStart = millis();
  double sumSquares = 0.0;
  unsigned long count = 0;

  while (millis() - tStart < sampleWindowMs) {
    int adcVal = analogRead(pin);
    double volts = (adcVal / 4095.0) * 3.3;
    sumSquares += volts * volts;
    count++;
  }
  return (count > 0) ? sqrt(sumSquares / count) : 0.0;
}

void updateMeasurements(unsigned long nowMs) {
  float vRmsPin = measurePinRMS(PIN_VOLT_ADC);
  float iRmsPin = measurePinRMS(PIN_CURR_ADC);

  voltageRMS = vRmsPin * VOLT_SCALE;
  currentRMS = iRmsPin * CURR_SCALE;

  if (voltageRMS < 10.0) voltageRMS = 0.0;
  if (currentRMS < 0.05) currentRMS = 0.0;

  powerWatts = voltageRMS * currentRMS;

  if (lastTelemetryMs > 0 && nowMs > lastTelemetryMs) {
    float hoursElapsed = (nowMs - lastTelemetryMs) / 3600000.0;
    energyKWh += (powerWatts * hoursElapsed) / 1000.0;
  }

  // Tamper / unexpected current alert when relay is OFF
  if (!relayOn && currentRMS > 0.15) {
    sendSMS("ALERT: Current detected (" + String(currentRMS, 2) + "A) while Load is OFF!");
  }
}

void refreshLCD() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("V:");
  lcd.print(voltageRMS, 0);
  lcd.print("V I:");
  lcd.print(currentRMS, 2);
  lcd.print("A");

  lcd.setCursor(0, 1);
  lcd.print("P:");
  lcd.print(powerWatts, 0);
  lcd.print("W ");
  lcd.print(relayOn ? "LOAD:ON " : "LOAD:OFF");
}

void pushToGoogleSheets(String tag) {
  if (WiFi.status() != WL_CONNECTED) return;
  if (String(GSHEET_URL).startsWith("YOUR_")) return;

  HTTPClient http;
  http.begin(GSHEET_URL);
  http.addHeader("Content-Type", "application/json");

  String json = "{\"voltage\":" + String(voltageRMS, 2) +
                ",\"current\":" + String(currentRMS, 3) +
                ",\"power\":" + String(powerWatts, 2) +
                ",\"energy\":" + String(energyKWh, 4) +
                ",\"status\":\"" + String(relayOn ? "ON" : "OFF") +
                "\",\"tag\":\"" + tag + "\"}";

  http.POST(json);
  http.end();
}

String renderDashboard() {
  String page = "<!DOCTYPE html><html><head><meta charset='UTF-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<meta http-equiv='refresh' content='3'>";
  page += "<title>Smart Energy Meter</title><style>";
  page += "body{font-family:Arial,sans-serif;background:#0f172a;color:#f8fafc;text-align:center;padding:20px}";
  page += ".card{background:#1e293b;max-width:420px;margin:auto;padding:20px;border-radius:12px}";
  page += ".grid{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin:16px 0}";
  page += ".tile{background:#334155;padding:12px;border-radius:8px}";
  page += ".val{font-size:18px;font-weight:bold;color:#38bdf8;margin-top:4px}";
  page += ".btn{display:inline-block;padding:10px 18px;margin:6px;border-radius:6px;color:#fff;text-decoration:none;font-weight:bold}";
  page += ".on{background:#16a34a}.off{background:#dc2626}";
  page += "</style></head><body><div class='card'>";
  page += "<h2>Smart Energy Meter</h2>";
  page += "<div class='grid'>";
  page += "<div class='tile'><div>Voltage</div><div class='val'>" + String(voltageRMS, 1) + " V</div></div>";
  page += "<div class='tile'><div>Current</div><div class='val'>" + String(currentRMS, 2) + " A</div></div>";
  page += "<div class='tile'><div>Power</div><div class='val'>" + String(powerWatts, 1) + " W</div></div>";
  page += "<div class='tile'><div>Energy</div><div class='val'>" + String(energyKWh, 3) + " kWh</div></div>";
  page += "</div>";
  page += "<p>Load State: <b>" + String(relayOn ? "ON" : "OFF") + "</b></p>";
  page += "<a class='btn on' href='/relay?state=on'>Turn ON</a>";
  page += "<a class='btn off' href='/relay?state=off'>Turn OFF</a>";
  page += "</div></body></html>";
  return page;
}

void setup() {
  Serial.begin(115200);
  gsm.begin(9600, SERIAL_8N1, 16, 17);

  pinMode(PIN_RELAY, OUTPUT);
  pinMode(PIN_LED_GRN, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  relayOn = false;
  digitalWrite(PIN_RELAY, HIGH); // OFF (Active-LOW)
  digitalWrite(PIN_LED_GRN, LOW);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 12000) {
    delay(400);
  }

  server.on("/", []() {
    server.send(200, "text/html", renderDashboard());
  });

  server.on("/relay", []() {
    if (server.hasArg("state")) {
      bool wantOn = (server.arg("state") == "on");
      setLoadState(wantOn, "Web");
      pushToGoogleSheets(wantOn ? "WEB_ON" : "WEB_OFF");
    }
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.begin();
  lastTelemetryMs = millis();
  updateMeasurements(lastTelemetryMs);
  refreshLCD();
}

void loop() {
  server.handleClient();

  // Debounced manual push-button toggle
  int reading = digitalRead(PIN_BUTTON);
  if (reading != lastBtnReading) {
    lastDebounceMs = millis();
  }
  if ((millis() - lastDebounceMs) > 50) {
    if (reading != stableBtnState) {
      stableBtnState = reading;
      if (stableBtnState == LOW) {
        setLoadState(!relayOn, "Button");
        pushToGoogleSheets(relayOn ? "BTN_ON" : "BTN_OFF");
      }
    }
  }
  lastBtnReading = reading;

  // Periodic sensor reading, LCD refresh, and sheet logging
  unsigned long now = millis();
  if (now - lastTelemetryMs >= 5000) {
    updateMeasurements(now);
    refreshLCD();
    pushToGoogleSheets("AUTO");
    lastTelemetryMs = now;
  }
}