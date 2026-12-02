# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Przyjmowanie zgłoszeń diagnostycznych z ukrytej strony /dev bramki (POST /api/diag, tekst zanonimizowany w przeglądarce).
# Tylko biblioteka standardowa. Nie zapisuje adresów IP ani nagłówków, tylko treść zgłoszenia.
# Ograniczenia: rozmiar zgłoszenia, liczba zgłoszeń na godzinę (łącznie), łączny rozmiar katalogu i czas przechowywania.
import json
import os
import secrets
import sys
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DATA = os.environ.get("DIAG_DIR", "/data")
MAX_BODY = int(os.environ.get("DIAG_MAX_BODY", str(512 * 1024)))
MAX_PER_HOUR = int(os.environ.get("DIAG_MAX_PER_HOUR", "30"))
MAX_FILES = int(os.environ.get("DIAG_MAX_FILES", "1000"))
MAX_TOTAL = int(os.environ.get("DIAG_MAX_TOTAL_MB", "200")) * 1024 * 1024
KEEP_DAYS = int(os.environ.get("DIAG_KEEP_DAYS", "90"))
MARKER = "=== Matter2Supla: dane diagnostyczne ==="

_lock = threading.Lock()
_recent = deque()


def _prune():
    """Usuwa zgłoszenia starsze niż KEEP_DAYS; zwraca (liczba plików, łączny rozmiar) po usunięciu."""
    limit = time.time() - KEEP_DAYS * 86400
    count = total = 0
    for name in os.listdir(DATA):
        path = os.path.join(DATA, name)
        try:
            st = os.stat(path)
        except FileNotFoundError:
            continue
        if name.endswith(".tmp") or st.st_mtime < limit:
            try:
                os.unlink(path)
            except FileNotFoundError:
                pass
            continue
        count += 1
        total += st.st_size
    return count, total


class Handler(BaseHTTPRequestHandler):
    server_version = "m2s-diag"
    sys_version = ""

    def log_message(self, fmt, *args):  # bez adresu klienta
        sys.stderr.write("%s %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), fmt % args))

    def _reply(self, code, obj):
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Max-Age", "86400")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        self._reply(404, {"error": "nie ma takiej strony"})

    def do_POST(self):
        if self.path.split("?")[0] != "/api/diag":
            return self._reply(404, {"error": "nie ma takiej strony"})
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            return self._reply(411, {"error": "brak długości zgłoszenia"})
        if length <= 0 or length > MAX_BODY:
            return self._reply(413, {"error": "zgłoszenie jest za duże (limit %d KB)" % (MAX_BODY // 1024)})
        raw = self.rfile.read(length)
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            return self._reply(400, {"error": "zgłoszenie nie jest tekstem UTF-8"})
        if MARKER not in text[:4096]:
            return self._reply(400, {"error": "to nie są dane diagnostyczne bramki"})
        now = time.time()
        with _lock:
            while _recent and now - _recent[0] > 3600:
                _recent.popleft()
            if len(_recent) >= MAX_PER_HOUR:
                return self._reply(429, {"error": "za dużo zgłoszeń, spróbuj za godzinę"})
            count, total = _prune()
            if count >= MAX_FILES or total + length > MAX_TOTAL:
                return self._reply(507, {"error": "brak miejsca na zgłoszenia, spróbuj później"})
            _recent.append(now)
            ident = time.strftime("%Y%m%d-%H%M%S", time.gmtime(now)) + "-" + secrets.token_hex(3)
            path = os.path.join(DATA, ident + ".txt")
            fd = os.open(path + ".tmp", os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644)  # czytelne dla nginx (podgląd w sieci lokalnej)
            with os.fdopen(fd, "wb") as f:
                f.write(raw)
            os.replace(path + ".tmp", path)
        self.log_message("zgłoszenie %s, %d B", ident, length)
        self._reply(201, {"id": ident})


def main():
    os.makedirs(DATA, exist_ok=True)
    port = int(os.environ.get("DIAG_PORT", "8000"))
    srv = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    srv.daemon_threads = True
    sys.stderr.write("m2s-diag: port %d, katalog %s\n" % (port, DATA))
    srv.serve_forever()


if __name__ == "__main__":
    main()
