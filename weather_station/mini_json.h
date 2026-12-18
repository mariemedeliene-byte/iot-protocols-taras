// mini_json.h - мінімальний розбір плоских JSON-об'єктів без зовнішніх бібліотек
#pragma once
#include <Arduino.h>

// Знаходить позицію початку значення для ключа key (після двокрапки). -1, якщо немає.
inline int jsonValuePos(const String &j, const char *key) {
  String pat = String("\"") + key + "\"";
  int p = j.indexOf(pat);
  if (p < 0) return -1;
  p += pat.length();
  while (p < (int)j.length() && (j[p] == ' ' || j[p] == '\t' || j[p] == '\n' || j[p] == '\r')) p++;
  if (p >= (int)j.length() || j[p] != ':') return -1;
  p++;
  while (p < (int)j.length() && (j[p] == ' ' || j[p] == '\t' || j[p] == '\n' || j[p] == '\r')) p++;
  return p < (int)j.length() ? p : -1;
}

inline bool jsonGetString(const String &j, const char *key, String &out) {
  int p = jsonValuePos(j, key);
  if (p < 0 || j[p] != '"') return false;
  out = "";
  for (int i = p + 1; i < (int)j.length(); i++) {
    char c = j[i];
    if (c == '\\' && i + 1 < (int)j.length()) {
      out += j[++i];
    } else if (c == '"') {
      return true;
    } else {
      out += c;
    }
  }
  return false;
}

inline bool jsonGetNumber(const String &j, const char *key, float &out) {
  int p = jsonValuePos(j, key);
  if (p < 0) return false;
  int e = p;
  while (e < (int)j.length() && j[e] != ',' && j[e] != '}' && j[e] != ' ' && j[e] != '\n' && j[e] != '\r') e++;
  String tok = j.substring(p, e);
  if (tok.length() == 0) return false;
  char *endp = nullptr;
  float v = strtof(tok.c_str(), &endp);
  if (endp == tok.c_str() || *endp != '\0') return false;
  out = v;
  return true;
}

// Екранування рядка для вставки в JSON
inline String jsonEscape(const String &s) {
  String r;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { r += '\\'; r += c; }
    else if (c == '\n') r += "\\n";
    else if ((uint8_t)c < 0x20) r += ' ';
    else r += c;
  }
  return r;
}
