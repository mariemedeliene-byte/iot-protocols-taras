// sensors.h - драйвери датчиків (BME280, BH1750, MQ-135, анемометр, батарея),
// фільтрація, калібрування та самодіагностика
#pragma once
#include <Wire.h>
#include <algorithm>
#include "station.h"

// ---------- Фільтр: медіана з 5 останніх + експоненційне згладжування ----------
struct Filter {
  float buf[5];
  uint8_t n = 0, idx = 0;
  float ema = 0;
  bool init = false;
  float alpha;
  explicit Filter(float a = 0.3f) : alpha(a) {}
  float push(float x) {
    buf[idx] = x;
    idx = (idx + 1) % 5;
    if (n < 5) n++;
    float tmp[5];
    memcpy(tmp, buf, sizeof(float) * n);
    std::sort(tmp, tmp + n);
    float med = tmp[n / 2];
    if (!init) { ema = med; init = true; }
    else ema = alpha * med + (1.0f - alpha) * ema;
    return ema;
  }
};

// ---------- Самодіагностика ----------
struct Health {
  bool present = false;
  uint32_t errors = 0, okCount = 0;
  uint16_t same = 0;
  float last = NAN;
  uint8_t state = H_ABSENT;
};

static Filter f_temp, f_hum, f_press, f_lux, f_air, f_wind;
static Health g_health[S_COUNT];
static bool g_bmeOk = false, g_bhOk = false;

inline void healthUpdate(int id, bool valid, float raw) {
  Health &h = g_health[id];
  if (!h.present) { h.state = H_ABSENT; return; }
  if (!valid) { h.errors++; h.state = H_FAULT; return; }
  h.okCount++;
  if (!isnan(h.last) && raw == h.last) h.same++; else h.same = 0;
  h.last = raw;
  h.state = (h.same >= STALE_SAMPLES) ? H_STALE : H_OK;
}

// ---------- I2C допоміжні ----------
inline bool i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}
inline bool i2cRead(uint8_t addr, uint8_t reg, uint8_t *dst, uint8_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, (int)len) != len) return false;
  for (uint8_t i = 0; i < len; i++) dst[i] = Wire.read();
  return true;
}

// ---------- BME280 (прямий доступ до регістрів, формули з datasheet Bosch) ----------
static uint16_t dT1, dP1;
static int16_t dT2, dT3, dP2, dP3, dP4, dP5, dP6, dP7, dP8, dP9, dH2, dH4, dH5;
static uint8_t dH1, dH3;
static int8_t dH6;
static int32_t t_fine;

inline bool bmeBegin() {
  uint8_t id = 0;
  if (!i2cRead(BME280_ADDR, 0xD0, &id, 1) || id != 0x60) return false;  // 0x60 - BME280 (0x58 - BMP280)
  uint8_t c[26], h[7];
  if (!i2cRead(BME280_ADDR, 0x88, c, 24)) return false;
  if (!i2cRead(BME280_ADDR, 0xA1, &dH1, 1)) return false;
  if (!i2cRead(BME280_ADDR, 0xE1, h, 7)) return false;
  dT1 = c[0] | (c[1] << 8);  dT2 = c[2] | (c[3] << 8);  dT3 = c[4] | (c[5] << 8);
  dP1 = c[6] | (c[7] << 8);  dP2 = c[8] | (c[9] << 8);  dP3 = c[10] | (c[11] << 8);
  dP4 = c[12] | (c[13] << 8); dP5 = c[14] | (c[15] << 8); dP6 = c[16] | (c[17] << 8);
  dP7 = c[18] | (c[19] << 8); dP8 = c[20] | (c[21] << 8); dP9 = c[22] | (c[23] << 8);
  dH2 = h[0] | (h[1] << 8);
  dH3 = h[2];
  dH4 = (int16_t)((int8_t)h[3] * 16) | (h[4] & 0x0F);
  dH5 = (int16_t)((int8_t)h[5] * 16) | (h[4] >> 4);
  dH6 = (int8_t)h[6];
  return true;
}

inline bool bmeRead(float &tC, float &hPct, float &pHpa) {
  if (!i2cWriteReg(BME280_ADDR, 0xF2, 0x01)) return false;  // вологість x1
  if (!i2cWriteReg(BME280_ADDR, 0xF4, 0x25)) return false;  // T x1, P x1, forced mode
  delay(12);
  uint8_t d[8];
  if (!i2cRead(BME280_ADDR, 0xF7, d, 8)) return false;
  int32_t adcP = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
  int32_t adcT = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);
  int32_t adcH = ((int32_t)d[6] << 8) | d[7];
  if (adcT == 0x80000 || adcP == 0x80000) return false;  // вимірювання пропущено

  int32_t v1 = ((((adcT >> 3) - ((int32_t)dT1 << 1))) * ((int32_t)dT2)) >> 11;
  int32_t v2 = (((((adcT >> 4) - ((int32_t)dT1)) * ((adcT >> 4) - ((int32_t)dT1))) >> 12) * ((int32_t)dT3)) >> 14;
  t_fine = v1 + v2;
  tC = ((t_fine * 5 + 128) >> 8) / 100.0f;

  int64_t p1 = ((int64_t)t_fine) - 128000;
  int64_t p2 = p1 * p1 * (int64_t)dP6;
  p2 = p2 + ((p1 * (int64_t)dP5) << 17);
  p2 = p2 + (((int64_t)dP4) << 35);
  p1 = ((p1 * p1 * (int64_t)dP3) >> 8) + ((p1 * (int64_t)dP2) << 12);
  p1 = (((((int64_t)1) << 47) + p1)) * ((int64_t)dP1) >> 33;
  if (p1 == 0) return false;
  int64_t p = 1048576 - adcP;
  p = (((p << 31) - p2) * 3125) / p1;
  p1 = (((int64_t)dP9) * (p >> 13) * (p >> 13)) >> 25;
  p2 = (((int64_t)dP8) * p) >> 19;
  p = ((p + p1 + p2) >> 8) + (((int64_t)dP7) << 4);
  pHpa = (float)p / 256.0f / 100.0f;

  int32_t x = t_fine - 76800;
  x = (((((adcH << 14) - (((int32_t)dH4) << 20) - (((int32_t)dH5) * x)) + 16384) >> 15) *
       (((((((x * (int32_t)dH6) >> 10) * (((x * (int32_t)dH3) >> 11) + 32768)) >> 10) + 2097152) * (int32_t)dH2 + 8192) >> 14));
  x = x - (((((x >> 15) * (x >> 15)) >> 7) * (int32_t)dH1) >> 4);
  x = x < 0 ? 0 : x;
  x = x > 419430400 ? 419430400 : x;
  hPct = (float)(x >> 12) / 1024.0f;
  return true;
}

// ---------- BH1750 ----------
inline bool bhBegin() {
  Wire.beginTransmission(BH1750_ADDR);
  Wire.write(0x10);  // безперервний режим, 1 lx
  return Wire.endTransmission() == 0;
}
inline bool bhRead(float &lux) {
  if (Wire.requestFrom((int)BH1750_ADDR, 2) != 2) return false;
  uint16_t raw = (Wire.read() << 8) | Wire.read();
  lux = raw / 1.2f;
  return true;
}

// ---------- Аналогові датчики ----------
inline float adcMv(int pin) {
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(pin);
  return sum / 16.0f;
}

// MQ-135: наближена оцінка еквівалента CO2 за степеневою залежністю Rs/R0
inline bool mqRead(float &ppm) {
  float mv = adcMv(PIN_MQ135);
  if (mv < 50 || mv > MQ_VREF_MV - 20) return false;  // обрив або замикання
  float rs = MQ_LOAD_KOHM * (MQ_VREF_MV / mv - 1.0f);
  ppm = 116.6020682f * powf(rs / g_cfg.mqR0, -2.769034857f);
  if (ppm < 300) ppm = 300;
  if (ppm > 5000) ppm = 5000;
  return true;
}

inline bool windRead(float &ms) {
  ms = adcMv(PIN_ANEMOMETER) / 3300.0f * WIND_MAX_MS;
  return true;
}

inline void batteryRead() {
  float v = adcMv(PIN_BATTERY) * 2.0f / 1000.0f;  // дільник 1:2
  g_now.batteryV = v;
  int pct = (int)((v - 3.2f) / (4.2f - 3.2f) * 100.0f);
  g_now.batteryPct = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

// ---------- Ініціалізація та цикл вибірки ----------
inline void sensorsBegin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  analogReadResolution(12);
  g_bmeOk = bmeBegin();
  g_bhOk = bhBegin();
  g_health[S_TEMP].present = g_health[S_HUM].present = g_health[S_PRESS].present = g_bmeOk;
  g_health[S_LIGHT].present = g_bhOk;
  g_health[S_AIR].present = true;   // наявність MQ-135 визначається за напругою
  g_health[S_WIND].present = true;
  for (int i = 0; i < S_COUNT; i++) { g_now.health[i] = g_health[i].state; g_now.value[i] = NAN; }
  Serial.printf("[diag] BME280: %s, BH1750: %s\n", g_bmeOk ? "знайдено" : "НЕ знайдено", g_bhOk ? "знайдено" : "НЕ знайдено");
}

// Одна вибірка: читання, діапазонна перевірка, фільтрація, калібрування
inline void sensorsSample() {
  float t, h, p, lux, aq, w;
  if (g_bmeOk) {
    bool ok = bmeRead(t, h, p);
    bool inRange = ok && t > -40 && t < 85 && h >= 0 && h <= 100 && p > 300 && p < 1100;
    healthUpdate(S_TEMP, inRange, t);
    healthUpdate(S_HUM, inRange, h);
    healthUpdate(S_PRESS, inRange, p);
    if (inRange) {
      g_now.value[S_TEMP] = f_temp.push(t) + g_cfg.calTemp;
      g_now.value[S_HUM] = constrain(f_hum.push(h) + g_cfg.calHum, 0.0f, 100.0f);
      g_now.value[S_PRESS] = f_press.push(p) + g_cfg.calPress;
    }
  }
  if (g_bhOk) {
    bool ok = bhRead(lux);
    healthUpdate(S_LIGHT, ok, lux);
    if (ok) g_now.value[S_LIGHT] = f_lux.push(lux) * g_cfg.calLuxScale;
  }
  bool okAq = mqRead(aq);
  healthUpdate(S_AIR, okAq, aq);
  if (okAq) g_now.value[S_AIR] = f_air.push(aq);
  windRead(w);
  healthUpdate(S_WIND, true, NAN);  // NAN: нерухомий потенціометр (штиль) не вважаємо "stale"
  g_now.value[S_WIND] = f_wind.push(w);
  batteryRead();
  for (int i = 0; i < S_COUNT; i++) g_now.health[i] = g_health[i].state;
  g_now.ts = nowTs();
}
