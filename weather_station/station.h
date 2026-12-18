// station.h - спільний стан метеостанції: покази, конфігурація, історія, лічильники, черга команд
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include "config.h"
#include "mini_json.h"

enum SensorId { S_TEMP = 0, S_HUM, S_PRESS, S_LIGHT, S_AIR, S_WIND, S_COUNT };

struct SensorMeta {
  const char *key;
  const char *unit;
};
static const SensorMeta SENSOR_META[S_COUNT] = {
  {"temperature", "°C"}, {"humidity", "%"},  {"pressure", "hPa"},
  {"light", "lx"},       {"air_quality", "ppm"}, {"wind_speed", "m/s"}};

enum HealthState { H_OK = 0, H_FAULT = 1, H_STALE = 2, H_ABSENT = 3 };
static const char *HEALTH_NAME[] = {"ok", "fault", "stale", "absent"};

struct Snapshot {
  float value[S_COUNT];
  uint8_t health[S_COUNT];
  float batteryV;
  int batteryPct;
  uint32_t ts;  // unix-час, якщо NTP синхронізовано, інакше секунди з запуску
};

struct HistorySample {
  uint32_t ts;
  float value[S_COUNT];
};

struct StationConfig {
  uint16_t intervalS;
  char location[32];
  float calTemp;      // зсув, °C
  float calHum;       // зсув, %
  float calPress;     // зсув, hPa
  float calLuxScale;  // множник
  float mqR0;         // опір MQ-135 у чистому повітрі, кОм
};

struct Stats {
  uint32_t mqttPublished, mqttFailed, mqttBytes, mqttReconnects, mqttReceived;
  uint32_t httpRequests, http2xx, http4xx, http429, httpBytes;
  uint32_t bleConnections, bleReads, bleWrites, bleNotifies, bleAuthFailed;
};

struct Command {
  char source;      // 'M' - MQTT, 'B' - BLE, 'H' - HTTP
  char key[24];
  char value[48];
};

// ---- Глобальний стан ----
static Snapshot g_now;
static StationConfig g_cfg;
static Stats g_stats;
static HistorySample g_hist[HISTORY_LEN];
static uint16_t g_histCount = 0;
static uint16_t g_histHead = 0;  // індекс наступного запису
static volatile uint32_t g_cfgRevision = 0;
static char g_cfgLastSource = '-';
static bool g_mqttUp = false;
static uint8_t g_bleClients = 0;
static bool g_measureNow = false;
static QueueHandle_t g_cmdQueue = nullptr;
static Preferences g_prefs;

inline uint32_t nowTs() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : (uint32_t)(millis() / 1000);
}

inline void cfgLoad() {
  g_prefs.begin("wstation", true);
  g_cfg.intervalS = g_prefs.getUShort("interval", DEFAULT_INTERVAL_S);
  String loc = g_prefs.getString("location", DEFAULT_LOCATION);
  strlcpy(g_cfg.location, loc.c_str(), sizeof(g_cfg.location));
  g_cfg.calTemp = g_prefs.getFloat("cal_temp", 0.0f);
  g_cfg.calHum = g_prefs.getFloat("cal_hum", 0.0f);
  g_cfg.calPress = g_prefs.getFloat("cal_press", 0.0f);
  g_cfg.calLuxScale = g_prefs.getFloat("cal_lux", 1.0f);
  g_cfg.mqR0 = g_prefs.getFloat("mq_r0", DEFAULT_MQ_R0);
  g_prefs.end();
  if (g_cfg.intervalS < MIN_INTERVAL_S || g_cfg.intervalS > MAX_INTERVAL_S) g_cfg.intervalS = DEFAULT_INTERVAL_S;
}

inline void cfgSave() {
  g_prefs.begin("wstation", false);
  g_prefs.putUShort("interval", g_cfg.intervalS);
  g_prefs.putString("location", g_cfg.location);
  g_prefs.putFloat("cal_temp", g_cfg.calTemp);
  g_prefs.putFloat("cal_hum", g_cfg.calHum);
  g_prefs.putFloat("cal_press", g_cfg.calPress);
  g_prefs.putFloat("cal_lux", g_cfg.calLuxScale);
  g_prefs.putFloat("mq_r0", g_cfg.mqR0);
  g_prefs.end();
}

// Єдина точка зміни конфігурації для всіх протоколів (MQTT, REST, BLE).
// Повертає true, якщо ключ відомий і значення коректне.
inline bool cfgApply(const char *key, const String &value, char source) {
  bool ok = false;
  if (!strcmp(key, "interval") || !strcmp(key, "interval_s")) {
    long v = value.toInt();
    if (v >= MIN_INTERVAL_S && v <= MAX_INTERVAL_S) { g_cfg.intervalS = (uint16_t)v; ok = true; }
  } else if (!strcmp(key, "location")) {
    if (value.length() > 0 && value.length() < sizeof(g_cfg.location)) {
      strlcpy(g_cfg.location, value.c_str(), sizeof(g_cfg.location));
      ok = true;
    }
  } else if (!strcmp(key, "cal_temp")) { g_cfg.calTemp = value.toFloat(); ok = fabsf(g_cfg.calTemp) <= 20; }
  else if (!strcmp(key, "cal_hum")) { g_cfg.calHum = value.toFloat(); ok = fabsf(g_cfg.calHum) <= 30; }
  else if (!strcmp(key, "cal_press")) { g_cfg.calPress = value.toFloat(); ok = fabsf(g_cfg.calPress) <= 50; }
  else if (!strcmp(key, "cal_lux")) { float v = value.toFloat(); if (v > 0.1f && v < 10) { g_cfg.calLuxScale = v; ok = true; } }
  else if (!strcmp(key, "mq_r0")) { float v = value.toFloat(); if (v > 1 && v < 1000) { g_cfg.mqR0 = v; ok = true; } }
  else if (!strcmp(key, "measure")) { g_measureNow = true; return true; }
  if (ok) {
    cfgSave();
    g_cfgLastSource = source;
    g_cfgRevision++;
  }
  return ok;
}

// Команди з інших задач FreeRTOS (BLE, MQTT) потрапляють у чергу й виконуються в loop()
inline void cmdPost(char source, const char *key, const String &value) {
  if (!g_cmdQueue) return;
  Command c;
  c.source = source;
  strlcpy(c.key, key, sizeof(c.key));
  strlcpy(c.value, value.c_str(), sizeof(c.value));
  xQueueSend(g_cmdQueue, &c, 0);
}

inline void cmdProcess() {
  Command c;
  while (g_cmdQueue && xQueueReceive(g_cmdQueue, &c, 0) == pdTRUE) {
    bool ok = cfgApply(c.key, String(c.value), c.source);
    Serial.printf("[cfg] %c: %s=%s -> %s\n", c.source, c.key, c.value, ok ? "OK" : "відхилено");
  }
}

inline void histPush(const Snapshot &s) {
  g_hist[g_histHead].ts = s.ts;
  for (int i = 0; i < S_COUNT; i++) g_hist[g_histHead].value[i] = s.value[i];
  g_histHead = (g_histHead + 1) % HISTORY_LEN;
  if (g_histCount < HISTORY_LEN) g_histCount++;
}

// i-й за віком запис (0 - найстаріший)
inline const HistorySample &histAt(uint16_t i) {
  uint16_t start = (g_histHead + HISTORY_LEN - g_histCount) % HISTORY_LEN;
  return g_hist[(start + i) % HISTORY_LEN];
}

inline const char *airCategory(float ppm) {
  if (ppm < 800) return "good";
  if (ppm < 1200) return "moderate";
  return "poor";
}

// JSON одного датчика: {"value":22.4,"unit":"°C","status":"ok"}
inline int sensorJson(int i, char *buf, size_t n) {
  if (i == S_AIR) {
    return snprintf(buf, n, "{\"value\":%.0f,\"unit\":\"%s\",\"status\":\"%s\",\"category\":\"%s\"}", g_now.value[i],
                    SENSOR_META[i].unit, HEALTH_NAME[g_now.health[i]], airCategory(g_now.value[i]));
  }
  int digits = (i == S_LIGHT) ? 0 : (i == S_PRESS ? 1 : 1);
  return snprintf(buf, n, "{\"value\":%.*f,\"unit\":\"%s\",\"status\":\"%s\"}", digits, g_now.value[i],
                  SENSOR_META[i].unit, HEALTH_NAME[g_now.health[i]]);
}

inline int findSensor(const String &name) {
  for (int i = 0; i < S_COUNT; i++)
    if (name == SENSOR_META[i].key) return i;
  return -1;
}
