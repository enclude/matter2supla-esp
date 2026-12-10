#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Strona główna panelu ("/") pochodzi z biblioteki supla-device i jest po angielsku. Łatka tłumaczy na polski teksty widoczne
# na tej stronie: szkielet strony (html_generator), informacje o urządzeniu, sekcje Wi-Fi, adresacji IP, SUPLA i MQTT, komunikaty
# błędów HTTP strony głównej oraz wpisy "ostatniego stanu" (statusy urządzenia i błędy połączenia), które strona pokazuje w nagłówku.
# Zmienia wyłącznie teksty: nazwy pól formularzy, klucze konfiguracji i identyfikatory używane przez skrypty strony zostają.
# Etykiety "GUID: " i "MAC: " muszą zostać bez zmian, bo szuka ich skrypt ukrywania danych wrażliwych.
#
# Użycie: supla-web-polish.py <katalog supla-device>
# Każda reguła to (fragment źródła, zamiennik, liczba wystąpień). Łatka jest idempotentna i kończy się błędem, gdy fragmentu nie ma
# albo występuje inną liczbę razy (np. po zmianie przypiętej wersji biblioteki) - wtedy trzeba poprawić reguły.
import os
import sys

HTTP_SERVER = "extras/porting/esp-idf/esp_idf_web_server.cpp"

RULES = {
    "src/supla/network/html_generator.cpp": [
        (r'"<html lang=en>"', r'"<html lang=pl>"', 1),
        (r"'Hide sensitive data'", r"'Ukryj dane wrażliwe'", 3),
        (r"'Show sensitive data'", r"'Pokaż dane wrażliwe'", 1),
        (r'"<div id=\"msg\">Data saved</div>"', r'"<div id=\"msg\">Zapisano ustawienia</div>"', 1),
        (r'"<div id=\"loader\">Loading...</div>"', r'"<div id=\"loader\">Wczytywanie...</div>"', 5),
        (r'"<h3>Additional Settings</h3>"', r'"<h3>Ustawienia dodatkowe</h3>"', 2),
        (r'"<button type=\"submit\">SAVE</button>"', r'"<button type=\"submit\">Zapisz</button>"', 1),
        (r'"SAVE &amp; RESTART"', r'"Zapisz i uruchom ponownie"', 1),
    ],
    "src/supla/network/html/device_info.cpp": [
        (r'sender->send("LAST STATE: ");', r'sender->send("OSTATNI STAN: ");', 1),
        (r'sender->send("Uptime: ");', r'sender->send("Czas pracy: ");', 1),
    ],
    "src/supla/network/html/wifi_parameters.cpp": [
        (r'"Wi-Fi Settings"', r'"Ustawienia Wi-Fi"', 1),
        (r'"Enable Wi-Fi"', r'"Włącz Wi-Fi"', 1),
        (r'"Network name"', r'"Nazwa sieci"', 1),
        (r'sender->labeledField(keyPass, "Password", ', r'sender->labeledField(keyPass, "Hasło", ', 1),
        (r'"Wi-Fi: \"%s\" found, RSSI %d dBm, quality %d%%"', r'"Wi-Fi: znaleziono \"%s\", RSSI %d dBm, jakość %d%%"', 1),
        (r'"Found in Wi-Fi scan: RSSI %d dBm, quality %d%%"', r'"Znaleziono w skanowaniu Wi-Fi: RSSI %d dBm, jakość %d%%"', 2),
        (r'"Wi-Fi: \"%s\" was not found in the latest scan"', r'"Wi-Fi: nie znaleziono \"%s\" w ostatnim skanowaniu"', 1),
        # dwa wystąpienia: komunikat w C++ i ten sam tekst w skrypcie strony
        ("Warning: this network was not found in the latest Wi-Fi scan", "Uwaga: tej sieci nie znaleziono w ostatnim skanowaniu Wi-Fi", 2),
        ("Wi-Fi scan result is no longer fresh", "Wynik skanowania Wi-Fi jest nieaktualny", 1),
        ("Wi-Fi scan result is not available yet", "Wynik skanowania Wi-Fi nie jest jeszcze dostępny", 2),
    ],
    "src/supla/network/html/network_address_parameters.cpp": [
        (r'"IP configuration"', r'"Konfiguracja IP"', 1),
        (r'"DHCP (recommended)"', r'"DHCP (zalecane)"', 1),
        (r'"Static",', r'"Statyczna",', 1),
        (r'"IP address"', r'"Adres IP"', 1),
        (r'"Enter an IPv4 address, e.g. 192.168.1.100"', r'"Podaj adres IPv4, np. 192.168.1.100"', 1),
        (r'"Subnet mask"', r'"Maska podsieci"', 1),
        (r'"255.255.255.0 or /24"', r'"255.255.255.0 lub /24"', 1),
        (r'"Enter a subnet mask or prefix, e.g. 255.255.255.0 or /24"', r'"Podaj maskę podsieci lub prefiks, np. 255.255.255.0 lub /24"', 1),
        (r'"Gateway"', r'"Brama domyślna"', 1),
        (r'"Enter an IPv4 gateway address, e.g. 192.168.1.1"', r'"Podaj adres IPv4 bramy domyślnej, np. 192.168.1.1"', 1),
        (r'"DNS 2 (optional)"', r'"DNS 2 (opcjonalnie)"', 1),
        (r'"Enter an IPv4 DNS server address, e.g. 8.8.8.8"', r'"Podaj adres IPv4 serwera DNS, np. 8.8.8.8"', 1),
        (r'"Enter an optional IPv4 DNS server address, e.g. 8.8.4.4"', r'"Opcjonalnie podaj adres IPv4 drugiego serwera DNS, np. 8.8.4.4"', 1),
    ],
    "src/supla/network/html/protocol_parameters.cpp": [
        (r'"Broker CA certificate (PEM)"', r'"Certyfikat CA brokera (PEM)"', 1),
        (r'"Leave empty to use the system CA bundle"', r'"Zostaw puste, aby użyć systemowych certyfikatów CA"', 1),
        (r'"Server"', r'"Serwer"', 2),
        (r'"Custom server (leave empty for official servers)"', r'"Własny serwer (zostaw puste dla serwerów oficjalnych)"', 1),
        (r'"Certificate verification"', r'"Weryfikacja certyfikatu"', 1),
        (r'"Supla CA"', r'"CA SUPLA"', 1),
        (r'"Custom CA"', r'"Własne CA"', 1),
        (r'"Skip certificate verification (INSECURE)"', r'"Bez weryfikacji certyfikatu (NIEBEZPIECZNE)"', 1),
        (r'"Custom CA (paste here CA certificate in PEM format)"', r'"Własne CA (wklej certyfikat CA w formacie PEM)"', 1),
        (r'"NO (INSECURE)"', r'"NIE (NIEBEZPIECZNE)"', 1),
        (r'"NO (INSECURE, LEGACY)"', r'"NIE (NIEBEZPIECZNE, STARY TRYB)"', 1),
        (r'"YES"', r'"TAK"', 4),
        (r'"NO"', r'"NIE"', 2),
        (r'"Broker certificate verification"', r'"Weryfikacja certyfikatu brokera"', 1),
        (r'"Auth"', r'"Logowanie"', 1),
        (r'"Username"', r'"Nazwa użytkownika"', 1),
        (r'"Password (required, max 255)"', r'"Hasło (wymagane, maks. 255 znaków)"', 1),
        (r'"Topic prefix"', r'"Prefiks tematów"', 1),
        (r'"Retain"', r'"Zachowywanie wiadomości (retain)"', 1),
        (r'"Protocol"', r'"Protokół"', 1),
        (r'"Supla Settings"', r'"Ustawienia SUPLA"', 2),
        (r'"Supla protocol"', r'"Protokół SUPLA"', 1),
        (r'"MQTT Settings"', r'"Ustawienia MQTT"', 2),
        (r'"MQTT protocol"', r'"Protokół MQTT"', 1),
        (r'"DISABLED"', r'"WYŁĄCZONY"', 2),
        (r'"ENABLED"', r'"WŁĄCZONY"', 2),
    ],
    # Statusy urządzenia: trafiają do "ostatniego stanu" na stronie głównej i do dziennika; nie są wysyłane do serwera SUPLA.
    "src/SuplaDevice.cpp": [
        (r'F("SuplaDevice is already initialized")', r'F("SuplaDevice jest już zainicjowane")', 1),
        (r'F("All communication protocols are disabled")', r'F("Wszystkie protokoły komunikacji są wyłączone")', 1),
        (r'F("Network Interface not defined!")', r'F("Brak interfejsu sieciowego!")', 1),
        (r'F("Missing GUID")', r'F("Brak GUID")', 1),
        (r'F("Missing AuthKey")', r'F("Brak AuthKey")', 1),
        (r'F("Offline mode")', r'F("Tryb offline")', 1),
        (r'F("Not configured mode")', r'F("Tryb bez konfiguracji")', 1),
        (r'F("SW update in progress...")', r'F("Trwa aktualizacja oprogramowania...")', 1),
        (r'F("No connection to network")', r'F("Brak połączenia z siecią")', 1),
        (r'F("Config mode")', r'F("Tryb konfiguracji")', 1),
        (r'F("Software reset")', r'F("Restart programowy")', 2),
        (r'addLastStateLog("Missing Wi-Fi SSID")', r'addLastStateLog("Brak nazwy sieci Wi-Fi")', 1),
        (r'addLastStateLog("Missing Wi-Fi password")', r'addLastStateLog("Brak hasła Wi-Fi")', 1),
    ],
    "src/supla/protocol/supla_srpc.cpp": [
        (r'F("Protocol version error")', r'F("Błąd wersji protokołu")', 1),
        (r'F("Registered and ready")', r'F("Zarejestrowane i gotowe")', 1),
        (r'F("Temporarily unavailable!")', r'F("Serwer chwilowo niedostępny!")', 1),
        (r'F("Incorrect device GUID!")', r'F("Niepoprawny GUID urządzenia!")', 1),
        (r'F("Incorrect AuthKey!")', r'F("Niepoprawny AuthKey!")', 1),
        (r'F("Bad credentials - incorrect AuthKey or email")', r'F("Błędne dane logowania - niepoprawny AuthKey lub e-mail")', 1),
        (r'F("Registration disabled!")', r'F("Rejestracja urządzeń wyłączona!")', 1),
        (r'F("Device limit exceeded!")', r'F("Przekroczono limit urządzeń!")', 1),
        (r'F("No location available!")', r'F("Brak dostępnej lokalizacji!")', 1),
        (r'F("Device is disabled!")', r'F("Urządzenie jest wyłączone!")', 1),
        (r'F("Location is disabled!")', r'F("Lokalizacja jest wyłączona!")', 1),
        (r'F("Location conflict!")', r'F("Konflikt lokalizacji!")', 1),
        (r'F("Channel conflict!")', r'F("Konflikt kanałów!")', 1),
        (r'F("Country rejected!")', r'F("Kraj odrzucony!")', 1),
        (r'F("Unknown registration error")', r'F("Nieznany błąd rejestracji")', 1),
        (r'F("Not connected to Supla server")', r'F("Brak połączenia z serwerem SUPLA")', 3),
        (r'F("Communication failure")', r'F("Błąd komunikacji")', 1),
        (r'F("Register in progress")', r'F("Trwa rejestracja")', 1),
        (r'F("Missing server address")', r'F("Brak adresu serwera")', 1),
        (r'F("Missing email address")', r'F("Brak adresu e-mail")', 1),
        # dwa wystąpienia: sizeof() bufora i format - muszą zmienić się razem
        (r'"AD got server: ', r'"Autodiscover: serwer ', 2),
        (r'"AD error: %s"', r'"Autodiscover: błąd: %s"', 1),
        (r'"AD error: unknown"', r'"Autodiscover: nieznany błąd"', 1),
    ],
    "src/supla/network/network.cpp": [
        (r'logLastState("IP lost")', r'logLastState("utracono adres IP")', 1),
        (r'logLastState("start failed")', r'logLastState("nie udało się uruchomić")', 1),
    ],
    "extras/porting/esp-idf/esp_idf_client.cpp": [
        (r'"Connection: can' "'" r't resolve hostname \"%s\""', r'"Połączenie: nie można ustalić adresu hosta \"%s\""', 1),
        (r'"Connection: failed connect to host \"%s\""', r'"Połączenie: nie udało się połączyć z hostem \"%s\""', 1),
        (r'"Connection: connection timeout to host \"%s\""', r'"Połączenie: przekroczono czas łączenia z hostem \"%s\""', 1),
        (r'"Connection TLS: handshake fail - server "', r'"Połączenie TLS: błąd negocjacji - błąd weryfikacji "', 1),
        (r'"certificate verification error \"%s\""', r'"certyfikatu serwera \"%s\""', 1),
        (r'"Connection TLS: handshake fail (TLS 0x%X "', r'"Połączenie TLS: błąd negocjacji (TLS 0x%X "', 1),
        (r'"CA certificate parsing error - please provide correct one"', r'"Błąd odczytu certyfikatu CA - podaj poprawny certyfikat"', 1),
        (r'"Connection: error 0x%X (TLS 0x%X ', r'"Połączenie: błąd 0x%X (TLS 0x%X ', 1),
    ],
    # Błędy HTTP: httpd_resp_send_err wysyła je jako text/html bez deklaracji kodowania, więc celowo są bez polskich znaków.
    HTTP_SERVER: [
        (r'"Invalid Host"', r'"Niepoprawny Host"', 2),
        (r'"Local address unavailable"', r'"Brak adresu lokalnego"', 4),
        (r'"Host not allowed"', r'"Host niedozwolony"', 1),
        (r'"Redirect failed"', r'"Przekierowanie nieudane"', 2),
        (r'"Request timeout"', r'"Przekroczono czas oczekiwania"', 3),
        (r'"Invalid CSRF token"', r'"Niepoprawny token CSRF"', 4),
        (r'"Invalid POST request"', r'"Niepoprawne zapytanie POST"', 3),
    ],
}


def patch(root):
    applied = skipped = 0
    for rel, rules in RULES.items():
        path = os.path.join(root, rel)
        if not os.path.isfile(path):
            sys.exit(f"łatka polonizacji: brak pliku {rel}")
        with open(path, encoding="utf-8") as f:
            src = f.read()
        out = src
        for old, new, count in rules:
            if old in new:
                sys.exit(f"łatka polonizacji: zamiennik zawiera szukany fragment ({rel}: {old})")
            found = out.count(old)
            if found == count:
                out = out.replace(old, new)
                applied += 1
            elif found == 0 and out.count(new) == count:
                skipped += 1
            else:
                sys.exit(f"łatka polonizacji: {rel}: fragment {old!r} występuje {found} razy, oczekiwano {count}")
        if out != src:
            with open(path, "w", encoding="utf-8") as f:
                f.write(out)
    print(f"łatka polonizacji strony głównej: zastosowano {applied} reguł, {skipped} było już zastosowanych")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("użycie: supla-web-polish.py <katalog supla-device>")
    patch(sys.argv[1])
