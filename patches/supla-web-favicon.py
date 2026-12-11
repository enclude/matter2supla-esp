#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Ikona karty przeglądarki (/favicon.ico) panelu pochodzi z biblioteki supla-device (tablica Supla::favico). Łatka podmienia ją
# na ikonę Matter2Supla, tę samą co na stronie wgrywania (gateway/main/web/favicon.ico = webflasher/site/favicon.ico).
# Serwer biblioteki wysyła ją bez logowania; z tej samej tablicy korzysta strona trybu ratunkowego (m2s_rescue.cpp).
#
# Użycie: supla-web-favicon.py <katalog supla-device> <plik .ico>
# Łatka jest idempotentna (zawsze zapisuje tablicę od nowa) i kończy się błędem, gdy nie znajdzie tablicy albo jej deklaracji.
import os
import re
import sys


def patch(root, ico_path):
    with open(ico_path, "rb") as f:
        ico = f.read()
    if ico[:4] != b"\x00\x00\x01\x00":
        sys.exit(f"łatka ikony: {ico_path} nie jest plikiem ICO")
    rows = [", ".join(f"0x{b:02x}" for b in ico[i:i + 12]) for i in range(0, len(ico), 12)]
    body = "const unsigned char Supla::favico[] SUPLA_WEB_PROGMEM = {\n    " + ",\n    ".join(rows) + "};"
    rules = [
        ("src/supla/network/web_server.cpp", r"const unsigned char Supla::favico\[\] SUPLA_WEB_PROGMEM = \{.*?\};", body),
        ("src/supla/network/web_server.h", r"extern const unsigned char favico\[\d+\];", f"extern const unsigned char favico[{len(ico)}];"),
    ]
    for rel, pattern, new in rules:
        path = os.path.join(root, rel)
        with open(path, encoding="utf-8") as f:
            src = f.read()
        out, n = re.subn(pattern, lambda m: new, src, flags=re.S)
        if n != 1:
            sys.exit(f"łatka ikony: {rel}: wzorzec występuje {n} razy, oczekiwano 1")
        if out != src:
            with open(path, "w", encoding="utf-8") as f:
                f.write(out)
    print(f"łatka ikony panelu: {len(ico)} B")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("użycie: supla-web-favicon.py <katalog supla-device> <plik .ico>")
    patch(sys.argv[1], sys.argv[2])
