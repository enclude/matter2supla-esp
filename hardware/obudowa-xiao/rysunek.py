#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rysunek złożeniowy: dopisuje numery i legendę do widoku rozstrzelonego z OpenSCAD.

Użycie: rysunek.py widok.png wynik.png  (widok 1500x1700 z export.sh, ustawienia domyślne)
"""
import sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

# (numer, punkt na części, środek balonika, opis)
POZYCJE = [
    (1, (520, 200), (250, 150), "Wkręt M3 x 8-10 z łbem stożkowym, 3 szt."),
    (2, (640, 430), (250, 400), "Pokrywa (druk wierzchem do stołu)"),
    (3, (900, 565), (1300, 640), "Szczeliny wentylacyjne nad płytkami"),
    (4, (1000, 850), (1300, 840), "Kanapka XIAO ESP32-S3 + XIAO ESP32-C6"),
    (5, (650, 925), (250, 800), "Antena foliowa Wi-Fi, naklejona w polu na ściance"),
    (6, (275, 1100), (150, 1230), "Gniazdo RP-SMA anteny Thread (przewód do u.FL radia)"),
    (7, (600, 1300), (420, 1520), "Podstawa (druk dnem do stołu)"),
    (8, (1040, 1280), (1300, 1420), "Otwór na wtyk USB-C, 11,6 mm"),
]
KOLEJNOSC = "Kolejność: 6 i 5 do podstawy, przewody do gniazd u.FL, 4 skosem w gniazdo (USB do otworu 8), 2, 1."

src, dst = sys.argv[1], sys.argv[2]
widok = Image.open(src).convert("RGB")
W, H = widok.size
legenda_h = 70 + 44 * len(POZYCJE) + 70
img = Image.new("RGB", (W, H + legenda_h), (248, 248, 248))
img.paste(widok, (0, 0))
d = ImageDraw.Draw(img)
f = ImageFont.truetype(FONT, 30)
fb = ImageFont.truetype(BOLD, 34)
ft = ImageFont.truetype(BOLD, 44)
R = 30

d.text((40, 30), "Obudowa kanapki XIAO: rysunek złożeniowy", font=ft, fill=(20, 20, 20))
for nr, p, b, _ in POZYCJE:
    d.line([p, b], fill=(20, 20, 20), width=3)
    d.ellipse([p[0] - 7, p[1] - 7, p[0] + 7, p[1] + 7], fill=(20, 20, 20))
    d.ellipse([b[0] - R, b[1] - R, b[0] + R, b[1] + R], fill="white", outline=(20, 20, 20), width=3)
    d.text(b, str(nr), font=fb, fill=(20, 20, 20), anchor="mm")
y = H + 20
d.line([(40, y - 10), (W - 40, y - 10)], fill=(120, 120, 120), width=2)
for nr, _, _, opis in POZYCJE:
    d.ellipse([40, y, 40 + 36, y + 36], fill="white", outline=(20, 20, 20), width=2)
    d.text((58, y + 18), str(nr), font=ImageFont.truetype(BOLD, 24), fill=(20, 20, 20), anchor="mm")
    d.text((95, y), opis, font=f, fill=(20, 20, 20))
    y += 44
d.text((40, y + 14), KOLEJNOSC, font=ImageFont.truetype(FONT, 26), fill=(60, 60, 60))
img.save(dst, optimize=True)
