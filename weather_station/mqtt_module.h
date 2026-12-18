// mqtt_module.h - MQTT-клієнт на esp-mqtt: QoS 0/1, retained, LWT, keepalive,
// перепідключення з експоненційною затримкою (backoff) і підписка на команди конфігурації
#pragma once
#include <WiFi.h>
#include <mqtt_client.h>
#include "station.h"

static esp_mqtt_client_handle_t g_mqtt = nullptr;
static char g_topicLwt[96];
static char g_uri[64];
static char g_clientId[40];
static bool g_mqttStarted = false;
static volatile bool g_mqttNeedRetry = false;
static volatile bool g_mqttJustConnected = false;
static uint32_t g_backoffMs = MQTT_BACKOFF_MIN_MS;
static uint32_t g_nextRetryMs = 0;
static uint32_t g_seq = 0;
static uint32_t g_lastHeartbeat = 0;
static uint32_t g_mqttConnectedAt = 0;
static uint32_t g_cfgRevisionPublished = 0;
static bool g_mqttRetryPending = false;

inline void topicBuild(char *dst, size_t n, const char *sub) { snprintf(dst, n, "%s/%s", TOPIC_ROOT, sub); }

// Публікація з обліком статистики. Повертає true, якщо брокер/черга прийняли повідомлення.
inline bool mqttPub(const char *sub, const char *payload, int qos, bool retain) {
  if (!g_mqtt || !g_mqttUp) return false;
  char topic[112];
  topicBuild(topic, sizeof(topic), sub);
  int len = strlen(payload);
  int id = esp_mqtt_client_publish(g_mqtt, topic, payload, len, qos, retain ? 1 : 0);
  if (id < 0) {
    g_stats.mqttFailed++;
    return false;
  }
  g_stats.mqttPublished++;
  g_stats.mqttBytes += len;
  return true;
}

// Розбір команди: значення або JSON {"value": ...}
inline String mqttPayloadValue(const String &raw) {
  String s = raw;
  s.trim();
  if (s.length() && s[0] == '{') {
    String str;
    float num;
    if (jsonGetString(s, "value", str)) return str;
    if (jsonGetNumber(s, "value", num)) return String(num, 3);
  }
  return s;
}

inline void mqttEventHandler(void *arg, esp_event_base_t base, int32_t eventId, void *eventData) {
  esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)eventData;
  switch ((esp_mqtt_event_id_t)eventId) {
    case MQTT_EVENT_CONNECTED:
      g_mqttUp = true;
      g_mqttJustConnected = true;
      g_backoffMs = MQTT_BACKOFF_MIN_MS;
      g_mqttConnectedAt = millis();
      break;
    case MQTT_EVENT_DISCONNECTED:
    case MQTT_EVENT_ERROR:
      g_mqttUp = false;
      g_mqttNeedRetry = true;
      break;
    case MQTT_EVENT_DATA:
      if (ev->current_data_offset == 0 && ev->data_len == ev->total_data_len && ev->topic_len > 0) {
        g_stats.mqttReceived++;
        String topic(ev->topic, ev->topic_len);
        String payload(ev->data, ev->data_len);
        // <root>/config/<ключ>/set
        String prefix = String(TOPIC_ROOT) + "/config/";
        if (topic.startsWith(prefix) && topic.endsWith("/set")) {
          String key = topic.substring(prefix.length(), topic.length() - 4);
          cmdPost('M', key.c_str(), mqttPayloadValue(payload));
        }
      }
      break;
    default:
      break;
  }
}

inline void mqttBegin() {
  snprintf(g_uri, sizeof(g_uri), "mqtt://%s:%d", MQTT_HOST, MQTT_PORT);
  snprintf(g_clientId, sizeof(g_clientId), "%s-%06X", STATION_ID, (uint32_t)(ESP.getEfuseMac() >> 24));
  topicBuild(g_topicLwt, sizeof(g_topicLwt), "status/online");

  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.uri = g_uri;
  cfg.credentials.client_id = g_clientId;
  cfg.session.last_will.topic = g_topicLwt;
  cfg.session.last_will.msg = "offline";
  cfg.session.last_will.msg_len = 7;
  cfg.session.last_will.qos = 1;
  cfg.session.last_will.retain = 1;
  cfg.session.keepalive = MQTT_KEEPALIVE_S;
  cfg.network.disable_auto_reconnect = true;  // перепідключення керуємо самі (backoff)
  cfg.network.timeout_ms = 8000;
  cfg.buffer.size = 1024;
  g_mqtt = esp_mqtt_client_init(&cfg);
  esp_mqtt_client_register_event(g_mqtt, MQTT_EVENT_ANY, mqttEventHandler, nullptr);
}

inline void mqttPublishConfig() {
  char buf[64];
  snprintf(buf, sizeof(buf), "%u", g_cfg.intervalS);
  mqttPub("config/interval", buf, 1, true);
  mqttPub("config/location", g_cfg.location, 1, true);
  g_cfgRevisionPublished = g_cfgRevision;
}

inline void mqttPublishDiagnostics() {
  char buf[320];
  int ok = 0;
  for (int i = 0; i < S_COUNT; i++) if (g_now.health[i] == H_OK) ok++;
  snprintf(buf, sizeof(buf),
           "{\"uptime_s\":%lu,\"heap_free\":%u,\"rssi\":%d,\"fw\":\"%s\",\"sensors_ok\":%d,\"sensors_total\":%d,"
           "\"mqtt_pub\":%lu,\"mqtt_fail\":%lu,\"mqtt_reconnects\":%lu,\"http_requests\":%lu,\"ble_clients\":%u}",
           millis() / 1000, ESP.getFreeHeap(), WiFi.RSSI(), FW_VERSION, ok, (int)S_COUNT, g_stats.mqttPublished,
           g_stats.mqttFailed, g_stats.mqttReconnects, g_stats.httpRequests, g_bleClients);
  mqttPub("status/diagnostics", buf, 0, false);
}

inline void mqttPublishTelemetry() {
  char sj[160], buf[320];
  for (int i = 0; i < S_COUNT; i++) {
    if (g_now.health[i] == H_ABSENT || isnan(g_now.value[i])) continue;
    sensorJson(i, sj, sizeof(sj));
    // sj починається з '{': додаємо метадані станції перед полями датчика
    snprintf(buf, sizeof(buf), "{\"station\":\"%s\",\"sensor\":\"%s\",\"ts\":%lu,\"seq\":%lu,\"location\":\"%s\",%s",
             STATION_ID, SENSOR_META[i].key, (unsigned long)g_now.ts, (unsigned long)g_seq++, g_cfg.location, sj + 1);
    char sub[40];
    snprintf(sub, sizeof(sub), "sensors/%s", SENSOR_META[i].key);
    mqttPub(sub, buf, 1, true);  // QoS 1 + retained: останній показ доступний новим підписникам
  }
  snprintf(buf, sizeof(buf), "{\"value\":%d,\"voltage\":%.2f,\"unit\":\"%%\"}", g_now.batteryPct, g_now.batteryV);
  mqttPub("status/battery", buf, 0, true);
}

// Викликається з loop(): підключення, backoff, heartbeat, синхронізація конфігурації
inline void mqttLoop(bool wifiUp) {
  uint32_t now = millis();
  if (!wifiUp) return;
  if (!g_mqttStarted) {
    esp_mqtt_client_start(g_mqtt);
    g_mqttStarted = true;
    Serial.println("[mqtt] запуск клієнта");
  }
  if (g_mqttJustConnected) {
    g_mqttJustConnected = false;
    Serial.println("[mqtt] підключено");
    mqttPub("status/online", "online", 1, true);
    char topic[112];
    topicBuild(topic, sizeof(topic), "config/+/set");
    esp_mqtt_client_subscribe(g_mqtt, topic, 1);
    mqttPublishConfig();
    mqttPublishDiagnostics();
  }
  if (g_mqttNeedRetry) {
    g_mqttNeedRetry = false;
    // експоненційна затримка 1, 2, 4 ... 60 c + випадковий джиттер до 25 %
    uint32_t jitter = random(0, g_backoffMs / 4 + 1);
    g_nextRetryMs = now + g_backoffMs + jitter;
    Serial.printf("[mqtt] втрата зв'язку, повтор через %lu мс\n", (unsigned long)(g_backoffMs + jitter));
    g_backoffMs = min<uint32_t>(g_backoffMs * 2, MQTT_BACKOFF_MAX_MS);
    g_mqttRetryPending = true;
  }
  if (g_mqttRetryPending && (int32_t)(now - g_nextRetryMs) >= 0) {
    g_mqttRetryPending = false;
    g_stats.mqttReconnects++;
    esp_mqtt_client_reconnect(g_mqtt);
  }
  if (g_mqttUp) {
    if (g_cfgRevisionPublished != g_cfgRevision) mqttPublishConfig();
    if (now - g_lastHeartbeat >= HEARTBEAT_PERIOD_MS) {
      g_lastHeartbeat = now;
      mqttPublishDiagnostics();
    }
  }
}
