// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
// Pokazuje wersje firmware przy przyciskach, wypełnia adres OTA; gdy firmware bramki nie został dołączony do obrazu, ukrywa przycisk
// zamiast pokazywać błąd 404 (tak samo sekcję modułu aktualizacji urządzeń bez jego firmware).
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
// Wybór anteny radia: przełącza manifest przycisku (ESP Web Tools czyta atrybut przy kliknięciu) i podpis.
// Gdy obraz strony nie zawiera wariantu z anteną zewnętrzną, wybór znika i zostaje zwykły obraz.
const radioButton = document.getElementById("radio-button");
const radioChoice = document.getElementById("radio-choice");
function applyRadioChoice() {
  const picked = radioChoice.querySelector("input:checked");
  const external = picked.value.indexOf("xiao-ext") !== -1;
  radioButton.setAttribute("manifest", picked.value);
  document.getElementById("radio-activate").textContent = external
    ? "Wgraj radio na XIAO C6 (antena zewnętrzna)"
    : "Wgraj radio na C5 / C6";
}
radioChoice.addEventListener("change", applyRadioChoice);
applyRadioChoice();
fetch("firmware/manifest-radio-xiao-ext.json")
  .then((r) => r.ok)
  .catch(() => false)
  .then((ok) => {
    if (!ok) {
      radioChoice.querySelector("input").checked = true;
      applyRadioChoice();
      radioChoice.style.display = "none";
    }
  });
// Obraz XIAO ESP32-S3 jest w wydaniach od wersji, która go wprowadziła; bez niego przycisk znika.
fetch("gateway/manifest-gateway-xiao.json")
  .then((r) => r.ok)
  .catch(() => false)
  .then((ok) => {
    if (!ok) document.getElementById("gateway-xiao-button").style.display = "none";
  });

// Moduł aktualizacji urządzeń (dostawca OTA na osobnej płytce ESP32-C5 albo ESP32-C6): sekcja pojawia się, gdy obraz strony zawiera
// firmware choć jednego wariantu; przycisk wariantu bez manifestu znika (obraz C5 jest w wydaniach od wersji, która go dodała, więc
// starsze wydanie z samym C6 nie psuje sekcji i odwrotnie). Przyciski wgrywania są ukryte do zaznaczenia potwierdzenia, że to osobna
// płytka, a nie radio Thread (radio też bywa na C5 albo C6 i ESP Web Tools przyjmie każdą płytkę danego układu).
Promise.all(
  [
    ["gateway/manifest-ota-provider-c5.json", "ota-c5-button"],
    ["gateway/manifest-ota-provider.json", "ota-button"],
    ["gateway/manifest-ota-provider-xiao.json", "ota-xiao-button"],
  ].map(([url, id]) =>
    fetch(url)
      .then((r) => (r.ok ? r.json() : null))
      .catch(() => null)
      .then((m) => {
        if (!m) document.getElementById(id).style.display = "none";
        return m;
      })
  )
).then((found) => {
  const m = found.find((x) => x && x.version);
  if (!m) return;
  document.getElementById("ota-status").textContent = "wersja: " + m.version;
  document.getElementById("modul-ota").hidden = false;
  const confirm = document.getElementById("ota-confirm");
  const install = document.getElementById("ota-install");
  confirm.checked = false;
  confirm.addEventListener("change", () => {
    install.hidden = !confirm.checked;
  });
});

// Licznik działających bramek: same liczby z usługi stats (/api/stats). Błąd albo zero = wiersz zostaje ukryty.
(function () {
  var box = document.getElementById("aktywne"), out = document.getElementById("aktywne-n");
  if (!box || !out || !window.fetch) return;
  fetch("/api/stats").then(function (r) { return r.ok ? r.json() : null; }).then(function (s) {
    var n = s && Number(s.active_24h);
    if (!n || n < 1) return;
    out.textContent = String(Math.floor(n));
    box.hidden = false;
  }).catch(function () {});
})();
