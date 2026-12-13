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
    learnLine(line);
    otapFeed(text);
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
    otapButtons();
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
    otapConnected();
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
    learnCommand(text);
    const w = port.writable.getWriter();
    try {
      await w.write(new TextEncoder().encode(text + "\r\n"));
    } catch (e) {
      setStatus("Nie udało się wysłać polecenia: " + e.message, true);
    } finally {
      w.releaseLock();
    }
  }

  // ---- Anonimizacja (pole „console-anon”): zapis do wysłania, do pliku i do podglądu na żywo ----
  // Strona nie zna danych bramki (rozmawia tylko przez port szeregowy), więc prywatne wartości wycina ze znanych wierszy dziennika
  // i odpowiedzi poleceń (formaty z kodu bramki, supla-device i ESP-IDF) oraz z poleceń wpisanych w polu konsoli. Każda tak rozpoznana
  // wartość jest też zastępowana w całym zapisie, także tam, gdzie pojawi się w innym wierszu. Potem wzorce jak w panelu bramki (/dev).
  // Wiersze z wartością: [wzorzec: grupa 1 = to, co zostaje przed wartością, grupa 2 = wartość; zastępnik].
  const VALUE_LINES = [
    [/(wifi:connected with )(.+?)(?=, aid = \d)/, "[sieć Wi-Fi]"], // ESP-IDF po połączeniu z siecią
    [/(with SSID: ")(.*)(?="$)/, "[sieć Wi-Fi]"], // supla-device
    [/(zapisano dane sieci Wi-Fi z panelu: )(.+)$/, "[sieć Wi-Fi]"],
    [/(nie przyjął danych sieci )(.+)(?= z panelu \()/, "[sieć Wi-Fi]"],
    [/(\(dla urządzeń Wi-Fi: sieć )(.+)(?=\)$)/, "[sieć Wi-Fi]"],
    [/(przepisano dane Wi-Fi do konfiguracji supla-device \()(.+)(?=\)$)/, "[sieć Wi-Fi]"],
    [/(Connecting to )(.+)(?=:\d+ \((?:TLS|plain TCP)\))/, "[serwer]"], // supla-device przy łączeniu z serwerem SUPLA
    [/(Connection fail \(-?\d+\)\. Server: )(.+)$/, "[serwer]"],
    [/((?:^|\] )serwer: )(?!\(brak\))(.+)$/, "[serwer]"], // m2s supla status
    [/((?:^|\] )e-mail: )(?!\(brak\))(.+)$/, "[e-mail]"],
    [/(kanal \d+: wezel \d+ endpoint \d+ rodzaj \d+ \(.*?\) ")(.*?)(?=": )/, "[nazwa]"], // m2s list
    [/(pilot \d+: wezel \d+, .*, bateria -?\d+%, ")(.*)(?="$)/, "[nazwa]"], // m2s remote
    [/(licznik bramek: wlaczony, identyfikator )([0-9a-f]+)(?=,)/, "[id]"], // m2s stats
    [/((?:^|\] |> )Network Name: )(.+)$/, "[sieć Thread]"], // polecenia OpenThread (dataset)
    [/(m2s_push: do wysłania \([^)]*\): )(.+)$/, "[treść powiadomienia]"], // nazwy kanałów i własne teksty
    [/(parowanie dostawcy OTA jako węzeł \d+ \(sieć Wi-Fi )(.+)(?=\)$)/, "[sieć Wi-Fi]"],
    [/(NetworkCommissioningDelegate: SSID: )(.+)$/, "[sieć Wi-Fi]"], // moduł aktualizacji przy parowaniu (sieć od bramki)
    // Kod parowania modułu aktualizacji urządzeń (baner co 30 s i „otap code”): QR i ręczny; ten sam kod w innych wierszach też znika.
    [/(kod parowania QR )(MT:[0-9A-Z.-]+)/, "[kod parowania]"],
    [/(kod reczny )(\d{11}(?:\d{10})?)(?!\d)/, "[kod parowania]"],
    [/(Manual pairing code: \[)(\d{11}(?:\d{10})?)(?=\])/, "[kod parowania]"], // connectedhomeip (PrintOnboardingCodes)
  ];
  // Echo wpisanych poleceń (konsola odsyła każdy wpisany znak) z hasłem, kodem parowania, danymi sieci albo nazwą.
  const SECRET_COMMANDS = [
    [/(m2s\s+passwd\s+)(?!<)[^\n]+/g, "$1[ukryte]"],
    [/(m2s\s+pair\s+)(?!<)\S+/g, "$1[ukryte]"],
    [/(m2s\s+supla\s+(?:server|email)\s+)\S+/g, "$1[ukryte]"],
    [/(m2s\s+(?:remote\s+)?name\s+\d+\s+)[^\n]+/g, "$1[ukryte]"],
    [/(matter\s+esp\s+wifi\s+connect\s+)[^\n]+/g, "$1[ukryte]"],
    [/(matter\s+esp\s+controller\s+pairing\s+\S+\s+\S+\s+)[^\n]+/g, "$1[ukryte]"],
  ];
  const learned = new Set(); // wartości rozpoznane od otwarcia strony (zostają po „Wyczyść”)

  function learn(s) {
    s = (s || "").trim();
    if (s.length >= 3 && s.charAt(0) !== "[") learned.add(s);
  }

  // Nowy wiersz konsoli: zapamiętuje wartości ze znanych wierszy.
  function learnLine(line) {
    for (const [re] of VALUE_LINES) {
      const m = re.exec(line);
      if (m) learn(m[2]);
    }
  }

  // Polecenie wpisane w polu konsoli: argumenty, które trafią do zapisu przez echo i odpowiedzi bramki.
  function learnCommand(cmd) {
    const a = cmd.trim().split(/\s+/);
    const rest = (n) => a.slice(n).join(" ");
    if (a[0] === "m2s") {
      if (a[1] === "passwd" || a[1] === "pair") learn(a[2]);
      else if (a[1] === "supla" && (a[2] === "server" || a[2] === "email")) learn(a[3]);
      else if (a[1] === "name") learn(rest(3));
      else if (a[1] === "remote" && a[2] === "name") learn(rest(4));
    } else if (a[0] === "matter" && a[1] === "esp") {
      if (a[2] === "wifi" && a[3] === "connect") a.slice(4).forEach(learn);
      else if (a[2] === "controller" && a[3] === "pairing") a.slice(6).forEach(learn);
    }
  }

  function escapeRe(s) {
    return s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  }

  function anonymize(text) {
    text = text.split("\n").map((line) => {
      for (const [re, tag] of VALUE_LINES) line = line.replace(re, (m, pre, val) => (val ? pre + tag : m));
      return line;
    }).join("\n");
    for (const [re, to] of SECRET_COMMANDS) text = text.replace(re, to);
    Array.from(learned).sort((a, b) => b.length - a.length).forEach((s) => { text = text.replace(new RegExp(escapeRe(s), "g"), "[ukryte]"); });
    return text
      // kody parowania Matter w każdym wierszu (kod QR, także w adresie z „MT%3A”), dyskryminator i kod z dziennika connectedhomeip
      .replace(/MT(?::|%3A)[0-9A-Z.-]{19,}/g, "[kod parowania]")
      .replace(/\b(discriminator=)\d+(?:\/\d+)?/gi, "$1[ukryte]")
      .replace(/(Setup (?:Discriminator|Pin Code) \([^)]*\): )\d+(?: \(0x[0-9a-f]+\))?/gi, "$1[ukryte]")
      .replace(/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}/g, "[e-mail]")
      // adres MAC: zostają trzy pierwsze bajty (producent układu)
      .replace(/\b((?:[0-9a-f]{2}[:-]){3})(?:[0-9a-f]{2}[:-]){2}[0-9a-f]{2}\b/gi, "$1xx:xx:xx")
      // adresy IPv6 (pełne i skrócone z „::”), jak w panelu bramki
      .replace(/\b(?:[0-9a-f]{0,4}:){3,7}[0-9a-f]{1,4}(?:%\w+)?/gi, "[adres]")
      .replace(/(?<![\w])[0-9a-f]{0,4}(?::[0-9a-f]{1,4})*::(?:[0-9a-f]{1,4}:)*[0-9a-f]{0,4}/gi, (m) => (m.length > 2 && /\d/.test(m) ? "[adres]" : m))
      // adres IPv4: zostają dwie pierwsze liczby (sieć domowa czy publiczna)
      .replace(/\b(\d{1,3}\.\d{1,3})\.\d{1,3}\.\d{1,3}\b/g, "$1.x.x")
      // GUID i AuthKey SUPLA, klucze sieci Thread (32 znaki), dłuższe ciągi (np. zestaw danych sieci Thread); skrót pliku ELF zostaje
      .replace(/(?<!(?:SHA256:|ELF) *)\b[0-9a-f]{32,}\b/gi, (m) => (m.length === 32 ? "[id]" : "[dane]"))
      // 16 znaków: adresy rozszerzone Thread, identyfikatory fabric, licznik bramek; numery węzłów (8 zer na początku) zostają
      .replace(/(?<!(?:SHA256:|ELF) *)\b(0x)?(?!00000000)[0-9a-f]{16}\b/gi, "[id]")
      .replace(/OpenThread-[0-9a-f]{4}/gi, "[sieć Thread]");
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

  // ---- Kod parowania modułu aktualizacji urządzeń (dostawcy OTA) ----
  // Rozpoznawanie wierszy: otap-code.js. Ramka pojawia się, gdy strona jest otwarta z kotwicą #modul (odnośnik z sekcji modułu na
  // zakładce Instalacja) albo gdy konsola pokaże wiersze modułu. Stan liczony od połączenia z portem, więc kod wypisany przed
  // otwarciem ramki też się liczy; nowe połączenie (może to być inna płytka) zaczyna od zera. Kod zostaje widoczny po rozłączeniu.
  const OTAP_HINT_MS = 45000; // niesparowany moduł wypisuje kod co 30 s
  const otapLib = window.M2sOtapCode;
  let otap = otapLib ? otapLib.createTracker() : null;
  let otapSince = 0; // chwila połączenia (do podpowiedzi)
  let otapTimer = null;
  let otapAsked = false;

  function otapVisible() {
    return !el("otap-panel").hidden;
  }

  function otapFeed(text) {
    if (otap && otap.feed(text)) otapRender();
  }

  function otapConnected() {
    if (!otapLib) return;
    otap = otapLib.createTracker();
    otapSince = Date.now();
    otapAsked = false;
    clearTimeout(otapTimer);
    otapTimer = setTimeout(otapRender, OTAP_HINT_MS + 500);
    // Pomocniczo pytamy moduł o stan i kod (konsola na UART; wbudowany USB XIAO poleceń nie przyjmuje, wtedy czekamy na baner).
    if (otapVisible()) setTimeout(() => { if (port && !otap.state.manual && otap.state.paired === null) otapAsk(); }, 2500);
    otapRender();
  }

  function otapAsk() {
    if (!port) return;
    otapAsked = true;
    sendCommand("otap status");
    setTimeout(() => sendCommand("otap code"), 700);
  }

  let otapPortOn = false;
  function otapButtons() {
    if (!otapLib || otapPortOn === (port !== null)) return;
    otapPortOn = port !== null;
    el("otap-ask").disabled = !otapPortOn;
    otapRender();
  }

  function otapHint(items) {
    const ul = el("otap-hints");
    ul.textContent = "";
    for (const t of items) {
      const li = document.createElement("li");
      li.textContent = t;
      ul.appendChild(li);
    }
    ul.hidden = items.length === 0;
  }

  function otapRender() {
    if (!otap) return;
    const st = otap.state;
    const panel = el("otap-panel");
    if (st.module) panel.hidden = false;
    if (panel.hidden) return;
    const showCode = st.paired !== true && (st.manual || st.qr);
    el("otap-code").hidden = !showCode;
    el("otap-paired").hidden = st.paired !== true;
    el("otap-wait").hidden = showCode || st.paired === true;
    el("otap-title").textContent = st.paired === true ? "Moduł już sparowany" : "Kod parowania modułu";
    if (showCode) {
      const box = el("otap-manual");
      box.textContent = "";
      if (st.manual) {
        for (const g of otapLib.groupManual(st.manual)) {
          const span = document.createElement("span");
          span.textContent = g;
          box.appendChild(span);
        }
      } else {
        box.textContent = st.qr;
      }
      el("otap-qr").textContent = st.manual && st.qr ? "kod QR: " + st.qr : "";
    }
    const parts = [];
    if (st.module) parts.push("moduł" + (st.version ? " " + st.version : "") + (st.board ? ", płytka " + st.board : ""));
    el("otap-info").textContent = parts.join("");
    // Podpowiedzi, gdy od połączenia minęła dłuższa chwila, a kodu ani stanu modułu nie widać.
    const waiting = !showCode && st.paired !== true;
    if (!waiting || !otapSince || Date.now() - otapSince < OTAP_HINT_MS) {
      otapHint([]);
      if (waiting) el("otap-wait-text").textContent = port
        ? "Czekam na kod. Niesparowany moduł wypisuje go co 30 s, kilka sekund po starcie także. Możesz kliknąć „Reset płytki” albo „Zapytaj moduł”."
        : "Podłącz płytkę modułu kablem USB, kliknij „Połącz” i wybierz jej port (115200 bodów). Niesparowany moduł wypisuje kod co 30 s; strona rozpozna go sama i pokaże tutaj.";
      return;
    }
    el("otap-wait-text").textContent = "Kodu modułu nie widać. Co sprawdzić:";
    const h = [];
    if (st.other === "radio") h.push("To konsola radia Thread (krok 1 instalacji), a nie modułu aktualizacji. Moduł wgrywa się na osobną, trzecią płytkę.");
    if (st.other === "bramka") h.push("To konsola bramki ESP32-S3, a nie modułu aktualizacji. Odłącz bramkę i podłącz płytkę modułu.");
    if (st.garbled > 1) h.push("W konsoli są przypadkowe znaki: zła prędkość portu. Kliknij „Rozłącz”, wybierz 115200 bodów i połącz ponownie.");
    if (!st.other) h.push("Płytka może nie mieć firmware modułu (np. wgrane jest radio albo fabryczny program): wgraj moduł na zakładce Instalacja.");
    h.push("Wybierz właściwy port. Na ESP32-C5 i C6 DevKitC kod widać na obu gniazdach („UART” i „USB”), ale polecenia przyjmuje tylko „UART”. XIAO ESP32-C6 ma jedno gniazdo USB, które tylko wypisuje.");
    h.push("Naciśnij na płytce RESET (RST/EN) albo kliknij „Reset płytki”: kilka sekund po starcie moduł wypisze stan, a niesparowany także kod.");
    if (!otapAsked) h.push("Sparowany moduł przypomina o sobie tylko co 10 minut: kliknij „Zapytaj moduł” (polecenia otap status i otap code).");
    otapHint(h);
  }

  function otapCopy() {
    const st = otap ? otap.state : null;
    const code = st ? st.manual || st.qr : "";
    if (!code) return;
    const done = () => { el("otap-copy").textContent = "Skopiowano"; setTimeout(() => { el("otap-copy").textContent = "Kopiuj kod"; }, 2000); };
    if (navigator.clipboard) navigator.clipboard.writeText(code).then(done, () => {});
  }

  // Przejście do panelu bramki: zwykła nawigacja w nowej karcie (strona jest po HTTPS, panel po HTTP w sieci domowej, więc żądania
  // w tle i tak byłyby zablokowane). Kod idzie we fragmencie adresu (#kod=...), który przeglądarka zostawia u siebie: nie trafia do
  // bramki ani do dzienników serwera. Bramka wpisuje go do formularza; parowanie i tak wymaga zalogowania i kliknięcia.
  const OTAP_HOST_KEY = "m2sAdresBramki";

  // Sam adres IPv4 albo nazwa hosta (bez schematu, ścieżki, portu); wklejone „http://adres/” jest przycinane do adresu.
  function otapHost(raw) {
    let h = String(raw || "").trim();
    const m = /^https?:\/\/([^/?#]*)\/?$/i.exec(h);
    if (m) h = m[1];
    h = h.replace(/\.$/, "");
    if (!h) return { err: "Wpisz adres bramki." };
    if (/^\d{1,3}(\.\d{1,3}){3}$/.test(h)) {
      return h.split(".").every((n) => Number(n) <= 255) ? { host: h } : { err: "Niepoprawny adres IP." };
    }
    const label = "[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?";
    if (h.length <= 253 && /[A-Za-z]/.test(h) && new RegExp("^" + label + "(?:\\." + label + ")*$").test(h)) return { host: h };
    return { err: "Podaj sam adres IP albo nazwę bramki, bez http://, ścieżki, portu i spacji." };
  }

  function otapOpen() {
    const st = otap ? otap.state : null;
    const code = st ? st.manual || st.qr : "";
    const field = el("otap-host");
    const r = otapHost(field.value);
    const msg = el("otap-gw-status");
    if (r.err) {
      msg.textContent = r.err;
      msg.style.color = "var(--bad)";
      field.focus();
      return;
    }
    field.value = r.host;
    try { localStorage.setItem(OTAP_HOST_KEY, r.host); } catch (e) { /* bez zapamiętania */ }
    msg.style.color = "";
    msg.textContent = "Otwarto panel bramki " + r.host + " w nowej karcie. Jeśli się nie otworzył, sprawdź adres i czy komputer jest w tej samej sieci co bramka; kod możesz też skopiować i wkleić.";
    window.open("http://" + r.host + "/ota-urzadzenia" + (code ? "#kod=" + encodeURIComponent(code) : ""), "_blank", "noopener,noreferrer");
  }

  if (otapLib) {
    try { el("otap-host").value = localStorage.getItem(OTAP_HOST_KEY) || ""; } catch (e) { /* brak dostępu do pamięci strony */ }
    el("otap-open").addEventListener("click", otapOpen);
    el("otap-host").addEventListener("keydown", (ev) => { if (ev.key === "Enter") { ev.preventDefault(); otapOpen(); } });
    el("otap-ask").addEventListener("click", otapAsk);
    el("otap-copy").addEventListener("click", otapCopy);
    if (location.hash === "#modul") el("otap-panel").hidden = false;
    otapRender();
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
