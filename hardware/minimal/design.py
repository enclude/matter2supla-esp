# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
"""Wariant minimalny: tylko gniazda na devkity i połączenia, bez elementów dyskretnych.
Piny: patrz ../carrier/design.py (te same numery pinów ESP32-S3-DevKitC-1 v1.1 i ESP32-C5-DevKitC-1 v1.1/v1.2)."""
S3_J1_NETS = {4: "C5_RST", 5: "C5_BOOT_IO28", 10: "UART_C5_TX_S3_RX", 11: "UART_S3_TX_C5_RX", 21: "5V", 22: "GND"}
S3_J3_NETS = {1: "GND", 21: "GND", 22: "GND"}
C5_J1_NETS = {2: "C5_RST", 14: "5V", 15: "GND"}
C5_J3_NETS = {1: "GND", 2: "UART_C5_TX_S3_RX", 3: "UART_S3_TX_C5_RX", 11: "C5_BOOT_IO28", 12: "GND", 15: "GND"}
COMPONENTS = [
    ("SK1", "Connector_Generic:Conn_01x22", "ESP32-S3 J1 (lewa)", "Connector_PinSocket_2.54mm:PinSocket_1x22_P2.54mm_Vertical", "", (250, 100), S3_J1_NETS),
    ("SK2", "Connector_Generic:Conn_01x22", "ESP32-S3 J3 (prawa)", "Connector_PinSocket_2.54mm:PinSocket_1x22_P2.54mm_Vertical", "", (330, 100), S3_J3_NETS),
    ("SK3", "Connector_Generic:Conn_01x16", "ESP32-C5 J1 (lewa)", "Connector_PinSocket_2.54mm:PinSocket_1x16_P2.54mm_Vertical", "", (250, 200), C5_J1_NETS),
    ("SK4", "Connector_Generic:Conn_01x16", "ESP32-C5 J3 (prawa)", "Connector_PinSocket_2.54mm:PinSocket_1x16_P2.54mm_Vertical", "", (330, 200), C5_J3_NETS),
]
