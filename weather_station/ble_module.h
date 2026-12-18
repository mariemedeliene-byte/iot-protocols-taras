// ble_module.h - BLE GATT-сервер: Weather Service (0x181A), Configuration Service, Diagnostic Service.
// Дані датчиків доступні без сполучення (тільки читання/notify), конфігурація й діагностика - після
// сполучення з PIN (passkey, MITM, Secure Connections).
#pragma once
#include <BLE.h>
#include "station.h"

// Weather Service та стандартні характеристики Bluetooth SIG
static const BLEUUID UUID_WEATHER_SVC((uint16_t)0x181A);
static const BLEUUID UUID_TEMP((uint16_t)0x2A6E);       // sint16, 0.01 °C
static const BLEUUID UUID_HUM((uint16_t)0x2A6F);        // uint16, 0.01 %
static const BLEUUID UUID_PRESS((uint16_t)0x2A6D);      // uint32, 0.1 Pa
static const BLEUUID UUID_LUX((uint16_t)0x2AFB);        // uint24, 0.01 lx
static const BLEUUID UUID_WIND((uint16_t)0x2A72);       // uint16, 0.01 m/s (Apparent Wind Speed)
static const BLEUUID UUID_AIR("5a1b0001-6d3e-4f6a-9c1d-3b1e7a000001");  // власна: uint16 ppm

// Configuration Service (власний)
static const BLEUUID UUID_CFG_SVC("5a1b1000-6d3e-4f6a-9c1d-3b1e7a000001");
static const BLEUUID UUID_CFG_INTERVAL("5a1b1001-6d3e-4f6a-9c1d-3b1e7a000001");  // uint16 с, R/W
static const BLEUUID UUID_CFG_LOCATION("5a1b1002-6d3e-4f6a-9c1d-3b1e7a000001");  // рядок, R/W
static const BLEUUID UUID_CFG_CALIB("5a1b1003-6d3e-4f6a-9c1d-3b1e7a000001");     // рядок "ключ=значення", W
static const BLEUUID UUID_CFG_COMMAND("5a1b1004-6d3e-4f6a-9c1d-3b1e7a000001");   // "measure", W

// Diagnostic Service (власний)
static const BLEUUID UUID_DIAG_SVC("5a1b2000-6d3e-4f6a-9c1d-3b1e7a000001");
static const BLEUUID UUID_DIAG_HEALTH("5a1b2001-6d3e-4f6a-9c1d-3b1e7a000001");   // 6 байт стану датчиків + % батареї, R/N
static const BLEUUID UUID_DIAG_STATS("5a1b2002-6d3e-4f6a-9c1d-3b1e7a000001");    // текст статистики з'єднань, R

static BLECharacteristic chTemp, chHum, chPress, chLux, chWind, chAir;
static BLECharacteristic chInterval, chLocation, chCalib, chCommand;
static BLECharacteristic chHealth, chStats;
static uint32_t g_bleCfgRevPublished = 0;

inline void bleUpdateConfigChars() {
  chInterval.setValue((uint16_t)g_cfg.intervalS);
  chLocation.setValue(String(g_cfg.location));
  g_bleCfgRevPublished = g_cfgRevision;
}

inline void bleBegin() {
  BTStatus st = BLE.begin(BLE_NAME);
  if (!st) {
    Serial.printf("[ble] помилка ініціалізації: %s\n", st.toString());
    return;
  }
  BLESecurity sec = BLE.getSecurity();
  sec.setStaticPassKey(BLE_PIN);
  sec.setIOCapability(BLEIOCapability::DisplayOnly);
  sec.setAuthenticationMode(true, true, true);  // bonding, MITM, Secure Connections
  sec.onAuthenticationComplete([](const BLEConnInfo &conn, bool success) {
    if (!success) g_stats.bleAuthFailed++;
    Serial.printf("[ble] сполучення %s: %s\n", conn.getAddress().toString().c_str(), success ? "успішно" : "невдало");
  });

  BLEServer server = BLE.createServer();
  server.onConnect([](BLEServer s, const BLEConnInfo &conn) {
    g_bleClients++;
    g_stats.bleConnections++;
    Serial.printf("[ble] клієнт підключено: %s\n", conn.getAddress().toString().c_str());
  });
  server.onDisconnect([](BLEServer s, const BLEConnInfo &conn, uint8_t reason) {
    if (g_bleClients) g_bleClients--;
    Serial.printf("[ble] клієнта відключено (причина 0x%02X)\n", reason);
    BLE.startAdvertising();
  });

  // --- Weather Service: тільки читання та notify ---
  BLEService weather = server.createService(UUID_WEATHER_SVC);
  auto rn = BLEProperty::Read | BLEProperty::Notify;
  chTemp = weather.createCharacteristic(UUID_TEMP, rn, BLEPermission::ReadOpen);
  chHum = weather.createCharacteristic(UUID_HUM, rn, BLEPermission::ReadOpen);
  chPress = weather.createCharacteristic(UUID_PRESS, rn, BLEPermission::ReadOpen);
  chLux = weather.createCharacteristic(UUID_LUX, rn, BLEPermission::ReadOpen);
  chWind = weather.createCharacteristic(UUID_WIND, rn, BLEPermission::ReadOpen);
  chAir = weather.createCharacteristic(UUID_AIR, rn, BLEPermission::ReadOpen);
  chTemp.setDescription("Temperature 0.01 C");
  chHum.setDescription("Humidity 0.01 %");
  chPress.setDescription("Pressure 0.1 Pa");
  chLux.setDescription("Illuminance 0.01 lx");
  chWind.setDescription("Wind speed 0.01 m/s");
  chAir.setDescription("Air quality ppm");
  BLECharacteristic *readable[] = {&chTemp, &chHum, &chPress, &chLux, &chWind, &chAir, nullptr};
  for (int i = 0; readable[i]; i++) readable[i]->onRead([](BLECharacteristic &c, const BLEConnInfo &conn) { g_stats.bleReads++; });

  // --- Configuration Service: запис потребує сполучення з PIN ---
  BLEService cfg = server.createService(UUID_CFG_SVC);
  chInterval = cfg.createCharacteristic(UUID_CFG_INTERVAL, BLEProperty::Read | BLEProperty::Write, BLEPermission::ReadWriteAuthenticated);
  chLocation = cfg.createCharacteristic(UUID_CFG_LOCATION, BLEProperty::Read | BLEProperty::Write, BLEPermission::ReadWriteAuthenticated);
  chCalib = cfg.createCharacteristic(UUID_CFG_CALIB, BLEProperty::Write, BLEPermission::WriteAuthenticated);
  chCommand = cfg.createCharacteristic(UUID_CFG_COMMAND, BLEProperty::Write, BLEPermission::WriteAuthenticated);
  chInterval.setDescription("Interval, s");
  chLocation.setDescription("Location");
  chCalib.setDescription("Calibration key=value");
  chCommand.setDescription("Command: measure");
  bleUpdateConfigChars();

  // Обробники записів лише ставлять команду в чергу - застосування відбувається в loop()
  chInterval.onWrite([](BLECharacteristic &c, const BLEConnInfo &conn) {
    g_stats.bleWrites++;
    size_t len = 0;
    const uint8_t *d = c.getValue(&len);
    if (d && len >= 2) cmdPost('B', "interval", String((uint16_t)(d[0] | (d[1] << 8))));
  });
  chLocation.onWrite([](BLECharacteristic &c, const BLEConnInfo &conn) {
    g_stats.bleWrites++;
    cmdPost('B', "location", c.getStringValue());
  });
  chCalib.onWrite([](BLECharacteristic &c, const BLEConnInfo &conn) {
    g_stats.bleWrites++;
    String s = c.getStringValue();
    int eq = s.indexOf('=');
    if (eq > 0) cmdPost('B', s.substring(0, eq).c_str(), s.substring(eq + 1));
  });
  chCommand.onWrite([](BLECharacteristic &c, const BLEConnInfo &conn) {
    g_stats.bleWrites++;
    String s = c.getStringValue();
    s.trim();
    if (s == "measure") cmdPost('B', "measure", "1");
  });

  // --- Diagnostic Service ---
  BLEService diag = server.createService(UUID_DIAG_SVC);
  chHealth = diag.createCharacteristic(UUID_DIAG_HEALTH, rn, BLEPermission::ReadAuthenticated);
  chStats = diag.createCharacteristic(UUID_DIAG_STATS, BLEProperty::Read, BLEPermission::ReadAuthenticated);
  chHealth.setDescription("Sensor health codes + battery %");
  chStats.setDescription("Connection statistics");

  server.start();
  BLEAdvertising adv = BLE.getAdvertising();
  adv.addServiceUUID(UUID_WEATHER_SVC);
  adv.start();
  Serial.printf("[ble] реклама запущена, ім'я %s\n", BLE_NAME);
}

// Оновлення значень характеристик і розсилка notify (виклик за інтервалом вимірювань)
inline void bleUpdateReadings() {
  if (isnan(g_now.value[S_TEMP]) && isnan(g_now.value[S_LIGHT])) return;
  auto num = [](int i) { return isnan(g_now.value[i]) ? 0.0f : g_now.value[i]; };
  int16_t t = (int16_t)lroundf(num(S_TEMP) * 100.0f);
  uint16_t h = (uint16_t)lroundf(num(S_HUM) * 100.0f);
  uint32_t p = (uint32_t)lroundf(num(S_PRESS) * 1000.0f);  // hPa -> 0.1 Pa
  uint32_t lx = (uint32_t)lroundf(num(S_LIGHT) * 100.0f);
  uint16_t w = (uint16_t)lroundf(num(S_WIND) * 100.0f);
  uint16_t aq = (uint16_t)lroundf(num(S_AIR));
  uint8_t lx24[3] = {(uint8_t)(lx & 0xFF), (uint8_t)((lx >> 8) & 0xFF), (uint8_t)((lx >> 16) & 0xFF)};
  chTemp.setValue(t);
  chHum.setValue(h);
  chPress.setValue(p);
  chLux.setValue(lx24, 3);
  chWind.setValue(w);
  chAir.setValue(aq);
  uint8_t health[7];
  for (int i = 0; i < S_COUNT; i++) health[i] = g_now.health[i];
  health[6] = (uint8_t)g_now.batteryPct;
  chHealth.setValue(health, 7);
  if (g_bleClients) {
    BLECharacteristic *all[] = {&chTemp, &chHum, &chPress, &chLux, &chWind, &chAir, &chHealth, nullptr};
    for (int i = 0; all[i]; i++) {
      if (all[i]->getSubscribedCount() > 0) {
        all[i]->notify();
        g_stats.bleNotifies++;
      }
    }
  }
  char st[120];
  snprintf(st, sizeof(st), "conn=%lu reads=%lu writes=%lu notif=%lu authfail=%lu clients=%u", g_stats.bleConnections,
           g_stats.bleReads, g_stats.bleWrites, g_stats.bleNotifies, g_stats.bleAuthFailed, g_bleClients);
  chStats.setValue(String(st));
}

inline void bleLoop() {
  if (g_bleCfgRevPublished != g_cfgRevision) bleUpdateConfigChars();  // синхронізація конфігурації зі змін через MQTT/REST
}
