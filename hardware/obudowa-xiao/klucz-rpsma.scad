// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Klucz płaski do nakrętki kontrującej gniazda RP-SMA od wewnątrz obudowy.
//
// Od wewnątrz oś gniazda jest tylko 6 mm od bocznej ścianki, a nakrętka 8 mm ma
// 4,6 mm do narożnika: na szczękę od strony ścianki zostaje ok. 1,4 mm. Dlatego:
// - głowa to pierścień 12-kątny z szczeliną od strony ścianki; zakłada się go
//   na przewód (szczelina) i nasuwa wzdłuż gniazda na nakrętkę, a nie z boku,
// - 12 kątów chwyta nakrętkę co 30°, więc wystarcza obrót o 30°; zarys jest
//   przycięty tak, żeby klucz dał się obrócić o +-wahniecie bez dotknięcia
//   ścianki, dna i słupka wkrętu (wymiary z obudowa-xiao.scad, ustawienia domyślne),
// - trzonek jest wąski tam, gdzie przechodzi między górną krawędzią ścianki
//   a słupkiem, i odchylony od pionu w stronę środka obudowy.
//
// Układ osi profilu: oś gniazda w (0, 0), X w stronę bocznej ścianki, Y do góry
// (pokrywa zdjęta), Z = grubość klucza (Z = 0 to strona przy tylnej ściance i stół
// drukarki). Drugie gniazdo (druga_antena) leży przy przeciwnej ściance: ten sam
// klucz, odwrócony na drugą stronę.

/* [Co rysować] */
// klucz = bryła do druku, podglad = klucz w obudowie w skrajnych położeniach, profil = zarys 2D
czesc = "klucz"; // [klucz, podglad, profil]

/* [Nakrętka] */
// Rozmiar nakrętki pod klucz (RP-SMA: zwykle 8 mm)
klucz = 8;
// Luz na stronę między nakrętką a gniazdem klucza
luz = 0.15;
// Fazka gniazda od strony stołu (zbiera „stopę słonia” pierwszej warstwy)
fazka = 0.4;

/* [Miejsce w obudowie, od osi gniazda] */
// Do wewnętrznej strony bocznej ścianki (obudowa-xiao: (rpsma_korpus_d + 1) / 2)
os_scianka = 6;
// Do dna od wewnątrz (obudowa-xiao: wys_podstawy / 2 - dno)
os_dno = 9.5;
// Do słupka wkrętu przy tylnej ściance, po stronie środka (obudowa-xiao: rpsma_rozstaw / 2 - slupek_d / 2)
os_slupek = 9.5;
// Do górnej krawędzi ścianek podstawy (obudowa-xiao: wys_podstawy / 2)
os_krawedz = 11.5;
// Najmniejszy odstęp klucza od ścianek, dna i słupka przy obracaniu
odstep = 0.3;

/* [Klucz] */
// Obrót bez zawadzania w każdą stronę od położenia środkowego (co najmniej 15 dla 12 kątów)
wahniecie = 18;
// Grubość klucza (nakrętka ma ok. 2 mm; reszta obejmuje gwint za nią i usztywnia szyjkę)
grubosc = 5;
// Promień zewnętrzny głowy
r_glowy = 8;
// Najcieńsze miejsce pierścienia przy szczelinie
min_scianka = 1.5;
// Szerokość trzonka przy głowie (przejście między ścianką a słupkiem)
szyjka = 6;
// Odchylenie trzonka od pionu w stronę środka obudowy
pochylenie = 7;
// Odległość od osi do końca trzonka
dlugosc = 70;
// Szerokość trzonka
trzonek = 11;
// Od tej odległości od osi trzonek zaczyna się poszerzać
poszerzenie_od = 15;
// Na tej odległości od osi trzonek ma pełną szerokość
poszerzenie_do = 26;
// Otwór do zawieszenia na końcu trzonka (0 = bez)
otwor = 5;
// Napis wgłębiony na trzonku (pusty = bez)
napis = "RP-SMA 8";

/* [Dokładność] */
$fn = 64;

// ---------------------------------------------------------------------------

eps = 0.01;
gniazdo_sw = klucz + 2 * luz;              // rozmiar gniazda klucza pod klucz
r_naroza = gniazdo_sw / 2 / cos(30);       // promień narożników gniazda
c_scianka = os_scianka - odstep;
// Szczelina: tam, gdzie po przycięciu na wahniecie pierścień byłby cieńszy niż min_scianka.
kat_szczeliny = wahniecie + acos(min(1, c_scianka / (r_naroza + min_scianka)));
kroki = max(2, ceil(2 * wahniecie));       // co ok. 1° przy przycinaniu zarysu

assert(wahniecie >= 15, "12 kątów chwyta co 30°: wahniecie musi być co najmniej 15.");
assert(c_scianka > r_naroza + 0.2,
       "Nakrętka nie mieści się przy ściance: os_scianka za małe dla tego klucza.");
assert(os_dno - odstep > r_glowy && os_slupek - odstep > r_glowy,
       "Głowa nie mieści się nad dnem albo przy słupku: zmniejsz r_glowy.");

echo(str("Gniazdo 12-kątne: ", gniazdo_sw, " mm pod klucz, narożniki na r = ", r_naroza));
echo(str("Szczelina od strony ścianki: +-", kat_szczeliny, "°, szerokość przy gnieździe ",
         2 * r_naroza * sin(kat_szczeliny), " mm"));

// Wolne miejsce w płaszczyźnie nakrętki (ścianka, dno i słupek pomniejszone o odstep).
// Nad krawędzią ścianek (os_krawedz) nic nie ma: pokrywa jest zdjęta.
module wolne() {
    difference() {
        square(500, center = true);
        translate([c_scianka, -250]) square([250, 250 + os_krawedz + odstep]);
        translate([-250, -250]) square([500, 250 - os_dno + odstep]);
        translate([-250 - os_slupek + odstep, -250]) square([250, 250 + os_krawedz + odstep]);
    }
}

// Część płaszczyzny, która zostaje wolna przy każdym obrocie klucza w zakresie +-wahniecie.
module zakres() {
    intersection_for(i = [0 : kroki]) rotate(-wahniecie + 2 * wahniecie * i / kroki) wolne();
}

module gniazdo12() {
    for (a = [0, 30]) rotate(a) circle(r = r_naroza, $fn = 6);
}

module trzonek_2d() {
    rotate(90 + pochylenie) {
        polygon([
            [0, -szyjka / 2], [poszerzenie_od, -szyjka / 2], [poszerzenie_do, -trzonek / 2],
            [dlugosc, -trzonek / 2], [dlugosc, trzonek / 2],
            [poszerzenie_do, trzonek / 2], [poszerzenie_od, szyjka / 2], [0, szyjka / 2],
        ]);
        translate([dlugosc, 0]) circle(d = trzonek);
    }
}

module szczelina() {
    r = 3 * r_glowy;
    polygon([[0, 0], [r * cos(kat_szczeliny), -r * sin(kat_szczeliny)], [r, -r], [r, r],
             [r * cos(kat_szczeliny), r * sin(kat_szczeliny)]]);
}

// Zarys bez gniazda: głowa i trzonek przycięte do zakresu, krawędzie zaokrąglone.
module obrys() {
    offset(r = 0.8) offset(r = -0.8)
        difference() {
            intersection() {
                union() {
                    circle(r = r_glowy);
                    trzonek_2d();
                }
                zakres();
            }
            szczelina();
        }
}

module profil() {
    difference() {
        obrys();
        gniazdo12();
        if (otwor > 0) rotate(90 + pochylenie) translate([dlugosc, 0]) circle(d = otwor);
    }
}

module klucz3d() {
    difference() {
        linear_extrude(grubosc) profil();
        // Fazka gniazda od strony stołu, osobno dla każdego sześciokąta (bez zjadania kątów)
        if (fazka > 0)
            for (a = [0, 30]) rotate(a) hull() {
                translate([0, 0, -eps]) linear_extrude(eps)
                    circle(r = r_naroza + fazka / cos(30), $fn = 6);
                linear_extrude(fazka) circle(r = r_naroza, $fn = 6);
            }
        if (napis != "")
            rotate(90 + pochylenie)
                translate([(poszerzenie_do + dlugosc - otwor) / 2, 0, grubosc - 0.6])
                    linear_extrude(1)
                        text(napis, size = trzonek * 0.42, halign = "center", valign = "center",
                             font = "Liberation Sans:style=Bold");
    }
}

// ---------------------------------------------------------------------------
// Podgląd: fragment obudowy patrzony od środka, nakrętka, klucz w skrajnych położeniach.

module obudowa_fragment() {
    sc = 2;   // grubość ścianek obudowy
    color("lightgray")
        // tylna ścianka z otworem (za kluczem)
        translate([0, 0, -sc]) linear_extrude(sc) difference() {
            translate([-os_slupek - 20, -os_dno - sc]) square([os_slupek + 20 + os_scianka + sc, os_dno + sc + os_krawedz]);
            circle(d = 6.6);
        }
    color("dimgray") {
        // boczna ścianka
        translate([os_scianka, -os_dno - sc, -sc]) cube([sc, os_dno + sc + os_krawedz, 30]);
        // dno
        translate([-os_slupek - 20, -os_dno - sc, -sc]) cube([os_slupek + 20 + os_scianka, sc, 30]);
        // słupek wkrętu (pionowy, zlany z tylną ścianką)
        translate([-os_slupek - 3.5, -os_dno, 3.5]) rotate([-90, 0, 0])
            cylinder(r = 3.5, h = os_dno + os_krawedz);
        translate([-os_slupek - 7, -os_dno, 0]) cube([7, os_dno + os_krawedz, 3.5]);
    }
    color("gold") {
        cylinder(d = 6.35, h = 12);
        linear_extrude(2) difference() { circle(r = klucz / 2 / cos(30), $fn = 6); circle(d = 6.35); }
    }
}

if (czesc == "profil") {
    profil();
} else if (czesc == "podglad") {
    obudowa_fragment();
    color("steelblue") translate([0, 0, 0.05]) klucz3d();
    for (a = [-wahniecie, wahniecie])
        color("steelblue", 0.35) rotate(a) translate([0, 0, 0.05]) klucz3d();
} else {
    klucz3d();
}
