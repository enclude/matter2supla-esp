# Pisanie dokumentacji

Dokumentacja jest w katalogu `docs/` repozytorium i powstaje w [Material for MkDocs](https://squidfunk.github.io/mkdocs-material/). Każdy push do `main`, który ją zmienia, buduje i publikuje stronę przez workflow **docs** (`.github/workflows/docs.yml`) na GitHub Pages.

## Wzór

Układ działów (Pierwsze kroki, Instrukcja, Informacje, Dla programistów) i sposób publikacji wzorujemy na dokumentacji [Z2S Gateway](https://lsroka76.github.io/Z2S_Library/), żeby projekty w ekosystemie SUPLA czytało się podobnie. Różnice: piszemy po polsku, a wygląd (kolory, kroje pisma) jest taki jak na stronie wgrywania <https://matter2supla-esp.zjawa.tech>.

## Pliki wspólne ze stroną wgrywania

Kroje pisma i ikona nie są trzymane w `docs/` drugi raz. Przed budową skrypt kopiuje je z `webflasher/site/` do `docs/wspolne/` (katalog pominięty w gicie). Wygląd strony jest w `docs/css/m2s.css`.

## Podgląd na własnym komputerze

```bash
scripts/build-docs.sh serve     # podgląd pod http://127.0.0.1:8000, odświeża się po zapisie pliku
scripts/build-docs.sh           # budowa do katalogu site/ (tak jak w GitHub Actions, z --strict)
```

Skrypt używa `mkdocs` z systemu, a gdy go nie ma, obrazu Dockera `squidfunk/mkdocs-material`.

Budowa z `--strict` kończy się błędem przy martwym odnośniku między stronami albo do nagłówka, więc uruchom ją przed wypchnięciem zmian.

## Styl

- **Krótkie zdania**, jedna myśl w zdaniu. Część czytelników korzysta z tłumacza w przeglądarce.
- **Jedno słowo na jedną rzecz.** Jeśli strona mówi „kanał”, nie zamieniaj go dalej na „endpoint” ani „urządzenie”.
- **Napisy z panelu dokładnie jak na ekranie**: w cudzysłowie „Utwórz sieć Thread” albo jako kod. Adresy stron, polecenia i nazwy plików jako kod (`/matter`, `m2s list`).
- **Pisz, co robi czytelnik i co się wtedy dzieje**, nie jak działa kod. Szczegóły kodu idą do działu „Dla programistów”.
- **Zaznaczaj stan sprawdzenia.** Jeśli coś nie było sprawdzone na sprzęcie, napisz to wprost („niesprawdzone na sprzęcie”) i podaj, na czym sprawdzono resztę.
- **Otwarte pytania** oznaczaj komentarzem HTML (`<!-- TODO: ... -->`); nie widać go na stronie.
- Odnośniki między stronami pisz jako ścieżki względne do plików `.md` (działają i na stronie, i w podglądzie na GitHubie).

## Nowa strona

1. Dodaj plik `.md` w odpowiednim dziale.
2. Dopisz go w `nav` w `mkdocs.yml`.
3. Jeśli zastępuje starą stronę albo zmienia jej adres, popraw odnośniki w `README.md` i na stronie wgrywania (`webflasher/site/`).
