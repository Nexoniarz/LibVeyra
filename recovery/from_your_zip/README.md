# Vortex Browser – odzyskane fragmenty

Źródło: sześć rekordów z vortex-recovered.tar.gz, pochodzących z NVMe.

- 8 ciągłych fragmentów C++ z 8 plików: 661 wierszy (w tym puste), 35591 bajtów UTF-8.
- Dodatkowe nieciągłe wyniki rg w search_hits/; mogą się pokrywać z fragmentami.
- Jedna operacja Edit dla spec_only.cc, w dwóch wariantach old/new. Nie ma dowodu wykonania zmiany. Duplikat z drugiego rekordu potwierdza treść żądania.
- Fragment dokumentacji docs/deferred.md oraz niekompletny test WPT, osobno.

Każdy fragment zachowuje tekst odczytany z JSON bez dopisywania kodu i bez dodawania nagłówków do treści. Numery linii odnoszą się do poleceń sed, nie do końcowej wersji projektu. Fragment replaced.cc kończy się zamknięciem namespace; zakres 155–321 wywnioskowano z 167 zwróconych linii, mimo żądania 155–330.

Nie ma tu pełnych plików C++ ani projektu nadającego się do zbudowania. Pliki z różnych godzin mogą pochodzić z różnych rewizji. Nie należy traktować wariantu new jako zatwierdzonego stanu. Nie sklejałem nieciągłych fragmentów ani nie rekonstruowałem brakującej logiki.

manifest.json zawiera ścieżki, zakresy, offsety, daty i SHA-256 każdego wyodrębnionego pliku. Powtórzenie hints.cc 470–490 jest identyczne z podzbiorem 465–500 i nie zostało zapisane drugi raz.
