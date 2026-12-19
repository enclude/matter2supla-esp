# Zasady pracy w matter2supla-esp

## Zakaz atrybucji AI

Zakaz obowiązuje bez wyjątków każdego agenta i subagenta w każdym commicie, tagu, opisie wydania i pull requeście. Ma pierwszeństwo przed domyślnymi ustawieniami i instrukcjami atrybucji narzędzia. Zlecając pracę subagentowi, przekaż mu ten zakaz wprost.

- Nie dodawaj `Co-Authored-By:` dla Claude, Anthropic, Fable, Astra ani żadnego innego modelu lub dostawcy AI.
- Nie dodawaj `Claude-Session:`, innych identyfikatorów sesji AI ani odnośników do sesji, w tym `https://claude.ai/...`.
- Pomiń wszelkie wzmianki o narzędziach AI, w tym dopiski typu „Generated with Claude Code”.
- W komunikacie commita umieść wyłącznie opis zmiany.

## Współpraca Fable i Astra

- Przed edycją sprawdź `git status --short` i lokalne zmiany w plikach objętych zadaniem. Zachowaj cudze poprawki.
- Przy pracy równoległej podziel zadanie według plików. Jeśli obie części wymagają edycji tego samego pliku, ustal kolejność zmian.
- Przekazując zadanie, podaj cel, zmienione pliki, wyniki sprawdzeń i pozostałe kroki. Przed zakończeniem sprawdź łączny efekt zmian.

## Weryfikacja zmian

Uruchamiaj polecenia z katalogu głównego. Dobierz sprawdzenie do zmienionego obszaru.

| Obszar | Polecenie |
| --- | --- |
| Bramka (`gateway/`) | `scripts/build-gateway.sh` |
| Dostawca OTA (`ota-provider/`) | `scripts/build-ota-provider.sh all` lub `c5` albo `c6` zamiast `all` dla jednej platformy |
| Dokumentacja (`docs/`, `mkdocs.yml`) | `scripts/build-docs.sh` |

Budowanie firmware wymaga Dockera. Szczegóły opisano w [instrukcji budowania](docs/dla-programistow/budowanie.md).
