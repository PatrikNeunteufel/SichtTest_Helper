[English](README.md) · **Deutsch**

# SichtTest_Helper

**Sichttest** ist ein eigenständiges Programm, mit dem ein Mensch Sichttests
durchführt. Es zeigt eine Liste Punkt für Punkt und nimmt je Punkt ein Urteil
auf — **Pass**, **Pass mit Befund**, **Fail** oder **Überspringen** —, dazu
eine Bemerkung und Screenshots. Das Ergebnis ist ein Testlog und ein Report,
die ein Mensch und Claude lesen. Das Programm läuft **neben** der Anwendung,
die geprüft wird, und braucht von ihr nichts.

**Zusätzlich** kann Sichttest die geprüfte Anwendung steuern: eine Vorlage
laden, ein Tab oder Panel nach vorn holen, einen Zustand herstellen. Dafür
bindet die Anwendung eine kleine DLL ein, die dieses Projekt mitliefert, und
meldet ihre Aktionen an; die Listen nennen dann je Punkt, was auszulösen ist.
Ohne die DLL arbeitet das Werkzeug wie bisher, und auch mit ihr bleibt jeder
Handgriff als Text stehen — das Urteil fällt immer der Mensch.

- **Eine Anwendung anbinden:** [docs/Integration_Guide.de.md](docs/Integration_Guide.de.md), Vorlagen
  zum Kopieren in [templates/](templates/)
- **Verbindliche Beschreibung** von Schnittstelle, Protokoll, Listenformat und Projektdatei:
  [docs/Specification.de.md](docs/Specification.de.md) (maßgeblich ist die englische Fassung)
- **Was je Version dazukam:** [CHANGELOG.de.md](CHANGELOG.de.md)

Das Fenster gibt es auf Deutsch und Englisch; Vorgabe ist Deutsch, die Wahl steht oben rechts im Fenster
([Spezifikation §6.9](docs/Specification.de.md#69-sprache)).

**Gebaut wird mit [CMakeCraft](https://github.com/PatrikNeunteufel/CMakeCraft):**
Das Build-System liegt nicht im Repo, es wird beim Configure in der Version aus
`cmakecraft.pin` geholt. Was gebaut und geschnürt wird, steht allein in
`Solution.json`. Anwendungen, die selbst mit CMakeCraft (ab v0.10.0) bauen,
beziehen das fertige Paket von hier als External der Art `archive`; Anwendungen ohne
CMakeCraft nehmen die eigenständige Datei `CMakeCraftPackage.cmake`.

## Aufbau

```
SichtTest_Helper/
├── CMakeLists.txt              Einstieg, holt CMakeCraft
├── CMakeCraftBootstrap.cmake   Bezug des Build-Systems
├── cmakecraft.pin              gepinnte CMakeCraft-Version
├── CMakePresets.json           Presets
├── CMakeUserPresets.json       lokal: QT_ROOT (nicht versioniert)
├── Solution.json               was gebaut und geschnürt wird, Version
├── CHANGELOG.md                was je Version dazukam (englisch, dazu .de.md)
├── LICENSE, LICENSE-MIT, LICENSE-APACHE
├── docs/                       Spezifikation, Anleitung zur Anbindung, Veröffentlichung
├── examples/                   Listen in Markdown und JSON, eine mit Aktionen, eine Projektdatei
├── templates/                  Vorlagen für eine Anwendung: Projektdatei, Listen, Pin, Anbindung
├── tools/                      git-Hook des Nachtest-Indikators (auch im Paket)
├── packaging/VERSION.in        Schablone der Datei VERSION im Paket
├── projects/exec/Sichttest/src/        das Werkzeug
│   ├── main.cpp                Fenster, Aufrufe, Selbsttest
│   ├── Protocol.hpp/.cpp       Listen lesen, Testlog und Report schreiben (ohne Widgets)
│   ├── Project.hpp/.cpp        die Projektdatei sichttest.project.json
│   ├── Results.hpp/.cpp        die Ergebnis-DB einer Ablage
│   ├── Indicator.hpp/.cpp      der Nachtest-Indikator
│   ├── AppControl.hpp/.cpp     Anwendungen annehmen, Aktionen aufrufen
│   ├── Language.hpp/.cpp       die Sprache des Fensters
│   └── Channel.hpp/.cpp        die Pipe, auf der das Werkzeug lauscht
├── projects/exec/Sichttest/translations/   die deutschen Texte (sichttest_de.ts)
├── projects/libs/SichttestControl/   die DLL für die geprüfte Anwendung (ohne Qt)
│   ├── include/                die drei Köpfe: C, C++, Qt
│   └── src/                    Kanal, Protokoll, Schnittstelle
└── projects/exec/ControlProbe/, ControlProbeQt/   kleine Anwendungen für den Selbsttest
```

Die Dokumente gibt es englisch (Standard) und deutsch (`.de.md` daneben).

Lokal und nicht versioniert: `out/`, `.externals/` (geholtes CMakeCraft),
`CMakeUserPresets.json`, `CLAUDE.md`, `.claude/`, `sichttest-logs/`.

## Bauen

```bash
cmake --preset windows-ninja-release-clang
```

```bash
cmake --build --preset build-ninja-release-clang
```

Das baut alle Targets: das Werkzeug, die DLL `SichttestControl2.dll` und die zwei Gegenproben,
die der Selbsttest braucht.

Exe: `out/build/windows-ninja-release-clang/exec/Sichttest/bin/Release/Sichttest.exe`

Voraussetzung: CMake ab 3.26; `QT_ROOT` zeigt auf ein Qt-6-Kit (lokal in
`CMakeUserPresets.json`, etwa `C:/Qt/6.10.1/msvc2022_64`). CMakeCraft wird beim
Configure in der Version aus `cmakecraft.pin` nach `.externals/` geholt.

Prüfen: `Sichttest.exe --selftest <leerer Ordner>` endet mit Exit-Code 0.

Das Paket für die Anwendungen (Köpfe, DLL, Werkzeug mit seinem Qt) schnürt

```bash
cmake --build --preset build-ninja-release-clang --target package_sichttest
```

nach `out/package/`. Ablauf einer Veröffentlichung: [docs/Releasing.de.md](docs/Releasing.de.md).

## Aufruf

```bash
Sichttest [datei|ordner|projektdatei]
Sichttest --check <datei>
Sichttest --snapshot <png> [datei|ordner]
Sichttest --selftest <leerer ordner>
Sichttest --control
```

- Ohne Argument: der zuletzt benutzte Ordner und das zuletzt benutzte
  Protokoll; beim ersten Start der Ordner `.claude/handover`, vom
  Arbeitsverzeichnis oder vom Ort der Exe aufwärts gesucht.
- Liegt im Ordner oder darüber ein Ordner `.sichttest` mit einer
  `sichttest.project.json`, gelten deren Listen und Ablage (siehe „Projektdatei").
- Eine ausdrücklich genannte Projektdatei muss ebenfalls in einem Ordner
  `.sichttest` liegen; ihr Name ist frei, muss aber auf `.project.json` enden.
- `--control`: so startet die DLL der geprüften Anwendung das Werkzeug, wenn
  keines lauscht. Es öffnet dann die Listen des Projekts dieser Anwendung.
- `--check` gibt die erkannten Schritte auf die Standardausgabe.
- `--snapshot` baut das Fenster auf, legt es als Bild ab und endet.
- `--selftest` legt eine kleine Liste an, bewertet sie über die Knöpfe und
  prüft Log und Report; der Exit-Code ist die Zahl der gescheiterten Prüfungen.
- Bis v0.4.0 hießen die Schalter `--pruefe`, `--schnapp`, `--selbsttest` und `--steuerung`. Nur der letzte
  wird weiter angenommen, weil ihn die DLL bis v0.4.0 benutzt. Ein unbekannter Schalter gibt den Aufruf
  aus und endet mit 2.

## Was es liest

**Markdown-Checklisten** — jede `*.md` des Ordners, die Punkte enthält
(Beispiel: [examples/Example.de.md](examples/Example.de.md)):

```markdown
## A. Abschnitt

- [ ] **A1 Titel des Punkts:** Was zu tun ist und was zu sehen sein muss,
      über mehrere eingerückte Zeilen.
```

Der Anfang des Fettdrucks ist die Kennung (`A1`), sofern er wie eine aussieht;
sonst zählt das Werkzeug durch (`P7`). Haken in der Datei gelten als
Ausgangsstand: `[x]` Pass, `[!]` Fail, `[-]` übersprungen. Eine Exe in
Backticks im Vorspann wird erkannt. **Die Liste selbst wird nie verändert.**

**`*.testprotocol.json`** — dieselbe Liste als JSON: `title`, `description` und
`steps`, je Schritt `id`, `section`, `title`, `text`
(Beispiel: [examples/Example.de.testprotocol.json](examples/Example.de.testprotocol.json)).

### Aktionen

Ein Punkt kann Aktionen tragen, die das Werkzeug in der geprüften Anwendung auslöst
(Beispiel: [examples/Example_Actions.de.md](examples/Example_Actions.de.md), Beschreibung:
[Spezifikation, „Listen“](docs/Specification.de.md#6-listen)). Die Anwendung muss dafür mit
`--testing` laufen und ihre Aktionen angemeldet haben; ohne Verbindung verhält sich die Liste wie
eine ohne Aktionen.

```markdown
**Application:** MeineAnwendung

- [ ] **A0 Vorbereiten:** Vorlage laden, dann Bearbeiten einschalten.
      `action: vorlage_laden datei="vorlagen\ansicht A.vorlage"` `action: bearbeiten an`
- [ ] **A1 Die Marke steht an ihrer Zeit:** Marke auf 0:20 setzen. `action: marke zeit=0:20`
- [ ] **A2 Wie A0, aber ohne Bearbeiten:** … `action: @A0` `action: bearbeiten aus`
```

- Form: `` `action: <name> [wert] [schlüssel=wert …]` ``, Werte mit Leerzeichen in `"…"`. Ein Wert
  ohne Schlüssel kommt als Argument `value` an (bei einer DLL bis v0.4.0 als `wert`). Im Fenster stehen die Stücke nicht im Text.
- Ein Punkt, dessen Titel mit **Prepare** oder **Vorbereiten** beginnt, ist eine Vorbereitung: kein Urteil,
  dafür **▶ Ausführen** und **Weiter →**; er zählt nicht mit. Vor dem ersten Abschnitt gilt er
  für die ganze Liste.
- Die Aktionen eines gewöhnlichen Punkts laufen nur auf **▶ Herstellen**. **↺ Vorbereitung**
  wiederholt die Vorbereitung des Abschnitts.
- `` `action: @A0` `` führt die Aktionen des Punkts `A0` an dieser Stelle aus.
- Vor Aktionen, die Ungespeichertes verwerfen können, fragt das Werkzeug nach. Der Haken
  **In dieser Sitzung nicht mehr fragen** stellt das ab, bis das Werkzeug beendet wird.
- Hat die Anwendung das Werkzeug gestartet und wird sie beendet, bietet es unter der
  Statuszeile **Tester beenden** an. Es schließt nie von selbst: die Anwendung kann auch nur
  neu starten.
- Scheitert eine Aktion oder kennt die Anwendung sie nicht, steht die Meldung rot am Punkt und
  darunter der Handgriff als Text. Der Lauf hält nie an, das Urteil bleibt beim Menschen.
- In JSON: `"application"`, `"preparation": [ … ]` an der Wurzel, je Schritt `"actions": [ { "action":
  …, "arguments": { … }, "text": …, "timeout": Sekunden } ]`, `"kind": "prep"` für eine Vorbereitung,
  `"teardown": [ … ]` an der Wurzel für das Ende des Laufs.

### Projektdatei

Die Datei `.sichttest/sichttest.project.json` im Root des Repos der geprüften Anwendung sagt dem
Werkzeug, was es über das Projekt wissen muss (Beschreibung:
[Spezifikation, „Projektdatei“](docs/Specification.de.md#7-die-projektdatei), Vorlage:
[templates/.sichttest/sichttest.project.json](templates/.sichttest/sichttest.project.json)).
Pfade gelten ab dem Root, also dem Ordner über `.sichttest`; unbekannte Schlüssel werden
überlesen. Eine Projektdatei, die nicht in einem Ordner `.sichttest` liegt, lädt das Werkzeug
nicht und meldet es.

```json
{
  "schema": 2,
  "application": "MeineAnwendung",
  "start": { "exe": "out/build/MeineAnwendung.exe", "arguments": ["--testing"] },
  "lists": [
    { "folder": "tests/sichttest", "storage": "tests/sichttest-logs" },
    { "folder": "docs", "pattern": "Sichttest_*.md" }
  ],
  "mapping": { "tab": "tab_zeigen titel", "setup.open": "datei_oeffnen pfad" }
}
```

| Schlüssel | Bedeutung | fehlt er |
|---|---|---|
| `application` | Name, unter dem sich die Anwendung meldet; gilt für Listen, die keinen nennen | die zuletzt verbundene Anwendung |
| `start` | womit **▶ Exe starten** die Anwendung startet | die Exe aus der Liste, ohne Argumente |
| `lists[]` | Ordner mit Listen (oder einzelne Listen), je mit `storage` und `pattern` | der Root des Projekts, Ablage `sichttest-logs/` im Root |
| `mapping` | welche Aktion ein Feld des JSON-Formats auslöst | das Feld wird gelesen und als Text gezeigt |
| `weighting` | Dateien des Nachtest-Indikators: `{ "manual": [ … ], "git": [ … ] }`; auch leer (`{}`) schaltet es den Indikator ein | kein Indikator |

Die frühere deutsche Form (`sichttest.projekt.json` mit `anwendung`, `listen`, …, Listen mit
`aktion:`, `*.testprotokoll.json`) wird weiter gelesen; Tester bis v0.4.0 lesen nur sie. Alle Namen:
[Spezifikation §7.2](docs/Specification.de.md#72-die-deutsche-form).

Das JSON-Format kennt einige Felder, die erst über `mapping` zu Aktionen werden:
`setup.close_all_tabs`, `setup.open`, `test_db` und `test_db.end` (Vorbereitung und
Nachbereitung der Liste), `tab` und `restart` (am Schritt). Jeder Schlüssel von `mapping` ist
zugleich ein Link im Text (`tab:<Titel>`, `sql:<Abfrage>`, `datei:<Pfad>` …, siehe unten). Welche
Aktion ein Feld auslöst, bestimmt allein die Projektdatei; das Werkzeug kennt keine
Aktionsnamen irgendeiner Anwendung.

### Links im Text eines Schritts

Der Text eines Schritts ist Markdown, in beiden Listenformaten. **Jeder Schlüssel von
`mapping` ist zugleich ein Link:** `[Text](<schlüssel>:<wert>)` löst die Aktion aus, die die
Projektdatei dem Schlüssel gibt, und der Wert geht als ihr erstes Argument mit. Ein Schema, das
`mapping` nicht nennt (`https:` …), öffnet sich wie gewohnt außerhalb.

| So steht es im Text | Ein Klick | Zeile in `mapping` (Beispiel) |
|---|---|---|
| `[Datenbank](tab:Datenbank)` | holt den Tab mit diesem Titel nach vorn | `"tab": "tab_zeigen titel"` |
| `[Abfrage](sql:SELECT%20*%20FROM%20t)` | legt die Abfrage in die Zwischenablage und reicht sie der Anwendung | `"sql": "sql_einfuegen sql"` |
| `[Vorlage](datei:configs/examples/a.json)` | öffnet die Datei in der Anwendung | `"datei": "datei_oeffnen pfad"` |

Die ersten beiden kennt das Werkzeug mit Namen, die dritte Zeile ist ein Beispiel: den
Schlüssel wählt die Projektdatei frei.

- **Schreibweise:** ein Leerzeichen im Ziel steht als `%20` (`tab:Firmware%20Update`), sonst
  endet der Link dort. `tab://Titel` gilt wie `tab:Titel`. Als Link taugt ein Schlüssel, der
  mit einem Buchstaben beginnt und nur Kleinbuchstaben, Ziffern, `.`, `+` und `-` trägt
  (`setup.open:` geht, `test_db:` wegen des Unterstrichs nicht).
- **Argument:** der Wert geht unter dem ersten Schlüssel mit, den die Zeile in `mapping`
  nach der Aktion nennt (`pfad` bei `"datei": "datei_oeffnen pfad"`); nennt sie keinen, heißt
  er `value`.
- **Verbunden:** die Aktion läuft wie über **▶ Herstellen**; die Antwort der Anwendung steht in
  der Zeile neben den Aktionsknöpfen, und das Testlog führt den Aufruf unter `actions` des
  gezeigten Schritts.
- **Nicht verbunden:** dort steht der Handgriff („von Hand: Tab »Datenbank« nach vorn holen",
  bei einem eigenen Schlüssel „von Hand: datei »configs/examples/a.json«"). `tab:` und `sql:`
  zeigen ihn auch dann, wenn die Projektdatei sie nicht abbildet. Die Abfrage eines
  `sql:`-Links liegt in jedem Fall in der Zwischenablage.
- **Die Anwendung antwortet mit einem Fehler** (etwa: kein offener Tab mit diesem Titel): die
  Zeile nennt Aktion und Fehler in Rot, darunter den Handgriff. Der Lauf hält nicht an.
- Solange eine Aktion läuft, und in einem Lauf, der nur angesehen wird, bleibt ein Klick ohne
  Wirkung.

Trägt ein Schritt das Feld `tab`, steht der Tab zusätzlich als Link **Tab: …** in der Zeile
unter dem Titel; ein Klick tut dasselbe wie der Link im Text.

Eine Zeile in `mapping` nennt nach dem Namen der Aktion die Schlüssel, die als Argumente
mitgehen (`"test_db": "testdb_einrichten name seed"`); sie kommen unverändert aus dem Feld der
Liste. Der Schlüssel **`resumed`** ist vorbelegt: ihn füllt das Werkzeug beim Aufruf mit
`true`, wenn der Lauf schon eine Bewertung trägt, sonst mit `false`; die Anwendung bekommt ihn als
`resumed` (mit einer DLL bis v0.4.0 als `fortgesetzt`). Antwortet die Aktion aus
`test_db` mit `ok`, steht im Testlog `test_db.active: true`; nach einem `ok` der Aktion aus
`test_db.end` steht es auf `false`.

Vor jedem Aufruf erlaubt das Werkzeug der Anwendung, ihr Fenster oder einen Dialog nach vorn
zu holen.

Die Nachbereitung einer Liste bietet das Werkzeug an, wenn der letzte Punkt bewertet ist, und
beim Schließen — dort auch dann, wenn noch nichts bewertet, aber schon eine Aktion der
Vorbereitung gelaufen ist.

**Zustände der Anwendung.** Eine Anwendung kann melden, was sie hergestellt hat und was
davon noch steht (`reportState("test_db", true, "meinetestdb")` in den Headern). Eine Aktion
der Nachbereitung nennt mit `"when": "test_db"` — in `mapping` als
`"test_db.end": "testdb_abbauen when=test_db"` —, wofür sie da ist. Steht so ein Zustand,
zeigt das Werkzeug es gleich nach dem Verbinden als Zeile mit dem Knopf **Nachbereitung
ausführen**, auch wenn er aus einem früheren Lauf übrig ist; das Testlog trägt unter
`states`, was die Anwendung zuletzt gemeldet hat. Der Wert `{resumed}` in den
Argumenten einer Aktion wird beim Aufruf durch wahr oder falsch ersetzt.

**Build am Urteil.** Jeder bewertete Schritt trägt im Testlog `build` mit der Exe und ihrem
Zeitstempel vom Zeitpunkt der Bewertung; `build` an der Wurzel nennt den zuletzt benutzten.
Ein Urteil zu einem Schritt, den die Liste nicht mehr kennt, bleibt im Testlog und steht am
Ende unter „Nicht mehr in der Liste".

## Was es schreibt

Neben die Liste, in den Unterordner `sichttest-logs/` — oder in die Ablage, die das Projekt
für den Ordner der Liste nennt:

| Datei | Inhalt |
|---|---|
| `<Liste>_<Zeit>.testlog.json` | der Lauf: je Schritt `result` (`pass`, `pass_remark`, `fail`, `skip`, `open`), `remark`, `screenshots`, `rated`, `rated_at` (Zeitpunkt des Urteils, ISO), bei ausgelösten Aktionen `actions`; dazu `build` und `summary`. Aus der Liste gehen `setup`, `test_db` und `areas` unverändert mit, die Nachbereitung steht unter `teardown_actions`. War eine Anwendung verbunden, nennt `control` ihren Namen, ihre Version, die Version der DLL (`product`), `p`, `s` und den `state` der Verbindung |
| `<Liste>_<Zeit>.report.md` | derselbe Stand zum Lesen: zuerst Fail und Pass mit Befund samt Bemerkung und Bildern, dann Übersprungen, Offen, Pass |
| `<Liste>_<Zeit>_<Kennung>_<n>.png` | die Screenshots |
| `test-results.sqlite` | je Ablage eine kleine SQLite-Datei über alle Läufe: je Lauf Summe und Build, je Schritt Urteil, Bemerkung und der Build, gegen den es fiel. Das Testlog bleibt die Wahrheit, die Datei ist der Index dazu |

Geschrieben wird nach jeder Bewertung, nach jedem Screenshot, beim Wechsel des
Schritts und beim Schließen. Beim nächsten Start wird der jüngste Lauf der
Liste fortgesetzt, solange er offene Schritte hat. Ist er abgeschlossen, beginnt
ein neuer Lauf, und die Kopfzeile sagt es; der abgeschlossene bleibt, wie er ist.
**▶ Neuer Lauf** beginnt jederzeit frisch.

`build` nennt die Exe, gegen die der Lauf lief, und ihren Zeitstempel (ISO): die
der verbundenen Anwendung; ohne Verbindung die aus der Liste oder dem Projekt.
Ein fortgesetzter Lauf ohne Verbindung behält, was sein Testlog schon nennt.

## Nachtest-Indikator

Nennt die Projektdatei `weighting`, zeigt das Werkzeug an jedem offenen Schritt, wie dringend
er wieder zu prüfen ist: **🔴** dringend (ab 0,7), **🟡** empfohlen (ab 0,3), ohne Zeichen
unkritisch. Die Begründung steht am Schritt, die Listenwahl nennt je Liste die Zahl der 🔴 und 🟡.
Als getestet gilt ein Schritt an dem Tag, an dem sein Urteil fiel — auch in einem Lauf, der
Wochen vorher begonnen wurde; das letzte Ergebnis eines Schritts ist das jüngste Urteil.
Ein Eintrag der Listenwahl beginnt mit dem Titel der Liste, dann die Zähler, dann der Dateiname;
der Pfad steht im Tooltip.

| Fall | Dringlichkeit |
|---|---|
| in `retest_steps` genannt · noch nie Pass oder Fail · letzter Test Fail | 1,0 |
| letzter Test Pass, eine Area des Schritts wurde danach geändert | ihr `weight`, das höchste gilt |
| letzter Test Pass, danach ein Commit an den Pfaden einer Area | `auto_weight` (Vorgabe 0,5), hebt nur |
| letzter Test Pass, nichts geändert | 0 |

Übersprungen zählt nicht als geprüft. Das letzte Ergebnis kommt je Schritt-Kennung aus der
Ergebnis-DB der Ablage, über alle Listen. Verglichen wird gegen den Build, gegen den der Pass
fiel.

Die **Hand-Datei** (`manual`) pflegt, wer den Code ändert (Vorlage:
[templates/test-weighting.json](templates/test-weighting.json)):

```json
{ "auto_weight": 0.5,
  "retest_steps": { "db-03": "Fix aus Lauf vom 10.10. nachtesten" },
  "areas": { "datenbank": { "weight": 0.8, "changed": "2026-10-10", "note": "Abfrage umgebaut",
                            "paths": [ "src/db/*.cpp" ] } } }
```

`changed` ist ein Datum oder ein Zeitstempel (`2026-10-10T14:30:00`). Ein Schritt nennt seine
Areas im Feld `areas` der Liste (JSON-Format). Die **git-Datei** (`git`) schreibt ein git-Hook:
je Area der jüngste Commit, der ihre `paths` berührt hat. Der Hook liegt im Paket unter
`tools/` (`install_hooks.ps1` im Repo der Anwendung einmal je Klon aufrufen, braucht
Python); er liest die Pfade aus der Projektdatei — die erste Datei unter `manual` gehört zur
ersten unter `git`, und so weiter. Die git-Datei ist rechnerlokal und gehört nicht ins Repo.

**↷ Unkritische überspringen** markiert alle offenen Schritte unter 0,3 als übersprungen;
derselbe Knopf nimmt genau diese wieder auf, von Hand Übersprungene bleiben.

## Statistik und ältere Läufe

**Statistik…** öffnet ein eigenes Fenster: die Lage in einem Satz, alle Läufe der Liste
(Start, Build, Zähler, Testlog) und ihre Schritte mit Pässen, Fails und dem letzten Ergebnis —
die Problemschritte zuerst. Es bleibt offen und frischt sich bei jedem Schreiben auf.

Die Statistik liest aus der Ergebnis-DB der Ablage (`test-results.sqlite`), und die füllt sich
mit jedem Schreiben eines Testlogs. Die Läufe aus der DB der Tester bis v0.4.0
(`testergebnisse.sqlite`) übernimmt sie von selbst; Testlogs, die keine der beiden kennt, fehlen. **Ältere Testlogs einlesen** nimmt alle Testlogs der Ablage auf, die in der DB fehlen —
für alle Listen der Ablage, nur auf diesen Klick, und ohne ein Testlog zu ändern. Danach rechnet
auch der Nachtest-Indikator mit ihnen.

**Lauf öffnen** (oder ein Doppelklick) zeigt einen älteren Lauf im Hauptfenster, **nur zum
Ansehen**: Urteile, Bemerkungen und Bilder sind da, geschrieben wird nichts. **Diesen Lauf
fortsetzen** macht ihn bearbeitbar; bei einem abgeschlossenen Lauf heißt der Knopf **Diesen Lauf
bearbeiten**. **Zurück zum aktuellen Lauf** führt zurück.

## Befund-Archiv

Jeder Schritt führt eine Historie seiner Befunde. **🗄 Archivieren** heftet Bemerkung und
Screenshots mit Zeitpunkt, Urteil und Build ab und leert das Feld für den nächsten Befund; das
Urteil bleibt. Von selbst geschieht das, wenn sich die Bemerkung eines schon bewerteten Schritts
ändert — beim Neubewerten, beim Weiterblättern, vor einem neuen Screenshot. Weicht ein Urteil
einem anderen (oder wird es zurückgenommen) und die Bemerkung bleibt gleich, steht das alte
Urteil mit seinem Build in der Historie; Bemerkung und Screenshots bleiben am Schritt.

Die archivierten Befunde stehen in einer Zeile unter den Screenshots (der jüngste zuerst, alle
im Tooltip), im Testlog unter `history` des Schritts und im Report im Abschnitt **Historie**.
Die Bilddateien bleiben liegen; ein neues Bild bekommt die nächste freie Nummer.

## Bedienung

| Was | Wie |
|---|---|
| Pass / Pass mit Befund / Fail / Überspringen | Knöpfe oder Strg+1 / 2 / 3 / 4; danach zum nächsten offenen Punkt |
| Bewertung zurücknehmen | ○ Offen |
| Screenshot | Win+Shift+S, dann **📋 Screenshot anhängen**, Strg+Shift+V oder Strg+V im Bemerkungsfeld; Bilddateien ins Fenster ziehen |
| Screenshot ansehen / löschen | Maus darüber (Vorschau), Doppelklick öffnet, Entf oder Rechtsklick löscht |
| Befund abheften, Feld leeren | **🗄 Archivieren** |
| Tab des Schritts nach vorn holen | Klick auf **Tab: …** in der Zeile unter dem Titel (Listen mit dem Feld `tab`) |
| Mehr Platz für den Schritttext oder die Bemerkung | den Teiler zwischen beiden ziehen; die Stellung bleibt über das Schließen hinweg |
| Fenster über dem Programm halten | Haken **Im Vordergrund** |
| nur das Unerledigte | Haken **Nur offene und Fail zeigen** |
| Befunde weitergeben | **Report-Pfad kopieren** und im Chat einfügen |

Fail und Pass mit Befund verlangen eine Bemerkung oder einen Screenshot.

## Was das Werkzeug noch nicht kann

Gebaut und geprüft ist nur Windows; die Steuerung gibt es nur dort.

## Lizenz

SichtTest_Helper steht wahlweise unter **MIT** ([LICENSE-MIT](LICENSE-MIT)) oder
**Apache-2.0** ([LICENSE-APACHE](LICENSE-APACHE)). Das Werkzeug benutzt Qt 6, das unter
eigenen Lizenzen steht; Einzelheiten in [LICENSE](LICENSE).
