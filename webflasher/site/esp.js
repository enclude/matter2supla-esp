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
