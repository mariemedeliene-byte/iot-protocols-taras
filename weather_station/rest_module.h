// rest_module.h - HTTP REST API, CORS, rate limiting, автогенерація OpenAPI-документації
#pragma once
#include <WiFi.h>
#include <WebServer.h>
#include "station.h"
#include "web_ui.h"

static WebServer g_http(HTTP_PORT);

// Єдина таблиця маршрутів: за нею реєструються обробники і генерується документація
struct Route {
  const char *method;
  const char *path;
  const char *summary;
  const char *desc;
};
static const Route ROUTES[] = {
  {"get", "/api/sensors", "Усі показання датчиків", "Поточні відфільтровані та калібровані значення всіх датчиків"},
  {"get", "/api/sensors/{type}", "Показання одного датчика", "type: temperature, humidity, pressure, light, air_quality, wind_speed"},
  {"get", "/api/history", "Історія за останню годину", "Параметри: sensor (необов'язково), limit (кількість останніх точок)"},
  {"get", "/api/config", "Поточна конфігурація", "interval_s, location, параметри калібрування"},
  {"post", "/api/config", "Зміна налаштувань", "JSON: interval_s, location, cal_temp, cal_hum, cal_press, cal_lux, mq_r0"},
  {"get", "/api/status", "Статус системи", "Стан Wi-Fi, MQTT, BLE, час роботи, станція"},
  {"get", "/api/diagnostics", "Діагностика", "Стан датчиків, ресурси пристрою, лічильники протоколів"},
  {"get", "/api/docs", "OpenAPI-документація", "Генерується з таблиці маршрутів у прошивці"},
};

// ---------- Rate limiting: token bucket для кожного клієнта ----------
struct Bucket {
  uint32_t ip;
  float tokens;
  uint32_t lastMs;
};
static Bucket g_buckets[8];

inline bool rateAllow(uint32_t ip) {
  uint32_t now = millis();
  Bucket *b = nullptr, *oldest = &g_buckets[0];
  for (auto &x : g_buckets) {
    if (x.ip == ip) { b = &x; break; }
    if (x.lastMs < oldest->lastMs) oldest = &x;
  }
  if (!b) {
    b = oldest;
    b->ip = ip;
    b->tokens = RATE_LIMIT_BURST;
    b->lastMs = now;
  }
  b->tokens = min<float>(RATE_LIMIT_BURST, b->tokens + (now - b->lastMs) * RATE_LIMIT_PER_SEC / 1000.0f);
  b->lastMs = now;
  if (b->tokens < 1.0f) return false;
  b->tokens -= 1.0f;
  return true;
}

// ---------- Допоміжні ----------
inline void sendCors() {
  g_http.sendHeader("Access-Control-Allow-Origin", "*");
  g_http.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  g_http.sendHeader("Access-Control-Allow-Headers", "Content-Type");
  g_http.sendHeader("Cache-Control", "no-store");
}

inline void sendJson(int code, const String &body) {
  sendCors();
  g_http.send(code, "application/json; charset=utf-8", body);
  if (code < 300) g_stats.http2xx++; else if (code < 500) g_stats.http4xx++;
  g_stats.httpBytes += body.length();
}

inline void sendError(int code, const char *msg) {
  sendJson(code, String("{\"error\":\"") + msg + "\",\"code\":" + code + "}");
}

// Перевірка ліміту; повертає false, якщо відповідь 429 уже надіслано
inline bool guard() {
  g_stats.httpRequests++;
  if (!rateAllow((uint32_t)g_http.client().remoteIP())) {
    g_stats.http429++;
    g_http.sendHeader("Retry-After", "1");
    sendError(429, "too many requests");
    return false;
  }
  return true;
}

inline String sensorsJson() {
  String s = String("{\"station\":\"") + STATION_ID + "\",\"location\":\"" + jsonEscape(g_cfg.location) +
             "\",\"ts\":" + g_now.ts + ",\"sensors\":{";
  char buf[160];
  for (int i = 0; i < S_COUNT; i++) {
    sensorJson(i, buf, sizeof(buf));
    if (i) s += ",";
    s += String("\"") + SENSOR_META[i].key + "\":" + buf;
  }
  s += "}}";
  return s;
}

inline String configJson() {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "{\"interval_s\":%u,\"location\":\"%s\",\"cal_temp\":%.2f,\"cal_hum\":%.2f,\"cal_press\":%.2f,"
           "\"cal_lux\":%.3f,\"mq_r0\":%.2f,\"last_changed_by\":\"%c\"}",
           g_cfg.intervalS, jsonEscape(g_cfg.location).c_str(), g_cfg.calTemp, g_cfg.calHum, g_cfg.calPress,
           g_cfg.calLuxScale, g_cfg.mqR0, g_cfgLastSource);
  return String(buf);
}

// ---------- Обробники ----------
inline void hSensors() {
  if (!guard()) return;
  sendJson(200, sensorsJson());
}

inline void hSensorOne(const String &type) {
  int i = findSensor(type);
  if (i < 0) { sendError(404, "unknown sensor type"); return; }
  char buf[160];
  sensorJson(i, buf, sizeof(buf));
  sendJson(200, String("{\"sensor\":\"") + type + "\",\"ts\":" + g_now.ts + ",\"data\":" + buf + "}");
}

inline void hHistory() {
  if (!guard()) return;
  int only = -1;
  if (g_http.hasArg("sensor")) {
    only = findSensor(g_http.arg("sensor"));
    if (only < 0) { sendError(400, "unknown sensor"); return; }
  }
  uint16_t limit = g_histCount;
  if (g_http.hasArg("limit")) {
    long l = g_http.arg("limit").toInt();
    if (l < 1 || l > HISTORY_LEN) { sendError(400, "limit must be 1..360"); return; }
    limit = min<uint16_t>(limit, (uint16_t)l);
  }
  uint16_t first = g_histCount - limit;
  sendCors();
  g_http.setContentLength(CONTENT_LENGTH_UNKNOWN);
  g_http.send(200, "application/json; charset=utf-8", "");
  String head = String("{\"step_s\":") + HISTORY_STEP_S + ",\"count\":" + limit + ",\"series\":{";
  g_http.sendContent(head);
  bool firstSeries = true;
  uint32_t total = head.length();
  for (int s = 0; s < S_COUNT; s++) {
    if (only >= 0 && s != only) continue;
    String line = String(firstSeries ? "" : ",") + "\"" + SENSOR_META[s].key + "\":[";
    for (uint16_t k = 0; k < limit; k++) {
      float v = histAt(first + k).value[s];
      if (k) line += ",";
      line += isnan(v) ? String("null") : String(v, s == S_LIGHT || s == S_AIR ? 0 : 1);
      if (line.length() > 1200) { g_http.sendContent(line); total += line.length(); line = ""; }
    }
    line += "]";
    g_http.sendContent(line);
    total += line.length();
    firstSeries = false;
  }
  g_http.sendContent("}");
  g_http.sendContent("");
  g_stats.http2xx++;
  g_stats.httpBytes += total + 1;
}

inline void hConfigGet() {
  if (!guard()) return;
  sendJson(200, configJson());
}

inline void hConfigPost() {
  if (!guard()) return;
  String body = g_http.arg("plain");
  if (body.length() == 0 || body[0] != '{') { sendError(400, "JSON body required"); return; }
  static const char *keys[] = {"interval_s", "location", "cal_temp", "cal_hum", "cal_press", "cal_lux", "mq_r0"};
  int applied = 0, rejected = 0;
  String rej;
  for (const char *k : keys) {
    String sv;
    float nv;
    bool has = false;
    if (jsonGetString(body, k, sv)) has = true;
    else if (jsonGetNumber(body, k, nv)) { sv = String(nv, 3); has = true; }
    if (!has) continue;
    if (cfgApply(k, sv, 'H')) applied++;
    else { rejected++; rej += String(rej.length() ? "," : "") + "\"" + k + "\""; }
  }
  if (applied == 0 && rejected == 0) { sendError(400, "no known keys in body"); return; }
  if (rejected) { sendJson(422, String("{\"error\":\"invalid values\",\"rejected\":[") + rej + "],\"applied\":" + applied + "}"); return; }
  sendJson(200, String("{\"applied\":") + applied + ",\"config\":" + configJson() + "}");
}

inline void hStatus() {
  if (!guard()) return;
  char buf[320];
  snprintf(buf, sizeof(buf),
           "{\"station\":\"%s\",\"fw\":\"%s\",\"uptime_s\":%lu,\"wifi\":{\"connected\":%s,\"rssi\":%d,\"ip\":\"%s\"},"
           "\"mqtt\":{\"connected\":%s,\"broker\":\"%s\"},\"ble\":{\"clients\":%u,\"name\":\"%s\"},"
           "\"battery\":{\"percent\":%d,\"voltage\":%.2f}}",
           STATION_ID, FW_VERSION, millis() / 1000, WiFi.isConnected() ? "true" : "false", WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), g_mqttUp ? "true" : "false", MQTT_HOST, g_bleClients, BLE_NAME,
           g_now.batteryPct, g_now.batteryV);
  sendJson(200, String(buf));
}

inline void hDiagnostics() {
  if (!guard()) return;
  String s = "{\"sensors\":{";
  for (int i = 0; i < S_COUNT; i++) {
    if (i) s += ",";
    s += String("\"") + SENSOR_META[i].key + "\":{\"status\":\"" + HEALTH_NAME[g_now.health[i]] + "\",\"errors\":" +
         g_health[i].errors + ",\"samples_ok\":" + g_health[i].okCount + "}";
  }
  char buf[480];
  snprintf(buf, sizeof(buf),
           "},\"system\":{\"heap_free\":%u,\"heap_min\":%u,\"cpu_mhz\":%u,\"flash_size\":%u},"
           "\"mqtt\":{\"published\":%lu,\"failed\":%lu,\"bytes\":%lu,\"reconnects\":%lu,\"received\":%lu},"
           "\"http\":{\"requests\":%lu,\"ok\":%lu,\"client_errors\":%lu,\"rate_limited\":%lu,\"bytes\":%lu},"
           "\"ble\":{\"connections\":%lu,\"reads\":%lu,\"writes\":%lu,\"notifies\":%lu,\"auth_failed\":%lu}}",
           ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getCpuFreqMHz(), ESP.getFlashChipSize(),
           g_stats.mqttPublished, g_stats.mqttFailed, g_stats.mqttBytes, g_stats.mqttReconnects, g_stats.mqttReceived,
           g_stats.httpRequests, g_stats.http2xx, g_stats.http4xx, g_stats.http429, g_stats.httpBytes,
           g_stats.bleConnections, g_stats.bleReads, g_stats.bleWrites, g_stats.bleNotifies, g_stats.bleAuthFailed);
  sendJson(200, s + buf);
}

// OpenAPI 3.0 генерується з ROUTES (документація не може розійтися з кодом)
inline void hDocs() {
  if (!guard()) return;
  sendCors();
  g_http.setContentLength(CONTENT_LENGTH_UNKNOWN);
  g_http.send(200, "application/json; charset=utf-8", "");
  g_http.sendContent(String("{\"openapi\":\"3.0.3\",\"info\":{\"title\":\"Weather Station API\",\"version\":\"") + FW_VERSION +
                     "\"},\"paths\":{");
  const int n = sizeof(ROUTES) / sizeof(ROUTES[0]);
  for (int i = 0; i < n; i++) {
    // групуємо методи одного шляху
    bool seen = false;
    for (int j = 0; j < i; j++) if (!strcmp(ROUTES[j].path, ROUTES[i].path)) seen = true;
    if (seen) continue;
    String p = String(i ? "," : "") + "\"" + ROUTES[i].path + "\":{";
    bool firstM = true;
    for (int j = i; j < n; j++) {
      if (strcmp(ROUTES[j].path, ROUTES[i].path)) continue;
      p += String(firstM ? "" : ",") + "\"" + ROUTES[j].method + "\":{\"summary\":\"" + ROUTES[j].summary +
           "\",\"description\":\"" + ROUTES[j].desc + "\",\"responses\":{\"200\":{\"description\":\"OK\"},\"429\":{\"description\":\"Rate limit\"}}}";
      firstM = false;
    }
    p += "}";
    g_http.sendContent(p);
  }
  g_http.sendContent("}}");
  g_http.sendContent("");
  g_stats.http2xx++;
}

inline void hRoot() {
  if (!guard()) return;
  g_http.sendHeader("Cache-Control", "max-age=60");
  g_http.send_P(200, "text/html; charset=utf-8", WEB_INDEX_HTML);
  g_stats.http2xx++;
  g_stats.httpBytes += strlen_P(WEB_INDEX_HTML);
}

// Маршрути з параметрами та CORS preflight
inline void hNotFound() {
  String uri = g_http.uri();
  if (g_http.method() == HTTP_OPTIONS) {
    sendCors();
    g_http.send(204);
    return;
  }
  if (uri.startsWith("/api/sensors/") && g_http.method() == HTTP_GET) {
    if (!guard()) return;
    hSensorOne(uri.substring(13));
    return;
  }
  g_stats.httpRequests++;
  sendError(404, "not found");
}

inline void restBegin() {
  g_http.on("/", HTTP_GET, hRoot);
  g_http.on("/api/sensors", HTTP_GET, hSensors);
  g_http.on("/api/history", HTTP_GET, hHistory);
  g_http.on("/api/config", HTTP_GET, hConfigGet);
  g_http.on("/api/config", HTTP_POST, hConfigPost);
  g_http.on("/api/status", HTTP_GET, hStatus);
  g_http.on("/api/diagnostics", HTTP_GET, hDiagnostics);
  g_http.on("/api/docs", HTTP_GET, hDocs);
  g_http.onNotFound(hNotFound);
  g_http.begin();
}
