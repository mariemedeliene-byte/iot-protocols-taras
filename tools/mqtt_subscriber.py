"""Підписник для перевірки MQTT-телеметрії: виводить повідомлення з тем метеостанції.

Приклад: python mqtt_subscriber.py --host broker.hivemq.com --root alk43/weather_station --seconds 60
Для керування можна додатково надіслати: --set interval=5 або --set location=Lviv
"""
import argparse

from mqtt_mini import MiniMqtt


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="broker.hivemq.com")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--root", default="alk43/weather_station")
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE", help="надіслати config/<KEY>/set")
    args = ap.parse_args()

    cli = MiniMqtt(args.host, args.port, client_id="ws-subscriber")
    cli.subscribe(f"{args.root}/#", 1)
    for item in args.set:
        key, value = item.split("=", 1)
        cli.publish(f"{args.root}/config/{key}/set", value)
        print(f"-> {args.root}/config/{key}/set = {value}")
    try:
        for topic, payload, qos, retain, _ in cli.messages(args.seconds):
            print(f"[QoS{qos}{' R' if retain else ''}] {topic}: {payload}")
    finally:
        cli.close()


if __name__ == "__main__":
    main()
