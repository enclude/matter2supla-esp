# Parowanie z konsoli (S3, ESP-Matter 1.6)

Konsola: natywny port USB (USB JTAG), 115200 bodów. Wszystkie komendy zaczynają się od `matter esp`.

1. Wi-Fi (2,4 GHz, potrzebne też do pobrania certyfikatów PAA z DCL): `matter esp wifi connect <ssid> <hasło>`
2. Sieć Thread (raz): `matter esp ot_cli dataset init new`, `dataset commit active`, `ifconfig up`, `thread start`; po kilkunastu sekundach `matter esp ot_cli state` daje `leader`.
3. Dataset: `matter esp ot_cli dataset active -x`.
4. Reset urządzenia do parowania (GRILLPLATS: ON/OFF ok. 10 s, potem włożyć do prądu; okno 15 minut).
5. Parowanie: `matter esp controller pairing code-thread <node-id> <dataset> <MT:...>`.
6. Sterowanie: `matter esp controller invoke-cmd <node-id> 1 6 2` (Toggle), odczyt: `matter esp controller read-attr <node-id> 1 6 0`.

Uwaga: linia z punktu 5 ma ok. 270 znaków i wklejona do monitora szeregowego bywa ucięta (urządzenie nic nie odpowiada). Wpisz ją wolno, znak po znaku (przerwa ok. 8 ms), np. skryptem zapisującym do portu COM.
