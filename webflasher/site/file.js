// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Przeglądarka i edytor pliku kopii zapasowej bramki (.m2s), strona /file (file.html). Plik jest czytany, zmieniany i składany
// wyłącznie w przeglądarce: skrypt nie wysyła niczego przez sieć. SHA-256 liczy WebCrypto (crypto.subtle).
//
// Część bez DOM (M2S: parse, build, verify, info, edycja) działa też w Node (module.exports) - tak jest testowana na prawdziwej kopii.
//
// Format pliku (źródło prawdy: gateway/main/m2s_backup.cpp): nagłówek 64 B (magia "M2SBAK1\0", format u32 = 1, wersja firmware jako
// tekst od przesunięcia 12, najwyżej 32 B), wpisy NVS (długość przestrzeni 1 B, przestrzeń, długość klucza 1 B, klucz, typ NVS 1 B,
// długość wartości u32 LE, wartość; bajt 0 kończy listę) i SHA-256 (32 B) wszystkiego, co przed nim. Odtwarzanie w bramce (walk)
// odrzuca plik, gdy: rozmiar < 97 B albo > 256 KB, zła magia albo format, zła suma, przestrzeń 0 albo > 15 B, klucz 0 albo > 15 B,
// wartość > 64 KB, liczba o złej długości, typ inny niż liczba/napis/blob, bajt 0 w nazwie, dane za znacznikiem końca, 0 wpisów.
// Napis jest zapisywany przez nvs_set_str, więc bajt 0 w środku by go uciął: edytor takich napisów nie tworzy.
'use strict';

(function () {
  // ---- zgodność z firmware ---------------------------------------------------------------------------------------------------
  // Najnowsza wersja firmware, której układy rekordów zna ten edytor (v0.1.42, v0.1.41 i v0.1.40: bez zmian w NVS; v0.1.39: usuwanie kanałów SUPLA, bit 0x02 w Entry.flags = kanał
  // usunięty z SUPLA (nagrobek, zawsze z 0x01, węzeł 0; sam 0x02 bez 0x01 = nagrobek użyty ponownie przez firmware <= 0.1.38,
  // przy starcie przywracany jako zwykły kanał), klucze chst (stan rejestracji kanałów, 40 B), chret (usunięte kanały, rekordy
  // po 24 B) i chdel (wyłącznik flag usuwania kanałów, u8); v0.1.38, v0.1.37, v0.1.36 i v0.1.35: bez zmian w NVS; sprawdzone na kodzie wydania v0.1.34: odciski certyfikatów
  // urządzeń, klucz devdac bez numerów kanałów; wcześniej v0.1.32: okna godzinowe reguł, klucze rwin i lwin, bajt okna w SensorRule
  // i LevelRule). Plik z nowszej wersji
  // (X.Y.Z z nagłówka większe) jest pokazywany tylko w widoku surowym, bez rozpoznanych sekcji i bez edycji.
  // Po zmianie firmware, która dotyka zapisu w NVS, sprawdź i popraw poniżej:
  //  - rozmiary rekordów w REC (Entry, Group, Remote, SensorRule, LevelRule, NotifyRule, NotifyConfig, DevInfo; static_assert
  //    i komentarze „układu pól nie wolno zmieniać” w gateway/main/m2s_*.h),
  //  - nowe klucze przestrzeni m2s w KEYS i ich sekcje, numery rodzajów kanałów (KINDS), akcji (ACTIONS), pomiarów (MEASURES),
  //  - zakresy z firmware: level_valid (m2s_level.cpp), długości nazw (clean_name, maxlength w m2s_web.cpp), limity supla-device,
  //  - potem podnieś KNOWN_FIRMWARE do wersji wydania, z którą sprawdzono układ.
  const KNOWN_FIRMWARE = '0.1.42';

  const T = { U8: 0x01, I8: 0x11, U16: 0x02, I16: 0x12, U32: 0x04, I32: 0x14, U64: 0x08, I64: 0x18, STR: 0x21, BLOB: 0x42 };
  const TYPE_NAMES = { 0x01: 'u8', 0x11: 'i8', 0x02: 'u16', 0x12: 'i16', 0x04: 'u32', 0x14: 'i32', 0x08: 'u64', 0x18: 'i64', 0x21: 'napis', 0x42: 'blob' };
  const HEADER = 64, SHA = 32, NAME_MAX = 15, VALUE_MAX = 64 * 1024, FILE_MAX = 256 * 1024, VERSION_LEN = 32;
  const MAGIC = [0x4d, 0x32, 0x53, 0x42, 0x41, 0x4b, 0x31, 0x00];

  // Rozmiary rekordów (sizeof w firmware na ESP32-S3) i największa liczba rekordów w blobie.
  const REC = {
    devs: { size: 16, max: 64, what: 'rejestr kanałów (Entry)' },
    groups: { size: 136, max: 16, what: 'grupy świateł (Group)' },
    remotes: { size: 120, max: 8, what: 'piloty (Remote)' },
    rules: { size: 8, max: 32, what: 'reguły czujników (SensorRule)' },
    lrules: { size: 16, max: 16, what: 'reguły progowe (LevelRule)' },
    rwin: { size: 8, max: 32, what: 'okna godzinowe reguł czujników (RuleWindow)' },
    lwin: { size: 8, max: 16, what: 'okna godzinowe reguł progowych (RuleWindow)' },
    chret: { size: 24, max: 64, what: 'kanały usunięte z SUPLA (ChdelRetired)' },
    pushr: { size: 88, max: 24, what: 'reguły powiadomień (NotifyRule)' },
    push: { size: 104, max: 1, exact: true, what: 'ustawienia powiadomień (NotifyConfig)' },
    devinfo: { size: 96, max: 64, what: 'opisy urządzeń (DevInfo)' },
    loose: { size: 16, max: 16, what: 'żarówki bez grupy i bez kanału (LooseBulb)' },
    spare: { size: 8, max: 8, what: 'urządzenia sparowane bez kanału (numery węzłów)' },
  };

  const KINDS = {
    1: 'przekaźnik', 2: 'licznik energii', 3: 'światło (biel)', 4: 'światło RGB', 5: 'temperatura i wilgotność', 6: 'temperatura',
    7: 'CO2', 8: 'pył PM2.5', 9: 'czujnik zalania', 10: 'czujnik ruchu', 11: 'czujnik otwarcia', 12: 'grupa świateł (biel)',
    13: 'grupa świateł (RGB)', 14: 'roleta', 15: 'roleta (2 przekaźniki)', 16: 'przełącznik wirtualny', 17: 'ściemniacz wirtualny',
    18: 'żarówka wirtualna (biel)', 19: 'żarówka wirtualna RGB',
  };
  const K = { LIGHT: 3, RGB_LIGHT: 4, LEAK: 9, MOTION: 10, CONTACT: 11, GROUP: 12, RGB_GROUP: 13, COVER_RELAYS: 15, VIRTUAL: 16, VDIMMER: 17, VLIGHT: 18, VRGB: 19 };
  const isVirtual = (k) => k >= 16 && k <= 19;
  const isGroupKind = (k) => k === K.GROUP || k === K.RGB_GROUP;
  const ACTIONS = ['brak', 'włącz', 'wyłącz', 'przełącz', 'jaśniej', 'ciemniej', 'jasność 100%', 'biel cieplej', 'biel zimniej', 'biel: następna', 'lokalizuj'];
  const MEASURES = {
    1: { name: 'temperatura', unit: '°C', min: -10000, max: 100000 },
    2: { name: 'wilgotność', unit: '%', min: 0, max: 10000 },
    3: { name: 'CO2', unit: 'ppm', min: 0, max: 10000000 },
    4: { name: 'pył PM2.5', unit: 'µg/m³', min: 0, max: 1000000 },
    0x11: { name: 'moc czynna', unit: 'W', min: -10000000, max: 10000000 },
    0x12: { name: 'napięcie', unit: 'V', min: 0, max: 100000 },
    0x13: { name: 'natężenie', unit: 'A', min: 0, max: 100000 },
  };
  const LEVEL_ABOVE = 1, LEVEL_BELOW = 2, LEVEL_MAX_MINUTES = 240;
  const PRIORITIES = { '-1': 'cichy', 0: 'zwykły', 1: 'ważny', 2: 'alarmowy' };
  const NOTIFY_EVENTS = [[0x01, 'urządzenie niedostępne i jego powrót'], [0x02, 'niska bateria'], [0x04, 'restart po awarii'], [0x08, 'nowa wersja firmware bramki, wynik aktualizacji urządzenia']];
  // Limity pól (firmware: clean_name z rozmiarem bufora, maxlength w panelu; supla-device: MAX_SSID_SIZE, SUPLA_SERVER_NAME_MAXSIZE...).
  const LIMITS = {
    channelName: { chars: 32, bytes: 71 }, remoteName: { chars: 30, bytes: 65 }, notifyText: { chars: 64, bytes: 67 },
    wifissid: { bytes: 32, min: 1 }, wifipasswd: { bytes: 63, min: 0 }, suplaserver: { bytes: 64, min: 1 }, email: { bytes: 255, min: 1 },
  };

  // ---- bajty -----------------------------------------------------------------------------------------------------------------
  const enc = new TextEncoder();
  const dec = new TextDecoder('utf-8');
  const u16 = (b, o) => b[o] | (b[o + 1] << 8);
  const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
  const i32 = (b, o) => b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24);
  const u64 = (b, o) => BigInt(u32(b, o)) | (BigInt(u32(b, o + 4)) << 32n);
  const i8 = (v) => (v > 127 ? v - 256 : v);
  function putI32(b, o, v) { b[o] = v & 255; b[o + 1] = (v >> 8) & 255; b[o + 2] = (v >> 16) & 255; b[o + 3] = (v >> 24) & 255; }
  function cstr(b) { const z = b.indexOf(0); return dec.decode(z < 0 ? b : b.subarray(0, z)); }
  function same(a, b) {
    if (a === b) return true;
    if (!a || !b || a.length !== b.length) return false;
    for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
    return true;
  }
  const hex = (b) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');
  function intSize(type) {
    switch (type) {
      case T.U8: case T.I8: return 1;
      case T.U16: case T.I16: return 2;
      case T.U32: case T.I32: return 4;
      case T.U64: case T.I64: return 8;
      default: return 0;
    }
  }
  function intValue(type, v) {
    const n = intSize(type);
    let x = 0n;
    for (let i = n - 1; i >= 0; i--) x = (x << 8n) | BigInt(v[i]);
    if (type & 0x10 && n && x >= 1n << BigInt(8 * n - 1)) x -= 1n << BigInt(8 * n);
    return x;
  }
  async function sha256(data) {
    const subtle = globalThis.crypto && globalThis.crypto.subtle;
    if (!subtle) throw new Error('Przeglądarka nie udostępnia WebCrypto (crypto.subtle): otwórz stronę przez HTTPS.');
    return new Uint8Array(await subtle.digest('SHA-256', data));
  }

  // Przejście po wpisach jak walk() w m2s_backup.cpp (bez sumy). cb(ns, key, type, start, len) dla każdego wpisu.
  function walk(f, end, cb) {
    let pos = HEADER, count = 0;
    for (;;) {
      if (pos >= end) return { count, error: 'brak znacznika końca listy wpisów' };
      const nsLen = f[pos++];
      if (nsLen === 0) return pos === end ? { count, error: null } : { count, error: 'dane za znacznikiem końca listy' };
      if (nsLen > NAME_MAX || pos + nsLen + 1 > end) return { count, error: `wpis ${count + 1}: zła długość przestrzeni` };
      const ns = f.subarray(pos, pos + nsLen);
      pos += nsLen;
      const keyLen = f[pos++];
      if (keyLen === 0 || keyLen > NAME_MAX || pos + keyLen + 5 > end) return { count, error: `wpis ${count + 1}: zła długość klucza` };
      const key = f.subarray(pos, pos + keyLen);
      pos += keyLen;
      const type = f[pos++];
      const len = u32(f, pos);
      pos += 4;
      if (len > VALUE_MAX || pos + len > end) return { count, error: `wpis ${count + 1}: zła długość wartości` };
      const fixed = intSize(type);
      if (fixed ? len !== fixed : type !== T.STR && type !== T.BLOB) return { count, error: `wpis ${count + 1}: nieznany typ albo zła długość liczby` };
      if (ns.includes(0) || key.includes(0)) return { count, error: `wpis ${count + 1}: bajt 0 w nazwie` };
      if (cb) cb(ns, key, type, pos, len);
      pos += len;
      count++;
    }
  }

  // Pełne sprawdzenie pliku tak, jak robi to bramka przed odtworzeniem. Zwraca { ok, count, error }.
  async function verify(f) {
    if (f.length < HEADER + 1 + SHA || f.length > FILE_MAX) return { ok: false, count: 0, error: 'zły rozmiar pliku' };
    for (let i = 0; i < 8; i++) if (f[i] !== MAGIC[i]) return { ok: false, count: 0, error: 'zła magia nagłówka' };
    if (u32(f, 8) !== 1) return { ok: false, count: 0, error: 'nieznany format' };
    if (!same(await sha256(f.subarray(0, f.length - SHA)), f.subarray(f.length - SHA))) return { ok: false, count: 0, error: 'zła suma SHA-256' };
    const w = walk(f, f.length - SHA, null);
    if (w.error) return { ok: false, count: w.count, error: w.error };
    if (w.count === 0) return { ok: false, count: 0, error: 'plik bez wpisów' };
    return { ok: true, count: w.count, error: null };
  }

  // ---- wczytanie i złożenie --------------------------------------------------------------------------------------------------
  async function parse(bytes) {
    const m = { bytes, header: null, format: null, version: '', entries: [], errors: [], structOk: false, shaOk: false, shaKnown: false };
    if (bytes.length < HEADER + 1 + SHA) {
      m.errors.push('Plik jest za krótki na kopię zapasową bramki.');
      return m;
    }
    for (let i = 0; i < 8; i++) {
      if (bytes[i] !== MAGIC[i]) {
        m.errors.push('To nie jest plik kopii zapasowej bramki (zły nagłówek).');
        return m;
      }
    }
    m.header = bytes.slice(0, HEADER);
    m.format = u32(bytes, 8);
    m.version = cstr(bytes.subarray(12, 12 + VERSION_LEN));
    if (m.format !== 1) {
      m.errors.push(`Nieznana wersja formatu pliku (${m.format}); ten edytor zna tylko format 1.`);
      return m;
    }
    if (bytes.length > FILE_MAX) m.errors.push(`Plik ma ${bytes.length} B, a bramka przyjmuje najwyżej ${FILE_MAX} B.`);
    const end = bytes.length - SHA;
    m.shaOk = same(await sha256(bytes.subarray(0, end)), bytes.subarray(end));
    m.shaKnown = true;
    if (!m.shaOk) m.errors.push('Suma kontrolna SHA-256 się nie zgadza: plik jest uszkodzony albo był zmieniany. Bramka go nie przyjmie.');
    const w = walk(bytes, end, (ns, key, type, start, len) => {
      const value = bytes.slice(start, start + len);
      m.entries.push({ nsBytes: ns.slice(), keyBytes: key.slice(), ns: dec.decode(ns), key: dec.decode(key), type, value, orig: value, removed: false, added: false });
    });
    if (w.error) m.errors.push(`Błędna struktura pliku: ${w.error}. Pokazane są tylko wpisy przed błędem.`);
    else if (w.count === 0) m.errors.push('Plik nie zawiera żadnych wpisów.');
    m.structOk = !w.error && w.count > 0;
    return m;
  }

  // Treść pliku bez sumy: nagłówek bez zmian, wpisy w kolejności z pliku (nowe na końcu), znacznik końca.
  function serialize(m) {
    const parts = [m.header];
    let size = HEADER + 1;
    for (const e of m.entries) {
      if (e.removed) continue;
      const head = new Uint8Array(1 + e.nsBytes.length + 1 + e.keyBytes.length + 1 + 4);
      let o = 0;
      head[o++] = e.nsBytes.length;
      head.set(e.nsBytes, o); o += e.nsBytes.length;
      head[o++] = e.keyBytes.length;
      head.set(e.keyBytes, o); o += e.keyBytes.length;
      head[o++] = e.type;
      head[o++] = e.value.length & 255; head[o++] = (e.value.length >> 8) & 255; head[o++] = (e.value.length >> 16) & 255; head[o++] = (e.value.length >>> 24) & 255;
      parts.push(head, e.value);
      size += head.length + e.value.length;
    }
    parts.push(new Uint8Array([0]));
    const out = new Uint8Array(size);
    let o = 0;
    for (const p of parts) { out.set(p, o); o += p.length; }
    return out;
  }

  // Gotowy plik z nową sumą. Rzuca Error z opisem, gdy pliku nie da się bezpiecznie zapisać.
  async function build(m) {
    const why = savable(m);
    if (why) throw new Error(why);
    for (const e of m.entries) {
      if (e.removed || e.value === e.orig) continue;
      if (e.type === T.STR && e.value.includes(0)) throw new Error(`Napis ${e.ns}/${e.key} zawiera bajt 0.`);
      if (e.value.length > VALUE_MAX) throw new Error(`Wpis ${e.ns}/${e.key} jest za duży.`);
    }
    const body = serialize(m);
    const out = new Uint8Array(body.length + SHA);
    out.set(body, 0);
    out.set(await sha256(body), body.length);
    const v = await verify(out);
    if (!v.ok) throw new Error(`Złożony plik nie przeszedł sprawdzenia (${v.error}).`);
    return out;
  }

  function savable(m) {
    if (!m.header || m.format !== 1) return 'To nie jest plik kopii w znanym formacie.';
    if (!m.structOk) return 'Plik ma błędną strukturę: zapis jest wyłączony.';
    if (!m.shaOk) return 'Suma kontrolna oryginału się nie zgadza: zapis jest wyłączony (nowa suma ukryłaby uszkodzenie).';
    if (m.bytes.length > FILE_MAX) return 'Plik jest większy, niż przyjmuje bramka.';
    return null;
  }

  // ---- wersje ----------------------------------------------------------------------------------------------------------------
  // Jak parse_version w m2s_web.cpp: X.Y.Z z opcjonalnym "v", potem koniec albo "-". Inne napisy (budowa rozwojowa) = null.
  function parseVersion(s) {
    const r = /^v?(\d+)\.(\d+)\.(\d+)(?:$|-)/.exec(s || '');
    return r ? [Number(r[1]), Number(r[2]), Number(r[3])] : null;
  }
  function versionNewer(a, b) {
    const x = parseVersion(a), y = parseVersion(b);
    if (!x) return false;
    if (!y) return true;
    for (let i = 0; i < 3; i++) if (x[i] !== y[i]) return x[i] > y[i];
    return false;
  }
  const tooNew = (m) => versionNewer(m.version, KNOWN_FIRMWARE);

  // ---- dostęp do wpisów ------------------------------------------------------------------------------------------------------
  const find = (m, ns, key) => m.entries.find((e) => !e.removed && e.ns === ns && e.key === key) || null;
  function setValue(m, ns, key, type, value) {
    let e = find(m, ns, key);
    if (!e) {
      // Klucz skasowany wcześniej w tej sesji wraca na swoje miejsce; nowy trafia na koniec listy.
      e = m.entries.find((x) => x.removed && x.ns === ns && x.key === key);
      if (e) e.removed = false;
    }
    if (!e) {
      e = { nsBytes: enc.encode(ns), keyBytes: enc.encode(key), ns, key, type, value, orig: null, removed: false, added: true };
      m.entries.push(e);
      return;
    }
    e.type = e.orig ? e.type : type;
    e.value = e.orig && same(value, e.orig) ? e.orig : value;
  }
  function removeKey(m, ns, key) {
    const i = m.entries.findIndex((e) => !e.removed && e.ns === ns && e.key === key);
    if (i < 0) return;
    if (m.entries[i].added) m.entries.splice(i, 1);
    else m.entries[i].removed = true;
  }
  function changes(m) {
    const out = [];
    for (const e of m.entries) {
      if (e.added && !e.removed) out.push({ what: 'dodany', ns: e.ns, key: e.key });
      else if (e.removed && !e.added) out.push({ what: 'usunięty', ns: e.ns, key: e.key });
      else if (!e.added && e.value !== e.orig && !same(e.value, e.orig)) out.push({ what: 'zmieniony', ns: e.ns, key: e.key });
    }
    return out;
  }

  // Blob z rekordami stałej długości: { state: 'ok' | 'absent' | 'bad', count, msg, recs: [Uint8Array] }.
  function records(m, key) {
    const r = REC[key];
    const e = find(m, 'm2s', key);
    if (!e) return { state: 'absent', count: 0, recs: [], msg: '' };
    const n = e.value.length / r.size;
    if (e.type !== T.BLOB || !Number.isInteger(n) || n > r.max || (r.exact && n !== 1)) {
      return { state: 'bad', count: 0, recs: [], msg: `Wpis m2s/${key} (${r.what}) ma ${e.value.length} B, co nie pasuje do znanego układu (${r.size} B na rekord${r.exact ? '' : `, najwyżej ${r.max}`}). Ta sekcja jest tylko w widoku surowym.` };
    }
    const recs = [];
    for (let i = 0; i < n; i++) recs.push(e.value.subarray(i * r.size, (i + 1) * r.size));
    return { state: 'ok', count: n, recs, msg: '' };
  }
  // Kopia bloba do zmiany jednego rekordu; po zmianie wstawiana przez setValue.
  function blobCopy(m, key) { return find(m, 'm2s', key).value.slice(); }

  function str(m, ns, key) {
    const e = find(m, ns, key);
    return e && e.type === T.STR ? dec.decode(e.value) : null;
  }

  // ---- odczyt sekcji ---------------------------------------------------------------------------------------------------------
  function channels(m) {
    const r = records(m, 'devs');
    const list = r.recs.map((b, i) => ({
      index: i, node: u64(b, 0), endpoint: u16(b, 8), kind: b[10], flags: b[11], extra: u32(b, 12),
      detached: (b[11] & 1) !== 0, retired: (b[11] & 3) === 3, name: str(m, 'm2s', 'cn' + i) || '',
    }));
    return { state: r.state, msg: r.msg, list };
  }
  function devinfo(m) {
    const r = records(m, 'devinfo');
    const map = new Map();
    for (const b of r.recs) {
      const node = u64(b, 0);
      if (node) map.set(node, { vendor: cstr(b.subarray(16, 40)), product: cstr(b.subarray(40, 72)), software: cstr(b.subarray(72, 96)) });
    }
    return map;
  }
  function groups(m) {
    const r = records(m, 'groups');
    const list = r.recs.map((b, g) => {
      const count = Math.min(b[1], 8), members = [];
      for (let k = 0; k < count; k++) members.push({ node: u64(b, 8 + k * 16), endpoint: u16(b, 16 + k * 16) });
      return { index: g, kind: b[0], members };
    });
    return { state: r.state, msg: r.msg, list };
  }
  function gestureCount(type) { return type === 1 ? 6 : type === 2 ? 15 : 0; }
  function gestureName(type, g) {
    const press = ['krótko', 'podwójnie', 'przytrzymanie'];
    const wheel = ['obrót w prawo', 'obrót w lewo', 'wciśnięcie', 'wciśnięcie podwójnie', 'przytrzymanie'];
    if (type === 1 && g >= 0 && g < 6) return `${g < 3 ? 'I' : 'O'} ${press[g % 3]}`;
    if (type === 2 && g >= 0 && g < 15) return `Kanał ${Math.floor(g / 5) + 1}: ${wheel[g % 5]}`;
    return '-';
  }
  function remotes(m) {
    const r = records(m, 'remotes');
    const list = r.recs.map((b, i) => {
      const rules = [];
      for (let g = 0; g < 15; g++) rules.push({ channel: i8(b[20 + g * 2]), action: b[21 + g * 2] });
      return { index: i, node: u64(b, 0), type: b[8], epCount: b[9], rules, name: cstr(b.subarray(50, 116)) };
    });
    return { state: r.state, msg: r.msg, list };
  }
  // Okna godzinowe (od 0.1.32): reguła wskazuje rekord bloba rwin (reguły czujników) albo lwin (progowe) numerem + 1 w bajcie 7
  // (SensorRule::window) albo 13 (LevelRule::window); 0 = bez okna. Rekord RuleWindow (m2s_window.h, 8 B): od (u16, minuta doby),
  // do (u16), dni (bit 0 = poniedziałek ... bit 6 = niedziela), 3 B zapasu. Usuwanie i przestawianie reguł przenosi numer razem
  // z regułą, więc okien nie trzeba ruszać; rekord bez reguły jest wolny (firmware zeruje go przy następnym zapisie reguł).
  // Wynik: null (bez okna) albo { from, to, days, valid }; valid = false: brak rekordu albo zły rekord (firmware nie wykona reguły).
  function windowOf(m, key, ref) {
    if (!ref) return null;
    const r = records(m, key);
    const b = r.state === 'ok' ? r.recs[ref - 1] : null;
    if (!b) return { from: 0, to: 0, days: 0, valid: false };
    const w = { from: u16(b, 0), to: u16(b, 2), days: b[4] };
    w.valid = w.from < 1440 && w.to < 1440 && w.days !== 0 && (w.days & 0x80) === 0;
    return w;
  }
  function sensorRules(m) {
    const r = records(m, 'rules');
    const list = r.recs.map((b, i) => ({
      index: i, src: b[0], event: b[1], dst: i8(b[2]), action: b[3], enabled: (b[4] & 1) !== 0, cond: b[5], condState: b[6], window: windowOf(m, 'rwin', b[7]),
    }));
    return { state: r.state, msg: r.msg, list };
  }
  function levelRules(m) {
    const r = records(m, 'lrules');
    const list = r.recs.map((b, i) => ({
      index: i, src: b[0], what: b[1], dir: b[2], minutes: b[3], level: i32(b, 4), dst: i8(b[8]), action: b[9], enabled: (b[10] & 1) !== 0, cond: b[11], condState: b[12],
      window: windowOf(m, 'lwin', b[13]),
    }));
    return { state: r.state, msg: r.msg, list };
  }
  function notifyRules(m) {
    const r = records(m, 'pushr');
    const list = r.recs.map((b, i) => ({
      index: i, type: b[0], src: b[1], event: b[2], what: b[3], level: i32(b, 4), node: u64(b, 8), priority: i8(b[16]), enabled: (b[17] & 1) !== 0,
      minutes: b[18], text: cstr(b.subarray(20, 88)),
    }));
    return { state: r.state, msg: r.msg, list };
  }
  function notifyConfig(m) {
    const r = records(m, 'push');
    if (r.state !== 'ok') return { state: r.state, msg: r.msg };
    const b = r.recs[0];
    return {
      state: 'ok', msg: '', token: cstr(b.subarray(0, 36)), user: cstr(b.subarray(36, 72)), device: cstr(b.subarray(72, 100)),
      enabled: b[100] !== 0, events: b[101], offlineMin: b[102], batteryPct: b[103],
    };
  }
  function intOf(m, ns, key) {
    const e = find(m, ns, key);
    return e && intSize(e.type) ? intValue(e.type, e.value) : null;
  }
  function info(m) {
    return {
      version: m.version, tooNew: tooNew(m), channels: channels(m), devinfo: devinfo(m), groups: groups(m), remotes: remotes(m),
      sensorRules: sensorRules(m), levelRules: levelRules(m), notifyRules: notifyRules(m), notifyConfig: notifyConfig(m),
      wifi: { ssid: str(m, 'supla', 'wifissid'), password: str(m, 'supla', 'wifipasswd') },
      supla: { server: str(m, 'supla', 'suplaserver'), email: str(m, 'supla', 'email'), guid: find(m, 'supla', 'guid'), authkey: find(m, 'supla', 'authkey') },
      statsEnabled: intOf(m, 'm2s', 'stat_en'), updateReported: (() => { const e = find(m, 'm2s', 'pushv'); return e ? cstr(e.value) : null; })(),
      panelPassword: !!(find(m, 'm2s', 'pwsalt') && find(m, 'm2s', 'pwhash')), antenna: intOf(m, 'm2s', 'rant'), lastNode: intOf(m, 'm2s', 'lastnode'),
    };
  }

  // ---- opisy jak w panelu ----------------------------------------------------------------------------------------------------
  const kindName = (k) => KINDS[k] || `nieznany rodzaj (${k})`;
  const actionName = (a) => ACTIONS[a] || `nieznana akcja (${a})`;
  function chanLabel(ch, i) {
    const c = ch.list[i];
    if (!c) return `Kanał ${i} (brak)`;
    return c.name || `Kanał ${i} (${kindName(c.kind)})`;
  }
  function eventName(kind, ev) {
    const on = ev === 1;
    if (ev !== 1 && ev !== 2) return '-';
    if (kind === K.LEAK) return on ? 'wykryto wodę' : 'woda ustąpiła';
    if (kind === K.MOTION) return on ? 'wykryto ruch' : 'ruch ustał';
    if (kind === K.CONTACT) return on ? 'zamknięto' : 'otwarto';
    if (isVirtual(kind)) return on ? 'włączono' : 'wyłączono';
    return '-';
  }
  function stateName(kind, s) {
    if (kind === K.LEAK) return s ? 'woda wykryta' : 'bez wody';
    if (kind === K.MOTION) return s ? 'ruch' : 'brak ruchu';
    if (kind === K.CONTACT) return s ? 'zamknięte' : 'otwarte';
    if (kind === K.VIRTUAL || kind === K.VDIMMER) return s ? 'włączony' : 'wyłączony';
    if (kind === K.VLIGHT || kind === K.VRGB) return s ? 'włączona' : 'wyłączona';
    return '-';
  }
  function measureFormat(v, what) {
    const u = MEASURES[what] ? MEASURES[what].unit : '';
    const a = Math.abs(v), sign = v < 0 ? '-' : '';
    if (what === 3 || what === 2) return `${Math.trunc((v + (v >= 0 ? 50 : -50)) / 100)} ${u}`;
    if (what === 0x13) return `${sign}${Math.trunc(a / 100)},${String(a % 100).padStart(2, '0')} ${u}`;
    return `${sign}${Math.trunc(a / 100)},${Math.trunc((a % 100) / 10)} ${u}`;
  }
  // Jak window_format w m2s_window.h: „22:00-6:00, pn-pt”, „cała doba, sb, nd”.
  function windowText(w) {
    if (!w) return '';
    if (!w.valid) return 'okno godzinowe uszkodzone (reguła nie zadziała)';
    const hm = (v) => `${Math.trunc(v / 60)}:${String(v % 60).padStart(2, '0')}`;
    const names = ['pn', 'wt', 'śr', 'cz', 'pt', 'sb', 'nd'];
    let t = `${hm(w.from)}-${hm(w.to)}`;
    if (w.from === w.to) t = w.from === 0 ? 'cała doba' : `24 godziny od ${hm(w.from)}`;
    if (w.days === 0x7f) return `${t}, codziennie`;
    for (let d = 0; d < 7; d++) {
      if (!(w.days & (1 << d))) continue;
      let e = d;
      while (e + 1 < 7 && (w.days & (1 << (e + 1)))) e++;
      if (e - d >= 2) t += `, ${names[d]}-${names[e]}`;
      else for (let k = d; k <= e; k++) t += `, ${names[k]}`;
      d = e;
    }
    return t;
  }
  function levelDescribe(what, dir, level, minutes) {
    const name = MEASURES[what] ? MEASURES[what].name : '-';
    return `${name} ${dir === LEVEL_ABOVE ? 'powyżej' : 'poniżej'} ${measureFormat(level, what)}${minutes > 0 ? ` przez ${minutes} min` : ''}`;
  }
  // Próg w setnych do pola edycji: bez zbędnych zer, z przecinkiem.
  function centiText(v) {
    const a = Math.abs(v), frac = a % 100;
    return `${v < 0 ? '-' : ''}${Math.trunc(a / 100)}${frac ? ',' + String(frac).padStart(2, '0').replace(/0$/, '') : ''}`;
  }
  // Jak measure_parse: przecinek albo kropka, -1e6..1e6, zaokrąglenie do setnych.
  function parseCenti(text) {
    const t = String(text).replace(/,/g, '.');
    if (t.length > 23 || !/^\s*[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?\s*$/.test(t)) return null;
    const v = Number(t);
    if (!Number.isFinite(v) || v < -1e6 || v > 1e6) return null;
    return Math.trunc(v * 100 + (v >= 0 ? 0.5 : -0.5));
  }
  function levelValid(what, dir, level, minutes) {
    if ((dir !== LEVEL_ABOVE && dir !== LEVEL_BELOW) || !Number.isInteger(minutes) || minutes < 0 || minutes > LEVEL_MAX_MINUTES) return false;
    const r = MEASURES[what];
    return !!r && level >= r.min && level <= r.max;
  }

  // ---- edycja ----------------------------------------------------------------------------------------------------------------
  // Każda funkcja zwraca null (zmieniono) albo komunikat błędu (nic nie zmieniono).
  function editable(m, section) {
    if (!m.structOk || !m.shaOk) return 'Plik jest uszkodzony: edycja wyłączona.';
    if (tooNew(m)) return `Kopia pochodzi z firmware ${m.version}, nowszego niż znane edytorowi (${KNOWN_FIRMWARE}).`;
    if (section && REC[section] && records(m, section).state === 'bad') return records(m, section).msg;
    return null;
  }

  // clean_name z m2s_supla.cpp: bez znaków sterujących (zamiana na spację) i skrajnych spacji, skrócenie na granicy znaku UTF-8.
  function cleanName(text, size) {
    const src = enc.encode(text);
    let s = 0;
    while (s < src.length && src[s] === 0x20) s++;
    const rest = src.subarray(s);
    let n = Math.min(rest.length, size - 1);
    const out = new Uint8Array(n);
    for (let i = 0; i < n; i++) out[i] = rest[i] < 0x20 || rest[i] === 0x7f ? 0x20 : rest[i];
    const cut = rest.length > n;
    if (cut) {
      let lead = n;
      while (lead > 0 && (out[lead - 1] & 0xc0) === 0x80) lead--;
      if (lead > 0) {
        const c = out[lead - 1], need = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        if (n - (lead - 1) < need) n = lead - 1;
      }
    }
    while (n > 0 && out[n - 1] === 0x20) n--;
    return { bytes: out.slice(0, n), cut };
  }
  function checkName(text, lim, what) {
    if (text.length > lim.chars) return `${what}: najwyżej ${lim.chars} znaków.`;
    const c = cleanName(text, lim.bytes + 1);
    if (c.cut) return `${what}: za długa (najwyżej ${lim.bytes} bajtów UTF-8; polskie litery zajmują po 2).`;
    return c.bytes;
  }

  function setChannelName(m, index, text) {
    const why = editable(m, 'devs');
    if (why) return why;
    const ch = channels(m);
    if (ch.state !== 'ok' || index < 0 || index >= ch.list.length) return 'Nie ma takiego kanału.';
    const b = checkName(text, LIMITS.channelName, 'Nazwa kanału');
    if (typeof b === 'string') return b;
    // Pusta nazwa: firmware kasuje klucz (nvs_erase_key).
    if (b.length === 0) removeKey(m, 'm2s', 'cn' + index);
    else setValue(m, 'm2s', 'cn' + index, T.STR, b);
    return null;
  }
  function setRemoteName(m, index, text) {
    const why = editable(m, 'remotes');
    if (why) return why;
    const r = records(m, 'remotes');
    if (r.state !== 'ok' || index < 0 || index >= r.count) return 'Nie ma takiego pilota.';
    const b = checkName(text, LIMITS.remoteName, 'Nazwa pilota');
    if (typeof b === 'string') return b;
    const v = blobCopy(m, 'remotes'), o = index * REC.remotes.size + 50;
    v.fill(0, o, o + 66);
    v.set(b, o);
    setValue(m, 'm2s', 'remotes', T.BLOB, v);
    return null;
  }
  // Reguły: key = 'rules' (czujników), 'lrules' (progowe), 'pushr' (powiadomienia). Bit włączenia: bajt flag rekordu, bit 0.
  const FLAGS_AT = { rules: 4, lrules: 10, pushr: 17 };
  function setRuleEnabled(m, key, index, on) {
    const why = editable(m, key);
    if (why) return why;
    const r = records(m, key);
    if (r.state !== 'ok' || index < 0 || index >= r.count) return 'Nie ma takiej reguły.';
    const v = blobCopy(m, key), o = index * REC[key].size + FLAGS_AT[key];
    v[o] = on ? v[o] | 1 : v[o] & 0xfe;
    setValue(m, 'm2s', key, T.BLOB, v);
    return null;
  }
  function deleteRule(m, key, index) {
    const why = editable(m, key);
    if (why) return why;
    const r = records(m, key);
    if (r.state !== 'ok' || index < 0 || index >= r.count) return 'Nie ma takiej reguły.';
    const s = REC[key].size, old = find(m, 'm2s', key).value;
    const v = new Uint8Array(old.length - s);
    v.set(old.subarray(0, index * s), 0);
    v.set(old.subarray((index + 1) * s), index * s);
    // Ostatnia reguła: firmware kasuje klucz zamiast zapisywać pusty blob.
    if (v.length === 0) removeKey(m, 'm2s', key);
    else setValue(m, 'm2s', key, T.BLOB, v);
    return null;
  }
  // Próg i czas trwania reguły progowej ('lrules') albo progowej reguły powiadomienia ('pushr', typ 3).
  function setLevel(m, key, index, levelText, minutesText) {
    const why = editable(m, key);
    if (why) return why;
    const list = key === 'lrules' ? levelRules(m).list : notifyRules(m).list;
    const rule = list[index];
    if (!rule || (key === 'pushr' && rule.type !== 3)) return 'Nie ma takiej reguły progowej.';
    const level = parseCenti(levelText);
    if (level === null) return 'Próg: to nie jest liczba (przecinek albo kropka, najwyżej ±1 000 000).';
    const minutes = /^\s*\d{1,3}\s*$/.test(String(minutesText)) ? Number(minutesText) : -1;
    const what = rule.what, dir = key === 'lrules' ? rule.dir : rule.event;
    if (!levelValid(what, dir, level, minutes)) {
      const r = MEASURES[what];
      if (minutes < 0 || minutes > LEVEL_MAX_MINUTES) return `Czas trwania: od 0 do ${LEVEL_MAX_MINUTES} minut.`;
      return r ? `Próg poza zakresem dla pomiaru „${r.name}”: od ${centiText(r.min)} do ${centiText(r.max)} ${r.unit}.` : 'Nieznany rodzaj pomiaru.';
    }
    // Duplikat jak przy dodawaniu reguły w firmware.
    for (const o of list) {
      if (o.index === index) continue;
      if (key === 'lrules' && o.src === rule.src && o.what === what && o.dir === dir && o.minutes === minutes && o.level === level && o.dst === rule.dst &&
          o.action === rule.action && o.cond === rule.cond && o.condState === rule.condState) return 'Taka reguła już jest.';
      if (key === 'pushr' && o.type === rule.type && o.src === rule.src && o.event === rule.event && o.what === what && o.level === level &&
          o.minutes === minutes && o.node === rule.node) return 'Taka reguła już jest.';
    }
    const v = blobCopy(m, key), o = index * REC[key].size;
    putI32(v, o + 4, level);
    v[o + (key === 'lrules' ? 3 : 18)] = minutes;
    setValue(m, 'm2s', key, T.BLOB, v);
    return null;
  }
  function setNotifyPriority(m, index, p) {
    const why = editable(m, 'pushr');
    if (why) return why;
    const r = records(m, 'pushr');
    p = Number(p);
    if (r.state !== 'ok' || index < 0 || index >= r.count) return 'Nie ma takiej reguły.';
    if (!Number.isInteger(p) || p < -1 || p > 2) return 'Priorytet: od -1 do 2.';
    const v = blobCopy(m, 'pushr');
    v[index * REC.pushr.size + 16] = p & 255;
    setValue(m, 'm2s', 'pushr', T.BLOB, v);
    return null;
  }
  function setNotifyText(m, index, text) {
    const why = editable(m, 'pushr');
    if (why) return why;
    const r = records(m, 'pushr');
    if (r.state !== 'ok' || index < 0 || index >= r.count) return 'Nie ma takiej reguły.';
    const b = checkName(text, LIMITS.notifyText, 'Tekst powiadomienia');
    if (typeof b === 'string') return b;
    const v = blobCopy(m, 'pushr'), o = index * REC.pushr.size + 20;
    v.fill(0, o, o + 68);
    v.set(b, o);
    setValue(m, 'm2s', 'pushr', T.BLOB, v);
    return null;
  }
  // Jak notify_set_options: offline 1-240 min, bateria 1-90 %.
  function setNotifyOptions(m, opt) {
    const why = editable(m, 'push');
    if (why) return why;
    if (records(m, 'push').state !== 'ok') return 'W kopii nie ma ustawień powiadomień (bramka używa domyślnych); zmień je w panelu.';
    const om = Number(opt.offlineMin), bp = Number(opt.batteryPct), ev = Number(opt.events);
    if (!Number.isInteger(om) || om < 1 || om > 240) return 'Czas niedostępności: od 1 do 240 minut.';
    if (!Number.isInteger(bp) || bp < 1 || bp > 90) return 'Próg baterii: od 1 do 90 %.';
    if (!Number.isInteger(ev) || ev < 0 || ev > 255) return 'Złe zdarzenia bramki.';
    const v = blobCopy(m, 'push');
    v[100] = opt.enabled ? 1 : 0;
    v[101] = ev;
    v[102] = om;
    v[103] = bp;
    setValue(m, 'm2s', 'push', T.BLOB, v);
    return null;
  }
  // Ustawienia supla-device (przestrzeń "supla"): SSID, hasło Wi-Fi, serwer i e-mail SUPLA.
  function setSuplaString(m, key, text) {
    const why = editable(m, null);
    if (why) return why;
    const lim = LIMITS[key];
    if (!lim) return 'Nieznane pole.';
    const b = enc.encode(text);
    const label = { wifissid: 'Nazwa sieci Wi-Fi', wifipasswd: 'Hasło Wi-Fi', suplaserver: 'Serwer SUPLA', email: 'E-mail SUPLA' }[key];
    if (b.length < lim.min) return `${label}: pole nie może być puste.`;
    if (b.length > lim.bytes) return `${label}: najwyżej ${lim.bytes} bajtów.`;
    if (b.includes(0) || /[\u0000-\u001f\u007f]/.test(text)) return `${label}: niedozwolone znaki sterujące.`;
    if ((key === 'suplaserver' || key === 'email') && /\s/.test(text)) return `${label}: bez spacji.`;
    if (key === 'email' && !/^[^@]+@[^@]+$/.test(text)) return 'E-mail SUPLA: to nie wygląda na adres e-mail.';
    setValue(m, 'supla', key, T.STR, b);
    return null;
  }
  // Licznik bramek: m2s/stat_en (u8, 0 = wyłączony; brak klucza = włączony).
  function setStatsEnabled(m, on) {
    const why = editable(m, null);
    if (why) return why;
    const e = find(m, 'm2s', 'stat_en');
    if (e && e.type !== T.U8) return 'Wpis m2s/stat_en ma nieznany typ.';
    if (on && e && e.added) removeKey(m, 'm2s', 'stat_en');
    else if (on && !e) return null;
    else setValue(m, 'm2s', 'stat_en', T.U8, new Uint8Array([on ? 1 : 0]));
    return null;
  }

  // ---- kanały: odłączanie, usuwanie, nowa tożsamość SUPLA -------------------------------------------------------------------
  // Odłączanie robi dokładnie to, co firmware (m2s_supla.cpp): node_detach dla urządzenia (wszystkie kanały węzła wolne, węzeł usunięty
  // z grup, usunięte żarówki na liście „loose”) i virtual_remove dla kanału wirtualnego (kanał wolny, reguły, akcje pilotów i reguły
  // powiadomień z tym kanałem usunięte, nazwa skasowana; jak w zadaniu SUPLA także stan vstate i vl<nr>). Numery kanałów zostają.
  // Usuwanie kanałów firmware nie ma (kanałów SUPLA nie wolno usuwać przy tej samej tożsamości): edytor usuwa wpisy rejestru,
  // przenumerowuje wszystko, co odwołuje się do numerów kanałów, i nadaje nową tożsamość SUPLA (GUID, AuthKey), więc bramka rejestruje
  // się jako nowe urządzenie. Odwołania do numerów kanałów w NVS (pełna lista, sprawdzona na kodzie firmware):
  //  m2s: kolejność rekordów devs; klucze cn<nr> (nazwa), vl<nr> (stan światła wirtualnego), rc<nr> (pozycja rolety na przekaźnikach);
  //       vstate (bit = kanał); remotes (RemoteRule.channel); rules i lrules (src, dst, cond = kanał + 1); pushr (src dla typu 1 i 3);
  //       endpoint wpisów grup = numer grupy (rekordy groups); endpoint kanałów wirtualnych = numer kolejny w rodzaju.
  //  supla (supla-device): <nr>_<znacznik> i corr_<nr>_<pod> (ustawienia kanału z SUPLA Cloud).
  // Bez numerów kanałów (zostają): sstate (węzeł/endpoint/rodzaj), devinfo, devota, devdac, naddr, mapext, loose, spare, otaprov, lastnode, push,
  //       rwin i lwin (okna godzinowe; reguła wskazuje okno numerem rekordu, który przechodzi razem z regułą).
  const LOOSE_MAX = 16, SPARE_MAX = 8;
  const SUPLA_CHANNEL_KEY = /^(?:(\d+)_.+|corr_(\d+)_\d+)$/;

  function putU16(b, o, v) { b[o] = v & 255; b[o + 1] = (v >> 8) & 255; }
  function putU64(b, o, v) { for (let i = 0; i < 8; i++) b[o + i] = Number((v >> BigInt(8 * i)) & 255n); }
  // Kopie rekordów bloba do zmiany (puste, gdy klucza nie ma).
  const recCopies = (m, key) => records(m, key).recs.map((r) => r.slice());
  function writeRecs(m, key, recs, eraseEmpty) {
    const size = REC[key].size, v = new Uint8Array(recs.length * size);
    recs.forEach((r, i) => v.set(r, i * size));
    if (!recs.length && eraseEmpty) removeKey(m, 'm2s', key);
    else setValue(m, 'm2s', key, T.BLOB, v);
  }
  // Zapis wpisu z wymuszonym typem (klucz skasowany wcześniej w tej sesji wraca na swoje miejsce z nowym typem i wartością).
  function putEntry(m, ns, key, type, value) {
    setValue(m, ns, key, type, value);
    find(m, ns, key).type = type;
  }

  // Stan rejestru do operacji na kanałach: rekordy jako kopie bajtów i pola odczytane z nich.
  function chanWork(m) {
    const devs = recCopies(m, 'devs').map((b) => ({ b, node: u64(b, 0), endpoint: u16(b, 8), kind: b[10], detached: (b[11] & 1) !== 0, retired: (b[11] & 3) === 3 }));
    const groups = recCopies(m, 'groups');
    const remotes = recCopies(m, 'remotes');
    return { devs, groups, remotes, remoteNodes: remotes.map((b) => u64(b, 0)) };
  }
  function groupMembers(b) {
    const out = [];
    for (let k = 0; k < Math.min(b[1], 8); k++) out.push({ node: u64(b, 8 + k * 16), endpoint: u16(b, 16 + k * 16) });
    return out;
  }
  // node_in_use i bulb_in_use z firmware (na stanie po zmianie).
  function nodeInUse(w, node) {
    if (node === 0n) return false;
    if (w.devs.some((e) => !isGroupKind(e.kind) && e.node === node && !e.detached)) return true;
    if (w.groups.some((g) => groupMembers(g).some((x) => x.node === node))) return true;
    return w.remoteNodes.includes(node);
  }
  function bulbInUse(w, node, ep) {
    if (w.devs.some((e) => (e.kind === K.LIGHT || e.kind === K.RGB_LIGHT) && e.node === node && e.endpoint === ep && !e.detached)) return true;
    return w.groups.some((g) => groupMembers(g).some((x) => x.node === node && x.endpoint === ep));
  }
  // loose_add i spare_add z firmware: lista bez pozycji już w użyciu, bez duplikatu, przy komplecie wypada najstarsza.
  function looseAdd(m, w, list, node, ep, kind) {
    let cur = list.cur;
    if (!cur) cur = list.cur = records(m, 'loose').recs.filter((b) => u64(b, 0) !== 0n && !bulbInUse(w, u64(b, 0), u16(b, 8))).map((b) => b.slice());
    if (cur.some((b) => u64(b, 0) === node && u16(b, 8) === ep)) return;
    if (cur.length === LOOSE_MAX) cur.shift();
    const b = new Uint8Array(16);
    putU64(b, 0, node); putU16(b, 8, ep); b[10] = kind;
    cur.push(b);
  }
  function spareAdd(m, w, list, node) {
    let cur = list.cur;
    if (!cur) cur = list.cur = records(m, 'spare').recs.map((b) => u64(b, 0)).filter((n) => n !== 0n && !nodeInUse(w, n));
    if (cur.includes(node)) return;
    if (cur.length === SPARE_MAX) cur.shift();
    cur.push(node);
  }
  function writeSpare(m, nodes) {
    const v = new Uint8Array(nodes.length * 8);
    nodes.forEach((n, i) => putU64(v, i * 8, n));
    setValue(m, 'm2s', 'spare', T.BLOB, v);
  }

  // Opisy reguł do podglądu skutków (to samo, co pokazuje edytor w sekcjach reguł).
  function ruleText(m, key, x) {
    const ch = channels(m);
    if (key === 'rules') {
      const s = ch.list[x.src];
      return `reguła czujnika ${x.index + 1}: ${chanLabel(ch, x.src)}: ${eventName(s ? s.kind : 0, x.event)} → ${chanLabel(ch, x.dst)}: ${actionName(x.action)}${x.window ? ` (${windowText(x.window)})` : ''}`;
    }
    if (key === 'lrules') {
      return `reguła progowa ${x.index + 1}: ${chanLabel(ch, x.src)}: ${levelDescribe(x.what, x.dir, x.level, x.minutes)} → ${chanLabel(ch, x.dst)}: ${actionName(x.action)}${x.window ? ` (${windowText(x.window)})` : ''}`;
    }
    if (x.type === 3) return `reguła powiadomienia ${x.index + 1}: ${chanLabel(ch, x.src)}: ${levelDescribe(x.what, x.event, x.level, x.minutes)}`;
    const s = ch.list[x.src];
    return `reguła powiadomienia ${x.index + 1}: ${chanLabel(ch, x.src)}: ${eventName(s ? s.kind : 0, x.event)}`;
  }
  function remoteName(m, r) { return r.name || `Pilot ${r.index + 1}`; }

  // Sekcje, których dotyka operacja na kanałach, muszą mieć znany układ.
  function chanEditable(m) {
    for (const key of ['devs', 'groups', 'remotes', 'rules', 'lrules', 'pushr', 'loose', 'spare']) {
      const why = editable(m, key);
      if (why) return why;
    }
    return channels(m).state === 'ok' ? null : 'W pliku nie ma rejestru kanałów.';
  }

  // Odłączenie: plan (bez zmian w pliku) albo wykonanie. Zwraca { error } albo { channels, groups, rules, remoteActions, notify }.
  function detachPlan(m, index) { return detach(m, index, true); }
  function detachChannel(m, index) {
    const r = detach(m, index, false);
    return r.error || null;
  }
  function detach(m, index, dry) {
    const why = chanEditable(m);
    if (why) return { error: why };
    const w = chanWork(m), e = w.devs[index];
    if (!e) return { error: 'Nie ma takiego kanału.' };
    if (e.detached) return { error: `Kanał ${index} jest już odłączony.` };
    const plan = { kind: isVirtual(e.kind) ? 'virtual' : 'node', node: e.node, channels: [], groups: [], rules: [], remoteActions: [], notify: [] };
    if (isVirtual(e.kind)) {
      // virtual_remove: wolny kanał dostanie kiedyś nowy kanał wirtualny, więc nic, co odnosiło się do starego, nie może na nim zostać.
      plan.channels.push(index);
      const uses = (x) => x.src === index || x.dst === index || (x.cond !== 0 && x.cond - 1 === index);
      for (const x of sensorRules(m).list) if (uses(x)) plan.rules.push({ key: 'rules', index: x.index, text: ruleText(m, 'rules', x) });
      for (const x of levelRules(m).list) if (uses(x)) plan.rules.push({ key: 'lrules', index: x.index, text: ruleText(m, 'lrules', x) });
      for (const x of notifyRules(m).list) if (x.type === 1 && x.src === index) plan.notify.push({ index: x.index, text: ruleText(m, 'pushr', x) });
      for (const r of remotes(m).list)
        r.rules.forEach((x, g) => { if (x.channel === index) plan.remoteActions.push({ remote: r.index, gesture: g, text: `${remoteName(m, r)}: ${gestureName(r.type, g)}` }); });
      if (dry) return plan;
      e.b[11] |= 1;
      writeRecs(m, 'devs', w.devs.map((x) => x.b));
      for (const key of ['rules', 'lrules']) {
        const drop = new Set(plan.rules.filter((x) => x.key === key).map((x) => x.index));
        if (drop.size) writeRecs(m, key, recCopies(m, key).filter((_, i) => !drop.has(i)), true);
      }
      if (plan.notify.length) {
        const drop = new Set(plan.notify.map((x) => x.index));
        writeRecs(m, 'pushr', recCopies(m, 'pushr').filter((_, i) => !drop.has(i)), true);
      }
      if (plan.remoteActions.length) {
        for (const a of plan.remoteActions) { w.remotes[a.remote][20 + a.gesture * 2] = 0xff; w.remotes[a.remote][21 + a.gesture * 2] = 0; }
        writeRecs(m, 'remotes', w.remotes);
      }
      removeKey(m, 'm2s', 'cn' + index);
      removeKey(m, 'm2s', 'vl' + index);
      const vs = find(m, 'm2s', 'vstate');
      if (vs && vs.type === T.U64 && (u64(vs.value, 0) >> BigInt(index)) & 1n) {
        const v = vs.value.slice();
        putU64(v, 0, u64(v, 0) & ~(1n << BigInt(index)));
        setValue(m, 'm2s', 'vstate', T.U64, v);
      }
      return plan;
    }
    if (isGroupKind(e.kind)) return { error: 'Kanału grupy świateł nie da się odłączyć (firmware też tego nie robi); można usunąć z grupy pojedyncze żarówki w panelu albo usunąć kanał.' };
    if (e.node === 0n) return { error: `Kanał ${index} nie ma urządzenia.` };
    // node_detach: wszystkie nieodłączone kanały węzła (bez kanałów grup) i jego miejsca w grupach.
    w.devs.forEach((x, i) => { if (!isGroupKind(x.kind) && x.node === e.node && !x.detached) plan.channels.push(i); });
    w.groups.forEach((g, gi) => { groupMembers(g).forEach((x, k) => { if (x.node === e.node) plan.groups.push({ group: gi, member: k, endpoint: x.endpoint, kind: g[0] }); }); });
    if (dry) return plan;
    for (const i of plan.channels) { w.devs[i].b[11] |= 1; w.devs[i].detached = true; }
    const removed = [];
    w.groups.forEach((g) => {
      for (let k = 0; k < Math.min(g[1], 8);) {
        if (u64(g, 8 + k * 16) !== e.node) { k++; continue; }
        removed.push({ endpoint: u16(g, 16 + k * 16), kind: g[0] });
        g.copyWithin(8 + k * 16, 8 + (k + 1) * 16, 8 + Math.min(g[1], 8) * 16);
        g[1]--;
        g.fill(0, 8 + g[1] * 16, 8 + (g[1] + 1) * 16);
      }
    });
    if (plan.channels.length) writeRecs(m, 'devs', w.devs.map((x) => x.b));
    if (removed.length) writeRecs(m, 'groups', w.groups);
    const loose = {};
    for (const x of removed) if (!bulbInUse(w, e.node, x.endpoint)) looseAdd(m, w, loose, e.node, x.endpoint, x.kind);
    if (loose.cur) writeRecs(m, 'loose', loose.cur);
    return plan;
  }

  // Nowa tożsamość SUPLA: losowy GUID i AuthKey (16 B, jak generateGuidAndAuthkey w firmware) oraz usunięcie ustawień kanałów
  // zapisanych przez supla-device (nowe urządzenie w SUPLA Cloud ma ustawienia domyślne i przyśle je samo).
  function randomBytes(n) {
    const c = globalThis.crypto;
    if (!c || !c.getRandomValues) throw new Error('Przeglądarka nie udostępnia crypto.getRandomValues.');
    let b;
    do b = c.getRandomValues(new Uint8Array(n)); while (b.every((x) => x === 0));
    return b;
  }
  function suplaChannelKeys(m) {
    const out = [];
    for (const e of m.entries) {
      if (e.removed || e.ns !== 'supla') continue;
      const r = SUPLA_CHANNEL_KEY.exec(e.key);
      if (r) out.push({ e, index: Number(r[1] !== undefined ? r[1] : r[2]) });
    }
    return out;
  }
  function newIdentity(m) {
    const why = editable(m, null);
    if (why) return why;
    const g = find(m, 'supla', 'guid'), a = find(m, 'supla', 'authkey');
    if (!g || !a || g.type !== T.BLOB || a.type !== T.BLOB || g.value.length !== 16 || a.value.length !== 16) return 'W pliku nie ma GUID i AuthKey SUPLA w znanym układzie (blob 16 B).';
    setValue(m, 'supla', 'guid', T.BLOB, randomBytes(16));
    setValue(m, 'supla', 'authkey', T.BLOB, randomBytes(16));
    for (const x of suplaChannelKeys(m)) removeKey(m, 'supla', x.e.key);
    forgetRegistration(m);
    return null;
  }

  // Usuwanie kanałów. opts.newGuid: nowa tożsamość SUPLA (obowiązkowa przy usuwaniu nie tylko końcowych kanałów).
  // Zwraca plan: { error } albo { deleted, map, rules, remoteActions, notify, groups, spare, loose, renamed }.
  function deletePlan(m, indices, opts) { return removeChannels(m, indices, opts || {}, true); }
  function deleteChannels(m, indices, opts) {
    const r = removeChannels(m, indices, opts || {}, false);
    return r.error || null;
  }
  function removeChannels(m, indices, opts, dry) {
    const why = chanEditable(m) || (opts.newGuid ? editable(m, null) : null);
    if (why) return { error: why };
    const w = chanWork(m), n = w.devs.length;
    const del = new Set(indices.map(Number));
    if (!del.size) return { error: 'Nie wybrano kanałów do usunięcia.' };
    for (const i of del) if (!Number.isInteger(i) || i < 0 || i >= n) return { error: 'Nie ma takiego kanału.' };
    // Nowa tożsamość = nowe urządzenie w SUPLA: kanały usunięte z SUPLA (nagrobki, bit 0x02) nie muszą już trzymać swoich numerów.
    if (opts.newGuid) w.devs.forEach((x, i) => { if (x.retired) del.add(i); });
    const trailing = [...del].every((i) => i >= n - del.size);
    if (!opts.newGuid && !trailing) return { error: 'Bez nowej tożsamości SUPLA można usunąć tylko ostatnie kanały (numery kanałów pozostałych nie mogą się zmienić).' };
    if (opts.newGuid) {
      const g = find(m, 'supla', 'guid'), a = find(m, 'supla', 'authkey');
      if (!g || !a || g.value.length !== 16 || a.value.length !== 16) return { error: 'W pliku nie ma GUID i AuthKey SUPLA w znanym układzie (blob 16 B).' };
    }
    // Nowe numery: kolejne nieusunięte kanały; -1 = usunięty. Odwołanie do numeru spoza rejestru też jest usuwane (inaczej po
    // przesunięciu mogłoby wskazać istniejący kanał).
    const map = [];
    let next = 0;
    for (let i = 0; i < n; i++) map.push(del.has(i) ? -1 : next++);
    const to = (c) => (c >= 0 && c < n ? map[c] : -1);
    const plan = { deleted: [...del].sort((a, b) => a - b), map, rules: [], remoteActions: [], notify: [], groups: [], spare: [], loose: [], renamed: [] };
    for (let i = 0; i < n; i++) if (map[i] >= 0 && map[i] !== i) plan.renamed.push({ from: i, to: map[i] });
    const gone = (c) => to(c) < 0;
    for (const x of sensorRules(m).list) if (gone(x.src) || gone(x.dst) || (x.cond !== 0 && gone(x.cond - 1))) plan.rules.push({ key: 'rules', index: x.index, text: ruleText(m, 'rules', x) });
    for (const x of levelRules(m).list) if (gone(x.src) || gone(x.dst) || (x.cond !== 0 && gone(x.cond - 1))) plan.rules.push({ key: 'lrules', index: x.index, text: ruleText(m, 'lrules', x) });
    for (const x of notifyRules(m).list) if ((x.type === 1 || x.type === 3) && gone(x.src)) plan.notify.push({ index: x.index, text: ruleText(m, 'pushr', x) });
    for (const r of remotes(m).list)
      r.rules.forEach((x, g) => { if (x.channel >= 0 && gone(x.channel)) plan.remoteActions.push({ remote: r.index, gesture: g, text: `${remoteName(m, r)}: ${gestureName(r.type, g)}` }); });
    // Grupy usuniętych kanałów grup: rekordy grup znikają, pozostałe dostają kolejne numery (endpoint wpisu kanału grupy = numer grupy).
    const delGroups = new Set();
    for (const i of del) if (isGroupKind(w.devs[i].kind) && w.devs[i].endpoint < w.groups.length) delGroups.add(w.devs[i].endpoint);
    const gmap = [];
    let gn = 0;
    for (let g = 0; g < w.groups.length; g++) gmap.push(delGroups.has(g) ? -1 : gn++);
    for (const g of [...delGroups].sort((a, b) => a - b)) plan.groups.push({ group: g, members: groupMembers(w.groups[g]).length });

    // Stan po zmianie (do node_in_use i bulb_in_use).
    const after = {
      devs: w.devs.filter((_, i) => !del.has(i)),
      groups: w.groups.filter((_, g) => !delGroups.has(g)),
      remotes: w.remotes, remoteNodes: w.remoteNodes,
    };
    // Urządzenia bez żadnego kanału (także odłączonego), poza grupami i pilotami: zostają sparowane, więc trafiają na listę
    // „sparowane bez kanału” (panel: Zaawansowane, „Dodaj kanały sparowanemu urządzeniu”). Żarówki bez kanału i grupy: lista „loose”.
    const nodes = new Set();
    for (const i of del) if (!isGroupKind(w.devs[i].kind) && w.devs[i].node !== 0n) nodes.add(w.devs[i].node);
    const bulbs = [];
    for (const i of del) {
      const e = w.devs[i];
      if ((e.kind === K.LIGHT || e.kind === K.RGB_LIGHT) && e.node !== 0n) bulbs.push({ node: e.node, endpoint: e.endpoint, kind: e.kind });
    }
    for (const g of delGroups) for (const x of groupMembers(w.groups[g])) { bulbs.push({ node: x.node, endpoint: x.endpoint, kind: w.groups[g][0] }); nodes.add(x.node); }
    for (const node of nodes) if (!after.devs.some((e) => !isGroupKind(e.kind) && e.node === node) && !nodeInUse(after, node)) plan.spare.push(node);
    for (const b of bulbs) if (!bulbInUse(after, b.node, b.endpoint) && !plan.loose.some((x) => x.node === b.node && x.endpoint === b.endpoint)) plan.loose.push(b);
    if (dry) return plan;

    // ---- wykonanie ----
    // Rejestr: bez usuniętych wpisów; grupy przenumerowane; kanały wirtualne z kolejnymi numerami w swoim rodzaju (virtual_create
    // dopisuje następny kanał z numerem = liczba kanałów tego rodzaju, a rejestr odrzuca duplikat).
    const seen = {};
    for (const e of after.devs) {
      if (isGroupKind(e.kind) && e.endpoint < gmap.length && gmap[e.endpoint] >= 0 && gmap[e.endpoint] !== e.endpoint) putU16(e.b, 8, gmap[e.endpoint]);
      if (isVirtual(e.kind)) {
        const k = seen[e.kind] || 0;
        seen[e.kind] = k + 1;
        if (e.endpoint !== k) putU16(e.b, 8, k);
      }
    }
    if (after.devs.length) writeRecs(m, 'devs', after.devs.map((x) => x.b));
    else removeKey(m, 'm2s', 'devs');
    if (delGroups.size) writeRecs(m, 'groups', after.groups, false);
    // Akcje pilotów: numer kanału przenumerowany, akcja na usuniętym kanale = „brak” (jak virtual_remove).
    let remotesChanged = false;
    w.remotes.forEach((b) => {
      for (let g = 0; g < 15; g++) {
        const c = i8(b[20 + g * 2]);
        if (c < 0) continue;
        const t = to(c);
        if (t === c) continue;
        b[20 + g * 2] = t < 0 ? 0xff : t;
        if (t < 0) b[21 + g * 2] = 0;
        remotesChanged = true;
      }
    });
    if (remotesChanged) writeRecs(m, 'remotes', w.remotes);
    // Reguły czujników i progowe: src, dst i warunek (kanał + 1).
    for (const [key, srcAt, dstAt, condAt] of [['rules', 0, 2, 5], ['lrules', 0, 8, 11]]) {
      const recs = recCopies(m, key);
      if (!recs.length) continue;
      const drop = new Set(plan.rules.filter((x) => x.key === key).map((x) => x.index));
      let changed = drop.size > 0;
      const out = [];
      recs.forEach((b, i) => {
        if (drop.has(i)) return;
        const s = to(b[srcAt]), d = to(i8(b[dstAt]));
        if (s !== b[srcAt]) { b[srcAt] = s; changed = true; }
        if (d !== i8(b[dstAt])) { b[dstAt] = d; changed = true; }
        if (b[condAt] !== 0) {
          const c = to(b[condAt] - 1) + 1;
          if (c !== b[condAt]) { b[condAt] = c; changed = true; }
        }
        out.push(b);
      });
      if (changed) writeRecs(m, key, out, true);
    }
    // Reguły powiadomień: kanał źródłowy dla czujników (typ 1) i progów (typ 3); gesty pilotów (typ 2) mają numer węzła.
    {
      const recs = recCopies(m, 'pushr');
      const drop = new Set(plan.notify.map((x) => x.index));
      let changed = drop.size > 0;
      const out = [];
      recs.forEach((b, i) => {
        if (drop.has(i)) return;
        if (b[0] === 1 || b[0] === 3) {
          const s = to(b[1]);
          if (s !== b[1]) { b[1] = s; changed = true; }
        }
        out.push(b);
      });
      if (recs.length && changed) writeRecs(m, 'pushr', out, true);
    }
    // Klucze z numerem kanału: cn<nr>, vl<nr>, rc<nr> w m2s; <nr>_<znacznik> i corr_<nr>_<pod> w supla (przy nowej tożsamości
    // wszystkie ustawienia kanałów z supla są usuwane). Najpierw zebranie i skasowanie, potem zapis pod nowymi numerami.
    const moves = [];
    for (const e of m.entries) {
      if (e.removed) continue;
      let r, idx, rebuild;
      if (e.ns === 'm2s' && (r = /^(cn|vl|rc)(\d+)$/.exec(e.key))) { idx = Number(r[2]); rebuild = (t) => r[1] + t; }
      else if (e.ns === 'supla' && (r = SUPLA_CHANNEL_KEY.exec(e.key))) {
        if (opts.newGuid) { moves.push({ e, drop: true }); continue; }
        idx = Number(r[1] !== undefined ? r[1] : r[2]);
        rebuild = r[1] !== undefined ? (t) => `${t}${e.key.slice(r[1].length)}` : (t) => `corr_${t}${e.key.slice(5 + r[2].length)}`;
      } else continue;
      const t = idx < n ? map[idx] : idx - del.size;  // numer spoza rejestru (pozostałość): przesunięty jak kanał za ostatnim
      if (idx < n && t < 0) moves.push({ e, drop: true });
      else if (t !== idx) moves.push({ e, key: rebuild(t), type: e.type, value: e.value });
    }
    for (const x of moves) removeKey(m, x.e.ns, x.e.key);
    for (const x of moves) if (!x.drop) putEntry(m, x.e.ns, x.key, x.type, x.value);
    // vstate: bit = numer kanału.
    const vs = find(m, 'm2s', 'vstate');
    if (vs && vs.type === T.U64) {
      const old = u64(vs.value, 0);
      let v = 0n;
      for (let i = 0; i < 64; i++) {
        if (!((old >> BigInt(i)) & 1n)) continue;
        const t = i < n ? map[i] : i - del.size;
        if (t >= 0 && t < 64) v |= 1n << BigInt(t);
      }
      if (v !== old) {
        const b = new Uint8Array(8);
        putU64(b, 0, v);
        setValue(m, 'm2s', 'vstate', T.U64, b);
      }
    }
    // Listy „loose” i „spare” (w firmware dopisują je loose_add i spare_add).
    if (plan.loose.length) {
      const list = {};
      for (const b of plan.loose) looseAdd(m, after, list, b.node, b.endpoint, b.kind);
      writeRecs(m, 'loose', list.cur);
    }
    if (plan.spare.length) {
      const list = {};
      for (const node of plan.spare) spareAdd(m, after, list, node);
      writeSpare(m, list.cur);
    }
    if (opts.newGuid) {
      setValue(m, 'supla', 'guid', T.BLOB, randomBytes(16));
      setValue(m, 'supla', 'authkey', T.BLOB, randomBytes(16));
      forgetRegistration(m);
    } else {
      if (find(m, 'm2s', 'chret')) {
        // Usunięte końcowe kanały z listy usuniętych kanałów (numery już nie istnieją).
        const recs = recCopies(m, 'chret').filter((b) => b[0] < after.devs.length);
        writeRecs(m, 'chret', recs, true);
      }
      forgetNumbers(m, plan.deleted);
    }
    return plan;
  }
  // Stan rejestracji kanałów (chst, ChState w m2s_chdel.cpp: wersja 1, 40 B; od bajtu 16 u64 registered, fresh, awaiting_cloud) po
  // usunięciu końcowych kanałów bez nowej tożsamości: usunięte numery wrócą do użycia przy następnym dodanym kanale, więc nie mogą zostać
  // „przyjęte przez serwer” (brak takiego numeru na serwerze wycofałby wtedy nowy kanał jak usunięty w SUPLA Cloud), „nowe” ani „czeka
  // na usunięcie w SUPLA Cloud”. Pozostałe pola (tożsamość, wstrzymanie nowych kanałów, flagi wysłane) zostają. Nieznany układ:
  // klucz usunięty (firmware zacznie od stanu nieznanego).
  function forgetNumbers(m, numbers) {
    const e = find(m, 'm2s', 'chst');
    if (!e) return;
    if (e.type !== T.BLOB || e.value.length !== 40 || e.value[0] !== 1) { removeKey(m, 'm2s', 'chst'); return; }
    let mask = 0n;
    for (const i of numbers) if (i >= 0 && i < 64) mask |= 1n << BigInt(i);
    const v = e.value.slice();
    for (const o of [16, 24, 32]) putU64(v, o, u64(v, o) & ~mask);
    setValue(m, 'm2s', 'chst', T.BLOB, v);
  }
  // Stan rejestracji kanałów (chst: kanały przyjęte przez serwer, tożsamość) i lista usuniętych kanałów (chret) dotyczą starej tożsamości
  // SUPLA: przy nowej są nieaktualne (firmware zacznie od stanu nieznanego).
  function forgetRegistration(m) {
    for (const key of ['chst', 'chret']) if (find(m, 'm2s', key)) removeKey(m, 'm2s', key);
  }

  // ---- opisy kluczy (widok surowy) -------------------------------------------------------------------------------------------
  const NS_INFO = {
    CHIP_KVS: 'Matter: fabric, certyfikaty, klucze sesji i grup',
    'chip-config': 'Matter: konfiguracja urządzenia',
    'chip-counters': 'Matter: liczniki (restarty, godziny pracy)',
    openthread: 'Thread: sieć, klucz sieci, dane routera',
    'nvs.net80211': 'sterownik Wi-Fi (ESP-IDF): kopia danych sieci i punktu dostępowego',
  };
  const KEY_INFO = {
    m2s: {
      devs: 'rejestr kanałów SUPLA', groups: 'grupy świateł', remotes: 'piloty', rules: 'reguły czujników', lrules: 'reguły progowe',
      rwin: 'okna godzinowe reguł czujników', lwin: 'okna godzinowe reguł progowych',
      push: 'konto i ustawienia powiadomień Pushover', pushr: 'reguły powiadomień', pushv: 'ostatnia zgłoszona nowa wersja firmware',
      stat_en: 'licznik działających bramek (0 = wyłączony)', pwsalt: 'hasło panelu (sól)', pwhash: 'hasło panelu (skrót)',
      rant: 'antena radia (0 = obraz radia, 1 = na płytce, 2 = u.FL)', lastnode: 'ostatni nadany numer węzła Matter', devinfo: 'opisy urządzeń (producent, model, wersja)',
      naddr: 'zapamiętane adresy urządzeń Thread', mapext: 'mapa sieci: adresy rozszerzone węzłów', loose: 'żarówki bez grupy i bez kanału',
      spare: 'urządzenia zapasowe (bez kanału)', vstate: 'stan przełączników wirtualnych (bit = kanał)', sstate: 'ostatnie wartości czujników',
      cloud: 'pozostałość po starszej wersji firmware (identyfikatory SUPLA Cloud), nieużywana',
      otaprov: 'dostawca aktualizacji urządzeń: numer węzła Matter modułu ESP32-C6',
      devota: 'wersje firmware urządzeń i obsługa aktualizacji (rekordy po 16 B)',
      devdac: 'odciski certyfikatów urządzeń: rozpoznanie urządzenia sparowanego ponownie (rekordy po 16 B)',
      chst: 'usuwanie kanałów SUPLA: kanały przyjęte przez serwer, nowe kanały, kanały czekające na usunięcie w SUPLA Cloud',
      chret: 'kanały usunięte z SUPLA (numer, przyczyna, rodzaj, czas, urządzenie; rekordy po 24 B)',
      chdel: 'flagi usuwania kanałów SUPLA (0 = domyślnie, 1 = włączone, 2 = wyłączone)',
    },
    supla: {
      wifissid: 'nazwa sieci Wi-Fi', wifipasswd: 'hasło Wi-Fi', suplaserver: 'serwer SUPLA', email: 'e-mail konta SUPLA', guid: 'GUID urządzenia SUPLA',
      authkey: 'AuthKey urządzenia SUPLA', suplacommproto: 'protokół SUPLA włączony', security_level: 'poziom zabezpieczeń połączenia', custom_ca: 'własny certyfikat CA',
      wifi_cfg: 'ustawienia interfejsu Wi-Fi supla-device', suplaport: 'port serwera SUPLA', devicemode: 'tryb urządzenia',
    },
  };
  function keyInfo(e) {
    if (e.ns === 'm2s') {
      if (KEY_INFO.m2s[e.key]) return KEY_INFO.m2s[e.key];
      let r = /^cn(\d+)$/.exec(e.key);
      if (r) return `nazwa kanału ${r[1]}`;
      if ((r = /^vl(\d+)$/.exec(e.key))) return `stan światła wirtualnego, kanał ${r[1]}`;
      if ((r = /^rc(\d+)$/.exec(e.key))) return `pozycja i czasy rolety, kanał ${r[1]}`;
      return '';
    }
    if (e.ns === 'supla') {
      if (KEY_INFO.supla[e.key]) return KEY_INFO.supla[e.key];
      if (/^mqtt/.test(e.key)) return 'MQTT (nieużywane przez bramkę)';
      const r = /^(?:corr_)?(\d+)_/.exec(e.key);
      if (r) return `ustawienie kanału ${r[1]} z SUPLA (supla-device)`;
      return '';
    }
    return NS_INFO[e.ns] || '';
  }
  const SECRET_KEYS = { supla: ['wifipasswd', 'guid', 'authkey'], m2s: ['pwsalt', 'pwhash', 'push'] };
  function isSecret(e) {
    if (e.ns === 'CHIP_KVS' || e.ns === 'openthread' || e.ns === 'chip-config') return true;
    if (e.ns === 'nvs.net80211') return e.type === T.BLOB;
    return !!(SECRET_KEYS[e.ns] && SECRET_KEYS[e.ns].includes(e.key));
  }
  // Wartość wpisu do widoku surowego: liczba, napis albo hex (najwyżej max bajtów).
  function valueText(e, max) {
    if (intSize(e.type)) return intValue(e.type, e.value).toString();
    if (e.type === T.STR) return JSON.stringify(dec.decode(e.value));
    const h = hex(e.value.subarray(0, max || e.value.length)).replace(/(.{8})/g, '$1 ').trim();
    return max && e.value.length > max ? h + ' …' : h;
  }

  const M2S = {
    KNOWN_FIRMWARE, T, TYPE_NAMES, REC, KINDS, ACTIONS, MEASURES, PRIORITIES, NOTIFY_EVENTS, LIMITS, FILE_MAX,
    parse, serialize, build, verify, savable, changes, info, find, editable, tooNew, parseVersion, versionNewer,
    channels, groups, remotes, sensorRules, levelRules, notifyRules, notifyConfig, devinfo,
    kindName, actionName, chanLabel, eventName, stateName, measureFormat, levelDescribe, windowText, centiText, parseCenti, gestureName, gestureCount, isVirtual,
    setChannelName, setRemoteName, setRuleEnabled, deleteRule, setLevel, setNotifyPriority, setNotifyText, setNotifyOptions, setSuplaString, setStatsEnabled,
    detachPlan, detachChannel, deletePlan, deleteChannels, newIdentity,
    keyInfo, isSecret, valueText, hex, cleanName,
  };
  if (typeof module === 'object' && module.exports) module.exports = M2S;
  if (typeof document !== 'undefined') ui(M2S);

  // =============================================================================================================================
  // Strona (DOM). Treść z pliku trafia do strony wyłącznie przez textContent i wartości pól.
  function ui(M) {
    const $ = (id) => document.getElementById(id);
    let model = null, fileName = '', original = null;
    const delSel = new Set();  // kanały zaznaczone do usunięcia

    function el(tag, attrs, ...kids) {
      const n = document.createElement(tag);
      for (const [k, v] of Object.entries(attrs || {})) {
        if (v === null || v === undefined || v === false) continue;
        if (k === 'class') n.className = v;
        else if (k === 'text') n.textContent = v;
        else if (k.startsWith('on')) n.addEventListener(k.slice(2), v);
        else if (k === 'value') n.value = v;
        else if (k === 'checked') n.checked = !!v;
        else n.setAttribute(k, v === true ? '' : v);
      }
      for (const c of kids.flat(Infinity)) if (c !== null && c !== undefined && c !== false) n.append(c instanceof Node ? c : String(c));
      return n;
    }
    const card = (kicker, title, ...kids) => el('section', { class: 'card fsec' }, el('p', { class: 'kicker', text: kicker }), el('h3', { text: title }), ...kids);
    const note = (text, bad) => el('p', { class: bad ? 'callout bad' : 'callout', text });
    const muted = (text) => el('p', { class: 'muted', text });
    const table = (head, rows) => el('div', { class: 'tablewrap' }, el('table', { class: 'ft' }, el('thead', {}, el('tr', {}, head.map((h) => el('th', { text: h })))), el('tbody', {}, rows)));
    // Sekret zakryty do kliknięcia.
    function secret(text) {
      const v = el('span', { class: 'sec', text: '••••••••' });
      let shown = false;
      const b = el('button', { type: 'button', class: 'btn small', text: 'pokaż', onclick: () => {
        shown = !shown;
        v.textContent = shown ? text : '••••••••';
        b.textContent = shown ? 'ukryj' : 'pokaż';
      } });
      return el('span', { class: 'secwrap' }, v, ' ', b);
    }

    // Zmiana pola: funkcja edycji M.set...; błąd pod sekcją, sukces = ponowne rysowanie (po zakończeniu obsługi zdarzenia, z
    // przywróceniem fokusu na pole o tym samym id).
    function apply(fn, errBox) {
      const err = fn();
      if (err) {
        errBox.textContent = err;
        errBox.hidden = false;
        return false;
      }
      setTimeout(() => {
        const id = document.activeElement && document.activeElement.id;
        render();
        if (id && $(id)) $(id).focus();
      }, 0);
      return true;
    }
    function errBox() { return el('p', { class: 'callout bad', hidden: true, role: 'alert' }); }
    function lockedMsg(section) { return M.editable(model, section); }

    function textField(id, value, maxChars, onSet, opts) {
      const o = opts || {};
      const input = el('input', { id, class: 'field', type: o.password ? 'password' : 'text', value, maxlength: maxChars, autocomplete: 'off', spellcheck: 'false',
        placeholder: o.placeholder || null, disabled: o.disabled || null, 'aria-label': o.label || null });
      input.addEventListener('change', () => onSet(input.value));
      if (!o.password) return input;
      const b = el('button', { type: 'button', class: 'btn small', text: 'pokaż', onclick: () => {
        input.type = input.type === 'password' ? 'text' : 'password';
        b.textContent = input.type === 'password' ? 'pokaż' : 'ukryj';
      } });
      return el('span', { class: 'inline' }, input, b);
    }

    // ---- sekcje ----
    function secSummary() {
      const v = model;
      const ch = M.changes(v);
      const why = M.savable(v);
      const rows = [
        ['Plik', `${fileName} (${v.bytes.length} B)`],
        ['Wersja firmware', v.version || '-'],
        ['Format', v.format === null ? '-' : String(v.format)],
        ['Suma SHA-256', !v.shaKnown ? '-' : v.shaOk ? 'zgodna' : 'NIEZGODNA'],
        ['Wpisy', String(v.entries.filter((e) => !e.removed).length)],
      ];
      const box = card('Plik', 'Podsumowanie',
        el('dl', { class: 'kv' }, rows.map(([k, val]) => [el('dt', { text: k }), el('dd', { text: val, class: k === 'Suma SHA-256' ? (v.shaOk ? 'okc' : 'badc') : null })])),
        v.errors.map((e) => note(e, true)),
        M.tooNew(v) ? note(`Ten plik pochodzi z firmware ${v.version}, nowszego niż znane edytorowi (${M.KNOWN_FIRMWARE}). Układ danych mógł się zmienić, więc pokazujemy tylko wszystkie wpisy, bez rozpoznanych sekcji i bez edycji.`) : null,
        !M.parseVersion(v.version) && v.header ? muted('Wersja w nagłówku to budowa rozwojowa: zgodności układu danych nie da się sprawdzić po numerze.') : null);
      const dl = el('button', { type: 'button', class: 'btn primary', text: 'Pobierz zmieniony plik', disabled: !!why, onclick: download });
      const reset = el('button', { type: 'button', class: 'btn', text: 'Cofnij wszystkie zmiany', disabled: ch.length === 0, onclick: async () => {
        model = await M.parse(original);
        delSel.clear();
        render();
      } });
      box.append(el('div', { class: 'row' }, dl, reset));
      if (why) box.append(muted(why));
      else if (ch.length === 0) box.append(muted('Bez zmian: pobrany plik będzie identyczny z wczytanym (inna jest tylko nazwa).'));
      else box.append(el('p', { class: 'muted', text: `Zmiany (${ch.length}):` }), el('ul', { class: 'chg' }, ch.map((c) => el('li', {}, el('code', { text: `${c.ns}/${c.key}` }), ` ${c.what}`))));
      box.append(el('p', { class: 'muted', id: 'dlmsg', role: 'status' }));
      return box;
    }

    function secWifi(inf) {
      const box = card('Sieć', 'Wi-Fi');
      const lock = lockedMsg(null), e = errBox();
      box.append(el('div', { class: 'grid2' },
        el('label', { text: 'Nazwa sieci (SSID)' }), textField('wifi-ssid', inf.wifi.ssid || '', 32, (t) => apply(() => M.setSuplaString(model, 'wifissid', t), e), { disabled: !!lock }),
        el('label', { text: 'Hasło' }), textField('wifi-pass', inf.wifi.password || '', 63, (t) => apply(() => M.setSuplaString(model, 'wifipasswd', t), e), { password: true, disabled: !!lock })),
      e);
      if (inf.wifi.password !== null && inf.wifi.password.length > 0 && inf.wifi.password.length < 8) box.append(note('Hasło ma mniej niż 8 znaków: sieć WPA2/WPA3 takiego nie przyjmie.'));
      box.append(muted('Bramka bierze dane sieci z ustawień SUPLA (przestrzeń supla) i przy starcie przepisuje je do sterownika Wi-Fi; jego kopia w przestrzeni nvs.net80211 zostaje bez zmian i jest nadpisywana przy pierwszym starcie.'));
      return box;
    }

    function secSupla(inf) {
      const box = card('SUPLA', 'Konto i tożsamość');
      const lock = lockedMsg(null), e = errBox();
      box.append(el('div', { class: 'grid2' },
        el('label', { text: 'Serwer' }), textField('supla-server', inf.supla.server || '', 64, (t) => apply(() => M.setSuplaString(model, 'suplaserver', t), e), { disabled: !!lock }),
        el('label', { text: 'E-mail' }), textField('supla-email', inf.supla.email || '', 255, (t) => apply(() => M.setSuplaString(model, 'email', t), e), { disabled: !!lock }),
        el('span', { class: 'lbl', text: 'GUID' }), inf.supla.guid ? secret(M.hex(inf.supla.guid.value)) : el('span', { text: 'brak' }),
        el('span', { class: 'lbl', text: 'AuthKey' }), inf.supla.authkey ? secret(M.hex(inf.supla.authkey.value)) : el('span', { text: 'brak' })),
      e, muted('GUID i AuthKey to tożsamość bramki w SUPLA. Zmienia je tylko świadomie wybrana operacja poniżej albo usunięcie kanałów.'));
      const ok = el('input', { type: 'checkbox', id: 'newid-ok', disabled: !!lock });
      const btn = el('button', { type: 'button', class: 'btn', text: 'Nadaj nowy GUID i AuthKey', disabled: true, onclick: () => {
        if (confirm('Nadać bramce nową tożsamość SUPLA? Po odtworzeniu pliku bramka zarejestruje się w SUPLA Cloud jako NOWE urządzenie.')) apply(() => M.newIdentity(model), e);
      } });
      ok.addEventListener('change', () => { btn.disabled = !ok.checked; });
      box.append(el('details', { id: 'newid' }, el('summary', { text: 'Nowa tożsamość SUPLA (nowe urządzenie w SUPLA Cloud)' }),
        muted('Nowy losowy GUID i AuthKey bez zmiany kanałów, np. żeby bramka zaczęła w SUPLA od czystego urządzenia albo żeby kopia działała obok oryginału na innym koncie. Usuwane są też ustawienia kanałów zapisane przez SUPLA (przestrzeń supla, klucze z numerem kanału).'),
        cloudWarning(), el('label', { class: 'check' }, ok, 'Rozumiem: w SUPLA Cloud powstanie nowe urządzenie, a stare trzeba usunąć ręcznie.'), el('div', { class: 'row' }, btn)));
      return box;
    }

    // Ostrzeżenie przed nową tożsamością SUPLA (nowy GUID i AuthKey).
    function cloudWarning() {
      return el('div', { class: 'callout bad' },
        el('p', {}, el('strong', { text: 'W SUPLA Cloud powstanie NOWE urządzenie.' }), ' Stare zostanie na koncie jako niepołączone: usuń je ręcznie w SUPLA Cloud. Na koncie musi być włączona rejestracja nowych urządzeń.'),
        el('p', { text: 'Przepadają nazwy, lokalizacje, ikony, sceny, harmonogramy, linki bezpośrednie, powiązania w aplikacji i historia pomiarów WSZYSTKICH kanałów oraz ustawienia kanałów z SUPLA Cloud (np. czasy przejazdu rolet, korekty pomiarów). Trzeba je ustawić od nowa.' }),
        el('p', { text: 'Urządzenia Matter zostają sparowane z bramką, a nazwy kanałów z panelu bramki zostają w pliku (firmware od 0.1.29 wysyła je do SUPLA jako nazwy początkowe kanałów). Plik odtwarzasz jak zwykłą kopię, na wymazanej bramce; oryginalnego pliku nie odtwarzaj już na innej bramce działającej równocześnie.' }));
    }

    function devLabel(inf, node) {
      if (!node) return '-';
      const d = inf.devinfo.get(node);
      return d && (d.vendor || d.product) ? `${node} · ${[d.vendor, d.product].filter(Boolean).join(' ')}` : String(node);
    }

    function secChannels(inf) {
      const ch = inf.channels;
      const box = card('Kanały', 'Kanały SUPLA');
      if (ch.state === 'bad') return box.append(note(ch.msg)), box;
      if (ch.state === 'absent') return box.append(muted('Brak kanałów (bramka bez sparowanych urządzeń).')), box;
      const lock = lockedMsg('devs'), e = errBox();
      const chLock = M.editable(model, 'devs') || chanLockMsg();
      for (const i of [...delSel]) if (i >= ch.list.length) delSel.delete(i);
      const rows = ch.list.map((c) => el('tr', { class: c.detached || c.retired ? 'dim' : null },
        el('td', { text: String(c.index) }),
        el('td', {}, textField(`cn-${c.index}`, c.name, M.LIMITS.channelName.chars, (t) => apply(() => M.setChannelName(model, c.index, t), e),
          { placeholder: 'bez nazwy', disabled: !!lock, label: `Nazwa kanału ${c.index}` })),
        el('td', { text: M.kindName(c.kind) }),
        el('td', { text: c.kind === K.GROUP || c.kind === K.RGB_GROUP ? `grupa ${c.endpoint + 1}` : M.isVirtual(c.kind) ? 'wirtualny' : devLabel(inf, c.node) }),
        el('td', { text: c.node ? String(c.endpoint) + (c.kind === K.COVER_RELAYS ? ` / ${c.extra}` : '') : '-' }),
        el('td', { text: c.retired ? 'usunięty z SUPLA (numer nie wraca)' : c.detached ? (M.isVirtual(c.kind) ? 'usunięty, kanał wolny' : 'odłączony') : '' }),
        el('td', { class: 'acts' },
          el('label', { class: 'check' }, el('input', { type: 'checkbox', id: `del-${c.index}`, checked: delSel.has(c.index), disabled: !!chLock, 'aria-label': `Usuń kanał ${c.index}`,
            onchange: (ev) => { if (ev.target.checked) delSel.add(c.index); else delSel.delete(c.index); setTimeout(render, 0); } }), 'usuń'),
          !c.detached && !(c.kind === K.GROUP || c.kind === K.RGB_GROUP) && (c.node || M.isVirtual(c.kind))
            ? el('button', { type: 'button', class: 'btn small', id: `det-${c.index}`, disabled: !!chLock, text: M.isVirtual(c.kind) ? 'Odłącz (usuń wirtualny)' : 'Odłącz urządzenie',
              onclick: () => detachAsk(inf, c.index, e) })
            : null)));
      box.append(table(['Nr', 'Nazwa w panelu', 'Rodzaj', 'Urządzenie (węzeł)', 'Endpoint', 'Stan', 'Działania'], rows), e);
      box.append(muted('Nazwy z panelu: firmware od 0.1.29 wysyła je do SUPLA jako nazwy początkowe kanałów (SUPLA przyjmuje je tylko dla kanału bez nazwy, np. przy pierwszej rejestracji). Numer kanału, rodzaj i urządzenie są tylko do odczytu.'));
      box.append(muted('„Odłącz” działa jak w panelu bramki: kanał zostaje w SUPLA jako wolny (offline), numery kanałów się nie zmieniają. Urządzenie odłącza się w całości (wszystkie jego kanały i miejsca w grupach). Usunięcie kanału wirtualnego usuwa też jego reguły, akcje pilotów i reguły powiadomień.'));
      if (lock) box.append(muted(lock));
      box.append(deleteBox(inf, chLock));
      return box;
    }

    function chanLockMsg() {
      for (const key of ['groups', 'remotes', 'rules', 'lrules', 'pushr', 'loose', 'spare']) {
        const why = M.editable(model, key);
        if (why) return why;
      }
      return null;
    }
    function nodeText(inf, node) { return devLabel(inf, node); }

    function detachAsk(inf, index, e) {
      const p = M.detachPlan(model, index);
      if (p.error) { e.textContent = p.error; e.hidden = false; return; }
      const lines = [];
      if (p.kind === 'virtual') lines.push(`Usunąć kanał wirtualny ${index} („${M.chanLabel(inf.channels, index)}”)? Kanał zostanie w SUPLA jako wolny (offline); nowy kanał wirtualny tego rodzaju może go kiedyś przejąć.`);
      else lines.push(`Odłączyć urządzenie ${nodeText(inf, p.node)}? Jego kanały (${p.channels.join(', ')}) zostaną w SUPLA jako wolne (offline)${p.groups.length ? `, a z grup świateł zniknie miejsc: ${p.groups.length}` : ''}. Urządzenie zostaje sparowane; w panelu można je podłączyć ponownie.`);
      if (p.rules.length) lines.push(`Usunięte reguły: ${p.rules.map((x) => x.text).join('; ')}.`);
      if (p.remoteActions.length) lines.push(`Akcje pilotów zmienione na „brak”: ${p.remoteActions.map((x) => x.text).join('; ')}.`);
      if (p.notify.length) lines.push(`Usunięte reguły powiadomień: ${p.notify.map((x) => x.text).join('; ')}.`);
      if (confirm(lines.join('\n\n'))) apply(() => M.detachChannel(model, index), e);
    }

    // Usuwanie zaznaczonych kanałów: podgląd skutków, ostrzeżenie i potwierdzenie.
    function deleteBox(inf, chLock) {
      const box = el('div', { class: 'delbox', id: 'usuwanie' }, el('h4', { text: 'Usuwanie kanałów' }));
      if (chLock) return box.append(muted(chLock)), box;
      if (!delSel.size) {
        box.append(muted('Zaznacz „usuń” przy kanałach, które mają zniknąć z SUPLA. Pozostałe kanały dostaną kolejne numery, a reguły, akcje pilotów, powiadomienia i nazwy zostaną przenumerowane. Bramka dostanie nową tożsamość SUPLA, czyli zarejestruje się jako nowe urządzenie. Kanały oznaczone „usunięty z SUPLA” są usuwane razem z wybranymi. Pojedynczy kanał bez zmiany tożsamości usuniesz w SUPLA Cloud albo w panelu bramki od firmware 0.1.39 (Zaawansowane, „Usuwanie kanałów SUPLA”); tam numery pozostałych kanałów się nie zmieniają.'));
        return box;
      }
      const sel = [...delSel].sort((a, b) => a - b), e = errBox();
      const p = M.deletePlan(model, sel, { newGuid: true });
      if (p.error) return box.append(note(p.error, true)), box;
      const li = (items) => el('ul', { class: 'chg' }, items.map((t) => el('li', { text: t })));
      box.append(el('p', { text: `Do usunięcia (${p.deleted.length}): ` }), li(p.deleted.map((i) => `${i}: ${M.chanLabel(inf.channels, i)}`)));
      box.append(el('p', { text: p.renamed.length ? `Nowe numery kanałów: ${p.renamed.map((x) => `${x.from} → ${x.to}`).join(', ')}.` : 'Numery pozostałych kanałów się nie zmienią.' }));
      if (p.rules.length) box.append(el('p', { text: 'Reguły do usunięcia (wskazują usuwany kanał):' }), li(p.rules.map((x) => x.text)));
      if (p.remoteActions.length) box.append(el('p', { text: 'Akcje pilotów zmienione na „brak”:' }), li(p.remoteActions.map((x) => x.text)));
      if (p.notify.length) box.append(el('p', { text: 'Reguły powiadomień do usunięcia:' }), li(p.notify.map((x) => x.text)));
      if (p.groups.length) box.append(el('p', { text: 'Grupy świateł do usunięcia (pozostałe dostaną kolejne numery):' }), li(p.groups.map((x) => `grupa ${x.group + 1} (żarówek: ${x.members})`)));
      if (p.spare.length) box.append(el('p', { text: 'Urządzenia, które zostaną sparowane bez kanału (panel: Zaawansowane, „Dodaj kanały sparowanemu urządzeniu”):' }), li(p.spare.map((x) => nodeText(inf, x))));
      if (p.loose.length) box.append(el('p', { text: 'Żarówki bez kanału i bez grupy (do przypisania w panelu, „Grupy świateł”):' }), li(p.loose.map((x) => `${nodeText(inf, x.node)} / ${x.endpoint}`)));
      box.append(cloudWarning());
      const ok = el('input', { type: 'checkbox', id: 'del-ok' });
      const btn = el('button', { type: 'button', class: 'btn primary', id: 'del-go', text: 'Usuń kanały i utwórz nowe urządzenie w SUPLA', disabled: true, onclick: () => {
        if (!confirm(`Usunąć kanały ${sel.join(', ')} i nadać bramce nową tożsamość SUPLA?`)) return;
        if (apply(() => M.deleteChannels(model, sel, { newGuid: true }), e)) delSel.clear();
      } });
      ok.addEventListener('change', () => { btn.disabled = !ok.checked; });
      box.append(el('label', { class: 'check' }, ok, 'Rozumiem skutki: nowe urządzenie w SUPLA Cloud, stare usunę ręcznie, ustawienia i historia kanałów w SUPLA przepadną.'),
        el('div', { class: 'row' }, btn, el('button', { type: 'button', class: 'btn', text: 'Odznacz wszystkie', onclick: () => { delSel.clear(); render(); } })), e);
      return box;
    }

    function secGroups(inf) {
      const g = inf.groups;
      if (g.state === 'absent') return null;
      const box = card('Kanały', 'Grupy świateł');
      if (g.state === 'bad') return box.append(note(g.msg)), box;
      const chanOf = (i) => inf.channels.list.findIndex((c) => (c.kind === K.GROUP || c.kind === K.RGB_GROUP) && c.endpoint === i);
      box.append(table(['Grupa', 'Kanał', 'Rodzaj', 'Żarówki (węzeł / endpoint)'], g.list.map((x) => {
        const ci = chanOf(x.index);
        return el('tr', {}, el('td', { text: String(x.index + 1) }), el('td', { text: ci >= 0 ? `${ci}: ${M.chanLabel(inf.channels, ci)}` : '-' }),
          el('td', { text: x.kind === 4 ? 'RGB' : 'biel' }), el('td', { text: x.members.map((mm) => `${devLabel(inf, mm.node)} / ${mm.endpoint}`).join('; ') || 'pusta' }));
      })), muted('Tylko do odczytu.'));
      return box;
    }

    function secRemotes(inf) {
      const r = inf.remotes;
      if (r.state === 'absent') return null;
      const box = card('Piloty', 'Piloty i ich akcje');
      if (r.state === 'bad') return box.append(note(r.msg)), box;
      const lock = lockedMsg('remotes'), e = errBox();
      for (const x of r.list) {
        const acts = [];
        for (let gi = 0; gi < M.gestureCount(x.type); gi++) {
          const rr = x.rules[gi];
          if (rr.channel >= 0 && rr.action) acts.push(el('tr', {}, el('td', { text: M.gestureName(x.type, gi) }), el('td', { text: `${rr.channel}: ${M.chanLabel(inf.channels, rr.channel)}` }), el('td', { text: M.actionName(rr.action) })));
        }
        box.append(el('div', { class: 'remote' },
          el('div', { class: 'grid2' },
            el('label', { text: `Pilot ${x.index + 1}` }), textField(`rn-${x.index}`, x.name, M.LIMITS.remoteName.chars, (t) => apply(() => M.setRemoteName(model, x.index, t), e),
              { placeholder: 'nazwa pilota', disabled: !!lock, label: `Nazwa pilota ${x.index + 1}` })),
          muted(`${x.type === 1 ? 'przycisk podwójny' : x.type === 2 ? 'pokrętło' : 'nieznany rodzaj'}, węzeł ${devLabel(inf, x.node)}`),
          acts.length ? table(['Gest', 'Kanał', 'Akcja'], acts) : muted('Bez akcji.')));
      }
      box.append(e, muted('Akcje gestów są tylko do odczytu.'));
      if (lock) box.append(muted(lock));
      return box;
    }

    function condText(inf, cond, cs) {
      if (!cond) return '';
      const c = inf.channels.list[cond - 1];
      return ` gdy ${M.chanLabel(inf.channels, cond - 1)}: ${M.stateName(c ? c.kind : 0, cs)}`;
    }
    function winText(w) { return w ? (w.valid ? `, w godzinach ${M.windowText(w)}` : `, ${M.windowText(w)}`) : ''; }
    function ruleControls(key, x, lock, e) {
      return el('td', { class: 'acts' },
        el('label', { class: 'check' }, el('input', { type: 'checkbox', id: `${key}-on-${x.index}`, checked: x.enabled, disabled: !!lock,
          onchange: (ev) => { if (!apply(() => M.setRuleEnabled(model, key, x.index, ev.target.checked), e)) ev.target.checked = x.enabled; } }), 'włączona'),
        el('button', { type: 'button', class: 'btn small', text: 'Usuń', disabled: !!lock, onclick: () => {
          if (confirm(`Usunąć regułę ${x.index + 1}?`)) apply(() => M.deleteRule(model, key, x.index), e);
        } }));
    }

    function secRules(inf) {
      const r = inf.sensorRules;
      if (r.state === 'absent') return null;
      const box = card('Akcje lokalne', 'Reguły czujników');
      if (r.state === 'bad') return box.append(note(r.msg)), box;
      const lock = lockedMsg('rules'), e = errBox();
      box.append(table(['Nr', 'Zdarzenie', 'Akcja', ''], r.list.map((x) => {
        const s = inf.channels.list[x.src];
        return el('tr', { class: x.enabled ? null : 'dim' }, el('td', { text: String(x.index + 1) }),
          el('td', { text: `${M.chanLabel(inf.channels, x.src)}: ${M.eventName(s ? s.kind : 0, x.event)}` }),
          el('td', { text: `${M.chanLabel(inf.channels, x.dst)}: ${M.actionName(x.action)}${condText(inf, x.cond, x.condState)}${winText(x.window)}` }),
          ruleControls('rules', x, lock, e));
      })), e);
      if (lock) box.append(muted(lock));
      return box;
    }

    function levelInputs(key, x, lock, e, dir) {
      const lv = el('input', { id: `${key}-lv-${x.index}`, class: 'field num', value: M.centiText(x.level), maxlength: 23, disabled: !!lock, 'aria-label': 'Próg' });
      const mn = el('input', { id: `${key}-mn-${x.index}`, class: 'field num', value: String(x.minutes), maxlength: 3, disabled: !!lock, inputmode: 'numeric', 'aria-label': 'Minuty' });
      const set = () => apply(() => M.setLevel(model, key, x.index, lv.value, mn.value), e);
      lv.addEventListener('change', set);
      mn.addEventListener('change', set);
      const unit = M.MEASURES[x.what] ? M.MEASURES[x.what].unit : '';
      return el('span', { class: 'inline' }, `${M.MEASURES[x.what] ? M.MEASURES[x.what].name : '?'} ${dir === 1 ? 'powyżej' : 'poniżej'}`, lv, unit, ' przez', mn, 'min');
    }

    function secLevelRules(inf) {
      const r = inf.levelRules;
      if (r.state === 'absent') return null;
      const box = card('Akcje lokalne', 'Reguły progowe');
      if (r.state === 'bad') return box.append(note(r.msg)), box;
      const lock = lockedMsg('lrules'), e = errBox();
      box.append(table(['Nr', 'Pomiar i próg', 'Akcja', ''], r.list.map((x) => el('tr', { class: x.enabled ? null : 'dim' }, el('td', { text: String(x.index + 1) }),
        el('td', {}, el('div', { text: M.chanLabel(inf.channels, x.src) }), levelInputs('lrules', x, lock, e, x.dir)),
        el('td', { text: `${M.chanLabel(inf.channels, x.dst)}: ${M.actionName(x.action)}${condText(inf, x.cond, x.condState)}${winText(x.window)}` }),
        ruleControls('lrules', x, lock, e)))), e,
      muted('Próg w jednostce pomiaru (przecinek albo kropka); czas trwania 0-240 min, 0 = od razu. Zakresy jak w panelu.'));
      if (lock) box.append(muted(lock));
      return box;
    }

    function secNotify(inf) {
      const c = inf.notifyConfig, r = inf.notifyRules;
      if (c.state === 'absent' && r.state === 'absent') return null;
      const box = card('Powiadomienia', 'Pushover');
      const e = errBox();
      if (c.state === 'bad') box.append(note(c.msg));
      else if (c.state === 'absent') box.append(muted('Brak ustawień konta (bramka używa domyślnych).'));
      else {
        const lock = lockedMsg('push');
        const cur = () => M.notifyConfig(model);
        const set = (patch) => apply(() => M.setNotifyOptions(model, Object.assign(cur(), patch)), e);
        box.append(el('div', { class: 'grid2' },
          el('span', { class: 'lbl', text: 'Klucz aplikacji' }), c.token ? secret(c.token) : el('span', { text: 'brak' }),
          el('span', { class: 'lbl', text: 'Klucz użytkownika' }), c.user ? secret(c.user) : el('span', { text: 'brak' }),
          el('span', { class: 'lbl', text: 'Urządzenie Pushover' }), el('span', { text: c.device || 'wszystkie' }),
          el('span', { class: 'lbl', text: 'Wysyłanie' }), el('label', { class: 'check' }, el('input', { type: 'checkbox', id: 'push-en', checked: c.enabled, disabled: !!lock,
            onchange: (ev) => set({ enabled: ev.target.checked }) }), 'powiadomienia włączone'),
          el('span', { class: 'lbl', text: 'Zdarzenia bramki' }), el('div', {}, M.NOTIFY_EVENTS.map(([bit, name]) => el('label', { class: 'check' },
            el('input', { type: 'checkbox', id: `push-ev-${bit}`, checked: (c.events & bit) !== 0, disabled: !!lock,
              onchange: (ev) => set({ events: ev.target.checked ? cur().events | bit : cur().events & ~bit }) }), name))),
          el('label', { for: 'push-om', text: 'Niedostępne dłużej niż (min)' }), el('input', { id: 'push-om', class: 'field num', value: String(c.offlineMin), maxlength: 3, disabled: !!lock,
            onchange: (ev) => { if (!set({ offlineMin: ev.target.value })) ev.target.value = String(c.offlineMin); } }),
          el('label', { for: 'push-bp', text: 'Bateria nie wyższa niż (%)' }), el('input', { id: 'push-bp', class: 'field num', value: String(c.batteryPct), maxlength: 2, disabled: !!lock,
            onchange: (ev) => { if (!set({ batteryPct: ev.target.value })) ev.target.value = String(c.batteryPct); } })),
        muted('Klucze konta są tylko do odczytu.'));
        if (lock) box.append(muted(lock));
      }
      if (r.state === 'bad') box.append(note(r.msg));
      else if (r.state === 'ok') {
        const lock = lockedMsg('pushr');
        const desc = (x) => {
          if (x.type === 1) { const s = inf.channels.list[x.src]; return `${M.chanLabel(inf.channels, x.src)}: ${M.eventName(s ? s.kind : 0, x.event)}`; }
          if (x.type === 2) {
            const rem = inf.remotes.list.find((y) => y.node === x.node);
            return `${rem ? rem.name || `Pilot ${rem.index + 1}` : 'pilot usunięty'}: ${rem ? M.gestureName(rem.type, x.event) : '-'}`;
          }
          if (x.type === 3) return `${M.chanLabel(inf.channels, x.src)}:`;
          return 'nieznany rodzaj reguły';
        };
        box.append(el('h4', { text: 'Reguły powiadomień' }), table(['Nr', 'Zdarzenie', 'Treść i priorytet', ''], r.list.map((x) => el('tr', { class: x.enabled ? null : 'dim' },
          el('td', { text: String(x.index + 1) }),
          el('td', {}, el('div', { text: desc(x) }), x.type === 3 ? levelInputs('pushr', x, lock, e, x.event) : null),
          el('td', {}, textField(`pt-${x.index}`, x.text, M.LIMITS.notifyText.chars, (t) => apply(() => M.setNotifyText(model, x.index, t), e),
            { placeholder: 'tekst domyślny (opis zdarzenia)', disabled: !!lock, label: `Tekst reguły ${x.index + 1}` }),
            el('select', { id: `pp-${x.index}`, class: 'field', disabled: !!lock, 'aria-label': 'Priorytet', onchange: (ev) => apply(() => M.setNotifyPriority(model, x.index, ev.target.value), e) },
              [-1, 0, 1, 2].map((p) => { const o = el('option', { value: String(p), text: `priorytet: ${M.PRIORITIES[p]}` }); o.selected = p === x.priority; return o; }))),
          ruleControls('pushr', x, lock, e)))));
        if (lock) box.append(muted(lock));
      }
      box.append(e);
      return box;
    }

    function secGateway(inf) {
      const box = card('Bramka', 'Licznik bramek i inne ustawienia');
      const lock = lockedMsg(null), e = errBox();
      const on = inf.statsEnabled === null ? true : inf.statsEnabled !== 0n;
      box.append(el('label', { class: 'check' }, el('input', { type: 'checkbox', id: 'stat-en', checked: on, disabled: !!lock,
        onchange: (ev) => apply(() => M.setStatsEnabled(model, ev.target.checked), e) }), 'licznik działających bramek włączony (raz na dobę zgłoszenie losowego identyfikatora, wersji i rodzaju płytki)'), e);
      const ant = { 0: 'jak w obrazie radia', 1: 'ceramiczna na płytce', 2: 'gniazdo u.FL' };
      box.append(el('dl', { class: 'kv' },
        el('dt', { text: 'Hasło panelu' }), el('dd', { text: inf.panelPassword ? 'ustawione (w kopii jest tylko jego skrót)' : 'brak' }),
        el('dt', { text: 'Antena radia (XIAO C6)' }), el('dd', { text: inf.antenna === null ? 'domyślna' : ant[Number(inf.antenna)] || String(inf.antenna) }),
        el('dt', { text: 'Ostatnia zgłoszona nowa wersja' }), el('dd', { text: inf.updateReported || '-' }),
        el('dt', { text: 'Ostatni numer węzła Matter' }), el('dd', { text: inf.lastNode === null ? '-' : inf.lastNode.toString() })));
      if (lock) box.append(muted(lock));
      return box;
    }

    function secRaw() {
      const box = card('Wszystkie wpisy', 'Widok surowy');
      const filter = el('input', { id: 'raw-filter', class: 'field', placeholder: 'szukaj: przestrzeń, klucz albo opis', 'aria-label': 'Filtr wpisów' });
      const unknown = el('input', { type: 'checkbox', id: 'raw-unknown' });
      const body = el('tbody');
      const draw = () => {
        const q = filter.value.trim().toLowerCase();
        body.replaceChildren();
        let i = 0;
        for (const e of model.entries) {
          i++;
          const info = M.keyInfo(e);
          if (unknown.checked && info) continue;
          if (q && !`${e.ns} ${e.key} ${info}`.toLowerCase().includes(q)) continue;
          const state = e.added ? 'dodany' : e.removed ? 'usunięty' : e.value !== e.orig ? 'zmieniony' : '';
          const val = el('td', { class: 'val' });
          if (M.isSecret(e)) val.append(secret(M.valueText(e)));
          else if (e.type === M.T.BLOB && e.value.length > 48) {
            let full = false;
            const t = el('span', { text: M.valueText(e, 48) });
            val.append(t, ' ', el('button', { type: 'button', class: 'btn small', text: 'całość', onclick: (ev) => {
              full = !full; t.textContent = M.valueText(e, full ? 0 : 48); ev.target.textContent = full ? 'skróć' : 'całość';
            } }));
          } else val.append(M.valueText(e));
          body.append(el('tr', { class: e.removed ? 'dim' : null }, el('td', { text: String(i) }), el('td', { text: e.ns }), el('td', { text: e.key }),
            el('td', { text: M.TYPE_NAMES[e.type] || e.type.toString(16) }), el('td', { text: String(e.value.length) }), val,
            el('td', { class: 'desc', text: [info || 'nierozpoznany', state].filter(Boolean).join(' · ') })));
        }
      };
      filter.addEventListener('input', draw);
      unknown.addEventListener('change', draw);
      const det = el('details', {}, el('summary', { text: `Pokaż wszystkie wpisy (${model.entries.length})` }),
        el('div', { class: 'row' }, filter, el('label', { class: 'check' }, unknown, 'tylko nierozpoznane')),
        el('div', { class: 'tablewrap' }, el('table', { class: 'ft raw' }, el('thead', {}, el('tr', {}, ['#', 'Przestrzeń', 'Klucz', 'Typ', 'B', 'Wartość', 'Znaczenie'].map((h) => el('th', { text: h })))), body)));
      det.addEventListener('toggle', () => { if (det.open && !body.firstChild) draw(); });
      box.append(muted('Każdy wpis NVS z pliku, w kolejności z pliku. Dane Matter (CHIP_KVS, chip-config), Thread (openthread) i bloby sterownika Wi-Fi są zakryte i tylko do odczytu; edytor przepisuje je bajt w bajt.'), det);
      return box;
    }

    let rawOpen = false;
    function render() {
      const out = $('result');
      const det = out.querySelector('details');
      if (det) rawOpen = det.open;
      out.replaceChildren();
      out.hidden = false;
      out.append(secSummary());
      if (model.structOk && !M.tooNew(model)) {
        const inf = M.info(model);
        for (const s of [secWifi, secSupla, secChannels, secGroups, secRemotes, secRules, secLevelRules, secNotify, secGateway]) {
          const n = s(inf);
          if (n) out.append(n);
        }
      }
      if (model.entries.length) {
        const raw = secRaw();
        out.append(raw);
        if (rawOpen) raw.querySelector('details').open = true;
      }
    }

    async function download() {
      const msg = $('dlmsg');
      try {
        const bytes = await M.build(model);
        const base = fileName.replace(/\.m2s$/i, '') || 'matter2supla-kopia';
        const url = URL.createObjectURL(new Blob([bytes], { type: 'application/octet-stream' }));
        const a = el('a', { href: url, download: `${base}-zmieniony.m2s` });
        document.body.append(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(url), 10000);
        msg.textContent = `Zapisano ${base}-zmieniony.m2s (${bytes.length} B, suma SHA-256 policzona od nowa i sprawdzona).`;
      } catch (err) {
        msg.textContent = `Nie zapisano: ${err.message}`;
      }
    }

    async function load(file) {
      const status = $('load-status');
      if (!file) return;
      if (file.size > 4 * M.FILE_MAX) {
        status.textContent = `Plik ma ${file.size} B: to nie jest kopia bramki (najwyżej ${M.FILE_MAX} B).`;
        return;
      }
      try {
        original = new Uint8Array(await file.arrayBuffer());
        fileName = file.name;
        model = await M.parse(original);
        delSel.clear();
        rawOpen = false;
        status.textContent = '';
        render();
      } catch (err) {
        status.textContent = `Nie udało się wczytać pliku: ${err.message}`;
      }
    }

    const input = $('file-input'), drop = $('drop');
    input.addEventListener('change', () => load(input.files[0]));
    // Upuszczenie pliku w dowolnym miejscu strony (zdarzenia z pola wyboru też tu docierają).
    document.addEventListener('dragover', (ev) => { ev.preventDefault(); drop.classList.add('over'); });
    document.addEventListener('dragleave', (ev) => { if (!ev.relatedTarget) drop.classList.remove('over'); });
    document.addEventListener('drop', (ev) => {
      ev.preventDefault();
      drop.classList.remove('over');
      if (ev.dataTransfer && ev.dataTransfer.files.length) load(ev.dataTransfer.files[0]);
    });
    window.addEventListener('beforeunload', (ev) => {
      if (model && M.changes(model).length) ev.preventDefault();
    });
    if (!(globalThis.crypto && globalThis.crypto.subtle)) $('load-status').textContent = 'Ta przeglądarka nie udostępnia WebCrypto (crypto.subtle): otwórz stronę przez HTTPS.';
  }
})();
