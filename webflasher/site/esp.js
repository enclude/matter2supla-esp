// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Pokazuje wersje firmware przy przyciskach, wypełnia adres OTA; gdy firmware bramki nie został dołączony do obrazu, ukrywa przycisk
// zamiast pokazywać błąd 404.
// Konsola na żywo przeniosła się na zakładkę Debug; stary odnośnik z kotwicą #konsola prowadzi tam.
if (location.hash === "#konsola") location.replace("debug.html");

function setVersion(url, id, label) {
  return fetch(url)
    .then((r) => (r.ok ? r.json() : null))
    .then((m) => {
      const el = document.getElementById(id);
      if (m && m.version) el.textContent = (label || "wersja") + ": " + m.version;
      return m;
    })
    .catch(() => null);
}
setVersion("firmware/manifest-radio.json", "radio-status");
setVersion("gateway/manifest-gateway.json", "gateway-status").then((m) => {
  if (!m) {
    document.getElementById("gateway-button").style.display = "none";
    document.getElementById("gateway-status").textContent = "firmware bramki nie jest jeszcze opublikowany na tej stronie";
  }
});
// Wariant radia dla XIAO ESP32-C6 z anteną zewnętrzną: przycisk znika, gdy obraz strony go nie zawiera.
fetch("firmware/manifest-radio-xiao-ext.json")
  .then((r) => r.ok)
  .catch(() => false)
  .then((ok) => {
    if (!ok) document.getElementById("radio-xiao-ext-button").style.display = "none";
  });
// Obraz XIAO ESP32-S3 jest w wydaniach od wersji, która go wprowadziła; bez niego przycisk znika.
fetch("gateway/manifest-gateway-xiao.json")
  .then((r) => r.ok)
  .catch(() => false)
  .then((ok) => {
    if (!ok) document.getElementById("gateway-xiao-button").style.display = "none";
  });
