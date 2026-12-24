#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <ESP32Servo.h>

/* ================= WIFI & SERVER ================= */
const char* ssid     = "YOUR_WIFI_NAME";
const char* password = "YOUR_WIFI_PASSWORD";
String apiKeyValue   = "YOUR_API_KEY";
String serverURL     = "http://YOUR_SERVER/post-esp-data.php";
String sensorName    = "MQ-5 Gas Monitor";
String sensorLocation = "YOUR_LOCATION";

/* ================= OLED ================= */
#define SDA_PIN 21
#define SCL_PIN 22
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

/* ================= PINS ================= */
#define MQ5_PIN    33
#define SERVO_PIN  14
#define BUZZER_PIN 27
#define LED_PIN     23       // GPIO2 is a strapping pin – conflicts with WiFi, use GPIO5

/* ================= SETTINGS ================= */
int GAS_THRESHOLD_HIGH = 500;   // Immediate close
int GAS_THRESHOLD_LOW  = 300;   // Must stay below this for 2s to open

#define SERVO_OPEN_ANGLE  0
#define SERVO_CLOSE_ANGLE 90

#define SERVER_INTERVAL 10000
#define OLED_INTERVAL   200

/* ================= GLOBALS ================= */
int gasRaw      = 0;
int gasFiltered = 0;

bool gasLeak      = false;
bool waitingToOpen = false;
bool valveIsOpen  = true;       // Tracks actual servo state to avoid redundant writes

String valveStatus  = "OPEN";
int    lastHttpCode = 0;       // Stores last server response code
Servo gasServo;

unsigned long lastServerSend  = 0;
unsigned long lastOLEDUpdate  = 0;
unsigned long lastSerialPrint = 0;
unsigned long safeStartTime   = 0;

/* ================================================= */

void openValve() {
  if (!valveIsOpen) {
    gasServo.write(SERVO_OPEN_ANGLE);
    valveIsOpen  = true;
    valveStatus  = "OPEN";
    Serial.println("[SERVO] Valve moved → OPEN (0°)");
  }
}

void closeValve() {
  if (valveIsOpen) {
    gasServo.write(SERVO_CLOSE_ANGLE);
    valveIsOpen  = false;
    valveStatus  = "CLOSED";
    Serial.println("[SERVO] Valve moved → CLOSED (90°)");
  }
}

/* ================================================= */

void setup() {
  Serial.begin(115200);
  Serial.println("\n========== GAS MONITOR BOOT ==========");

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  pinMode(BUZZER_PIN, OUTPUT);

  gasServo.attach(SERVO_PIN);
  gasServo.write(SERVO_OPEN_ANGLE);   // physically move to 0° on boot
  valveIsOpen = true;
  valveStatus = "OPEN";
  Serial.println("[SERVO] Boot position → OPEN (0°)");

  Wire.begin(SDA_PIN, SCL_PIN);
  u8g2.begin();
  Serial.println("[OLED] Display initialised");

  Serial.print("[WiFi] Connecting to ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  // Non-blocking boot message while WiFi connects
  int dots = 0;
  while (WiFi.status() != WL_CONNECTED && dots < 20) {
    delay(500);
    Serial.print(".");
    dots++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] Connected! IP: " + WiFi.localIP().toString());
  } else {
    Serial.println("\n[WiFi] Not connected – will retry in loop");
  }
  Serial.println("=======================================\n");
}

/* ================================================= */

void loop() {

  /* 1️⃣  SENSOR READING WITH SMOOTHING */
  gasRaw      = analogRead(MQ5_PIN);
  gasFiltered = (gasFiltered * 3 + gasRaw) / 4;   // IIR low-pass

  if (millis() - lastSerialPrint >= 1000) {
    Serial.print("[GAS] Raw: ");    Serial.print(gasRaw);
    Serial.print(" | Filtered: ");  Serial.print(gasFiltered);
    Serial.print(" | Valve: ");     Serial.print(valveStatus);
    Serial.print(" | Last HTTP: "); Serial.println(lastHttpCode == 0 ? "N/A" : String(lastHttpCode));
    lastSerialPrint = millis();
  }

  /* 2️⃣  DANGER: GAS ABOVE HIGH THRESHOLD → CLOSE IMMEDIATELY */
  if (gasFiltered > GAS_THRESHOLD_HIGH && !gasLeak) {

    gasLeak       = true;
    waitingToOpen = false;

    Serial.println("[ALERT] Gas exceeded HIGH threshold! Closing valve...");
    closeValve();
    Serial.println("[ALERT] !!! GAS LEAK DETECTED – VALVE CLOSED !!!");
  }

  /* 3️⃣  GAS DROPPED BELOW LOW THRESHOLD → START SAFETY TIMER */
  if (gasLeak && !waitingToOpen && gasFiltered < GAS_THRESHOLD_LOW) {

    waitingToOpen = true;
    safeStartTime = millis();

    Serial.println("[RECOVERY] Gas below LOW threshold. Starting 2s stability timer...");
  }

  /* 4️⃣  SAFETY TIMER WINDOW */
  if (waitingToOpen) {

    unsigned long elapsed = millis() - safeStartTime;

    if (gasFiltered >= GAS_THRESHOLD_LOW) {
      // Gas spiked again → cancel timer
      waitingToOpen = false;
      Serial.print("[RECOVERY] Gas unstable (");
      Serial.print(gasFiltered);
      Serial.println("). Timer cancelled – valve stays CLOSED.");
    }
    else if (elapsed >= 2000) {
      // Stable for 2 s → safe to reopen
      gasLeak       = false;
      waitingToOpen = false;

      noTone(BUZZER_PIN);             // silence buzzer
      digitalWrite(LED_PIN, LOW);

      Serial.println("[RECOVERY] 2s stability confirmed. Reopening valve...");
      openValve();
      Serial.println("[RECOVERY] System SECURE – Valve OPEN");
    }
    else {
      // Show countdown progress
      Serial.print("[RECOVERY] Stabilising... ");
      Serial.print(elapsed);
      Serial.println(" / 2000 ms");
    }
  }

  /* 5️⃣  ALARM – LED blinks ONLY during gas leak */
  if (gasLeak) {
    runNonBlockingAlarm();
  } else {
    noTone(BUZZER_PIN);
    digitalWrite(LED_PIN, LOW);   // LED always OFF when no leak
  }

  /* 6️⃣  OLED UPDATE */
  if (millis() - lastOLEDUpdate > OLED_INTERVAL) {
    drawOLED();
    lastOLEDUpdate = millis();
  }

  /* 7️⃣  SERVER UPDATE */
  if (millis() - lastServerSend > SERVER_INTERVAL) {
    if (WiFi.status() == WL_CONNECTED) {
      sendToServer();
    } else {
      Serial.println("[SERVER] WiFi disconnected – skipping upload");
    }
    lastServerSend = millis();
  }
}

/* ================================================= */

void runNonBlockingAlarm() {
  if ((millis() / 300) % 2 == 0) {
    tone(BUZZER_PIN, 1000);
    digitalWrite(LED_PIN, HIGH);
  } else {
    noTone(BUZZER_PIN);
    digitalWrite(LED_PIN, LOW);
  }
}

/* ================================================= */

void drawOLED() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(25, 10, "GAS MONITORING");

  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 28, "LVL:");

  int barWidth = map(gasFiltered, 0, 4095, 0, 65);
  u8g2.drawFrame(30, 20, 67, 10);
  u8g2.drawBox(31, 21, constrain(barWidth, 0, 65), 8);

  char valBuf[10];
  sprintf(valBuf, "%d", gasFiltered);
  u8g2.drawStr(100, 28, valBuf);

  u8g2.drawHLine(0, 35, 128);

  u8g2.setFont(u8g2_font_7x14B_tf);
  if (gasLeak)          u8g2.drawStr(0, 55, "DANGER: LEAK");
  else if (waitingToOpen) u8g2.drawStr(0, 55, "STABILIZING...");
  else                  u8g2.drawStr(0, 55, "SYSTEM: SECURE");

  if (WiFi.status() == WL_CONNECTED)
    u8g2.drawStr(115, 10, "W");

  u8g2.sendBuffer();
}

/* ================================================= */

void sendToServer() {

  Serial.println("[SERVER] Sending data...");
  Serial.print  ("[SERVER]   Gas value : "); Serial.println(gasFiltered);
  Serial.print  ("[SERVER]   Leak flag : "); Serial.println(gasLeak ? "1 (LEAK)" : "0 (OK)");
  Serial.print  ("[SERVER]   Valve     : "); Serial.println(valveStatus);

  HTTPClient http;
  http.begin(serverURL);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");

  String postData = "api_key="  + apiKeyValue   +
                    "&sensor="  + sensorName     +
                    "&location="+ sensorLocation +
                    "&value1="  + String(gasFiltered)         +
                    "&value2="  + String(gasLeak ? 1 : 0)     +
                    "&value3="  + valveStatus;

  int httpCode = http.POST(postData);
  lastHttpCode = httpCode;
  String response = http.getString();
  http.end();

  if (httpCode > 0) {
    Serial.print  ("[SERVER] HTTP ");  Serial.print(httpCode);
    Serial.print  (" | Response: ");  Serial.println(response);
  } else {
    Serial.print("[SERVER] POST failed. Error: ");
    Serial.println(http.errorToString(httpCode));
  }
}
