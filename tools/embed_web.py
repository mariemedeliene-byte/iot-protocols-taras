"""Генерує weather_station/web_ui.h із web/index.html (веб-інтерфейс вбудовується в прошивку)."""
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parent.parent
src = root / "web" / "index.html"
dst = root / "weather_station" / "web_ui.h"
html = src.read_text(encoding="utf-8")
delim = "WEBUI"
if f"){delim}\"" in html:
    sys.exit("Роздільник сирого рядка трапляється у HTML")
dst.write_text(
    "// Згенеровано tools/embed_web.py з web/index.html - не редагувати вручну\n"
    "#pragma once\n"
    f"const char WEB_INDEX_HTML[] PROGMEM = R\"{delim}({html}){delim}\";\n",
    encoding="utf-8",
)
print(f"{dst}: {len(html)} байт HTML")
