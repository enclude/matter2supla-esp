// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Konsola szeregowa na żywo (Web Serial) dla płytki podłączonej do komputera: podgląd logu, reset płytki, wysyłanie poleceń,
// pobranie logu do pliku i wysłanie go autorom (POST /api/diag, ta sama usługa co zgłoszenia z panelu bramki).
// Nic nie jest wysyłane bez kliknięcia „Wyślij do nas”.
(function () {
  "use strict";
  const el = (id) => document.getElementById(id);
  const out = el("console-out");
  if (!out) return;
  const status = el("console-status");
  const MARKER = "=== Matter2Supla: dane diagnostyczne ===";
  const MAX_LINES = 20000; // w pamięci (do pobrania i wysłania)
  const MAX_DOM_LINES = 3000; // widoczne na stronie
  const MAX_SEND_BYTES = 480 * 1024; // limit usługi to 512 KB

  let port = null;
  let reader = null;
  let keepReading = false;
  let loopDone = null;
  let pending = "";
  let pendingTimer = null;
  const lines = [];
  let firstIndex = 0; // numer (od początku sesji strony) wiersza lines[0]; rośnie przy przycinaniu i czyszczeniu
  // Podgląd na żywo: klucz nadawcy (tajny, zostaje w tej karcie), numer następnego wiersza do wysłania.
  const LIVE_PERIOD_MS = 1500;
  const LIVE_MAX_CHUNK = 48 * 1024;
  let liveKey = null;
  let liveNext = 0;
  let liveTimer = null;
  let liveBusy = false;

  function setStatus(text, bad) {
    status.textContent = text;
    status.style.color = bad ? "var(--bad)" : "";
  }

  function stamp() {
    const d = new Date();
    const p = (n) => String(n).padStart(2, "0");
    return "[" + p(d.getHours()) + ":" + p(d.getMinutes()) + ":" + p(d.getSeconds()) + "] ";
  }

  // Kody kolorów terminala i znaki sterujące (np. binarne ramki radia) nie nadają się do wyświetlenia.
  function clean(s) {
    return s
      .replace(/\x1b\[[0-9;?]*[A-Za-z]/g, "")
      .replace(/\r/g, "")
      .replace(/[\x00-\x08\x0b-\x1f\x7f]/g, "·");
  }

  function addLine(text) {
    const line = stamp() + text;
    lines.push(line);
    if (lines.length > MAX_LINES) {
      firstIndex += lines.length - MAX_LINES;
      lines.splice(0, lines.length - MAX_LINES);
    }
    const stick = out.scrollHeight - out.scrollTop - out.clientHeight < 40;
    out.appendChild(document.createTextNode(line + "\n"));
    while (out.childNodes.length > MAX_DOM_LINES) out.removeChild(out.firstChild);
    if (stick) out.scrollTop = out.scrollHeight;
    updateButtons();
  }

  function flushPending() {
    pendingTimer = null;
    if (pending) {
      addLine(clean(pending));
      pending = "";
    }
  }

  function feed(chunk) {
    pending += chunk;
    const parts = pending.split("\n");
    pending = parts.pop();
    for (const p of parts) addLine(clean(p));
    if (pendingTimer) clearTimeout(pendingTimer);
    // Tekst bez końca wiersza (znak zachęty, dane binarne) pokazujemy po chwili.
    if (pending) pendingTimer = setTimeout(flushPending, pending.length > 400 ? 0 : 500);
  }

  function updateButtons() {
    const on = port !== null;
    el("console-connect").hidden = on;
    el("console-disconnect").hidden = !on;
    el("console-reset").disabled = !on;
    el("console-input").disabled = !on;
    const empty = lines.length === 0;
    el("console-clear").disabled = empty;
    el("console-save").disabled = empty;
    el("console-send").disabled = empty;
  }

  async function readLoop() {
    const dec = new TextDecoder("utf-8", { fatal: false });
    while (port && port.readable && keepReading) {
      reader = port.readable.getReader();
      try {
        for (;;) {
          const r = await reader.read();
          if (r.done) break;
          if (r.value) feed(dec.decode(r.value, { stream: true }));
        }
      } catch (e) {
        addLine("--- błąd odczytu: " + e.message + " ---");
      } finally {
        try { reader.releaseLock(); } catch (e) { /* już zwolniony */ }
        reader = null;
      }
    }
  }

  async function connect() {
    if (port) return;
    let p;
    try {
      p = await navigator.serial.requestPort();
    } catch (e) {
      return; // użytkownik zamknął okno wyboru portu
    }
    const baud = parseInt(el("console-baud").value, 10) || 115200;
    try {
      await p.open({ baudRate: baud, bufferSize: 65536 });
      // Otwarcie portu ustawia linie DTR/RTS; puszczamy je, żeby płytka nie została w resecie ani w trybie wgrywania.
      try { await p.setSignals({ dataTerminalReady: false, requestToSend: false }); } catch (e) { /* port bez linii sterujących */ }
    } catch (e) {
      setStatus("Nie udało się otworzyć portu: " + e.message + " (czy nie jest otwarty w innym programie albo w oknie wgrywania?)", true);
      return;
    }
    port = p;
    keepReading = true;
    const info = p.getInfo ? p.getInfo() : {};
    port.m2sInfo = info.usbVendorId !== undefined ? info.usbVendorId.toString(16).padStart(4, "0") + ":" + (info.usbProductId || 0).toString(16).padStart(4, "0") : "nieznane";
    addLine("--- połączono (" + baud + " bodów, USB " + port.m2sInfo + ") ---");
    setStatus("Połączono. Jeśli nic się nie pojawia, kliknij „Reset płytki”.");
    updateButtons();
    loopDone = readLoop().then(() => { if (port && keepReading) disconnect("port został odłączony"); });
  }

  async function disconnect(why) {
    if (!port) return;
    const p = port;
    keepReading = false;
    port = null;
    try { if (reader) await reader.cancel(); } catch (e) { /* bez znaczenia */ }
    try { if (loopDone) await loopDone; } catch (e) { /* bez znaczenia */ }
    try { await p.close(); } catch (e) { /* już zamknięty */ }
    flushPending();
    addLine("--- rozłączono" + (typeof why === "string" ? ": " + why : "") + " ---");
    setStatus("Rozłączono.");
    updateButtons();
  }

  async function resetBoard() {
    if (!port) return;
    try {
      await port.setSignals({ dataTerminalReady: false, requestToSend: true });
      await new Promise((r) => setTimeout(r, 120));
      await port.setSignals({ dataTerminalReady: false, requestToSend: false });
      addLine("--- reset płytki ---");
    } catch (e) {
      setStatus("Reset z przeglądarki nie zadziałał (" + e.message + "): naciśnij przycisk RESET / EN na płytce.", true);
    }
  }

  async function sendCommand(text) {
    if (!port || !port.writable) return;
    const w = port.writable.getWriter();
    try {
      await w.write(new TextEncoder().encode(text + "\r\n"));
    } catch (e) {
      setStatus("Nie udało się wysłać polecenia: " + e.message, true);
    } finally {
      w.releaseLock();
    }
  }

  // Dane, które pozwalają rozpoznać sieć albo konto: adresy e-mail w całości, końcówki adresów MAC i IPv4.
  function anonymize(text) {
    return text
      .replace(/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}/g, "<e-mail>")
      .replace(/\b((?:[0-9a-f]{2}[:-]){3})(?:[0-9a-f]{2}[:-]){2}[0-9a-f]{2}\b/gi, "$1xx:xx:xx")
      .replace(/\b(\d{1,3}\.\d{1,3})\.\d{1,3}\.\d{1,3}\b/g, "$1.x.x");
  }

  function logText() {
    const t = lines.join("\n") + "\n";
    return el("console-anon").checked ? anonymize(t) : t;
  }

  function saveLog() {
    const blob = new Blob([logText()], { type: "text/plain;charset=utf-8" });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(blob);
    a.download = "matter2supla-konsola-" + new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19) + ".txt";
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  }

  // Najnowsza część logu, która mieści się w limicie usługi (liczone w bajtach UTF-8, cięcie na granicy wiersza).
  function tailBytes(text, max) {
    const enc = new TextEncoder();
    if (enc.encode(text).length <= max) return text;
    let lo = 0, hi = text.length;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (enc.encode(text.slice(mid)).length > max) lo = mid + 1; else hi = mid;
    }
    const nl = text.indexOf("\n", lo);
    return "[... początek pominięty, log za długi ...]\n" + text.slice(nl >= 0 ? nl + 1 : lo);
  }

  async function sendLog() {
    const anon = el("console-anon").checked;
    const note = el("console-note").value.trim().slice(0, 500);
    const head = [
      MARKER,
      "Źródło: konsola strony wgrywania",
      "Czas: " + new Date().toISOString(),
      "Port USB: " + (port && port.m2sInfo ? port.m2sInfo : "rozłączony"),
      "Anonimizacja: " + (anon ? "tak" : "nie"),
      "Opis: " + (note || "(brak)"),
      "=== Konsola ===",
      "",
    ].join("\n");
    const body = head + tailBytes(logText(), MAX_SEND_BYTES);
    const kb = Math.ceil(new TextEncoder().encode(body).length / 1024);
    if (!window.confirm("Wysłać zapis konsoli (" + kb + " KB) autorom Matter2Supla?" + (anon ? "" : "\n\nAnonimizacja jest wyłączona: zapis pójdzie bez zmian."))) return;
    el("console-send").disabled = true;
    setStatus("Wysyłanie...");
    try {
      const r = await fetch("api/diag", { method: "POST", headers: { "Content-Type": "text/plain; charset=utf-8" }, body: body });
      const j = await r.json().catch(() => ({}));
      if (r.status === 201 && j.id) {
        setStatus("Wysłano. Numer zgłoszenia: " + j.id + " - podaj go nam w wiadomości albo w zgłoszeniu na GitHubie.");
        addLine("--- wysłano zapis konsoli, numer zgłoszenia " + j.id + " ---");
      } else {
        setStatus("Nie wysłano: " + (j.error || (r.status === 429 ? "za dużo zgłoszeń, spróbuj za chwilę" : "błąd " + r.status)) + ". Możesz pobrać plik i przesłać go sam.", true);
      }
    } catch (e) {
      setStatus("Nie wysłano (" + e.message + "). Możesz pobrać plik i przesłać go sam.", true);
    } finally {
      updateButtons();
    }
  }

  function liveStatus(text, bad) {
    const s = el("live-status");
    s.textContent = text;
    s.style.color = bad ? "var(--bad)" : "";
  }

  function liveUi() {
    const on = liveKey !== null;
    el("live-start").hidden = on;
    el("live-stop").hidden = !on;
    if (!on) el("live-link-row").hidden = true;
  }

  function livePost(path, body, keepalive) {
    return fetch(path, { method: "POST", headers: { "Content-Type": "text/plain; charset=utf-8", "X-Live-Key": liveKey }, body: body, keepalive: !!keepalive });
  }

  // Dosyła wiersze, których serwer jeszcze nie ma (najwyżej jeden fragment na raz); pusty fragment podtrzymuje sesję.
  async function liveTick() {
    if (!liveKey || liveBusy) return;
    liveBusy = true;
    try {
      if (liveNext < firstIndex) liveNext = firstIndex;
      const anon = el("console-anon").checked;
      let chunk = "";
      let n = liveNext;
      while (n - firstIndex < lines.length) {
        const line = lines[n - firstIndex] + "\n";
        if (chunk && chunk.length + line.length > LIVE_MAX_CHUNK / 3) break; // znak to najwyżej 3 bajty UTF-8
        chunk += line.length > LIVE_MAX_CHUNK / 3 ? line.slice(0, LIVE_MAX_CHUNK / 3 - 1) + "\n" : line;
        n++;
      }
      const r = await livePost("api/live/send", anon ? anonymize(chunk) : chunk);
      if (!liveKey) return;
      const j = await r.json().catch(() => ({}));
      if (r.ok && j.id) {
        liveNext = n;
        if (el("live-link-row").hidden) {
          el("live-link").value = new URL("podglad.html#" + j.id, location.href).href;
          el("live-link-row").hidden = false;
          liveStatus("Podgląd działa. Wyślij ten link osobie, która ma zobaczyć konsolę; kto ma link, ten widzi zapis (tylko do odczytu).");
        }
      } else if (r.status === 429) {
        // chwilowy limit: spróbujemy przy następnym takcie
      } else {
        liveStop(false);
        liveStatus("Podgląd przerwany: " + (j.error || "błąd " + r.status) + ".", true);
      }
    } catch (e) {
      liveStatus("Brak połączenia z serwerem podglądu (" + e.message + "); ponawiam.", true);
    } finally {
      liveBusy = false;
    }
  }

  function liveStart() {
    if (liveKey) return;
    const bytes = crypto.getRandomValues(new Uint8Array(16));
    liveKey = Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
    liveNext = firstIndex; // razem z tym, co już jest na ekranie
    liveStatus("Uruchamianie podglądu...");
    liveUi();
    liveTimer = setInterval(liveTick, LIVE_PERIOD_MS);
    liveTick();
  }

  function liveStop(notify) {
    if (!liveKey) return;
    if (notify !== false) livePost("api/live/end", "", true).catch(() => {});
    clearInterval(liveTimer);
    liveTimer = null;
    liveKey = null;
    liveUi();
    liveStatus("Podgląd zakończony.");
  }

  el("live-start").addEventListener("click", liveStart);
  el("live-stop").addEventListener("click", () => liveStop());
  el("live-copy").addEventListener("click", () => {
    const f = el("live-link");
    f.select();
    (navigator.clipboard ? navigator.clipboard.writeText(f.value) : Promise.reject()).then(() => liveStatus("Link skopiowany."), () => document.execCommand("copy"));
  });
  window.addEventListener("pagehide", () => liveStop());

  if (!("serial" in navigator)) {
    el("console-controls").hidden = true;
    el("live-controls").hidden = true;
    setStatus("Ta przeglądarka nie ma dostępu do portu szeregowego. Otwórz stronę w Chrome albo Edge na komputerze.", true);
    return;
  }
  el("console-connect").addEventListener("click", connect);
  el("console-disconnect").addEventListener("click", () => disconnect());
  el("console-reset").addEventListener("click", resetBoard);
  el("console-clear").addEventListener("click", () => { firstIndex += lines.length; lines.length = 0; out.textContent = ""; updateButtons(); });
  el("console-save").addEventListener("click", saveLog);
  el("console-send").addEventListener("click", sendLog);
  el("console-input").addEventListener("keydown", (ev) => {
    if (ev.key !== "Enter") return;
    ev.preventDefault();
    sendCommand(ev.target.value);
    ev.target.value = "";
  });
  // Port może być otwarty tylko w jednym miejscu: przed wgrywaniem zwalniamy go.
  for (const b of document.querySelectorAll("esp-web-install-button")) b.addEventListener("click", () => disconnect("port potrzebny do wgrywania"), true);
  navigator.serial.addEventListener("disconnect", (ev) => { if (port && ev.target === port) disconnect("płytka odłączona"); });
  updateButtons();
})();
