[English](CHANGELOG.md) · **Deutsch**

# Änderungen

Jede Version ist ein Git-Tag `vX.Y.Z`; ab v0.2.0 trägt ein Release auf GitHub das Paket
`sichttest-vX.Y.Z-win64.zip` (Köpfe, DLL, Tester). Schnittstelle **S** und Protokoll **P** haben
eigene Nummern ([Spezifikation §5](docs/Specification.de.md#5-drei-nummern-zwei-davon-werden-geprüft)).

## Unveröffentlicht

- Die Vorlage `sichttest.pin` verweist auf v0.5.0. Die Anleitung zur Anbindung weist darauf hin, dass der Compiler die
  umbenannten Schlüssel `wert` und `fortgesetzt` nicht meldet
  ([Von S 1 auf S 2](docs/Integration_Guide.de.md#von-s-1-bis-v040-auf-s-2)).

## v0.5.0 — 2026-12-27 · S 2.0 · P 2.0

- Dokumentation englisch als Standard, deutsch daneben (`.de.md`). Neu: die
  [Spezifikation](docs/Specification.de.md) (ersetzt `docs/Konzept_Steuerung.md`), die
  [Anleitung zur Anbindung](docs/Integration_Guide.de.md), [templates/](templates/) für
  Anwendungen, ein Beispielprojekt in [examples/project/](examples/project/),
  [Veröffentlichen](docs/Releasing.de.md) (ersetzt `docs/GitHub_Einrichtung.md`). `beispiele/`
  heißt jetzt `examples/`.
- Code auf Englisch: Dateinamen, Bezeichner und Kommentare des Werkzeugs, der DLL, der Anwendungen für den
  Selbsttest und des git-Hooks, auch die Ausgabe des Selbsttests.
- **Fenster auf Deutsch oder Englisch:** Auswahl oben rechts, wirksam beim nächsten Start; Vorgabe bleibt
  Deutsch. Report und freie Texte im Testlog folgen der Sprache, Schlüssel und Status nicht
  ([Spezifikation §6.9](docs/Specification.de.md#69-sprache)). Auch die Knöpfe der Dialoge (Ja, Nein) folgen ihr.
- **Schnittstelle S 2.0:** englische Namen für Header, Klassen, Aufrufe und Schalter (`sichttest_control_qt.hpp`,
  `sichttest::Control::load`, `STS_ASKS_FIRST`, Define `SICHTTEST_AVAILABLE`); die Aufrufe sind die von S 1.1. Die
  DLL heißt `SichttestControl2.dll` und nennt ihre Gründe auf Englisch. Anwendungen stellen um, wenn sie ihren Pin
  heben ([Tabelle](docs/Integration_Guide.de.md#von-s-1-bis-v040-auf-s-2)).
- **Protokoll P 2.0:** englische Namen für Nachrichten, Felder, Schalter und Status. Der Tester spricht P 1 und
  P 2, Anwendungen mit v0.2.0 bis v0.4.0 laufen also weiter
  ([Spezifikation §4.1](docs/Specification.de.md#41-die-deutsche-form-p-1)). Anwendungen mit P 2 bekommen `value` und
  `resumed` statt `wert` und `fortgesetzt`. Ein Tester bis v0.4.0 lehnt eine Anwendung mit P 2 ab und nennt den
  Grund.
- **Projektdatei und Listen auf Englisch:** `sichttest.project.json` (`schema` 2) mit `application`,
  `lists`, `mapping`, …; `*.testprotocol.json`; in Markdown `` `action: …` ``, `**Application:**` und
  **Prepare**. Die deutsche Form wird weiter gelesen, samt Dateinamen; bestehende Dateien müssen sich nicht
  ändern ([Spezifikation §7.2](docs/Specification.de.md#72-die-deutsche-form)). Neue Dateien brauchen einen
  Tester ab v0.5.0. Ein Punkt, dessen Titel mit dem Wort „Prepare“ beginnt, ist jetzt eine Vorbereitung.
  Vorlagen und Beispiele tragen die englische Form; `test-gewichtung.json` heißt dort `test-weighting.json`.
- **Testlog auf Englisch:** `control`, `states`, `step_actions`, `orphaned`; ausgelöste Aktionen mit
  `action` und `arguments`; Status `error`, `unknown`, `invalid`, `timeout`, `disconnected`, `skipped`,
  `cancelled`. Ältere Testlogs lassen sich fortsetzen und ansehen; beim nächsten Schreiben werden sie
  englisch.
- **Neue Ergebnis-DB** `test-results.sqlite` mit `test_run` und `test_step`. Die Läufe aus
  `testergebnisse.sqlite` werden aus ihren Testlogs übernommen; jene Datei wird nur gelesen
  ([Spezifikation §6.6](docs/Specification.de.md#66-ergebnis-db)). Eine `.gitignore`, die die DB beim
  Namen nennt, braucht den neuen.
- **Kommandozeile auf Englisch:** `--check`, `--snapshot`, `--selftest`, `--control` statt `--pruefe`,
  `--schnapp`, `--selbsttest`, `--steuerung`; nur der letzte wird weiter angenommen. Ein unbekannter Schalter
  gibt den Aufruf aus und endet mit 2, statt das Fenster zu öffnen.
- **Paket:** der Ordner `werkzeuge/` heißt `tools/`, der Hook `weighting_autoupdate.py`. Nach dem Wechsel der
  Version `install_hooks.ps1` erneut aufrufen; es ersetzt die Hooks der früheren.
- Die DLL liest `SICHTTEST_CHANNEL` und weiterhin `SICHTTEST_KANAL`. Die Einstellungen des Fensters haben
  englische Namen und werden einmal übernommen. Die Anwendungen für den Selbsttest heißen `ControlProbe` und
  `ControlProbeQt`.
- Build: CMakeCraft v0.21.0 (baut die deutschen Texte in den Tester ein; MSVC kompiliert parallel mit `/MP8` und mit `/bigobj`; die Konfiguration `Testing` ist optimiert, mit Asserts und Debug-Info). `CMakeLists.txt` ruft jetzt `project(SichtTest_Helper LANGUAGES NONE)` auf, Pflicht seit v0.13.0. `CMakePresets.json` ist auf dem Stand von v0.20.0: Die Visual-Studio-Presets nennen den Generator `Visual Studio 18 2026` und brauchen CMake ab 4.2. `CMakeCraftBootstrap.cmake` ist die Vorlage aus v0.20.0: Scheitert das Holen, steht die Meldung von git dabei.

## v0.4.0 — 2026-10-11 · S 1.1 · P 1.1

- **Zustände der Anwendung:** `sts_melde_zustand` / `meldeZustand` meldet einen benannten Zustand
  (etwa eine Test-Datenbank); eine Nachbereitung mit `"wenn": "<zustand>"` wird angeboten, solange
  er steht, auch gleich nach dem Verbinden. `sts_bei_ende` / `beiEnde` meldet der Anwendung, dass
  der Tester gegangen ist. Das Testlog führt `zustaende`. Anwendungen mit Köpfen S 1.0 laufen
  weiter.
- `{fortgesetzt}` als Wert in den Argumenten jeder Aktion.
- **Build am Urteil:** jeder bewertete Schritt trägt die Exe und ihren Zeitstempel; verwaiste
  Urteile (Schritte, die die Liste nicht mehr kennt) bleiben im Testlog.
- **Ergebnis-DB** `testergebnisse.sqlite` je Ablage; Fenster **Statistik…**; ältere Läufe öffnen
  nur zum Ansehen und lassen sich fortsetzen oder bearbeiten; **Ältere Testlogs einlesen** nimmt
  Testlogs auf, die die DB nicht kennt.
- **Nachtest-Indikator** (🔴/🟡) aus `gewichtung` der Projektdatei, mit Hand- und git-Schicht,
  **↷ Unkritische überspringen** und einem git-Hook im Paket (`werkzeuge/`).
- **Befund-Archiv:** `history[]` je Schritt, abgeheftet per Knopf und von selbst; abgeschlossene
  Läufe sind bearbeitbar.
- **Links:** jeder Schlüssel der `abbildung` ist ein Link im Text des Schritts; der Tab eines
  Schritts ist ein Link unter seinem Titel.
- `rated_at` (Zeitpunkt des Urteils): der Indikator vergleicht gegen den Tag des Urteils; das
  letzte Ergebnis eines Schritts ist sein jüngstes Urteil.
- Fenster: Teiler zwischen Schritttext und Bemerkung; Listenwahl und Schrittliste zeigen zuerst den
  Titel.
- Ein Report je Lauf; `summary.open` zählt Vorbereitungen nie.

## v0.3.6 — 2026-10-10

- Schließen nach bloßer Vorbereitung (noch nichts bewertet) bietet die Nachbereitung an.

## v0.3.5 — 2026-10-10

- `test_db.active` im Testlog; vorbelegter Schlüssel `fortgesetzt` in der `abbildung`.
- Vor jedem Aufruf erlaubt der Tester der Anwendung, nach vorn zu kommen.

## v0.3.4 — 2026-10-10

- Ein abgeschlossener Lauf wird nicht mehr fortgesetzt: das Öffnen seiner Liste beginnt einen
  neuen.
- `build` bleibt erhalten, wenn ein Lauf ohne Verbindung fortgesetzt wird.

## v0.3.3 — 2026-10-09

- Das Testlog nennt die verbundene Anwendung und die DLL (Block `steuerung`).

## v0.3.2 — 2026-10-09

- Die Rückfrage vor Aktionen mit `STS_FRAGT_NACH` hat den Haken „In dieser Sitzung nicht mehr
  fragen“.
- Nach dem Ende der Anwendung bietet der Tester **Tester beenden** an.

## v0.3.1 — 2026-10-09

- Die Köpfe nennen die Fassung der geladenen DLL (`fassung()`).

## v0.3.0 — 2026-10-09

- Die Projektdatei liegt unter `.sichttest/sichttest.projekt.json`; ihre Pfade gelten ab dem Root
  des Projekts.

## v0.2.0 — 2026-10-09 · S 1.0 · P 1

- **Steuerung der geprüften Anwendung:** DLL `SichttestSteuerung1.dll` mit der C-Schnittstelle
  S 1.0, Köpfe für C++ und Qt; der Tester lauscht auf einer benannten Pipe (P 1).
- Aktionen in Listen (Markdown `aktion:`, JSON `vorbereitung` / `aktionen` / `nachbereitung`),
  Knöpfe ▶, der Handgriff als Rückfall.
- Projektdatei; Felder des JSON-Formats, die über die `abbildung` zu Aktionen werden.
- Erstes Paket und Release, gebaut mit CMakeCraft v0.10.0.

## v0.1.0 — 2026-10-08

- Das Werkzeug als eigenes Projekt: Markdown-Checklisten und `*.testprotokoll.json` abhaken,
  Testlog, Report und Screenshots schreiben.
