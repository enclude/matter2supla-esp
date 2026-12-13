// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Obudowa na kanapkę XIAO ESP32-S3 (bramka) + XIAO ESP32-C6 (radio Thread).
//
// Dwie części: podstawa (z gniazdami anten i otworem USB) i pokrywa na 3 wkręty.
// Wymiary w milimetrach. Parametry można zmieniać w oknie Customizer
// (OpenSCAD: Okno -> Customizer) albo z wiersza poleceń (-D nazwa=wartość).
//
// Układ osi: X = długość (przód z USB przy x=0, tył z antenami), Y = szerokość,
// Z = wysokość (dno na z=0).

/* [Co rysować] */
// zlozenie = podgląd z płytkami, druk = obie części ułożone do druku
czesc = "zlozenie"; // [zlozenie, podstawa, pokrywa, druk]
// W podglądzie złożenia pokaż makiety płytek i gniazd
pokaz_makiety = true;
// W podglądzie złożenia odsuń pokrywę w górę o tyle mm
rozsuniecie = 0;
// W podglądzie złożenia unieś kanapkę o tyle mm (rysunek złożeniowy)
uniesienie_kanapki = 0;

/* [Anteny] */
// Drugie gniazdo RP-SMA na antenę Wi-Fi bramki (false = antena foliowa naklejona w obudowie)
druga_antena = false;
// Otwór na gwint gniazda RP-SMA (gwint 1/4"-36 ma 6,35 mm)
rpsma_d = 6.6;
// Otwór ze spłaszczeniem (kształt D): wymiar od spłaszczenia do przeciwnej strony, 0 = otwór okrągły
rpsma_splaszczenie = 0;
// Odstęp osi gniazd RP-SMA (także: położenie pierwszego gniazda względem środka)
rpsma_rozstaw = 26;
// Średnica miejsca na korpus i podkładkę gniazda po wewnętrznej stronie ścianki
rpsma_korpus_d = 11;
// Antena foliowa bramki: długość pola do naklejenia
fpc_dl = 40;
// Antena foliowa bramki: szerokość pola do naklejenia
fpc_szer = 20;
// Zaznacz pole anteny foliowej płytkim wgłębieniem w bocznej ściance
fpc_pole = true;

/* [USB] */
// Średnica obudowy wtyku kabla USB-C
usb_wtyk_d = 11;
// Do której płytki kanapki wchodzi kabel
usb_plytka = "dolna"; // [dolna, gorna]
// Wysokość osi gniazda USB-C nad górną powierzchnią płytki
usb_os_nad_pcb = 1.6;
// ZMIERZ: o ile gniazdo USB-C wystaje przed krawędź laminatu (obie płytki kanapki)
usb_wystep = 1.5;
// Szerokość metalowego gniazda USB-C
usb_gn_szer = 9;
// Wysokość metalowego gniazda USB-C nad płytką
usb_gn_wys = 3.2;

/* [Kanapka] */
// Długość płytki XIAO (laminat bez gniazda USB, karta Seeed: 21 x 17,8 mm)
plytka_dl = 21;
// Szerokość płytki XIAO
plytka_szer = 17.8;
// Luz montażowy płytki na tolerancję druku: z przodu, z tyłu i z każdego boku
luz_plytki = 0.3;
// Grubość laminatu
pcb_gr = 1.2;
// ZMIERZ: wysokość kanapki od spodu dolnej płytki do końców pinów nad górną płytką
wys_kanapki = 15;
// ZMIERZ: odległość między górnymi powierzchniami obu płytek (potrzebna tylko dla usb_plytka = gorna)
odstep_plytek = 12.2;
// Wolne miejsce pod dolną płytką (luty, końcówki pinów)
zapas_pod = 4;
// Rozstaw rzędów pinów
rozstaw_pinow = 15.24;

/* [Obudowa] */
// Grubość ścianek bocznych
scianka = 2;
// Grubość dna
dno = 2;
// Grubość pokrywy
pokrywa_gr = 2.4;
// Luz pasowania pokrywy w podstawie i otworu USB
luz = 0.3;
// Luz docisków pokrywy nad końcami pinów (0 = dotykają; z podkładką z pianki: grubość minus ściśnięcie)
docisk_luz = 0.3;
// Miejsce za płytkami na przewody antenowe i korpusy gniazd
miejsce_za = 29;
// Wolne miejsce nad kanapką
zapas_gora = 2;
// Promień zaokrąglenia naroży
r_naroza = 3;
// Szczeliny wentylacyjne w pokrywie nad płytkami
wentylacja = true;
// Napisy THREAD / WIFI na pokrywie nad gniazdami
napisy = true;
// Wysokość liter napisów
napis_wys = 3;

/* [Wkręty] */
// Średnica wkrętu (3 = M3 albo wkręt do plastiku 3 mm)
sruba_d = 3;
// Otwór w słupku, w który wkręt nacina gwint
otwor_pod_gwint = 2.5;
// Głębokość otworu w słupku
otwor_gl = 10;
// Średnica łba stożkowego (0 = bez pogłębienia, łeb na wierzchu)
leb_d = 6;
// Średnica słupka
slupek_d = 7;

/* [Dokładność] */
$fn = 48;

// ---------------------------------------------------------------------------
// Wymiary wyliczane

eps = 0.01;
wargi_h = 2.5;    // głębokość wargi pokrywy wchodzącej w podstawę
wargi_gr = 1.2;

usb_r = usb_wtyk_d / 2 + luz;
// Gniazda USB obu płytek wystają przed laminat, a w ściance jest otwór tylko na jedno
// (drugie stoi przed pełną ścianką). Dlatego płytki są odsunięte od ścianki o występ
// gniazda i luz, a ogranicznik stoi za laminatem z luzem: ścianka-ogranicznik
// = usb_wystep + plytka_dl + 2 * luz_plytki.
x_pcb = scianka + usb_wystep + luz_plytki;                // przednia krawędź laminatu
x_ogr = x_pcb + plytka_dl + luz_plytki;                   // przednia ściana ogranicznika
dl_wewn = x_ogr - scianka + miejsce_za;
szer_wewn = rpsma_rozstaw + rpsma_korpus_d + 1;

z_pcb = dno + zapas_pod;                                  // spód dolnej płytki
z_usb = z_pcb + pcb_gr + usb_os_nad_pcb
        + (usb_plytka == "gorna" ? odstep_plytek : 0);    // oś otworu USB
z_usb_gorne = z_pcb + odstep_plytek + pcb_gr + usb_gn_wys; // wierzch gniazda USB górnej płytki

// Wysokość wnętrza: kanapka z zapasem, pole anteny foliowej, otwór USB pod wargą pokrywy,
// gniazdo USB górnej płytki pod pokrywą.
wys_wewn = max(zapas_pod + wys_kanapki + zapas_gora,
               (!druga_antena && fpc_pole) ? fpc_szer + 1 : 0,
               z_usb + usb_r + wargi_h + 0.5 - dno,
               z_usb_gorne + 0.3 - dno,
               rpsma_korpus_d + 3);

dl = dl_wewn + 2 * scianka;
szer = szer_wewn + 2 * scianka;
wys_podstawy = dno + wys_wewn;                            // górna krawędź ścianek
y_sr = szer / 2;
z_rpsma = wys_podstawy / 2;
y_thread = y_sr + rpsma_rozstaw / 2;
y_wifi = y_sr - rpsma_rozstaw / 2;

r_s = slupek_d / 2;
slupki = [
    [scianka + r_s, scianka + r_s],
    [scianka + r_s, szer - scianka - r_s],
    [dl - scianka - r_s, y_sr],
];

fpc_x0 = dl - scianka - 0.5 - (fpc_dl + 1);

// Kontrole: komunikat w konsoli, gdy parametry się wykluczają.
assert(z_usb - usb_r >= 0.8,
       "Otwór USB wychodzi poza dno: zwiększ zapas_pod albo dno.");
assert(!(!druga_antena && fpc_pole) || fpc_x0 >= scianka + slupek_d,
       "Pole anteny foliowej nie mieści się na ściance: zwiększ miejsce_za albo zmniejsz fpc_dl.");
assert(y_sr - plytka_szer / 2 - luz_plytki - 1.6 >= scianka + slupek_d - 0.5,
       "Płytka koliduje ze słupkami: zwiększ rpsma_rozstaw.");
assert(rpsma_rozstaw - rpsma_korpus_d >= slupek_d + 1,
       "Tylny słupek nie mieści się między gniazdami: zwiększ rpsma_rozstaw.");

echo(str("Wymiary zewnętrzne: ", dl, " x ", szer, " x ", wys_podstawy + pokrywa_gr, " mm"));
echo(str("Wnętrze: ", dl_wewn, " x ", szer_wewn, " x ", wys_wewn, " mm"));
echo(str("Gniazdo płytki: ścianka-ogranicznik ", x_ogr - scianka, " mm, prowadnice ",
         plytka_szer + 2 * luz_plytki, " mm"));

// ---------------------------------------------------------------------------
// Kształty pomocnicze

module obrys(odsuniecie = 0, r = r_naroza) {
    rr = max(r - odsuniecie, 0.5);
    hull() for (x = [odsuniecie + rr, dl - odsuniecie - rr],
                y = [odsuniecie + rr, szer - odsuniecie - rr])
        translate([x, y]) circle(r = rr);
}

module slupek_2d(i, dodatek = 0) {
    p = slupki[i];
    // Słupek zlany ze ścianką, przy której stoi.
    hull() {
        translate(p) circle(r = r_s + dodatek);
        if (i < 2) {
            translate([scianka - eps, p[1] - r_s - dodatek]) square([eps, slupek_d + 2 * dodatek]);
            translate([p[0] - r_s - dodatek, i == 0 ? scianka - eps : szer - scianka]) square([slupek_d + 2 * dodatek, eps]);
        } else {
            translate([dl - scianka, p[1] - r_s - dodatek]) square([eps, slupek_d + 2 * dodatek]);
        }
    }
}

module otwor_rpsma(y) {
    translate([dl - scianka - 1, y, z_rpsma]) rotate([0, 90, 0])
        intersection() {
            cylinder(d = rpsma_d, h = scianka + 2);
            if (rpsma_splaszczenie > 0)
                // Spłaszczenie od góry (kierunek +Z po obrocie to -X lokalnie).
                translate([-rpsma_d / 2 - 1 + (rpsma_d - rpsma_splaszczenie), -rpsma_d, -1])
                    cube([rpsma_d + 1, 2 * rpsma_d, scianka + 4]);
        }
}

// ---------------------------------------------------------------------------
// Podstawa

module podstawa() {
    difference() {
        union() {
            // Skorupa
            difference() {
                linear_extrude(wys_podstawy) obrys();
                translate([0, 0, dno]) linear_extrude(wys_wewn + eps) obrys(scianka);
            }
            // Słupki pod wkręty
            intersection() {
                linear_extrude(wys_podstawy) obrys(scianka - eps);
                for (i = [0 : 2]) linear_extrude(wys_podstawy) slupek_2d(i);
            }
            // Podpora pod dolną płytką, między rzędami pinów
            translate([x_pcb + 1.5, y_sr - 5, dno - eps])
                cube([plytka_dl - 3, 10, zapas_pod + eps]);
            // Prowadnice boczne płytki
            for (s = [-1, 1])
                translate([x_pcb + 3, y_sr + s * (plytka_szer / 2 + luz_plytki) - (s < 0 ? 1.6 : 0), dno - eps])
                    cube([plytka_dl - 6, 1.6, zapas_pod + pcb_gr + 1 + eps]);
            // Ogranicznik za tylną krawędzią płytki
            translate([x_ogr, y_sr - 4, dno - eps])
                cube([1.6, 8, zapas_pod + pcb_gr + 0.8 + eps]);
        }
        // Otwory pod wkręty
        for (p = slupki)
            translate([p[0], p[1], wys_podstawy - otwor_gl])
                cylinder(d = otwor_pod_gwint, h = otwor_gl + eps);
        // Otwór na wtyk USB-C
        translate([-1, y_sr, z_usb]) rotate([0, 90, 0])
            cylinder(r = usb_r, h = scianka + 2);
        // Gniazda RP-SMA
        otwor_rpsma(y_thread);
        if (druga_antena) otwor_rpsma(y_wifi);
        // Pole anteny foliowej: wgłębienie otwarte od góry, więc drukuje się bez podpór
        if (!druga_antena && fpc_pole)
            translate([fpc_x0, scianka - 0.4, wys_podstawy - fpc_szer - 1])
                cube([fpc_dl + 1, 0.4 + eps, fpc_szer + 1 + eps]);
    }
}

// ---------------------------------------------------------------------------
// Pokrywa (w położeniu po złożeniu: spód na z = wys_podstawy)

module pokrywa() {
    z0 = wys_podstawy;
    docisk_h = wys_wewn - zapas_pod - wys_kanapki - docisk_luz;
    difference() {
        union() {
            translate([0, 0, z0]) linear_extrude(pokrywa_gr) obrys();
            // Warga ustalająca pokrywę w podstawie
            translate([0, 0, z0 - wargi_h]) linear_extrude(wargi_h + eps)
                difference() {
                    obrys(scianka + luz);
                    obrys(scianka + luz + wargi_gr);
                    for (i = [0 : 2]) slupek_2d(i, luz + 0.2);
                    // Wycięcie na gniazdo USB górnej płytki, gdy sięga wysokości wargi
                    if (z_usb_gorne > z0 - wargi_h)
                        translate([0, y_sr - usb_gn_szer / 2 - 1])
                            square([scianka + luz + wargi_gr + 1, usb_gn_szer + 2]);
                }
            // Dociski nad rzędami pinów: nie pozwalają kanapce wyjść z gniazda
            if (docisk_h > 0)
                for (s = [-1, 1])
                    translate([x_pcb + 6, y_sr + s * rozstaw_pinow / 2 - 1.2, z0 - docisk_h])
                        cube([plytka_dl - 12, 2.4, docisk_h + eps]);
        }
        // Otwory na wkręty
        for (p = slupki) translate([p[0], p[1], z0 - wargi_h - 1]) {
            cylinder(d = sruba_d + 0.4, h = wargi_h + pokrywa_gr + 2);
            if (leb_d > 0)
                translate([0, 0, wargi_h + 1 + pokrywa_gr - (leb_d - sruba_d) / 2 + eps])
                    cylinder(d1 = sruba_d, d2 = leb_d + 0.2, h = (leb_d - sruba_d) / 2 + 0.1);
        }
        // Szczeliny wentylacyjne między rzędami pinów
        if (wentylacja)
            for (i = [0 : 3])
                translate([x_pcb + 2.5 + i * 3.6, y_sr - 4.5, z0 - 1])
                    cube([1.6, 9, pokrywa_gr + 2]);
        // Napisy nad gniazdami, czytane od strony anten
        if (napisy) {
            napis("THREAD", y_thread);
            if (druga_antena) napis("WIFI", y_wifi);
        }
    }
}

module napis(t, y) {
    // Napis nad gniazdem, ale odsunięty od krawędzi pokrywy (szerokość szacowana z liczby znaków).
    w = len(t) * napis_wys * 0.95;
    yy = min(max(y, r_naroza + 1 + w / 2), szer - r_naroza - 1 - w / 2);
    translate([dl - scianka - slupek_d - 3, yy, wys_podstawy + pokrywa_gr - 0.4])
        rotate([0, 0, 90]) linear_extrude(0.5)
            text(t, size = napis_wys, halign = "center", valign = "center",
                 font = "Liberation Sans:style=Bold");
}

// ---------------------------------------------------------------------------
// Makiety do podglądu (nie są drukowane)

module makieta_plytki(z) {
    translate([x_pcb, y_sr - plytka_szer / 2, z]) {
        color("darkgreen") cube([plytka_dl, plytka_szer, pcb_gr]);
        // gniazdo USB-C
        color("silver") translate([-usb_wystep, plytka_szer / 2 - usb_gn_szer / 2, pcb_gr])
            cube([7.3, usb_gn_szer, usb_gn_wys]);
        // ekran modułu
        color("gray") translate([8, plytka_szer / 2 - 5, pcb_gr]) cube([11, 10, 2]);
    }
}

module makieta_kanapki() {
    makieta_plytki(z_pcb);
    makieta_plytki(z_pcb + odstep_plytek);
    // listwy
    color("dimgray") for (s = [-1, 1])
        translate([x_pcb + 2.9, y_sr + s * rozstaw_pinow / 2 - 1.27, z_pcb])
            cube([15.24 + 2.54 - 2.54, 2.54, wys_kanapki]);
}

module makieta_wkretow() {
    color("silver") for (p = slupki) translate([p[0], p[1], wys_podstawy + pokrywa_gr]) {
        translate([0, 0, -1.5]) cylinder(d1 = sruba_d, d2 = leb_d, h = 1.5);
        translate([0, 0, -10]) cylinder(d = sruba_d, h = 8.5);
    }
}

module makiety() {
    translate([0, 0, uniesienie_kanapki]) makieta_kanapki();
    translate([0, 0, rozsuniecie * 1.6]) makieta_wkretow();
    // gniazda RP-SMA z nakrętką
    for (y = druga_antena ? [y_thread, y_wifi] : [y_thread])
        color("gold") translate([dl - scianka - 12, y, z_rpsma]) rotate([0, 90, 0]) {
            cylinder(d = 4, h = 12);
            translate([0, 0, 9.5]) cylinder(d = 9.2, h = 2.5, $fn = 6);
            cylinder(d = 6.35, h = 12 + scianka + 9);
            translate([0, 0, 12 + scianka]) cylinder(d = 9.2, h = 2, $fn = 6);
        }
    // antena foliowa
    if (!druga_antena)
        color("orange") translate([fpc_x0 + 0.5, scianka - 0.3, wys_podstawy - fpc_szer - 0.5])
            cube([fpc_dl, 0.3, fpc_szer]);
}

// ---------------------------------------------------------------------------

if (czesc == "podstawa") {
    podstawa();
} else if (czesc == "pokrywa") {
    // Do druku: wierzchem do stołu
    translate([0, szer, wys_podstawy + pokrywa_gr]) rotate([180, 0, 0]) pokrywa();
} else if (czesc == "druk") {
    podstawa();
    translate([0, 2 * szer + 8, wys_podstawy + pokrywa_gr]) rotate([180, 0, 0]) pokrywa();
} else {
    podstawa();
    translate([0, 0, rozsuniecie]) pokrywa();
    if (pokaz_makiety) makiety();
}
