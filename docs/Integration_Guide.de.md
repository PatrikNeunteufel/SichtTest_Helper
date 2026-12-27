[English](Integration_Guide.md) · **Deutsch**

# Eine Anwendung anbinden

Diese Anleitung zeigt, wie eine Anwendung von Sichttest steuerbar wird: welche Aktionen sie
anbietet, wie sie das Paket bezieht, was in ihren Quelltext, ihre Projektdatei und ihre Listen
gehört. Jede Regel, auf die sie sich bezieht, steht in der [Spezifikation](Specification.de.md);
die Dateien zum Kopieren liegen in [templates/](../templates/). Die Beispiele benutzen eine
Anwendung namens **MyApp**, wie die (englischen) Vorlagen.

Ohne all das arbeitet Sichttest schon als Checklisten-Werkzeug neben der Anwendung — die Anbindung
fügt nur hinzu, dass Punkte einer Liste Aktionen in ihr auslösen können.

## Überblick

| Schritt | Was | Ergebnis |
|---|---|---|
| 1 | Namen und Aktionen wählen | eine kurze Liste von Aktionen mit Schaltern |
| 2 | Paket beziehen | Köpfe beim Bauen; DLL und Tester neben der Exe |
| 3 | Aktionen im Code anmelden | `MyApp.exe --testing` verbindet sich mit dem Tester |
| 4 | Projektdatei schreiben | der Tester findet Listen, Ablage und Start |
| 5 | Listen schreiben | Punkte lösen Aktionen aus; der Text bleibt der Rückfall |
| 6 | wahlweise: Nachtest-Indikator | 🔴/🟡 an Schritten, deren Code sich geändert hat |
| 7 | ausprobieren | die Prüfungen am Ende dieser Anleitung |

## 1. Name und Aktionen

**Der Name** (`application`) ist der, unter dem sich MyApp beim Tester meldet. Listen und
Projektdatei benutzen denselben Namen. Einmal wählen; er erscheint in den Testlogs.

**Aktionen** sind, was eine Liste auslösen darf: eine Vorlage laden, ein Tab nach vorn holen, eine
Test-Datenbank einrichten. Die Namen gehören der Anwendung — `[a-z0-9_.]`, etwa `datei_oeffnen`,
`tab_zeigen`, `bearbeiten`. Das Werkzeug kennt keinen davon; es erfährt sie bei jedem Verbinden.

Gute Kandidaten sind die Handgriffe, die ein Tester sonst **vor** der eigentlichen Prüfung von Hand
täte (einen Zustand herstellen), nicht das, was geprüft wird: lautet die Prüfung „der Knopf
Bearbeiten schaltet das Bearbeiten ein“, soll die Liste ihn nicht über eine Aktion drücken. Je
Aktion entscheiden:

| Frage | Wenn ja |
|---|---|
| Kann sie etwas zerstören, das der Mensch vermissen würde (Tabs schließen, Ungespeichertes verwerfen) — ohne selbst zu fragen? | Schalter `STS_ASKS_FIRST`: der Tester fragt vorher |
| Räumt sie ab, statt herzustellen, gehört also nur an den Anfang eines neuen Laufs? | Schalter `STS_FIRST_RUN_ONLY`: entfällt beim Fortsetzen |
| Öffnet sie einen Dialog in MyApp, dauert also so lange, wie der Mensch braucht? | Schalter `STS_WAITS_FOR_HUMAN`: keine Frist. Nie zusammen mit `STS_ASKS_FIRST` |
| Endet MyApp nach der Antwort oder startet neu? | Schalter `STS_ENDS_APPLICATION`: der Tester wartet auf die neue Verbindung |

Zwei Regeln machen fortgesetzte Läufe möglich:

- **Aktionen der Vorbereitung sind wiederholbar.** Beim Fortsetzen bereitet der Tester erneut vor
  (ohne `STS_FIRST_RUN_ONLY`). Eine Aktion, die eine Datei öffnet, antwortet `ok`, wenn die Datei
  schon offen ist.
- **Nie `ok` ohne Ergebnis.** Eine Aktion, die einen Zustand herstellt, antwortet `error`, wenn der
  Mensch ablehnt oder etwas scheitert, und meldet den Zustand (Schritt 3). Der Tester verlässt sich
  darauf.

Antworten sind `ok`, `error` (gescheitert, mit einem Text, der sagt, warum) oder `invalid`
(Argumente passen nicht). Der Text der Antwort erscheint im Tester.

## 2. Paket beziehen

[templates/sichttest.pin](../templates/sichttest.pin) in den Root des Repos kopieren und Version
und Prüfsumme setzen (aus der `.zip.sha256` des Release). Dann eines von beiden:

- **Mit CMakeCraft** (ab v0.10.0):
  [templates/integration/Solution.external.json](../templates/integration/Solution.external.json)
  in `Solution.json` einfügen und `"sichttest"` unter `externals` der Exe nennen, die die Aktionen
  anmeldet.
- **Ohne CMakeCraft:** `CMakeCraftPackage.cmake` unverändert aus dem Repo von CMakeCraft nach
  `cmake/` kopieren, [templates/integration/sichttest.cmake](../templates/integration/sichttest.cmake)
  daneben legen, `MyApp` durch das eigene Target ersetzen und nach `add_executable` mit
  `include()` einbinden.

In beiden Fällen bekommt das Target den Include-Pfad und das Define `SICHTTEST_AVAILABLE`, nichts
wird gelinkt, und `SichttestControl2.dll` samt Ordner `sichttest\` (der Tester mit seinem eigenen
Qt) wird beim Bauen neben die Exe kopiert. Lässt sich das Paket nicht holen, warnt der Configure,
und MyApp baut ohne Steuerung. Den Zwischenspeicher (`.externals/` oder das eigene `CACHE_DIR`)
nicht versionieren.

Zur Entwicklung gegen einen lokalen Bau dieses Repos mit
`-DSICHTTEST_LOCAL_DIR=<Pfad zu out/package/sichttest-vX.Y.Z-win64>` konfigurieren; der Pin gilt
dann nicht.

## 3. Aktionen im Code anmelden

[templates/integration/SichttestIntegration.hpp](../templates/integration/SichttestIntegration.hpp)
und [.cpp](../templates/integration/SichttestIntegration.cpp) kopieren und anpassen. Die Vorlage ist
für Qt (`sichttest_control_qt.hpp`); ohne Qt gibt es `sichttest_control.hpp`, deren Klasse
`sichttest::Session` die Argumente als JSON-Text übergibt.

Worauf es ankommt:

- **Eine `.cpp`, hinter `#ifdef SICHTTEST_AVAILABLE`.** Die Köpfe binden `<windows.h>` ein; aus
  eigenen Köpfen heraushalten. Ohne das Define übersetzt die Datei zu nichts.
- **Nur bei `--testing`.** `sichttest::Control::load("MyApp", version, &reason)` lädt die DLL aus
  dem Ordner der Exe; fehlt sie oder passt sie nicht, kommt nichts zurück — `reason` einmal zeigen
  und weiterlaufen.
- **Erst anmelden, dann verbinden.** `registerAction(name, beschreibung, parameterHinweis, rueckruf,
  schalter)` je Aktion, danach `connect()`. `connect()` erst rufen, wenn MyApp gesteuert werden
  kann (nach dem Wiederherstellen des Startzustands): vorher läuft kein Rückruf, danach laufen alle
  im GUI-Thread.
- **Zustände melden**, die die Anwendung herstellt und abräumt: `reportState("test_db", true,
  name)` beim Herstellen, `reportState("test_db", false)` wenn er weg ist — auch für einen Zustand,
  der aus einer früheren Sitzung übrig ist. Der Tester bietet dann die passende Nachbereitung von
  selbst an.
- **Wahlweise:** `onEnd([](bool orderly) { … })` meldet, dass der Tester gegangen ist.
- **Pfade kommen unverändert an.** Ein Pfad-Argument ist genau das, was in der Liste steht; in
  MyApp auflösen (der Aufruf trägt dazu `base`, den Root des Projekts, als Angebot) und ablehnen,
  was nicht geöffnet werden soll.

Eine Anwendung, die je Exe nur eine Instanz zulässt: startet der Tester MyApp selbst (`start` in
der Projektdatei), während MyApp schon ohne `--testing` läuft, endet der zweite Start sofort; der
Tester meldet dann „gestartet, aber nicht verbunden“.

## 4. Die Projektdatei

[templates/.sichttest/sichttest.project.json](../templates/.sichttest/sichttest.project.json) nach
`.sichttest/sichttest.project.json` im Root des Repos kopieren und versionieren. Alle Pfade gelten
ab dem Root des Repos.

- `application`: der Name aus Schritt 1.
- `start`: die Exe und `["--testing"]`, damit der Tester MyApp selbst starten kann.
- `lists`: die Ordner mit den Listen, je mit ihrer Ablage `storage` (für Testlogs, Reports, Screenshots
  und `test-results.sqlite`). Die Ablagen in `.gitignore` aufnehmen, wenn Ergebnisse lokal
  bleiben sollen.
- `mapping`: nur, wenn die JSON-Listen die Felder `setup.*`, `tab`, `restart`, `sql`, `test_db`,
  `test_db.end` benutzen oder eigene Link-Schemata gewünscht sind (Schritt 5). Sonst weglassen.

## 5. Listen

**Markdown** ([templates/Sichttest_List.de.md](../templates/Sichttest_List.de.md)): eine
gewöhnliche Checkliste; eine Aktion ist ein Code-Stück `` `action: <name> [schlüssel=value …]` `` im
Punkt, zu dem sie gehört. Ein Punkt mit dem Titel **Prepare …** oder **Vorbereiten …** ist eine Vorbereitung ohne
Urteil; `` `action: @A0` `` übernimmt die Aktionen des Punkts `A0`. Die
deutsche Form der festen Wörter wird weiter gelesen
([Spezifikation §7.2](Specification.de.md#72-die-deutsche-form)).

**JSON** ([templates/List.testprotocol.json](../templates/List.testprotocol.json)):
`preparation` und `teardown` an der Wurzel, `actions` je Schritt, jede Aktion mit `action`,
`arguments` und `text` (der Handgriff). Eine Nachbereitung mit `"when": "test_db"` wird nur
angeboten, solange MyApp diesen Zustand als stehend meldet.

Jeden Punkt so schreiben, dass ein Mensch ihn **ohne** die Aktion tun kann: der Text ist, was
erscheint, wenn MyApp nicht verbunden ist oder eine Aktion scheitert. Und den geprüften Handgriff
dem Menschen lassen — Aktionen stellen her, der Mensch prüft.

**Ein vorhandenes JSON-Format.** Hat MyApp schon Testlisten mit Feldern wie `setup.open`, `tab`,
`restart` oder `test_db`, bleiben sie: das Werkzeug liest diese Felder, und `mapping` in der
Projektdatei sagt, welche Aktion der Anwendung jedes auslöst. Jeder Schlüssel von `mapping` ist
zugleich ein Link im Text des Schritts — mit `"datei": "datei_oeffnen pfad"` öffnet der Text
`[Vorlage](datei:configs/a.json)` die Datei mit einem Klick in MyApp. Ein vollständiges Beispiel
liegt in [examples/project/](../examples/project/).

## 6. Wahlweise: Nachtest-Indikator

Nennt die Projektdatei `weighting`, zeigt der Tester an jedem offenen Schritt, wie dringend er
wieder zu prüfen ist.

- **Hand-Datei** ([templates/test-weighting.json](../templates/test-weighting.json)): Bereiche
  von MyApp mit `weight`, `changed` und `paths`; Schritte nennen ihre Bereiche im Feld `areas`
  (JSON-Listen). Wer den Code ändert, zieht `changed` nach; `retest_steps` erzwingt den Nachtest
  einzelner Schritte.
- **git-Datei:** schreibt der Hook aus dem Paketordner `tools/`; `install_hooks.ps1` einmal je
  Klon aufrufen (braucht Python). Sie ist rechnerlokal — nicht versionieren.

## 7. Ausprobieren

1. MyApp bauen. Neben `MyApp.exe` liegen `SichttestControl2.dll` und der Ordner `sichttest\`;
   das Configure-Log nennt das Paket.
2. `MyApp.exe --testing` starten. Der Tester öffnet sich von selbst (oder verbindet sich mit einem
   laufenden) und zeigt die Listen des Projekts; seine Statuszeile nennt MyApp und ihre Version.
3. Eine Liste mit Aktionen öffnen: die Knöpfe ▶ sind aktiv. Unbekannte Aktionsnamen werden beim
   Laden der Liste gemeldet.
4. MyApp ohne `--testing` starten: nichts wird geladen, nichts öffnet sich.

| Anzeichen | Ursache |
|---|---|
| `--testing` meldet, die DLL fehle | das Paket wurde beim Configure nicht gefunden (siehe Warnung), oder die Exe wurde nach dem Wechsel des Pins nicht neu gebaut |
| der Tester meldet die Fassungen als unverträglich | der Pin von MyApp ist für den Tester zu alt oder zu neu; Pin heben oder Tester erneuern |
| „gestartet, aber nicht verbunden“ | MyApp läuft schon ohne `--testing`, oder `connect()` wird nie erreicht |
| „Die Projektdatei … liegt nicht in einem Ordner .sichttest.“ | die Projektdatei liegt nicht in einem Ordner namens `.sichttest` |
| alte DLL nach dem Wechsel der Version | die Exe neu bauen; wurde unter derselben Version neu geschnürt, `.externals/sichttest/<version>/` löschen |
| eine Aktion tut nichts, am Punkt steht „von Hand:“ | MyApp hat `error`, `unknown` oder `invalid` geantwortet; der Grund steht rot am Punkt und im Testlog unter `actions` |

## Aktualisieren

Version und Prüfsumme in `sichttest.pin` ändern, konfigurieren, bauen. Die Schnittstelle ist
versioniert (§5 der Spezifikation): eine Anwendung, die gegen ältere Köpfe übersetzt ist, läuft mit
einer neueren DLL derselben großen Fassung weiter, und der Tester spricht die aktuelle und die
vorige Fassung des Protokolls. [CHANGELOG.de.md](../CHANGELOG.de.md) sagt, was je Version dazukam.

### Von S 1 (bis v0.4.0) auf S 2

S 2 hat die Aufrufe von S 1.1 unter englischen Namen. Bis der Pin gehoben wird, ändert sich nichts:
der Tester spricht weiter mit einer DLL von v0.4.0. Mit dem Heben in einem Zug umbenennen:

| S 1 | S 2 |
|---|---|
| `sichttest_steuerung.h`, `.hpp`, `_qt.hpp` | `sichttest_control.h`, `.hpp`, `_qt.hpp` |
| `SichttestSteuerung1.dll`; `SICHTTEST_VORHANDEN` | `SichttestControl2.dll`; `SICHTTEST_AVAILABLE` |
| `Steuerung`, `Sitzung`, `Ergebnis`, `Fassung` | `Control`, `Session`, `Result`, `Version` |
| `lade`, `aktion`, `verbinde`, `pumpe`, `setzeWecker` | `load`, `registerAction`, `connect`, `pump`, `setWaker` |
| `melde`, `meldeZustand`, `beiEnde` | `notify`, `reportState`, `onEnd` |
| `zustand`, `letzterFehler`, `fassung` (`.produkt`) | `state`, `lastError`, `version` (`.product`) |
| `ok`, `fehler`, `ungueltig` | `ok`, `error`, `invalid` |
| `STS_FEHLER`, `STS_UNBEKANNT`, `STS_UNGUELTIG`, `STS_UNVERTRAEGLICH`, `STS_KEIN_TESTER` | `STS_ERROR`, `STS_UNKNOWN`, `STS_INVALID`, `STS_INCOMPATIBLE`, `STS_NO_TESTER` |
| `STS_FRAGT_NACH`, `STS_NUR_ERSTLAUF`, `STS_WARTET_AUF_MENSCH`, `STS_BEENDET_ANWENDUNG` | `STS_ASKS_FIRST`, `STS_FIRST_RUN_ONLY`, `STS_WAITS_FOR_HUMAN`, `STS_ENDS_APPLICATION` |
| `STS_GETRENNT`, `STS_VERBINDET`, `STS_VERBUNDEN`, `STS_ABGELEHNT` | `STS_DISCONNECTED`, `STS_CONNECTING`, `STS_CONNECTED`, `STS_REJECTED` |
| `sts_oeffne`, `sts_melde_aktion`, `sts_setze_wecker`, `sts_verbinde`, `sts_pumpe`, `sts_schliesse` | `sts_open`, `sts_register_action`, `sts_set_waker`, `sts_connect`, `sts_pump`, `sts_close` |
| `sts_antwort_text`, `sts_melde`, `sts_melde_zustand`, `sts_bei_ende` | `sts_set_reply_text`, `sts_notify`, `sts_report_state`, `sts_on_end` |
| `sts_zustand`, `sts_letzter_fehler`, `sts_fassung` | `sts_state`, `sts_last_error`, `sts_version` |
| Argumente, die Aktionen vom Tester bekommen: `wert`, `fortgesetzt` | `value`, `resumed` |

**Die letzte Zeile meldet der Compiler nicht:** Die Schlüssel sind Zeichenketten. Den Code jeder Aktion,
die ihre Argumente liest, nach `wert` und `fortgesetzt` durchsuchen, nicht nur die Anbindung selbst.

Die Namen der Aktionen und ihre eigenen Argumente bleiben. Ein Tester bis v0.4.0 lehnt eine
Anwendung mit S 2 ab und sagt es. `SichttestSteuerung1.dll` neben der Exe löschen; das Verteilen
entfernt sie nicht. Die DLL nennt ihre Gründe jetzt auf Englisch.
