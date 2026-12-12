# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Licznik działających bramek. Bramka z włączoną opcją (panel /ota) zgłasza się raz na dobę:
#   POST /api/ping   treść JSON {"id": "<16 znaków szesnastkowych>", "v": "<wersja firmware>", "b": "<płytka>"} -> {"ok": true}
#   GET  /api/stats  -> liczba różnych identyfikatorów z ostatniej doby, 7 i 30 dni oraz rozkład wersji i płytek z ostatniej doby
# Tylko biblioteka standardowa (baza sqlite3 w katalogu danych). Dla identyfikatora trzymane są: godzina ostatniego zgłoszenia
# (zaokrąglona w dół do pełnej godziny), wersja i płytka. Usługa nie zapisuje adresów IP ani nagłówków, a w logu nie wypisuje
# ani adresów, ani identyfikatorów. Statystyki to same liczby.
# Ograniczenia: rozmiar żądania, liczba identyfikatorów w bazie, liczba nowych identyfikatorów na godzinę, czas przechowywania.
import json
import os
import re
import sqlite3
import sys
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DATA = os.environ.get("STATS_DIR", "/data")
MAX_BODY = int(os.environ.get("STATS_MAX_BODY", "256"))
MAX_IDS = int(os.environ.get("STATS_MAX_IDS", "200000"))
MAX_NEW_PER_HOUR = int(os.environ.get("STATS_MAX_NEW_PER_HOUR", "2000"))
KEEP_DAYS = int(os.environ.get("STATS_KEEP_DAYS", "90"))
MAX_VERSIONS = int(os.environ.get("STATS_MAX_VERSIONS", "30"))  # najwyżej tyle pozycji rozkładu wersji, reszta jako "inne"
CACHE_S = int(os.environ.get("STATS_CACHE_S", "60"))
# Bramka zgłasza się co 24 h (plus czas samego żądania), a czas zgłoszenia jest zaokrąglany w dół do godziny, więc okna mają
# 2 h zapasu: działająca bez przerwy bramka jest wtedy w liczniku dobowym zawsze, dokładnie raz.
SLACK_S = 2 * 3600

_ID_RE = re.compile(r"^[0-9a-f]{16}$")
_VERSION_RE = re.compile(r"^[0-9A-Za-z][0-9A-Za-z._+-]{0,31}$")
_BOARD_RE = re.compile(r"^[a-z0-9-]{1,16}$")

_lock = threading.Lock()
_db = None
_new = deque()  # czasy dodania nowych identyfikatorów z ostatniej godziny
_pruned = 0.0
_cache = (0.0, None)


def log(text):
    sys.stderr.write("%s %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), text))


def _open():
    db = sqlite3.connect(os.path.join(DATA, "stats.db"), check_same_thread=False, isolation_level=None)
    db.execute("PRAGMA journal_mode=DELETE")
    db.execute("PRAGMA synchronous=FULL")
    db.execute("CREATE TABLE IF NOT EXISTS gateways (id TEXT PRIMARY KEY, last INTEGER NOT NULL, version TEXT NOT NULL, board TEXT NOT NULL) WITHOUT ROWID")
    db.execute("CREATE INDEX IF NOT EXISTS gateways_last ON gateways (last)")
    return db


def _prune(now):
    """Raz na godzinę usuwa identyfikatory, które nie zgłosiły się od KEEP_DAYS dni."""
    global _pruned
    if now - _pruned < 3600:
        return
    _pruned = now
    removed = _db.execute("DELETE FROM gateways WHERE last < ?", (int(now) - KEEP_DAYS * 86400,)).rowcount
    if removed:
        log("usunięto %d identyfikatorów bez zgłoszenia od %d dni" % (removed, KEEP_DAYS))


def ping(ident, version, board, now):
    """Zapisuje zgłoszenie. Zwraca (kod HTTP, odpowiedź)."""
    hour = int(now) // 3600 * 3600
    with _lock:
        _prune(now)
        row = _db.execute("SELECT last, version, board FROM gateways WHERE id = ?", (ident,)).fetchone()
        if row is None:
            while _new and now - _new[0] > 3600:
                _new.popleft()
            if len(_new) >= MAX_NEW_PER_HOUR:
                return 429, {"error": "za dużo nowych zgłoszeń, spróbuj później"}
            if _db.execute("SELECT COUNT(*) FROM gateways").fetchone()[0] >= MAX_IDS:
                return 507, {"error": "licznik jest pełny"}
            _new.append(now)
            _db.execute("INSERT INTO gateways (id, last, version, board) VALUES (?, ?, ?, ?)", (ident, hour, version, board))
        elif row != (hour, version, board):  # kolejne zgłoszenie w tej samej godzinie niczego nie zmienia
            _db.execute("UPDATE gateways SET last = ?, version = ?, board = ? WHERE id = ?", (hour, version, board, ident))
    return 200, {"ok": True}


def _grouped(column, since):
    rows = _db.execute("SELECT %s, COUNT(*) FROM gateways WHERE last >= ? GROUP BY 1 ORDER BY 2 DESC, 1" % column, (since,)).fetchall()
    out = {name: count for name, count in rows[:MAX_VERSIONS]}
    rest = sum(count for _, count in rows[MAX_VERSIONS:])
    if rest:
        out["inne"] = rest
    return out


def stats(now):
    global _cache
    with _lock:
        if _cache[1] is not None and now - _cache[0] < CACHE_S:
            return _cache[1]
        t = int(now)

        def count(days):
            return _db.execute("SELECT COUNT(*) FROM gateways WHERE last >= ?", (t - days * 86400 - SLACK_S,)).fetchone()[0]

        day = t - 86400 - SLACK_S
        result = {
            "active_24h": count(1),
            "active_7d": count(7),
            "active_30d": count(30),
            "versions_24h": _grouped("version", day),
            "boards_24h": _grouped("board", day),
            "generated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now)),
        }
        _cache = (now, result)
        return result


def parse_ping(raw):
    """Zwraca (identyfikator, wersja, płytka) albo None, gdy treść nie jest poprawnym zgłoszeniem."""
    try:
        obj = json.loads(raw.decode("ascii"))
    except (UnicodeDecodeError, ValueError, RecursionError):
        return None
    if not isinstance(obj, dict) or not set(obj) <= {"id", "v", "b"}:
        return None
    ident, version, board = obj.get("id"), obj.get("v"), obj.get("b", "nieznana")  # płytka jest nieobowiązkowa
    if not isinstance(ident, str) or not isinstance(version, str) or not isinstance(board, str):
        return None
    if not _ID_RE.match(ident) or not _VERSION_RE.match(version) or not _BOARD_RE.match(board):
        return None
    if ident == "0" * 16:
        return None
    return ident, version, board


class Handler(BaseHTTPRequestHandler):
    server_version = "m2s-stats"
    sys_version = ""
    timeout = 15  # powolne połączenie nie blokuje wątku bez końca

    def log_message(self, fmt, *args):  # bez dziennika żądań: ani adresu klienta, ani treści
        pass

    def _reply(self, code, obj):
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.split("?")[0] != "/api/stats":
            return self._reply(404, {"error": "nie ma takiej strony"})
        self._reply(200, stats(time.time()))

    def do_POST(self):
        if self.path.split("?")[0] != "/api/ping":
            return self._reply(404, {"error": "nie ma takiej strony"})
        self.close_connection = True  # przy błędzie treść mogła nie zostać odczytana
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            return self._reply(411, {"error": "brak długości żądania"})
        if length <= 0 or length > MAX_BODY:
            return self._reply(413, {"error": "żądanie jest za duże"})
        parsed = parse_ping(self.rfile.read(length))
        if parsed is None:
            return self._reply(400, {"error": "niepoprawne zgłoszenie"})
        code, reply = ping(*parsed, time.time())
        self._reply(code, reply)


def main():
    global _db
    os.makedirs(DATA, exist_ok=True)
    _db = _open()
    port = int(os.environ.get("STATS_PORT", "8000"))
    srv = ThreadingHTTPServer((os.environ.get("STATS_BIND", "0.0.0.0"), port), Handler)
    srv.daemon_threads = True
    with _lock:
        _prune(time.time())
        known = _db.execute("SELECT COUNT(*) FROM gateways").fetchone()[0]
    log("m2s-stats: port %d, katalog %s, identyfikatorów w bazie: %d" % (port, DATA, known))
    srv.serve_forever()


if __name__ == "__main__":
    main()
