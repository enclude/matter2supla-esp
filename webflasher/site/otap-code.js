// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Rozpoznawanie kodu parowania modułu aktualizacji urządzeń (dostawcy OTA z ota-provider/) w wierszach konsoli szeregowej.
// Sama logika, bez portu i strony (używa jej console.js; da się ją sprawdzić w Node na zapisie prawdziwej konsoli).
// Wiersze modułu (ota-provider/main/app_main.cpp, otap_code.cpp, otap_provider.cpp):
//   „Matter2Supla dostawca OTA <wersja> (<płytka>): czeka na parowanie przez Bluetooth” - baner co 30 s, dopóki moduł nie jest sparowany,
//   „otap: kod parowania QR MT:...  kod reczny <11 cyfr>” - zaraz po banerze i na polecenie „otap code” (także po sparowaniu),
//   „Matter2Supla dostawca OTA <wersja> (<płytka>): sparowany, polecenie konsoli: otap status” - baner po sparowaniu (co 10 min),
//   „otap: sparowany: tak|nie (fabric: N)” - odpowiedź „otap status”,
//   „sparowano z kontrolerem (bramką)” i „kontroler usunął ten moduł ze swojej sieci Matter: restart za 2 s...” - zdarzenia.
// Kod ręczny jest sprawdzany cyfrą kontrolną (Verhoeff), kod QR - alfabetem base38 i nagłówkiem; gdy w wierszu są oba, muszą do siebie
// pasować (ten sam kod i dyskryminator). Dzięki temu przekłamane znaki (zła prędkość, zakłócenia) nie dają fałszywego kodu.
(function (root) {
  "use strict";

  // Verhoeff (specyfikacja Matter 5.1.4.1): tablice mnożenia, permutacji i odwrotności.
  const VD = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9], [1, 2, 3, 4, 0, 6, 7, 8, 9, 5], [2, 3, 4, 0, 1, 7, 8, 9, 5, 6], [3, 4, 0, 1, 2, 8, 9, 5, 6, 7],
    [4, 0, 1, 2, 3, 9, 5, 6, 7, 8], [5, 9, 8, 7, 6, 0, 4, 3, 2, 1], [6, 5, 9, 8, 7, 1, 0, 4, 3, 2], [7, 6, 5, 9, 8, 2, 1, 0, 4, 3],
    [8, 7, 6, 5, 9, 3, 2, 1, 0, 4], [9, 8, 7, 6, 5, 4, 3, 2, 1, 0],
  ];
  const VP = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9], [1, 5, 7, 6, 2, 8, 3, 0, 9, 4], [5, 8, 0, 3, 7, 9, 6, 1, 4, 2], [8, 9, 1, 6, 0, 4, 3, 5, 2, 7],
    [9, 4, 5, 3, 1, 2, 6, 8, 7, 0], [4, 2, 8, 6, 5, 7, 3, 9, 0, 1], [2, 7, 9, 3, 8, 0, 6, 4, 1, 5], [7, 0, 4, 6, 9, 1, 3, 2, 5, 8],
  ];
  const VINV = [0, 4, 3, 2, 1, 5, 6, 7, 8, 9];

  function verhoeffDigit(digits) {
    let c = 0;
    for (let i = 0; i < digits.length; i++) c = VD[c][VP[(i + 1) % 8][digits.charCodeAt(digits.length - 1 - i) - 48]];
    return String(VINV[c]);
  }

  function manualOk(code) {
    return /^(\d{11}|\d{21})$/.test(code) && verhoeffDigit(code.slice(0, -1)) === code.slice(-1);
  }

  const B38 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.";

  // Kod QR „MT:...” -> {disc, pin, flow} albo null. Base38: 5 znaków = 3 bajty, 4 = 2, 2 = 1 (little-endian), bity od najmłodszego:
  // wersja 3, VID 16, PID 16, przepływ 2, sposoby wykrywania 8, dyskryminator 12, kod 27.
  function qrDecode(qr) {
    const m = /^MT:([0-9A-Z.-]+)$/.exec(qr);
    if (!m) return null;
    const s = m[1];
    const bytes = [];
    for (let i = 0; i < s.length;) {
      const n = Math.min(5, s.length - i);
      const nb = n === 5 ? 3 : n === 4 ? 2 : n === 2 ? 1 : 0;
      if (!nb) return null;
      let v = 0;
      for (let k = n - 1; k >= 0; k--) v = v * 38 + B38.indexOf(s.charAt(i + k));
      for (let k = 0; k < nb; k++) { bytes.push(v & 0xff); v = Math.floor(v / 256); }
      if (v) return null;
      i += n;
    }
    if (bytes.length < 11) return null;
    let pos = 0;
    const bits = (n) => {
      let v = 0;
      for (let k = 0; k < n; k++, pos++) if (bytes[pos >> 3] & (1 << (pos & 7))) v += 2 ** k;
      return v;
    };
    const version = bits(3);
    bits(32); // VID, PID
    const flow = bits(2);
    bits(8);
    const disc = bits(12);
    const pin = bits(27);
    if (version !== 0 || pin < 1 || pin > 99999998) return null;
    return { disc: disc, pin: pin, flow: flow };
  }

  // Pierwsze 10 cyfr kodu ręcznego wynikające z danych kodu QR (specyfikacja Matter 5.1.4.1).
  function manualPrefix(p) {
    const c1 = ((p.disc >> 10) & 3) | (p.flow ? 4 : 0);
    const c2 = (((p.disc >> 8) & 3) << 14) | (p.pin & 0x3fff);
    const c3 = Math.floor(p.pin / 16384);
    return String(c1) + String(c2).padStart(5, "0") + String(c3).padStart(4, "0");
  }

  // Kod ręczny do wyświetlenia w grupach jak w aplikacjach Matter: 4-3-4 (21 cyfr: 4-3-4-5-5).
  function groupManual(code) {
    const g = code.length === 21 ? [4, 3, 4, 5, 5] : [4, 3, 4];
    const out = [];
    let i = 0;
    for (const n of g) { out.push(code.slice(i, i + n)); i += n; }
    return out;
  }

  const RE_BANNER = /Matter2Supla dostawca OTA (\S+) \(([^,)]*).*?\): (czeka na parowanie|sparowany)/; // XIAO: „(xiao-esp32c6, antena ... (GPIO3=0, ...))”
  const RE_BOOT = /otap_main: Matter2Supla dostawca OTA (\S+), płytka (\S+)/;
  const RE_QR = /kod parowania QR (MT:[0-9A-Z.-]{19,37})(?![0-9A-Z.-])/;
  const RE_MANUAL = /kod reczny (\d{11}(?:\d{10})?)(?!\d)/;
  const RE_STATUS = /otap: sparowany: (tak|nie) \(fabric/;
  const RE_PAIRED = /otap_main: sparowano z kontrolerem/;
  const RE_REMOVED = /otap_main: kontroler usunął ten moduł ze swojej sieci Matter: restart/;
  const RE_RADIO = /Matter2Supla radio Thread/;
  const RE_GATEWAY = /\b(?:m2s_[a-z]+|SUPLA): |nazwa hosta: Matter2Supla-/;

  // Śledzi stan modułu na podstawie kolejnych wierszy konsoli. feed() zwraca true, gdy coś się zmieniło.
  function createTracker() {
    const st = {
      module: false, // widać wiersze modułu aktualizacji
      paired: null, // true / false / null (nie wiadomo)
      manual: "", // kod ręczny (same cyfry)
      qr: "", // kod QR (MT:...)
      version: "",
      board: "",
      other: "", // "radio" albo "bramka": konsola innej płytki Matter2Supla
      garbled: 0, // wiersze wyglądające na złą prędkość portu
    };
    function feed(line) {
      const before = JSON.stringify(st);
      const bad = (line.match(/[·�]/g) || []).length;
      if (bad >= 4 && bad * 4 >= line.length - 11) st.garbled++;
      let m = RE_BANNER.exec(line);
      if (m) {
        st.module = true;
        st.version = m[1];
        st.board = m[2];
        st.paired = m[3] === "sparowany";
      }
      if ((m = RE_BOOT.exec(line))) {
        st.module = true;
        st.version = m[1];
        st.board = m[2];
      }
      if ((m = RE_STATUS.exec(line))) {
        st.module = true;
        st.paired = m[1] === "tak";
      }
      if (RE_PAIRED.test(line)) { st.module = true; st.paired = true; }
      if (RE_REMOVED.test(line)) { st.module = true; st.paired = false; }
      const q = RE_QR.exec(line);
      const n = RE_MANUAL.exec(line);
      const qd = q ? qrDecode(q[1]) : null;
      const nOk = n ? manualOk(n[1]) : false;
      if (qd && nOk) {
        if (manualPrefix(qd) === n[1].slice(0, 10)) { st.qr = q[1]; st.manual = n[1]; st.module = true; }
      } else if (qd && !n) {
        st.qr = q[1];
        if (st.manual && manualPrefix(qd) !== st.manual.slice(0, 10)) st.manual = "";
        st.module = true;
      } else if (nOk && !q) {
        st.manual = n[1];
        if (st.qr && manualPrefix(qrDecode(st.qr)) !== n[1].slice(0, 10)) st.qr = "";
        st.module = true;
      }
      if (!st.module) {
        if (RE_RADIO.test(line)) st.other = "radio";
        else if (RE_GATEWAY.test(line)) st.other = "bramka";
      }
      return JSON.stringify(st) !== before;
    }
    return { state: st, feed: feed };
  }

  const api = { createTracker: createTracker, manualOk: manualOk, qrDecode: qrDecode, manualPrefix: manualPrefix, groupManual: groupManual, verhoeffDigit: verhoeffDigit };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.M2sOtapCode = api;
})(this);
