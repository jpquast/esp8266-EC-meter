// ---------- Libraries ----------
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <LittleFS.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include "secrets.h"

// ---------- Wi‑Fi ----------
// WIFI_SSID and WIFI_PASSWORD are defined in the secrets.h file
unsigned long last_wifi_check = 0;
unsigned long wifi_check_interval = 20000;

// ---------- Temperature (DS18B20) ----------
#define ONE_WIRE_BUS D1  // D1 = GPIO5

OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature tempSensors(&oneWire);

unsigned long lastTempRequest = 0;
const unsigned long TEMP_INTERVAL_MS = 2000;  // 2 seconds
float lastTempC = NAN;
const float TEMP_COEFF = 0.02;

// ----- Calibration data -----
// Each point: (EC in uS/cm) and volt
struct CalPoint {
  float ec_us;
  float volt;  // averaged analogRead(A0) value (0..1023) * 3.2 V / 1024
};

CalPoint lowPts[3];
CalPoint highPts[3];
bool lowRecorded[3] = { false, false, false };
bool highRecorded[3] = { false, false, false };

// Linear model per range: EC(uS/cm) = m * V + b
float mLow = 0, bLow = 0;
float mHigh = 0, bHigh = 0;

float volt0 = 0;  // baseline volt offset (measured in distilled / probe out)

// ----- Range switching (hysteresis) -----
bool useHighRange = false;

// Switch between two linear regions (<2763 and >4098)
const float SWITCH_UP_US = 3600.0f;    // go to high if EC rises above this
const float SWITCH_DOWN_US = 3200.0f;  // go back to low if EC falls below this

// ----- Volt rolling buffer (3 s @ 25 ms → 120 samples) -----
const int SAMPLE_INTERVAL_MS = 25;
const int NUM_SAMPLES = 480;  // 120 * 25 ms = 3000 ms = 3 s
float voltSamples[NUM_SAMPLES];
int voltIndex = 0;
bool voltBufferFilled = false;
unsigned long lastVoltSample = 0;

// ---------- Web server ----------
ESP8266WebServer server(80);

// ---------- Helper Functions ----------
float getAveragedVolt() {
  float sum = 0.0f;

  int count = voltBufferFilled ? NUM_SAMPLES : voltIndex;

  if (count == 0) {
    return analogRead(A0) * 0.003125;  //convert to voltage 3.2/1024
  }

  for (int i = 0; i < count; i++) {
    sum += voltSamples[i];
  }

  return (float)(sum / count);
}

void handleVolt() {
  float volt = getAveragedVolt();  // Average Analog Voltage: 0..1023
  server.send(200, "text/plain", String(volt, 4));
}

void handleZero() {
  volt0 = getAveragedVolt();
  server.send(200, "text/plain", "Baseline stored: volt0=" + String(volt0));
}

bool fitLine3(const CalPoint pts[3], const bool recorded[3], float& m, float& b) {
  // ensure all 3 are present
  for (int i = 0; i < 3; i++) {
    if (!recorded[i]) return false;
  }

  // Least squares: y = m*x + b, where x=volt, y=ec_us
  float sum_x = 0, sum_y = 0, sum_xx = 0, sum_xy = 0;
  for (int i = 0; i < 3; i++) {
    float x = (float)pts[i].volt;
    float y = pts[i].ec_us;
    sum_x += x;
    sum_y += y;
    sum_xx += x * x;
    sum_xy += x * y;
  }

  const float n = 3.0f;
  float denom = n * sum_xx - sum_x * sum_x;
  if (denom == 0) return false;

  m = (n * sum_xy - sum_x * sum_y) / denom;
  b = (sum_y - m * sum_x) / n;
  return true;
}

void handleRecord() {
  // Expected args:
  //   set=low|high
  //   point=1|2|3
  //   ec=<uS/cm>
  if (!server.hasArg("set") || !server.hasArg("point") || !server.hasArg("ec")) {
    server.send(400, "text/plain", "Need args: set=low|high, point=1..3, ec=<uS/cm>");
    return;
  }

  String setName = server.arg("set");
  int point = server.arg("point").toInt();
  if (point < 1 || point > 3) {
    server.send(400, "text/plain", "Invalid point (use 1..3)");
    return;
  }

  float ec25_us = server.arg("ec").toFloat();  // button value (defined at 25°C)
  float ec_us = ec25_us;                       // what we will store for calibration: EC at current temp
  float volt = getAveragedVolt() - volt0;

  // convert EC@25 -> EC@T for calibration point storage
  if (!isnan(lastTempC) && lastTempC > -10 && lastTempC < 80) {
    ec_us = ec25_us * (1.0f + TEMP_COEFF * (lastTempC - 25.0f));
  }

  int idx = point - 1;

  if (setName == "low") {
    lowPts[idx].ec_us = ec_us;
    lowPts[idx].volt = volt;
    lowRecorded[idx] = true;
  } else if (setName == "high") {
    highPts[idx].ec_us = ec_us;
    highPts[idx].volt = volt;
    highRecorded[idx] = true;
  } else {
    server.send(400, "text/plain", "Invalid set (use low or high)");
    return;
  }

  server.send(200, "text/plain",
              "Stored " + setName + " point " + String(point) + ": EC = " + String(ec_us, 0) + " µS/cm @" + String(lastTempC, 1) + " ºC, volt = " + String(volt, 4) + "V");
}

void handleCalibrate() {
  // Fit low range
  if (!fitLine3(lowPts, lowRecorded, mLow, bLow)) {
    server.send(400, "text/plain", "Low range: need 3 recorded points (set=low, point=1..3)");
    return;
  }

  // Fit high range
  if (!fitLine3(highPts, highRecorded, mHigh, bHigh)) {
    server.send(400, "text/plain", "High range: need 3 recorded points (set=high, point=1..3)");
    return;
  }

  // Save to file
  File f = LittleFS.open("/ec_cal.txt", "w");
  if (!f) {
    server.send(500, "text/plain", "Failed to open /ec_cal.txt for writing");
    return;
  }
  f.printf("volt0=%f\nmLow=%f\nbLow=%f\nmHigh=%f\nbHigh=%f\n", volt0, mLow, bLow, mHigh, bHigh);
  f.close();

  // Clear recorded points so a new calibration starts clean
  for (int i = 0; i < 3; i++) {
    lowRecorded[i] = false;
    highRecorded[i] = false;
  }

  server.send(200, "text/plain",
              "Calibrated+saved. "
              "Low: m="
                + String(mLow, 6) + " b=" + String(bLow, 2) + " | "
                                                              "High: m="
                + String(mHigh, 6) + " b=" + String(bHigh, 2));
}


void loadCalibration() {
  if (!LittleFS.exists("/ec_cal.txt")) {
    Serial.println("No EC calibration file found.");
    return;
  }

  File f = LittleFS.open("/ec_cal.txt", "r");
  if (!f) {
    Serial.println("Failed to open /ec_cal.txt");
    return;
  }

  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) continue;

    int eq = line.indexOf('=');
    if (eq < 0) continue;

    String key = line.substring(0, eq);
    float val = line.substring(eq + 1).toFloat();

    if (key == "volt0") volt0 = val;
    else if (key == "mLow") mLow = val;
    else if (key == "bLow") bLow = val;
    else if (key == "mHigh") mHigh = val;
    else if (key == "bHigh") bHigh = val;
  }

  f.close();

  Serial.printf("Loaded EC calibration:\n");
  Serial.printf("  Low : m=%.6f b=%.2f\n", mLow, bLow);
  Serial.printf("  High: m=%.6f b=%.2f\n", mHigh, bHigh);
}

void handleEC() {
  float volt = getAveragedVolt() - volt0;

  // need both calibrations to do switching
  if ((mLow == 0 && bLow == 0) || (mHigh == 0 && bHigh == 0)) {
    server.send(200, "text/plain", "ec_us=NA");
    return;
  }

  // First compute with the currently selected range
  float ec_us = useHighRange ? (mHigh * volt + bHigh) : (mLow * volt + bLow);

  // Hysteresis switch decision based on computed EC
  if (!useHighRange && ec_us > SWITCH_UP_US) {
    useHighRange = true;
    ec_us = mHigh * volt + bHigh;  // recompute after switching
  } else if (useHighRange && ec_us < SWITCH_DOWN_US) {
    useHighRange = false;
    ec_us = mLow * volt + bLow;  // recompute after switching
  }

  String ec25_str = "NA";
  if (!isnan(lastTempC) && lastTempC > -10 && lastTempC < 80) {
    float ec25_us = ec_us / (1.0f + TEMP_COEFF * (lastTempC - 25.0f));
    ec25_str = String(ec25_us, 0);
  }

  String temp_str = "NA";
  if (!isnan(lastTempC) && lastTempC > -10 && lastTempC < 80) {
    temp_str = String(lastTempC, 1);
  }

  // response to server also inlcudes more than just the required ec_us and ec25_us for debugging purposes.
  server.send(200, "text/plain",
              "volt=" + String(volt, 4) + ", range=" + String(useHighRange ? "high" : "low") + ", tempC=" + temp_str + ", ec_us=" + String(ec_us, 0) + ", ec25_us=" + ec25_str);
}

// ----- Temperature (DS18B20) -----
void handleTemp() {
  // Dallas lib returns -127 if disconnected; also handle NAN
  if (isnan(lastTempC) || lastTempC <= -100) {
    server.send(200, "text/plain", "NA");
    return;
  }
  server.send(200, "text/plain", String(lastTempC, 1));  // e.g. "23.4"
}

void setup() {
  Serial.begin(115200);  // Start serial communication
  delay(2000);           // give time to startup

  // ---------- LittleFS ----------
  if (!LittleFS.begin()) {
    Serial.println("LittleFS mount failed!");
    return;
  }
  Serial.println("\nLittleFS mounted successfully");
  loadCalibration();

  // ---------- Web server ----------
  server.serveStatic("/", LittleFS, "/index.html");
  server.serveStatic("/style.css", LittleFS, "/style.css");
  server.serveStatic("/script.js", LittleFS, "/script.js");
  server.on("/volt", handleVolt);
  server.on("/record", handleRecord);
  server.on("/calibrate", handleCalibrate);
  server.on("/ec", handleEC);
  server.on("/zero", handleZero);
  server.on("/temp", handleTemp);

  // ----- Wi‑Fi -----
  Serial.printf("Connecting to Wi-Fi %s\n", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.printf("\nWi-Fi connected,\nIP: %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("RSSI: %d\n", WiFi.RSSI());

  // ----- Web server -----
  server.begin();  // Start listening for incoming HTTP connections
  Serial.println("HTTP server started");

  // ----- Temperature (DS18B20) -----
  tempSensors.begin();  // start DS18B20
}

void loop() {
  // ----- Wi‑Fi reconnect -----
  // Check every 10 seconds
  if (WiFi.status() != WL_CONNECTED && millis() - last_wifi_check > wifi_check_interval) {
    last_wifi_check = millis();
    Serial.println("Wi-Fi lost. Reconnecting...");
    WiFi.disconnect();  // First disconnect before reconnecting
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }

  // ----- Web server -----
  server.handleClient();  // Process any incoming web requests

  // ----- periodic temperature sampling -----
  if (millis() - lastTempRequest >= TEMP_INTERVAL_MS) {
    lastTempRequest = millis();

    tempSensors.requestTemperatures();           // start conversion
    lastTempC = tempSensors.getTempCByIndex(0);  // read result
  }

  // ----- periodic Volt sampling -----
  if (millis() - lastVoltSample >= SAMPLE_INTERVAL_MS) {
    lastVoltSample = millis();

    float raw = analogRead(A0) * 0.003125;  //convert ADC to voltage 3.2/1024
    voltSamples[voltIndex++] = raw;

    if (voltIndex >= NUM_SAMPLES) {
      voltIndex = 0;
      voltBufferFilled = true;
    }
  }
}
