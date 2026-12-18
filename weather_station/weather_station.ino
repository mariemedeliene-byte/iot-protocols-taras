// Практична робота 3: мультипротокольна метеостанція ESP32 (MQTT + HTTP REST + BLE)
// Датчики: BME280 (I2C), BH1750 (I2C), MQ-135 (ADC), анемометр (потенціометр, ADC)
#include <WiFi.h>
#include <time.h>
#include "config.h"
#include "station.h"
#include "sensors.h"
#include "mqtt_module.h"
#include "rest_module.h"
#include "ble_module.h"

static uint32_t lastSampleMs = 0, lastPublishMs = 0, lastHistoryMs = 0, lastWifiTryMs = 0;
static bool wifiStarted = false;

static void wifiLoop() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (!wifiStarted || millis() - lastWifiTryMs > 10000) {
    lastWifiTryMs = millis();
    wifiStarted = true;
    Serial.println("[wifi] підключення...");
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

static void publishCycle() {
  lastPublishMs = millis();
  mqttPublishTelemetry();
  bleUpdateReadings();
  Serial.printf("[data] T=%.1f H=%.1f P=%.1f L=%.0f AQ=%.0f W=%.1f\n", g_now.value[S_TEMP], g_now.value[S_HUM],
                g_now.value[S_PRESS], g_now.value[S_LIGHT], g_now.value[S_AIR], g_now.value[S_WIND]);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\nМетеостанція %s, прошивка %s\n", STATION_ID, FW_VERSION);
  g_cmdQueue = xQueueCreate(8, sizeof(Command));
  cfgLoad();
  sensorsBegin();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  wifiLoop();
  configTime(0, 0, "pool.ntp.org");
  mqttBegin();
  restBegin();
  bleBegin();
  sensorsSample();
}

void loop() {
  uint32_t now = millis();
  wifiLoop();
  bool wifiUp = WiFi.status() == WL_CONNECTED;

  cmdProcess();  // команди з BLE/MQTT -> єдина конфігурація

  if (now - lastSampleMs >= SAMPLE_PERIOD_MS || g_measureNow) {
    lastSampleMs = now;
    sensorsSample();
    if (g_measureNow) {
      g_measureNow = false;
      publishCycle();
    }
  }
  if (now - lastHistoryMs >= (uint32_t)HISTORY_STEP_S * 1000UL) {
    lastHistoryMs = now;
    histPush(g_now);
  }
  if (now - lastPublishMs >= (uint32_t)g_cfg.intervalS * 1000UL) publishCycle();

  mqttLoop(wifiUp);
  bleLoop();
  if (wifiUp) g_http.handleClient();
  delay(2);
}
