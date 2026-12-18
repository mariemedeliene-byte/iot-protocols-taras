"""Аналіз продуктивності: затримка та пропускна здатність HTTP, інтенсивність і розмір MQTT-повідомлень.

Приклад: python protocol_bench.py --base http://192.168.1.50 --host broker.hivemq.com --root alk43/weather_station
Результати записуються у bench_result.csv. Скрипт нічого не вигадує: усі числа вимірюються під час запуску.
"""
import argparse
import csv
import statistics
import time
import urllib.request

from mqtt_mini import MiniMqtt


def bench_http(base: str, path: str, n: int):
    lat, size, errors = [], 0, 0
    t0 = time.perf_counter()
    for _ in range(n):
        t = time.perf_counter()
        try:
            with urllib.request.urlopen(base + path, timeout=10) as r:
                size += len(r.read())
            lat.append((time.perf_counter() - t) * 1000)
        except Exception:
            errors += 1
        time.sleep(0.25)  # нижче ліміту rate limiting станції (5 запитів/с)
    total = time.perf_counter() - t0
    return lat, size, errors, total


def bench_mqtt(host: str, port: int, root: str, seconds: float):
    cli = MiniMqtt(host, port, client_id="ws-bench")
    cli.subscribe(f"{root}/sensors/#", 1)
    stamps, sizes = [], []
    try:
        for topic, payload, qos, retain, ts in cli.messages(seconds):
            if retain and not stamps:
                continue  # перше retained-повідомлення не є живим вимірюванням
            stamps.append(ts)
            sizes.append(len(topic) + len(payload))
    finally:
        cli.close()
    return stamps, sizes


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", help="HTTP-адреса станції")
    ap.add_argument("--host", help="MQTT-брокер")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--root", default="alk43/weather_station")
    ap.add_argument("--requests", type=int, default=40)
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--out", default="bench_result.csv")
    args = ap.parse_args()

    rows = [("protocol", "metric", "value", "unit")]
    if args.base:
        for path in ("/api/sensors", "/api/status", "/api/diagnostics"):
            lat, size, err, total = bench_http(args.base.rstrip("/"), path, args.requests)
            if lat:
                med = statistics.median(lat)
                p95 = sorted(lat)[int(len(lat) * 0.95) - 1]
                rows += [("HTTP", f"{path} latency median", f"{med:.1f}", "ms"),
                         ("HTTP", f"{path} latency p95", f"{p95:.1f}", "ms"),
                         ("HTTP", f"{path} body size", f"{size // len(lat)}", "bytes"),
                         ("HTTP", f"{path} errors", str(err), "count")]
    if args.host:
        stamps, sizes = bench_mqtt(args.host, args.port, args.root, args.seconds)
        if stamps:
            span = max(stamps[-1] - stamps[0], 1e-9)
            rows += [("MQTT", "messages received", str(len(stamps)), "count"),
                     ("MQTT", "avg topic+payload", f"{sum(sizes) / len(sizes):.0f}", "bytes"),
                     ("MQTT", "message rate", f"{len(stamps) / span:.2f}", "msg/s")]
        else:
            rows.append(("MQTT", "messages received", "0", "count"))
    with open(args.out, "w", newline="", encoding="utf-8") as f:
        csv.writer(f).writerows(rows)
    for r in rows[1:]:
        print(" | ".join(r))
    print(f"Збережено у {args.out}")


if __name__ == "__main__":
    main()
