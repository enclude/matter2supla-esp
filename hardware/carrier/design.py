# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Wspólny opis płytki-nośnika (lista elementów, połączenia). Źródło prawdy dla schematu i układu PCB."""

# Pin devkitów (numeracja z dokumentacji Espressif, J1 = lewa listwa, J3 = prawa, antena u góry, USB u dołu).
# ESP32-S3-DevKitC-1 v1.1: J1 pin 3 = RST, 4 = GPIO4, 5 = GPIO5, 10 = GPIO17, 11 = GPIO18, 21 = 5V, 22 = GND; J3 pin 1, 21, 22 = GND.
# ESP32-C5-DevKitC-1 v1.1 i v1.2 (te piny leżą w obu wersjach tak samo): J1 pin 2 = RST, 14 = 5V, 15 = GND;
#   J3 pin 1, 12, 15 = GND, 2 = GPIO11 (U0TXD), 3 = GPIO12 (U0RXD), 11 = GPIO28 (BOOT).
S3_J1_NETS = {3: "S3_NC_EN", 4: "S3_IO4", 5: "S3_IO5", 10: "S3_IO17_RX", 11: "S3_IO18_TX", 21: "5V_S3", 22: "GND"}
S3_J3_NETS = {1: "GND", 21: "GND", 22: "GND"}
C5_J1_NETS = {2: "C5_RST", 14: "5V_C5", 15: "GND"}
C5_J3_NETS = {1: "GND", 2: "C5_IO11_TX", 3: "C5_IO12_RX", 11: "C5_IO28_BOOT", 12: "GND", 15: "GND"}
S3_J1_NETS.pop(3)  # EN/RST ESP32-S3 nie jest używany (nośnik nie resetuje S3)

USB_NETS = {  # numer pinu symbolu USB-C -> sieć (reszta: niepodłączona)
    "A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "S1": "GND",
    "A4": "+5V", "A9": "+5V", "B4": "+5V", "B9": "+5V",
    "A5": "CC1", "B5": "CC2",
}

# ref, symbol, wartość, footprint, LCSC (puste = montaż ręczny), pozycja na schemacie, sieci pinów
COMPONENTS = [
    ("J1", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C (zasilanie)", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12", "C165948", (70, 80), USB_NETS),
    ("SK1", "Connector_Generic:Conn_01x22", "ESP32-S3 J1 (lewa)", "Connector_PinSocket_2.54mm:PinSocket_1x22_P2.54mm_Vertical", "", (250, 100), S3_J1_NETS),
    ("SK2", "Connector_Generic:Conn_01x22", "ESP32-S3 J3 (prawa)", "Connector_PinSocket_2.54mm:PinSocket_1x22_P2.54mm_Vertical", "", (330, 100), S3_J3_NETS),
    ("SK3", "Connector_Generic:Conn_01x16", "ESP32-C5 J1 (lewa)", "Connector_PinSocket_2.54mm:PinSocket_1x16_P2.54mm_Vertical", "", (250, 200), C5_J1_NETS),
    ("SK4", "Connector_Generic:Conn_01x16", "ESP32-C5 J3 (prawa)", "Connector_PinSocket_2.54mm:PinSocket_1x16_P2.54mm_Vertical", "", (330, 200), C5_J3_NETS),
    ("J2", "Connector_Generic:Conn_01x02", "VIN 5V", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical", "", (70, 140), {1: "VIN", 2: "GND"}),
    ("D3", "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", "C8678", (110, 140), {"A": "VIN", "K": "+5V"}),
    ("D1", "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", "C8678", (150, 60), {"A": "+5V", "K": "5V_S3"}),
    ("D2", "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", "C8678", (150, 100), {"A": "+5V", "K": "5V_C5"}),
    ("R1", "Device:R", "5.1k", "Resistor_SMD:R_0603_1608Metric", "C23186", (110, 60), {1: "CC1", 2: "GND"}),
    ("R2", "Device:R", "5.1k", "Resistor_SMD:R_0603_1608Metric", "C23186", (125, 60), {1: "CC2", 2: "GND"}),
    ("C1", "Device:C", "10u", "Capacitor_SMD:C_0805_2012Metric", "C15850", (110, 100), {1: "+5V", 2: "GND"}),
    ("C2", "Device:C", "100n", "Capacitor_SMD:C_0603_1608Metric", "C14663", (125, 100), {1: "+5V", 2: "GND"}),
    ("R7", "Device:R", "1k", "Resistor_SMD:R_0603_1608Metric", "C21190", (110, 180), {1: "+5V", 2: "LED_A"}),
    ("D4", "Device:LED", "czerwona", "LED_SMD:LED_0603_1608Metric", "C2286", (125, 180), {"K": "GND", "A": "LED_A"}),
    # UART S3 <-> C5 (S3 GPIO18 TX -> C5 GPIO12 RX; C5 GPIO11 TX -> S3 GPIO17 RX), rezystory szeregowe 100R
    ("R3", "Device:R", "100R", "Resistor_SMD:R_0603_1608Metric", "C22775", (180, 60), {1: "S3_IO18_TX", 2: "C5_IO12_RX"}),
    ("R4", "Device:R", "100R", "Resistor_SMD:R_0603_1608Metric", "C22775", (195, 60), {1: "C5_IO11_TX", 2: "S3_IO17_RX"}),
    # sterowanie C5 przez S3: GPIO4 -> RST, GPIO5 -> GPIO28 (BOOT), rezystory szeregowe 1k
    ("R5", "Device:R", "1k", "Resistor_SMD:R_0603_1608Metric", "C21190", (180, 100), {1: "S3_IO4", 2: "C5_RST"}),
    ("R6", "Device:R", "1k", "Resistor_SMD:R_0603_1608Metric", "C21190", (195, 100), {1: "S3_IO5", 2: "C5_IO28_BOOT"}),
]
