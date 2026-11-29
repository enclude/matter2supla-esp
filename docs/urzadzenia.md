# Obsługiwane urządzenia

Typ urządzenia bramka rozpoznaje sama po parowaniu: czyta listę klastrów każdego endpointu (Descriptor `ServerList`) i dobiera kanały. Ręcznie: `matter esp m2s add <węzeł> <endpoint> relay|meter|light|rgb|climate|temp|co2|pm25|leak`, albo wymuszenie typu przy parowaniu w panelu.

| Klaster Matter | Kanał SUPLA | Uwagi |
| --- | --- | --- |
| OnOff (0x0006) bez poziomu | przekaźnik | |
| ElectricalPowerMeasurement / EnergyMeasurement (0x0090, 0x0091) | licznik energii, jedna faza | V, A, W, kWh |
| OnOff + LevelControl + ColorControl (temperatura barwowa) | ściemniacz z regulacją bieli | biel 0 = ciepła, 100 = zimna (454..153 mired) |
| jw. + kolor HS | ściemniacz z bielą i kolorem (RGB) | kolor wysyłany jako odcień/nasycenie; tryb tylko XY zostaje kanałem bieli |
| TemperatureMeasurement (0x0402) | temperatura (z wilgotnością w jednym kanale, jeśli jest 0x0405) | |
| RelativeHumidity (0x0405) | wilgotność | |
| CarbonDioxide (0x040D) | pomiar ogólny, ppm | |
| PM2.5 (0x042A) | pomiar ogólny, µg/m³ | |
| BooleanState (0x0045) | czujnik zalania | każdy BooleanState staje się czujnikiem zalania |
| PowerSource (0x002F), BatPercentRemaining | poziom baterii kanału | tylko urządzenia bateryjne |

## Zasady

- **Kolejność kanałów SUPLA jest trwała.** Kanał można tylko dopisać na końcu; usunięcie lub zmiana typu powoduje konflikt i wymaga usunięcia urządzenia w SUPLA Cloud razem z historią.
- **Dostępność:** kanał jest offline, dopóki węzeł nie odpowiada albo nie przyszedł pierwszy pomiar. Czujniki zgłaszają tylko zmiany, więc wiek danych nie oznacza utraty łączności.
- **Jedna subskrypcja na węzeł z czujnikami.** Urządzenia dopuszczają niewiele subskrypcji na fabric (specyfikacja gwarantuje 3), więc czujniki (pomiary, bateria, OnOff) korzystają z jednej subskrypcji całego węzła. Światła subskrybują cały endpoint.
- Po restarcie Thread składa się 70-100 s; do tego czasu kanały są offline.

## Znane ograniczenia

- ALPSTUGA ma klaster OnOff na endpointcie z pomiarami; w jednej z pierwszych wersji rozpoznawania powstał z niego zbędny przekaźnik. Obecne rozpoznawanie pomija przekaźnik dla węzłów z czujnikami.
- Czujnik drzwi/okna (BooleanState) trafi jako „czujnik zalania”; osobny typ nie jest zrobiony.
- Brak obsługi pilotów (BILRESA, zdarzenia klastra Switch), TVOC, PM10 i AirQuality.
- Tylko jeden border router (bramka sama jest nim); nie sprawdzano współpracy z innym.
