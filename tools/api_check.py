"""Перевірка REST API метеостанції: усі маршрути, коди помилок, CORS і rate limiting.

Запуск: python api_check.py --base http://192.168.1.50
Станція повинна бути запущена (реальний пристрій або Wokwi з мережевим шлюзом).
"""
import argparse
import json
import sys
import urllib.error
import urllib.request

SENSORS = ["temperature", "humidity", "pressure", "light", "air_quality", "wind_speed"]


def call(base, method, path, body=None, headers=None):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(base + path, data=data, method=method, headers=headers or {})
    if data:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            raw = r.read()
            return r.status, dict(r.headers), raw
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers), e.read()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", required=True, help="наприклад http://192.168.1.50")
    args = ap.parse_args()
    base = args.base.rstrip("/")
    results = []

    def check(name, cond, extra=""):
        results.append(cond)
        print(f"[{'OK' if cond else 'FAIL'}] {name} {extra}")

    s, h, b = call(base, "GET", "/api/sensors")
    j = json.loads(b) if s == 200 else {}
    check("GET /api/sensors", s == 200 and set(j.get("sensors", {})) == set(SENSORS), f"({s})")
    check("CORS заголовок", h.get("Access-Control-Allow-Origin") == "*")
    for name in SENSORS:
        s, _, b = call(base, "GET", f"/api/sensors/{name}")
        check(f"GET /api/sensors/{name}", s == 200 and "data" in json.loads(b), f"({s})")
    s, _, _ = call(base, "GET", "/api/sensors/unknown")
    check("GET /api/sensors/unknown -> 404", s == 404, f"({s})")
    s, _, b = call(base, "GET", "/api/history?limit=5")
    check("GET /api/history", s == 200 and "series" in json.loads(b), f"({s})")
    s, _, _ = call(base, "GET", "/api/history?limit=9999")
    check("GET /api/history?limit=9999 -> 400", s == 400, f"({s})")
    for path in ("/api/status", "/api/diagnostics", "/api/config", "/api/docs"):
        s, _, b = call(base, "GET", path)
        check(f"GET {path}", s == 200 and json.loads(b) is not None, f"({s})")
    s, _, b = call(base, "GET", "/api/config")
    old = json.loads(b)
    s, _, _ = call(base, "POST", "/api/config", {"interval_s": 15})
    check("POST /api/config interval_s=15", s == 200, f"({s})")
    s, _, _ = call(base, "POST", "/api/config", {"interval_s": 1})
    check("POST /api/config interval_s=1 -> 422", s == 422, f"({s})")
    s, _, _ = call(base, "POST", "/api/config", {"interval_s": old.get("interval_s", 10)})
    check("відновлення інтервалу", s == 200, f"({s})")
    s, h, _ = call(base, "OPTIONS", "/api/config")
    check("OPTIONS preflight", s == 204 and "Access-Control-Allow-Methods" in h, f"({s})")
    limited = 0
    for _ in range(60):
        s, _, _ = call(base, "GET", "/api/status")
        if s == 429:
            limited += 1
    check("rate limiting (очікується хоча б один 429)", limited > 0, f"(429: {limited}/60)")
    print(f"Пройдено {sum(results)} з {len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
