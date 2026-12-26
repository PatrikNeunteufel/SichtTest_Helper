[English](Specification.md) · **Deutsch**

# Sichttest-Steuerung — Spezifikation

> **Übersetzung.** Maßgeblich ist die englische Fassung ([Specification.md](Specification.md)); bei
> Abweichung gilt sie. Dieses Dokument legt fest, wie das Werkzeug `Sichttest.exe` eine geprüfte
> Anwendung steuert: die C-Schnittstelle **S** der DLL, das Protokoll **P** zwischen DLL und
> Werkzeug, die Regeln der Versionen, die Listenformate, die Projektdatei, das Laden und das Paket.
> Es beschreibt die Schnittstelle **S 2.0** und das Protokoll **P 2.0**, also die Produktversion
> **v0.4.0** und dazu, was das Changelog als unveröffentlicht führt; v0.4.0 selbst hat S 1.1 und
> P 1.1, dasselbe mit deutschen Namen (§4.1).
>
> Eine Anwendung Schritt für Schritt anbinden: [Integration_Guide.de.md](Integration_Guide.de.md).
> Vorlagen: [templates/](../templates/). Was je Version dazukam: [CHANGELOG.de.md](../CHANGELOG.de.md).

## 1. Grundsätze

1. Das Werkzeug ist ein eigenes Programm. Es wird nicht als Bibliothek in die Anwendungen
   eingebunden.
2. Dieses Projekt baut eine **DLL**, die die ganze Schnittstelle zur Steuerung einer Anwendung
   bereitstellt. Die Anwendungen laden sie; Werkzeug, DLL und Anwendungen entwickeln getrennt
   weiter, geprüft wird die Verträglichkeit über Versionsnummern (§5).
3. Gesteuert wird eine Anwendung nur, wenn sie mit einem eigenen Argument gestartet wird, nach
   Konvention `<Anwendung>.exe --testing`.
4. Das Werkzeug kennt die Listenformate, aber **keinen Aktionsnamen irgendeiner Anwendung**.
   Aktionsnamen, ihre Bedeutung und alles Projektspezifische gehören der Anwendung: ihr Quelltext
   meldet die Aktionen an, ihre Projektdatei (§7) sagt, wo Listen und Ergebnisse liegen.
5. **Der Lauf hält nie an, und das Urteil fällt immer der Mensch.** Jede Aktion hat einen Text,
   der den Handgriff beschreibt; ohne Verbindung, oder wenn eine Aktion scheitert, bleibt dieser
   Text.

## 2. Die Teile und wem sie gehören

```
 Sichttest.exe (Qt, eigener Prozess)            Anwendung.exe --testing (ihr eigenes Qt)
 ┌───────────────────────────────┐              ┌──────────────────────────────────────────┐
 │ Listen, Bewertung, Log, Report│   Kanal      │ SichttestControl2.dll  (kein Qt)        │
 │ Aktionen einer Liste auslösen │◄────────────►│   Kanal, Rahmen, Warteschlange            │
 │ lauscht (Server)              │ Protokoll P  │ ───────── C-Schnittstelle S ───────────── │
 └───────────────────────────────┘              │ Kopf sichttest_control.h (+ .hpp, Qt)   │
                                                │   in der Anwendung übersetzt              │
                                                │ Aktionen der Anwendung (Name → Funktion)  │
                                                └──────────────────────────────────────────┘
```

| Teil | Gehört | Inhalt |
|---|---|---|
| `Sichttest.exe` | diesem Projekt | Listen, Bewertung, Testlog, Report; Kanal (lauscht), Aktionen auslösen, Handgriff als Text zeigen |
| `SichttestControl<S>.dll` | diesem Projekt | Kanal, Protokoll P, Warteschlange; **kein Qt, keine C++-Typen an der Grenze** |
| `sichttest_control.h` | diesem Projekt | die C-Schnittstelle S (einzige verbindliche Grenze) |
| `sichttest_control.hpp` | diesem Projekt | kleiner Kopf für C++: lädt die DLL zur Laufzeit, RAII, Lambdas als Aktionen; **wird in der Anwendung übersetzt** |
| `sichttest_control_qt.hpp` | diesem Projekt | Zusatz für Qt: stellt die Rückrufe im GUI-Thread zu, `QString`/`QJsonObject`-Bequemlichkeit; ebenfalls in der Anwendung übersetzt |
| Listenformate, Format der Projektdatei | diesem Projekt | §6, §7 |
| Aktionen (Namen, Wirkung, Schalter) | jeder Anwendung | werden zur Laufzeit angemeldet |
| Projektdatei, Listen, Gewichtungsdateien | jeder Anwendung | im Repo der Anwendung |

## 3. Schnittstelle S der DLL (C)

Grundsätze: nur C-Typen; Zeichenketten sind UTF-8, nullterminiert; **Speicher wechselt nie den
Besitzer** (was die DLL liefert, gilt bis zum nächsten Aufruf oder bis zum Ende des Rückrufs; was
die Anwendung übergibt, kopiert die DLL sofort); jede Struktur beginnt mit ihrer Größe, damit sie
in einer kleinen Fassung wachsen kann; kein Aufruf wirft.

```c
#define STS_S_MAJOR 2          /* Fassung der Schnittstelle S, mit der die Anwendung übersetzt ist */
#define STS_S_MINOR 0          /* 2.0: englische Namen; die Aufrufe sind die von S 1.1 */

typedef struct sts_session sts_session;       /* undurchsichtig */
typedef struct sts_reply sts_reply;           /* undurchsichtig, lebt nur im Rückruf */

typedef enum {
    STS_OK = 0,            /* erledigt */
    STS_ERROR = 1,         /* Aktion bekannt, aber gescheitert (Text sagt, warum) */
    STS_UNKNOWN = 2,       /* diese Aktion kennt die Anwendung nicht */
    STS_INVALID = 3,       /* Argumente passen nicht */
    STS_INCOMPATIBLE = 4,  /* Fassung S oder P passt nicht */
    STS_NO_TESTER = 5      /* kein Tester erreichbar */
} sts_status;

/* Rückruf einer Aktion. Läuft im Thread, der sts_pump() ruft — also im GUI-Thread. */
typedef sts_status (*sts_callback)(void* user,
                                   const char* action,          /* Name, wie angemeldet */
                                   const char* arguments_json,  /* JSON-Objekt, UTF-8 */
                                   sts_reply* reply);           /* Text für den Tester */

typedef struct {
    uint32_t     size;           /* sizeof(sts_action) */
    const char*  name;           /* [a-z0-9_.], gehört der Anwendung */
    const char*  description;    /* ein Satz, erscheint im Tester */
    const char*  parameters;     /* Hinweis: "datei=<pfad>" o. ä., frei */
    uint32_t     flags;          /* STS_ASKS_FIRST | STS_FIRST_RUN_ONLY | STS_WAITS_FOR_HUMAN |
                                    STS_ENDS_APPLICATION, s. u. */
    sts_callback callback;
    void*        user;
} sts_action;

typedef struct {
    uint32_t    size;            /* sizeof(sts_config) */
    uint16_t    s_major, s_minor;/* STS_S_MAJOR / STS_S_MINOR der Anwendung */
    const char* application;     /* "MeineAnwendung" — der Name, den Listen und Projektdatei nennen */
    const char* version;         /* Version der Anwendung, landet im Testlog */
    const char* project_file;    /* optional: Pfad zur Projektdatei in einem Ordner .sichttest; sonst Suchregel §7 */
} sts_config;

/* Fassungen der DLL, ohne Sitzung abfragbar. */
void       sts_version(uint16_t* s_major, uint16_t* s_minor,
                       uint16_t* p_major_min, uint16_t* p_major_max,
                       const char** product);                 /* "0.4.0" = Tag des Repos ohne v */

/* Sitzung anlegen; prüft S (§5). Öffnet noch nichts. Scheitert es, gibt es keine Sitzung;
   den Grund nennt dann sts_last_error(NULL). */
sts_status sts_open(const sts_config* config, sts_session** session);
/* Aktion anmelden; vor oder nach dem Verbinden (später Angemeldetes wird nachgemeldet). */
sts_status sts_register_action(sts_session* session, const sts_action* action);
/* Wecker: wird aus dem Lesethread der DLL gerufen, sobald etwas wartet. Darf nur
   einen Anstoß in den GUI-Thread stellen (z. B. ein Ereignis posten). */
void       sts_set_waker(sts_session* session, void (*waker)(void* user), void* user);
/* Mit dem Tester verbinden; startet ihn, falls keiner lauscht. Kehrt sofort zurück,
   das Ergebnis kommt über den Zustand. */
sts_status sts_connect(sts_session* session);
/* Im GUI-Thread: wartende Aufrufe ausführen (Rückrufe laufen HIER). Liefert die Zahl. */
int        sts_pump(sts_session* session);
/* Text zur Antwort legen (nur im Rückruf). */
void       sts_set_reply_text(sts_reply* reply, const char* text);
/* Freie Meldung an den Tester, erscheint dort in der Statuszeile und im Log. */
sts_status sts_notify(sts_session* session, const char* text);
/* Einen benannten Zustand melden, den die Anwendung herstellt und wieder abräumt
   (etwa eine Test-Datenbank). name: [a-z0-9_.]; standing: 0 oder 1; text: frei, darf NULL sein.
   Jederzeit erlaubt, auch vor sts_connect(): die DLL merkt sich den letzten Stand je Name
   und schickt ihn bei jeder Änderung und nach jedem Verbinden. */
sts_status sts_report_state(sts_session* session, const char* name, int standing, const char* text);
/* Rückruf, wenn eine bestehende Verbindung zum Tester endet. orderly = 1: der
   Tester wurde geschlossen; 0: Abriss. Läuft wie eine Aktion in sts_pump(). Die DLL
   verbindet danach nicht von selbst neu. */
void       sts_on_end(sts_session* session, void (*callback)(void* user, int orderly), void* user);
/* 0 = getrennt, 1 = verbindet, 2 = verbunden, 3 = abgelehnt (Fassung). */
int        sts_state(sts_session* session);
/* Grund des letzten Fehlschlags dieser Sitzung. Der Text bleibt stehen, bis ein neuer
   Fehlschlag ihn ersetzt; ein Erfolg leert ihn nicht. Aussagekräftig ist er nur unmittelbar
   nach einem Aufruf, der einen Fehler gemeldet hat, oder solange der Zustand getrennt oder
   abgelehnt ist. */
const char* sts_last_error(sts_session* session);
/* Schreibt wartende Antworten und `goodbye` noch hinaus (höchstens 2 s), dann Ende. */
void       sts_close(sts_session* session);
```

**Was nicht in der Schnittstelle steht:** Pfade zu Listen, Ablage, Gewichtung, der Ort des Testers
und wie die Anwendung gestartet wird. Das alles steht in der **Projektdatei** (§7) und nicht im
Quelltext der Anwendung. Im Quelltext stehen nur der Name, die Version und die Aktionen — also
das, was nur der Quelltext wissen kann. Eine neue Anwendung braucht damit keine Änderung an der
Schnittstelle, und ein neuer Listenordner keine Übersetzung.

**Die vier Schalter einer Aktion** setzt die Anwendung beim Anmelden:

| Schalter | Bedeutung | Was der Tester tut |
|---|---|---|
| `STS_ASKS_FIRST` | verändert Zustand, der verloren gehen kann (Tabs schließen, Ungespeichertes verwerfen), fragt aber **nicht selbst** | fragt vorher, einmal je Vorbereitung — auch beim Fortsetzen. Die Rückfrage trägt den Haken „In dieser Sitzung nicht mehr fragen“: gesetzt und mit Ja beantwortet, fragt der Tester nicht mehr, bis er beendet wird; er gilt für alle Anwendungen und Listen |
| `STS_FIRST_RUN_ONLY` | räumt ab, statt herzustellen; gehört nur an den Anfang eines neuen Laufs | lässt die Aktion beim **Fortsetzen** eines Laufs aus (§6.4) |
| `STS_WAITS_FOR_HUMAN` | die Aktion fragt **in der Anwendung** nach (Dialoge), ihre Dauer hängt am Menschen | keine Frist; zeigt „wartet auf die Anwendung“ mit **Abbrechen** (der Tester wartet dann nicht weiter, eine späte Antwort wird verworfen) |
| `STS_ENDS_APPLICATION` | nach der Antwort endet die Anwendung oder startet neu | wertet das Ende der Verbindung nicht als Fehler, zeigt „Anwendung startet neu“ und wartet auf die neue Verbindung |

Eine Aktion trägt `STS_ASKS_FIRST` **oder** `STS_WAITS_FOR_HUMAN`, nie beide — gefragt wird an
einer Stelle, dort, wo der Text stimmt.

„Fragt vorher“ und „nur im ersten Lauf“ sind getrennt, weil sie nicht immer zusammenfallen: eine
Aktion, die alle Tabs schließt, trägt beide; eine Aktion, die eine Vorlage lädt und dabei
Ungespeichertes ersetzt, trägt `STS_ASKS_FIRST`, **ist** aber das Herstellen und muss beim
Fortsetzen laufen.

**Kein Rückruf vor `sts_connect()`.** Vorher gibt es keine Verbindung und damit keinen Aufruf;
danach laufen Rückrufe nur in `sts_pump()`. Die Anwendung bestimmt mit dem Zeitpunkt von
`sts_connect()` also, ab wann sie gesteuert werden kann (etwa erst nach dem Wiederherstellen
ihres Startzustands).

**Wiedereintritt.** Ein Rückruf darf einen modalen Dialog öffnen; der dreht die Ereignisschleife,
und der Wecker stellt `sts_pump()` erneut zu, während der erste Rückruf noch läuft. Festgelegt:
je Sitzung läuft **höchstens ein Rückruf zugleich**. Ein `sts_pump()` innerhalb eines Rückrufs
führt nichts aus und liefert 0; was wartet, kommt nach dessen Ende an die Reihe (die DLL weckt
dann erneut). Kein Aufruf wird zweimal ausgeführt. Der Tester schickt je Verbindung ohnehin nur
einen Aufruf zur Zeit.

**Rückrufe im GUI-Thread.** Die DLL liest den Kanal in einem eigenen Thread und legt jeden Aufruf
in eine Warteschlange. Ausgeführt wird **nur** in `sts_pump()`, das die Anwendung in ihrem
GUI-Thread ruft. Damit sie nicht pollen muss, ruft die DLL den **Wecker**; der Qt-Kopf setzt ihn
auf `QMetaObject::invokeMethod(…, Qt::QueuedConnection)`, sodass `sts_pump()` im nächsten
Durchlauf der Ereignisschleife läuft. Die DLL kennt dabei weder Qt noch eine Ereignisschleife.

**So sieht es in einer Qt-Anwendung aus** (mit `sichttest_control_qt.hpp`):

```cpp
if (QCoreApplication::arguments().contains("--testing")) {
    m_control = sichttest::Control::load("MeineAnwendung", version);   // lädt die DLL, sonst leer
    if (m_control) {
        m_control->registerAction("panel_zeigen", "Holt ein Panel nach vorn", "name=<Titel>",
            [this](const QJsonObject& arg) -> sichttest::Result {
                return zeigePanel(arg["name"].toString())
                     ? sichttest::ok() : sichttest::error("kein Panel dieses Namens");
            });
        m_control->connect();
    }
}
```

**Die Klassen der Köpfe:** `sichttest::Session` in `sichttest_control.hpp` (ohne Qt; Aktionen
als Lambdas, die die Argumente als JSON-Text bekommen) und `sichttest::Control` in
`sichttest_control_qt.hpp` (Argumente als `QJsonObject`, Zustellung im GUI-Thread). Beide
entstehen über `load(application, version, …)` und sind leer, wenn die DLL fehlt oder die Fassung
nicht passt; beide kennen `registerAction()`, `connect()`, `notify()`, `state()`, `lastError()`,
`version()`, `reportState()` und `onEnd()`. Ergebnisse baut man mit
`sichttest::ok()`, `sichttest::error(text)` und `sichttest::invalid(text)`. Eine Ausnahme aus
einer Aktion wird zum Status `error` mit ihrem Text.

**Zustände der Anwendung.** Was eine Anwendung herstellt und wieder abräumt, kennt nur sie
selbst — eine Test-Datenbank kann aus einem alten Lauf noch stehen oder von Hand abgebaut sein.
Deshalb meldet die Anwendung solche Zustände mit Namen (`sts_report_state`, in den Köpfen
`reportState(name, standing, text)`), und der Tester führt keine eigene Vorstellung davon, was wahr
ist. Über `sts_on_end` (`onEnd`) erfährt sie, dass der Tester gegangen ist.

**Bewusst nicht enthalten:** Aktionen, die erst später fertig werden (Antwort nach dem
Rückruf), Ereignisse der Anwendung als Bedingung eines Schritts. Beides lässt sich als kleine
Fassung (neue Aufrufe) nachtragen.

## 4. Kanal und Protokoll P (Werkzeug ↔ DLL)

**Der Tester lauscht, die DLL verbindet sich** — nicht umgekehrt.

- Die Anwendung öffnet nichts, worauf jemand von außen zugreifen könnte; sie baut bei
  `--testing` eine Verbindung **nach außen** auf.
- Der Tester überlebt Absturz und Neustart der Anwendung. Die neu gestartete Anwendung verbindet
  sich wieder, der Lauf geht beim selben Schritt weiter, ohne dass der Tester etwas über den
  Neustart wissen muss.
- **Beenden:** Verabschiedet sich die Anwendung geordnet (`goodbye`) und hat sie den Tester
  gestartet (`--control`), zeigt der Tester unter der Statuszeile „Die Anwendung … wurde
  beendet“ mit dem Knopf **Tester beenden**. Er schließt nicht von selbst und fragt nicht modal;
  verbindet sich die Anwendung wieder, verschwindet der Hinweis. Kein Hinweis bei einem Abriss,
  nach einer Aktion mit `STS_ENDS_APPLICATION` und bei einem von Hand gestarteten Tester. Beendet
  der Mensch den Tester, läuft die Anwendung weiter; sie erfährt es über `sts_on_end`.
- Mehrere Anwendungen können zugleich verbunden sein; eine Liste nennt ihre Anwendung (§6), der
  Tester wählt die Verbindung nach dem Namen aus `sts_config.application`.

**Ablauf beim Start** (`Anwendung.exe --testing`):

1. Anwendung lädt die DLL (§8), meldet ihre Aktionen an, ruft `sts_connect()`.
2. Die DLL sucht den Kanal des Testers. Lauscht keiner, startet sie `Sichttest.exe` (Suchregel
   §7.1) mit `--control` (bis v0.4.0 `--steuerung`, das der Tester weiter annimmt) und versucht es
   bis zu 10 s erneut.
3. `hello` → `welcome` (oder `rejected`). Aus `hello` kennt der Tester den Pfad der Exe; von
   dort findet er die Projektdatei (§7) und öffnet deren Listen. Danach Aufrufe.

Die DLL liest keine Projektdatei und kennt keine Pfade außer dem des Testers.

Ein Tester, der von Hand gestartet wird, lauscht ebenfalls; eine Liste ohne Aktionen verhält sich
genau wie ohne DLL.

**Kanal:** unter Windows eine benannte Pipe `\\.\pipe\sichttest-<Benutzer>`, nur für den
angemeldeten Benutzer zugänglich (`QLocalServer::UserAccessOption`). Dass nur ein Tester je
Benutzer lauscht, sichert ein benannter Mutex `Global\sichttest-<Benutzer>`, den der Tester vor
dem Lauschen nimmt. Ein zweiter Tester lauscht nicht, sagt das in der Statuszeile und arbeitet
ohne Steuerung. Die DLL benutzt die Windows-API direkt; der Tester benutzt `QLocalServer` (unter
Windows dieselbe Pipe). Andere Plattformen: §10, D3.

Zwei Umgebungsvariablen liest **nur die DLL**, beide für Entwicklung und Selbsttest:
`SICHTTEST_CHANNEL` ersetzt den Namen der Pipe, `SICHTTEST_EXE` den Pfad des Testers, den die DLL
startet (sonst `<Ordner der DLL>\sichttest\Sichttest.exe`, §7.1). Ist `SICHTTEST_CHANNEL` nicht gesetzt,
liest die DLL noch den früheren Namen `SICHTTEST_KANAL`. Der Tester selbst liest keine von beiden; er
lauscht immer auf `sichttest-<Benutzer>`.

**Rahmen:** 4 Byte Länge (little endian) + ein JSON-Objekt in UTF-8. Die DLL bringt dafür einen
eigenen kleinen JSON-Leser mit; die Argumente einer Aktion reicht sie ungeprüft als Text weiter.
Welche Nachricht ein Rahmen trägt, steht im Feld **`message`** (`{"message":"hello", …}`).

| Nachricht | Richtung | Inhalt |
|---|---|---|
| `hello` | DLL → Tester | `p_min`, `p_max` (große Fassungen von P, die die DLL spricht), `s`, `product`, `application`, `version`, `exe`, `pid`, `project_file` (falls gesetzt), `actions[]` (`name`, `description`, `parameters`, `flags[]`). Die Schalter stehen als **Wörter**: `asks_first`, `first_run_only`, `waits_for_human`, `ends_application` |
| `welcome` | Tester → DLL | gewählte Fassung `p`, Produktversion des Testers als `tester` |
| `rejected` | Tester → DLL | Grund als Text (keine gemeinsame Fassung) |
| `actions` | DLL → Tester | nachgemeldete Aktionen |
| `call` | Tester → DLL | `id`, `action`, `arguments{}`, `base` (Root des Projekts nach §7, sonst der Ordner der Liste). Der Tester reicht jeden Wert **unverändert** durch, auch Pfade; aufgelöst wird in der Anwendung (die etwa nur Ziele unterhalb ihres Repos zulassen kann), `base` ist nur ein Angebot |
| `reply` | DLL → Tester | `id`, `status` (`ok`, `error`, `unknown`, `invalid`), `text` |
| `notice` | DLL → Tester | freier Text |
| `state` | DLL → Tester | `name`, `standing` (wahr/falsch), `text` — der letzte Stand eines Zustands, bei jeder Änderung und nach jedem Verbinden |
| `goodbye` | beide | geordnetes Ende |

Eine Nachricht, die die DLL nicht kennt, beantwortet sie mit `reply`, Status `unknown` (mit der
`id`, falls die Nachricht eine trug); der Tester überliest Unbekanntes (§5).

**Gemeldet und ausgehandelt wird von P nur die große Fassung.** `sts_version`, `p_min` / `p_max`
im `hello` und `p=` in `VERSION` nennen sie als Spanne; die kleine Fassung steht allein im Kopf
(`STS_P_MINOR`). Eine DLL, die P 2.0 spricht, meldet deshalb „2 bis 2“ — eine kleine Fassung
ergänzt nur (wie P 1.1 die Nachricht `state`), und wer sie nicht kennt, überliest sie.

Der Tester wartet je Aufruf 10 s (in der Liste je Aktion änderbar); für Aktionen mit
`STS_WAITS_FOR_HUMAN` gilt keine Frist (§3). Bleibt die Antwort aus, gilt §6.3: der Handgriff
erscheint als Text, eine verspätete Antwort wird verworfen.

**Vordergrund:** Vor jedem Aufruf erlaubt der Tester der Anwendung, sich nach vorn zu holen
(`AllowSetForegroundWindow` mit der `pid` aus `hello`) — sonst bliebe ein Dialog der Aktion
hinter dem Tester. Nach vorn holen muss sich die Anwendung selbst.

### 4.1 Die deutsche Form P 1

Die DLLs bis v0.4.0 sprechen P 1. Es hat dieselben Nachrichten mit deutschen Namen; der Tester
spricht es ebenfalls und arbeitet innen mit den Namen von P 2. Eine Anwendung mit P 1 bekommt nur
die Namen von P 1.

| P 2 | P 1 |
|---|---|
| Feld `message` | `nachricht` |
| Nachrichten `hello`, `welcome`, `rejected`, `goodbye` | `hallo`, `willkommen`, `abgelehnt`, `tschuess` |
| Nachrichten `actions`, `call`, `reply`, `notice`, `state` | `aktionen`, `aufruf`, `antwort`, `meldung`, `zustand` |
| Felder `application`, `product`, `project_file`, `actions` | `anwendung`, `produkt`, `projekt_datei`, `aktionen` |
| Felder `description`, `parameters`, `flags` | `beschreibung`, `parameter`, `schalter` |
| Felder `action`, `arguments`, `base`, `standing`, `reason` | `aktion`, `argumente`, `basis`, `steht`, `grund` |
| Schalter `asks_first`, `first_run_only`, `waits_for_human`, `ends_application` | `fragt_nach`, `nur_erstlauf`, `wartet_auf_mensch`, `beendet_anwendung` |
| Status `error`, `unknown`, `invalid` | `fehler`, `unbekannt`, `ungueltig` |
| Argumente vom Tester: `value` (Wert ohne Schlüssel), `resumed` (§7) | `wert`, `fortgesetzt` |

Alle anderen Argumente gehören der Anwendung und sind in beiden gleich. Damit beide Seiten einander
im Klartext ablehnen können, trägt `hello` zusätzlich `nachricht` und `anwendung`, `rejected`
zusätzlich `nachricht` und `grund`.

## 5. Drei Nummern, zwei davon werden geprüft

| Nummer | Wo sie steht | Wann geprüft | Von wem |
|---|---|---|---|
| **P** — Protokoll Tester ↔ DLL, `groß.klein` | in Tester und DLL einkompiliert | beim Verbinden (`hello`) | Tester |
| **S** — Schnittstelle DLL ↔ Anwendung, `groß.klein` | `STS_S_MAJOR/MINOR` im Kopf, also in der Anwendung; in der DLL; die große Nummer zusätzlich **im Dateinamen** `SichttestControl2.dll` | beim Laden (`sts_open`) | DLL |
| **Produkt** — Tag des Repos, etwa `v0.4.0` | `Solution.json`, Git-Tag | gar nicht zur Laufzeit; das ist der **Pin** der Anwendung | — |

**Was die große, was die kleine Nummer ändert**

- **Kleine Nummer** (P und S): es kommt etwas dazu, nichts ändert seine Bedeutung. P: neue
  Nachrichten, neue Felder. S: neue Aufrufe, neue Felder am Ende einer Struktur, neue Statuswerte.
- **Große Nummer**: etwas Bestehendes ändert Form oder Bedeutung oder fällt weg.
- Pflicht dazu, auf beiden Seiten: unbekannte Felder werden überlesen; eine unbekannte Nachricht
  wird mit `unknown` beantwortet, nie mit einem Abbruch.

**Regel zur Verträglichkeit**

- **S:** Die DLL nimmt eine Anwendung an, wenn die große Nummer gleich ist und die kleine der
  Anwendung nicht über der der DLL liegt. Sonst `STS_INCOMPATIBLE` mit Klartext
  (`sts_last_error`); die Anwendung läuft ohne Steuerung weiter. Durch die große Nummer im
  Dateinamen kann eine unverträgliche DLL gar nicht erst geladen werden.
- **P:** Der **Tester** trägt die Last, denn er ist der Teil, der einmal je Rechner aktuell
  gehalten wird, während jede Anwendung ihren eigenen, älteren Pin hat. Er spricht die aktuelle
  große Fassung und die vorige. Gewählt wird die höchste gemeinsame.
  - Gegenstelle **älter**, gleiche große Fassung: was ihr fehlt, antwortet sie mit `unknown`;
    der Tester zeigt den Handgriff als Text.
  - Gegenstelle **älter als die vorige große Fassung**: `rejected` mit dem Hinweis, den Pin der
    Anwendung zu heben. Der Lauf geht ohne Steuerung weiter.
  - Gegenstelle **neuer** als der Tester (große Fassung): `rejected` mit dem Hinweis, den Tester
    zu erneuern. Der Lauf geht ohne Steuerung weiter.
- **In keinem Fall hält eine Unverträglichkeit den Lauf an.** Sie steht sichtbar in der
  Statuszeile des Testers und im Testlog (`control: { application, version, product, p, s, state }`).
  `state` ist `connected` (verbunden) oder `disconnected` (getrennt) — dann bleiben die Angaben der zuletzt verbundenen
  Anwendung stehen — oder `rejected` (abgelehnt); dann trägt der Block statt der Angaben `reason` (Grund). Er
  nennt die Anwendung der Liste. Hat sich in einem Lauf nie eine Anwendung gemeldet, fehlt er.

Die **Aktionen** tragen keine eigene Nummer von dieser Seite: ihre Namen gehören der Anwendung,
und der Tester erfährt bei jedem Verbinden, welche es gibt.

## 6. Listen

Eine **Aktion** ist: Name, Argumente (Schlüssel = Wert), dazu der **Text**, der den Handgriff für
einen Menschen beschreibt. Der Text ist immer da — er ist der Rückfall.

Die Namen in diesem Abschnitt sind die englischen; die frühere deutsche Form wird weiter gelesen
(§7.2).

### 6.1 Markdown

Die Liste bleibt als gewöhnliche Checkliste lesbar. Eine Aktion ist ein **Code-Stück, das mit
`action:` beginnt**; es steht im Text des Punkts, zu dem es gehört:

```markdown
**Application:** MeineAnwendung · **Exe:** `out\build\MeineAnwendung.exe`

## M. Die Marke bleibt an ihrer Zeit

- [ ] **M0 Vorbereiten:** Im Panel Composer **Laden...** → `vorlagen\szene_A.vorlage`.
      Dann **Bearbeiten** an, einmal **Einpassen** klicken. Du siehst: Länge 1:00 …
      `action: vorlage_laden datei="vorlagen\szene_A.vorlage"`
      `action: bearbeiten an` `action: einpassen`
- [ ] **M1 Die Marke ist zu hören und zu sehen:** *Tun:* Abspielmarke auf 0:20 setzen, Play …
      `action: abspielmarke zeit=0:20`
```

- Form: `` `action: <name> [value] [schlüssel=value …]` ``; Werte mit Leerzeichen in `"…"`. Ein
  einzelner Wert ohne Schlüssel kommt als Argument `value` an.
- **Vorbereitung:** ein Punkt, dessen Titel mit dem Wort **Prepare** oder mit **Vorbereiten** beginnt. Er bekommt kein Urteil,
  sondern **▶ Ausführen** und **Weiter →**; seine Aktionen laufen der Reihe nach. Steht er vor dem
  ersten Abschnitt, gilt er für die ganze Liste.
- **Je Schritt:** die Aktionen eines gewöhnlichen Punkts laufen **nicht von selbst**, sondern auf
  den Knopf **▶ Herstellen** — der Mensch entscheidet, ob er den Handgriff selbst macht (oft ist
  gerade der Handgriff das, was geprüft wird).
- **Neu laden:** jeder Punkt zeigt zusätzlich **↺ Vorbereitung**, das die Vorbereitung seines
  Abschnitts wiederholt („Hast du etwas verstellt, lade die Vorlage einfach neu“).
- Das Werkzeug nimmt die `action:`-Stücke aus dem angezeigten Text heraus; in jedem anderen
  Markdown-Betrachter stehen sie als unauffälliger Code am Ende des Punkts.
- **Verweis:** `` `action: @G0` `` führt die Aktionen des Punkts mit der Kennung `G0` derselben
  Liste aus, an dieser Stelle der Reihe; eigene Aktionen dürfen davor und danach stehen. So
  schreibt „wie G0, aber Bearbeiten an“ nur `` `action: @G0` `action: bearbeiten an` `` und läuft
  nicht auseinander. Ein Verweis auf eine unbekannte Kennung oder im Kreis wird beim Laden der
  Liste gemeldet und wie eine unbekannte Aktion behandelt (§6.3).
- `**Application:**` im Vorspann nennt den Namen, unter dem sich die Anwendung meldet. Fehlt er,
  gilt die einzige verbundene Anwendung.

### 6.2 `*.testprotocol.json`

Allgemeine Form:

```json
{
  "title": "…", "application": "MeineAnwendung",
  "preparation": [ { "action": "datei_oeffnen", "arguments": { "pfad": "beispiele/demo.meinprojekt" },
                      "text": "Projekt demo öffnen" } ],
  "steps": [
    { "id": "db-01", "section": "A", "title": "…", "text": "…",
      "actions": [ { "action": "tab_zeigen", "arguments": { "titel": "Datenbank" } } ] },
    { "id": "db-00", "kind": "prep", "title": "Vorbereiten", "text": "…", "actions": [ … ] }
  ],
  "teardown": [ { "action": "testdb_abbauen", "when": "test_db", "text": "…" } ]
}
```

Ein Eintrag einer Aktion trägt `action`, `arguments`, `text` (Handgriff) und optional
`timeout` (Sekunden) und `when` (siehe unten). Die Schlüssel in `arguments` gehören der Anwendung
und gehen unverändert mit. Schlüssel mit `_` vorn sind Kommentare und werden
überlesen.

**`teardown`** an der Wurzel: Aktionen, die der Tester am Ende des Laufs anbietet (bei FERTIG
und beim Schließen), nie während er auf eine neu startende Anwendung wartet. Beim Schließen bietet
er sie an, wenn der Lauf eine Bewertung trägt **oder in dieser Sitzung eine Aktion der
Vorbereitung mit `ok` gelaufen ist** (sonst bliebe stehen, was die Vorbereitung hergestellt hat);
läuft die Vorbereitung nach einer Nachbereitung erneut, wird die Nachbereitung wieder fällig. Im
Testlog stehen ihre ausgelösten Aktionen an der Wurzel unter `teardown_actions`, in derselben Form
wie `actions[]` eines Schritts. (In einer Liste sind `actions` die Aktionen des Schritts; im Testlog
heißen sie `step_actions`, und `actions` sind die ausgelösten.)

**`when` und die Zustände der Anwendung** (§3): eine Aktion der Nachbereitung kann mit
`"when": "<state>"` nennen, wofür sie da ist — `{ "action": "testdb_abbauen", "when":
"test_db" }`, in `mapping` als `"test_db.end": "testdb_abbauen when=test_db"`. Sie gehört
nur zum Angebot, solange die Anwendung diesen Zustand nicht als abgeräumt gemeldet hat; ohne
`when`, oder wenn die Anwendung den Zustand nie meldet, gilt die Regel oben. Steht ein Zustand, zu
dem die offene Liste eine Nachbereitung hat, zeigt der Tester es als Zeile unter der Statuszeile —
„In MeineAnwendung 1.2.0 steht noch: test_db (meinetestdb)“ mit dem Knopf **Nachbereitung
ausführen** —, sofort nach dem Verbinden und ohne Dialog; beim Schließen bietet er sie dann in
jedem Fall an. Trägt ein Lauf schon eine Bewertung, hat er noch offene Schritte und meldet die
Anwendung den Zustand als abgeräumt, warnt dieselbe Zeile. Das Testlog trägt an der Wurzel
`states { name: { standing, text } }`: was die Anwendung zuletzt gemeldet hat.

**`{resumed}`**: steht dieser Wert in den Argumenten irgendeiner Aktion — in Markdown
`action: x lauf={resumed}`, in `preparation`, `actions` oder `teardown` —, ersetzt ihn
der Tester beim Aufruf durch wahr oder falsch (§6.4). Der vorbelegte Schlüssel von `mapping`
(§7) bleibt gültig.

**Felder, die über `mapping` zu Aktionen werden.** Das JSON-Format kennt einige Felder, die für
einen Schritt oder eine Liste etwas bedeuten, deren Aktion aber der Anwendung gehört. **Welche
Aktion** ein Feld auslöst, steht in der Projektdatei unter `mapping` (§7); ohne Zeile dort wird
das Feld gelesen und als Text gezeigt.

| Feld | wird zu |
|---|---|
| `setup.close_all_tabs` | Vorbereitung: eine Aktion, typisch mit `STS_ASKS_FIRST` und `STS_FIRST_RUN_ONLY` |
| `setup.open[]` | Vorbereitung: eine Aktion je Eintrag, der Eintrag als erstes Argument |
| Schritt `"tab"` und Link `[…](tab://Titel)` im Text | eine Aktion mit dem Titel als Argument; zusätzlich als Link **Tab: …** unter dem Titel des Schritts |
| Schritt `"restart": true` | eine Aktion, typisch mit `STS_ENDS_APPLICATION` |
| Link `[…](sql:SELECT…)` im Text (ohne `//`) | eine Aktion mit der Abfrage als Argument; die Zwischenablage füllt der Tester selbst |
| `test_db { name, seed[] }` | Vorbereitung, läuft **vor** `setup`; mit `test_db.end` als Nachbereitung |
| Schritt `"kind": "prep"` | Vorbereitungs-Punkt ohne Urteil (wie 6.1) |
| Schritt `"areas": […]` | keine Aktion; wird gelesen und ins Log getragen (Nachtest-Indikator, §6.7) |
| Schlüssel mit `_` vorn | Kommentar, wird überlesen |

**Links allgemein:** `tab` und `sql` sind kein Sonderfall. **Jeder Schlüssel von `mapping` ist
zugleich ein Link** im Text eines Schritts — `[Text](<schlüssel>:<value>)` löst die dort genannte
Aktion aus, der Wert geht als ihr erstes Argument mit (etwa `"datei": "datei_oeffnen pfad"` und
`[Vorlage](datei:configs/a.json)`). Ein Schema, das `mapping` nicht nennt, öffnet sich
außerhalb. Nur zweierlei bleibt an den Namen `tab` und `sql` hängen: `sql` füllt zusätzlich die
Zwischenablage, und beide zeigen ohne Zeile in `mapping` den Handgriff, statt sich außerhalb zu
öffnen. Als Link taugt nur ein Schlüssel, der ein gültiges URL-Schema ist (Kleinbuchstaben,
Ziffern, `.`, `+`, `-`; also nicht `test_db`).

**`test_db.active` im Testlog** folgt dem Zustand, den die Nachbereitung aus `test_db.end` mit
`when` nennt, sobald die Anwendung ihn je gemeldet hat. Meldet sie keinen (Köpfe S 1.0), ist es
`true` nach einem `ok` der Aktion aus `test_db` und `false` nach einem `ok` der aus
`test_db.end`. Damit das stimmt, antwortet eine Aktion, die einen Zustand herstellt, **nie `ok`,
ohne ihn hergestellt zu haben** — `error`, wenn der Mensch ablehnt, und bei jedem Fehlschlag (die
Vorbereitung endet dort, §6.3), `ok` sonst; Einzelheiten gehören in den Antworttext. Ein Abbau, der
nichts abzubauen findet, antwortet `ok`. Über den vorbelegten Schlüssel `resumed` erfährt die
herstellende Aktion, ob der Lauf fortgesetzt wird, und kann einen stehenden Zustand ohne Rückfrage
weiterverwenden.

**Testlog älterer Läufe:** Das Werkzeug liest und schreibt zusätzlich die Felder `history[]` je
Schritt, `setup` und `test_db` samt `test_db.active` an der Wurzel und `pass_remark` in der
Zusammenfassung, damit Läufe früherer Tester lesbar bleiben.

### 6.3 Unbekannte Aktion, keine Verbindung, Fehler

Für alle Fälle dieselbe Regel: **der Lauf hält nie an, der Handgriff erscheint als Text.**

| Fall | Was der Tester tut |
|---|---|
| keine Anwendung verbunden | Knöpfe ▶ sind grau; der Text des Punkts steht da wie in jeder Liste |
| Aktion steht nicht in der Liste aus `hello` | schon beim Laden der Liste: Hinweis „3 Aktionen kennt MeineAnwendung 1.2.0 nicht“ mit den Namen; am Punkt: „von Hand:“ + Text |
| Antwort `unknown` / `invalid` / `error` | Meldung der Anwendung in Rot am Punkt, darunter „von Hand:“ + Text |
| keine Antwort in der Frist | wie Fehler, Text „keine Antwort nach 10 s“ |
| der Tester hat die Anwendung gestartet (`start`, §7), aber in der Frist kommt kein `hello` | eigene Meldung: „gestartet, aber nicht verbunden — läuft die Anwendung schon ohne `--testing`?“; typisch für eine Anwendung, die je Exe nur eine Instanz zulässt |
| Aktion mit `asks_first` (schließt Tabs, verwirft Ungespeichertes) | der Tester fragt einmal je Vorbereitung, was gleich passiert |

Jede ausgelöste Aktion steht mit Name, Status und Text im Testlog des Schritts (`actions[]`).
Das Urteil bleibt immer beim Menschen — eine gescheiterte Aktion macht keinen Punkt zu Fail.

**Mehrere Aktionen an einem Punkt** laufen der Reihe nach, und die Reihe **endet bei der ersten,
die scheitert**: die folgenden laufen nicht, denn sie bauen meist auf der gescheiterten auf. Der
Tester nennt die gescheiterte Aktion und zeigt den Handgriff. Status im Testlog: von der Anwendung
`ok`, `error`, `unknown`, `invalid`; vom
Tester `timeout` (keine Antwort), `disconnected` (keine Verbindung), `skipped` (`first_run_only` beim
Fortsetzen) und `cancelled` (der Mensch hat bei
`waits_for_human` abgebrochen).

### 6.4 Fortsetzen eines Laufs

Wird ein Lauf fortgesetzt (neuer Start des Testers, oder die Anwendung hat sich neu verbunden),
bietet der Tester die Vorbereitung erneut an, lässt dabei aber jede Aktion mit `STS_FIRST_RUN_ONLY`
aus: es wird nur hergestellt, nie abgeräumt. Aktionen mit `STS_ASKS_FIRST` laufen, nach der
Rückfrage. Das setzt voraus, dass die übrigen Aktionen der Vorbereitung wiederholbar sind — eine
Aktion, die eine Datei öffnet, antwortet `ok`, wenn die Datei schon offen ist; eine, die eine
Test-Datenbank einrichtet, wenn sie schon aktiv ist.

**Woran der Tester das Fortsetzen erkennt:** der Lauf trägt schon mindestens eine Bewertung (Pass,
Pass mit Befund, Fail oder übersprungen). Ein Lauf ohne Bewertung gilt als erster Lauf, auch wenn
die Vorbereitung schon einmal gelaufen ist.

**Welchen Lauf der Tester beim Öffnen einer Liste nimmt:** den jüngsten der Liste, **solange er
offene Schritte hat** (`summary.open` des Testlogs über null). Ist der jüngste abgeschlossen,
beginnt ein neuer Lauf; die Kopfzeile sagt es, und der abgeschlossene bleibt unverändert. Sortiert
wird nach dem Namen, der den Zeitstempel trägt.

**Der Build hängt am Urteil:** jeder bewertete Schritt trägt `build { exe, exe_timestamp }` vom
Zeitpunkt der Bewertung — die Exe der verbundenen Anwendung aus `hello`, sonst die der Liste oder
`start.exe` des Projekts; der Stempel ist ISO. Wird ein Urteil zurückgenommen, fällt sein `build`
weg. Der Block `build` an der Wurzel nennt den zuletzt benutzten Build; ohne Verbindung bleibt er
beim Fortsetzen stehen, bis wieder bewertet wird. Ein Urteil ohne eigenen Stempel (aus einem
älteren Lauf) bekommt beim Fortsetzen den, den der Lauf bis dahin an der Wurzel nannte — so bleibt
ein Pass vom Juni ein Pass gegen den Build vom Juni, auch wenn der Lauf im Oktober weitergeht.

**Zeitpunkt des Urteils:** neben `rated` (Tag und Uhrzeit ohne Jahr, zum Lesen) trägt jedes Urteil
`rated_at` (ISO, Ortszeit). Beim Zurücknehmen auf offen geht `rated_at` mit `rated`.

**Verwaiste Urteile:** Texte, Links, `areas` und die Schrittmenge kommen beim Fortsetzen aus der
aktuellen Liste. Trägt das Testlog ein Urteil, eine Bemerkung oder Bilder zu einem Schritt, den die
Liste nicht mehr kennt, bleibt er mit `"orphaned": true` in `steps[]`, steht am Ende unter „Nicht
mehr in der Liste“, lässt sich ansehen, nicht bewerten, und zählt weder in der Summe noch im
Indikator.

**Regeln fürs Testlog:** ein Report je Lauf, `<lauf>.report.md`, bei jedem Schreiben; die erzeugte
Vorbereitung `V0` steht in `steps[]` als `kind: prep`; `summary.open` zählt Vorbereitungen nie.

**Öffnen und Verbinden ändern kein Testlog**, auch nicht das eines fortgesetzten Laufs; geschrieben
wird erst nach einer Bewertung, einem Screenshot, einem Schrittwechsel oder beim Schließen.

### 6.5 Ablage

Ohne Projektdatei schreibt das Werkzeug nach `<Ordner der Liste>/sichttest-logs/`. Mit
Projektdatei (§7) nennt jeder Listenordner seine Ablage (`storage`); dorthin gehen Testlog, Report,
Screenshots und die Ergebnis-DB.

Die **Kennung eines Schritts** ist je Ablage eindeutig; die letzten Ergebnisse eines Schritts
werden je Ablage über alle Listen gelesen, damit ein verschobener Schritt seine Historie behält.

### 6.6 Ergebnis-DB

Je Ablage führt das Werkzeug `test-results.sqlite`, gespiegelt bei jedem Schreiben; **das Testlog
bleibt die Wahrheit**, die DB ist der Index dazu. Die Tabelle `test_run` hat eine Zeile je Lauf
(`run_id`, `protocol`, `log_file`, Build, Anfang, Ende und Summen), `test_step` eine je Schritt eines
Laufs (Urteil, Bemerkung, Bilder, Archiv, `build_exe`, `build_timestamp`, `rated_at`). `log_file` ist
der Dateiname des Testlogs ohne Ordner. Spalten werden nur ergänzt. Vorbereitungen werden nicht
gespiegelt, verwaiste Urteile schon. Gesucht wird ein Lauf über den Namen ohne Groß-/Kleinschreibung.

- **Die DB der Tester bis v0.4.0** heißt `testergebnisse.sqlite`. Das Werkzeug liest sie nur; ältere
  Tester und andere Programme können sie weiter benutzen. Bei jedem Öffnen einer Ablage übernimmt es
  die Läufe, die jene DB kennt und die eigene nicht — aus ihren Testlogs. Ein Lauf, dessen Testlog
  fehlt, bleibt nur in der alten DB.
- Angelegt wird die DB beim ersten Schreiben in einer Ablage, oder beim ersten Lesen, wenn es eine
  ältere gibt. **Das Öffnen einer Ablage kann also in die DB schreiben**, nie aber in ein Testlog.
- Setzt ein älterer Tester einen Lauf fort, der schon in `test-results.sqlite` steht, zieht die Zeile
  mit dem nächsten Schreiben dieses Werkzeugs nach.
- Ein Fehler der DB hält nichts an; er steht einmal im Fenster.
- **Ältere Testlogs einlesen** spiegelt alle `*.testlog.json` der Ablage, deren Name die DB nicht
  kennt — über alle Listen der Ablage, **nur auf diesen Klick**, nie beim Öffnen einer Liste, und
  ohne ein Testlog zu ändern. Eine Datei, die sich nicht als Testlog lesen lässt, wird übergangen
  und gezählt.
- Ein älterer Lauf öffnet aus der Statistik **nur zum Ansehen**: nichts wird geschrieben, weder
  Testlog noch DB. **Diesen Lauf fortsetzen** macht einen Lauf mit offenen Schritten bearbeitbar,
  **Diesen Lauf bearbeiten** einen abgeschlossenen; die Kopfzeile nennt ihn dann „wieder geöffnet“.

### 6.7 Nachtest-Indikator

**Wann es ihn gibt:** sobald die Projektdatei `weighting` nennt, auch leer — dann wirkt nur die
Historie (nie verifiziert, letzter Fail). Ohne den Schlüssel, und ohne Projektdatei, gibt es
keinen.

**Dringlichkeit je Schritt, 0 bis 1:** Vorbereitung 0 · in `retest_steps` genannt 1,0 · nie
verifiziert 1,0 · letztes Ergebnis Fail 1,0 · sonst das höchste `weight` einer Area des Schritts,
die nach dem letzten Pass geändert wurde. `skip` ist nicht verifiziert, `pass_remark` zählt als
verifiziert. Die git-Schicht hebt nur auf `auto_weight` (Vorgabe 0,5), nie senkt sie.

- Schwellen: 🔴 ab 0,7 · 🟡 ab 0,3 · darunter unkritisch.
- Bezug beider Schichten ist der Build am Urteil, sonst der des Laufs, sonst sein Start.
  Zeitstempel werden als Zeitpunkte verglichen, nicht als Text (die git-Datei trägt eine Zone, der
  Build-Stempel nicht; ohne Zone gilt Ortszeit). Die Hand-Schicht vergleicht tageweise, wenn
  `changed` ein reines Datum ist — gegen den Tag des Urteils (`rated_at`); ein Urteil ohne
  `rated_at` gilt am Start seines Laufs.
- „Das letzte Ergebnis“ eines Schritts ist das mit dem jüngsten Urteil, über alle Listen der Ablage
  (nach Schritt-Kennung), nicht das aus dem zuletzt begonnenen Lauf.
- **↷ Unkritische überspringen** setzt offene Schritte unter 0,3 nach einer Rückfrage auf `skip`,
  mit der Bemerkung „Auto-Skip (Nachtest-Indikator …): …“ und dem Merkmal `"auto_skip": true`;
  derselbe Knopf nimmt genau diese wieder auf, ohne von Hand Übersprungene anzufassen.
- Im Fenster: 🔴 und 🟡 nur an offenen Schritten; die Begründung in einer Zeile am Schritt; in der
  Listenwahl je Liste die Zahl der 🔴 und 🟡. Wird ein Lauf gegen einen anderen Build fortgesetzt
  als den, den sein Testlog nennt, sagt es die Kopfzeile.

**Die Hand-Datei** (`weighting.manual[]`): `areas { <name>: { weight, changed, note?, auto_weight?,
paths[]? } }`, `retest_steps { <kennung>: <grund> }`, `auto_weight` an der Wurzel. `changed` ist ein
Datum oder ein ISO-Zeitstempel; `paths` sind Muster (wie `fnmatch`) für die git-Schicht.
**Die git-Datei** (`weighting.git[]`): `areas { <name>: { changed, commit, file, commits } }`,
`changed` als ISO-Zeitstempel mit Zone. Sie ist rechnerlokal. Mehrere Dateien je Schicht werden in
der Reihenfolge der Liste verschmolzen: `areas` und `retest_steps` je Schlüssel, alles andere
überschrieben. Eine genannte Datei, die fehlt, wird still übergangen.

**Der Hook** `tools/weighting_autoupdate.py` (post-commit und
post-merge, eingerichtet von `install_hooks.ps1`, braucht Python) nimmt `manual[i]` als Quelle der
Muster und schreibt `git[i]`; fehlt `git[i]`, schreibt er für `manual[i]` nichts. Er endet immer mit
0.

### 6.8 Befund-Archiv

`history[]` je Schritt: `{ archived, result, remark, screenshots, rated, build }`.

- **🗄 Archivieren** nimmt den Befund, wie er im Feld steht, leert Bemerkung und Bilder und lässt
  das Urteil stehen; ohne Bemerkung und Bild gibt es nichts zu archivieren.
- **Von selbst**, wenn sich der Text eines Schritts ändert, der nicht offen ist (ohne Rand
  verglichen) — beim Neubewerten, beim Sichern der Bemerkung (auch beim Schrittwechsel) und vor
  einem neuen Screenshot.
- Bei jedem Wechsel eines Urteils in ein anderes, auch beim Zurücknehmen auf offen: der Eintrag
  trägt dann Urteil, `rated`, `build` und die Bemerkung des alten Stands, auch wenn sie leer ist,
  und keine Bilder; Bemerkung und Bilder bleiben am Schritt, solange der Text gleich bleibt. Hat
  die geänderte Bemerkung den alten Befund schon abgeheftet, entsteht kein zweiter Eintrag. Ein
  Bild allein und dasselbe Urteil noch einmal archivieren nichts.
- Das nächste Bild bekommt eine Nummer über der höchsten, die der Schritt je trug, auch im Archiv.
- Am Schritt steht eine Zeile mit den jüngsten zwei Einträgen, alle im Tooltip; der Report nennt je
  Schritt alle, den jüngsten zuerst (Abschnitt **Historie**). Die Ergebnis-DB spiegelt `history`.

### 6.9 Sprache

Das Fenster gibt es auf Deutsch und Englisch. **Vorgabe ist Deutsch**; die Auswahl oben rechts stellt um,
wirksam beim nächsten Start des Testers (Einstellung `language`: `de` oder `en`).

- Die Sprache umfasst das Fenster, den Report und die freien Texte im Testlog: Meldungen des Testers
  zu einer Aktion, den Titel einer erzeugten Vorbereitung, den Abschnitt verwaister Urteile, die
  Bemerkung übersprungener Schritte.
- **Schlüssel, Ergebnisse und Status folgen ihr nie.** Ein Lauf lässt sich deshalb in der anderen
  Sprache fortsetzen; was schon geschrieben ist, bleibt, wie es geschrieben wurde.
- Texte einer Liste erscheinen, wie sie in der Liste stehen. Texte der Anwendung (`text`, Zustand,
  Grund) kommen von der Anwendung; die DLL nennt ihre eigenen Gründe auf Englisch.
- Englisch ist die Sprache des Quelltexts. Die deutschen Texte stehen in
  `projects/exec/Sichttest/translations/sichttest_de.ts` und kommen mit ins Programm; fehlen sie darin,
  bleibt das Fenster englisch, und der Selbsttest scheitert.

## 7. Die Projektdatei

**Eine Datei je Anwendung, im Repo der Anwendung, versioniert:**
`.sichttest/sichttest.project.json`. Sie trägt alles, was der Tester über das Projekt wissen muss
und was sich ändern kann, ohne dass jemand übersetzt. Vorlage:
[templates/.sichttest/sichttest.project.json](../templates/.sichttest/sichttest.project.json).

**Ort und Root:** Die Datei liegt im Ordner `.sichttest` im Root des Projekts. **Alle Pfade in der
Datei gelten ab dem Root** — dem Ordner über `.sichttest` —, nicht relativ zur Datei.

```json
{
  "schema": 2,
  "application": "MeineAnwendung",
  "start": { "exe": "out/build/release/MeineAnwendung.exe", "arguments": ["--testing"] },
  "lists": [
    { "folder": "tests/sichttest", "storage": "tests/sichttest-logs" },
    { "folder": "docs", "pattern": "Sichttest_*.md", "storage": "tests/sichttest-logs" }
  ],
  "weighting": {
    "manual": [ "tests/sichttest/test-weighting.json" ],
    "git":  [ "tests/sichttest/gitWeighting.json" ]
  },
  "mapping": {
    "setup.close_all_tabs": "tabs_schliessen",
    "setup.open":           "datei_oeffnen pfad",
    "tab":                  "tab_zeigen titel",
    "restart":              "neustart",
    "sql":                  "sql_einfuegen sql",
    "test_db":              "testdb_einrichten name seed resumed",
    "test_db.end":          "testdb_abbauen when=test_db"
  }
}
```

| Schlüssel | Bedeutung | fehlt er |
|---|---|---|
| `schema` | Fassung dieser Datei; unbekannte Schlüssel werden überlesen | gilt als 1 |
| `application` | der Name, unter dem sich die Anwendung meldet (`sts_config.application`) | der Tester nimmt die einzige verbundene Anwendung |
| `start` | wie der Tester die Anwendung startet, **wenn sich in seiner Sitzung noch keine gemeldet hat**. Hatte sich eine gemeldet (Absturz, Neustart), startet er die Exe aus deren `hello` — sonst holte er nach dem Absturz einer Debug-Exe die Release-Exe | er startet sie nicht, der Mensch tut es |
| `lists[]` | Listenordner (oder einzelne Listen), je mit `storage` und optional `pattern` (Dateimuster, etwa `"Sichttest_*.md"` — ohne es nimmt das Werkzeug jede `*.md` mit Schritten). Ein genannter Ordner, den es nicht gibt, wird still übergangen (etwa ein lokaler Ordner, der in einem frischen Klon fehlt) | der Root des Projekts; Ablage `sichttest-logs/` im Root |
| `weighting { manual[], git[] }` | **schaltet den Nachtest-Indikator ein** (§6.7), auch leer. Dateien in **zwei Schichten**, die verschieden gerechnet werden: `manual` trägt je Bereich `weight`, `changed`, `note`, dazu `retest_steps` und `auto_weight`; `git` trägt `changed`, `commit`, `file` und hebt nur auf `auto_weight`. Innerhalb einer Schicht gilt die Reihenfolge der Liste. Eine genannte Datei, die fehlt, wird still übergangen. Format und Pflege bleiben bei der Anwendung | kein Indikator |
| `mapping` | welche Aktion ein Feld des JSON-Formats auslöst (§6.2): der Name der Aktion, danach die Schlüssel, die als Argumente unverändert aus dem Feld mitgehen (ein Array wie `seed` bleibt ein Array; was die Zeile nicht nennt, geht nicht mit). Jeder Schlüssel ist zugleich ein Link im Text (`tab://…`, `sql:…`, `datei:…`; §6.2). **Vorbelegt ist der Schlüssel `resumed`**: er ist kein Feld der Liste, der Tester füllt ihn beim Aufruf mit `true`, wenn der Lauf schon eine Bewertung trägt (§6.4), sonst mit `false`; die Anwendung bekommt ihn unter diesem Namen (P 1: §4.1). Ein Stück `when=<state>` ist kein Schlüssel: es nennt den Zustand der Anwendung, für den die Aktion da ist (§6.2) | das Feld wird gelesen und als Text gezeigt |

Die kleinste sinnvolle Datei nennt nur die Anwendung, ihren Start und ihre Listen:

```json
{ "schema": 2, "application": "MeineAnwendung",
  "start": { "exe": "out/build/release/MeineAnwendung.exe", "arguments": ["--testing"] },
  "lists": [ { "folder": "docs/tests", "pattern": "Sichttest_*.md" } ] }
```

**Wie sie gefunden wird**

- Start über die Anwendung: `hello` nennt den Pfad der Exe. Der Tester sucht von dort **aufwärts**
  bis zum ersten Ordner `.sichttest`, der eine `sichttest.project.json` enthält.
  `sts_config.project_file` setzt den Pfad ausdrücklich, falls die Exe außerhalb des Repos liegt.
- **Wechsel der Listen bei `hello`:** Meldet sich eine Anwendung, deren Projektdatei eine andere
  ist als die gerade offene, öffnet der Tester die Listen ihres Projekts — auch wenn er von Hand
  mit anderen Listen gestartet war. Er wechselt nicht, solange Aktionen laufen, und nicht, wenn die
  Anwendung keine Projektdatei hat.
- Start von Hand: `Sichttest <projektdatei>` oder `Sichttest <ordner>` — im zweiten Fall sucht er
  vom Ordner aufwärts. Ohne Projektdatei arbeitet er mit dem Ordner allein.
- **Eine ausdrücklich genannte Projektdatei** (`Sichttest <projektdatei>`,
  `sts_config.project_file`) muss ebenfalls in einem Ordner `.sichttest` liegen; ihr Name ist
  frei (im Aufruf von Hand muss er auf `.project.json` enden, daran erkennt der Tester sie). Root
  ist der Ordner über `.sichttest`, wie bei der gesuchten Datei. Liegt sie woanders, lädt der
  Tester sie nicht, öffnet keine Liste und meldet: „Die Projektdatei <pfad> liegt nicht in einem
  Ordner .sichttest.“
- Eine Projektdatei, die sich nicht laden lässt (falscher Ort, nicht lesbar, kein JSON), wird
  gemeldet und nicht umgangen: der Tester zeigt dann auch die Listen des Ordners nicht.

**Was die Datei zusammenführt:** ein Ort für Listen, Ablage, Gewichtung und Start; derselbe für
einen von der Anwendung und einen von Hand gestarteten Tester; und die Namen der Aktionen bleiben
bei der Anwendung. Eine neue Anwendung schreibt eine solche Datei und meldet Aktionen an; an
Werkzeug, DLL und Schnittstelle ändert sich dafür nichts.

### 7.1 Wo der Tester bei der Anwendung liegt

`Sichttest.exe` bringt **sein eigenes Qt** mit. Es darf deshalb **nicht neben der Exe der
Anwendung liegen**: dort liegt deren Qt, und beide Sätze heißen `Qt6Core.dll` (die Anwendung kann
eine andere Qt-Fassung benutzen, oder ein Debug-Build lädt `Qt6Cored.dll`).

Suchregel der DLL für den Tester, in dieser Reihenfolge: Umgebungsvariable `SICHTTEST_EXE` (für
die Entwicklung am Werkzeug) → `<Ordner der DLL>\sichttest\Sichttest.exe` (§10, D2).

### 7.2 Die deutsche Form

Bis v0.4.0 trugen die Projektdatei (`schema` 1), die Listen und das Testlog deutsche Namen. Der Tester
liest sie weiter; **bestehende Dateien müssen sich nicht ändern**. Tester bis v0.4.0 lesen Projektdatei
und Listen nur in der deutschen Form.

| Heute | Wird weiter gelesen |
|---|---|
| `sichttest.project.json`, `….project.json` | `sichttest.projekt.json`, `….projekt.json` |
| `*.testprotocol.json` | `*.testprotokoll.json` |
| Projektdatei: `application`, `start.arguments`, `lists`, `folder`, `storage`, `pattern` | `anwendung`, `start.argumente`, `listen`, `ordner`, `ablage`, `muster` |
| Projektdatei: `weighting { manual, git }`, `mapping`, `test_db.end`, `when=`, `resumed` | `gewichtung { hand, git }`, `abbildung`, `test_db.ende`, `wenn=`, `fortgesetzt` |
| JSON-Liste: `application`, `preparation`, `teardown`, `actions` | `anwendung`, `vorbereitung`, `nachbereitung`, `aktionen` |
| Aktion: `action`, `arguments`, `timeout`, `when`; Wert `{resumed}` | `aktion`, `mit`, `frist`, `wenn`; `{fortgesetzt}` |
| Markdown: `**Application:**`, `` `action: …` ``, Titel **Prepare** | `**Anwendung:**`, `` `aktion: …` ``, Titel **Vorbereiten** |
| Testlog: `control { application, product, state, reason }`, `states { … { standing } }` | `steuerung { anwendung, produkt, zustand, grund }`, `zustaende { … { steht } }` |
| Testlog, Schritt: `step_actions`, `orphaned` | `aktionen`, `verwaist` |
| Testlog, ausgelöste Aktion: `action`, `arguments` | `aktion`, `mit` |
| Status: `error`, `unknown`, `invalid`, `timeout`, `disconnected`, `skipped`, `cancelled` | `fehler`, `unbekannt`, `ungueltig`, `frist`, `getrennt`, `ausgelassen`, `abgebrochen` |
| `control.state`: `connected`, `disconnected`, `rejected` | `verbunden`, `getrennt`, `abgelehnt` |

- Der Tester entscheidet Schlüssel für Schlüssel, nicht nach `schema`; stehen beide in einer Datei, gilt
  der englische.
- Liegen beide Projektdateien im selben `.sichttest`, gilt `sichttest.project.json`. Ein Ordner weiter
  unten geht weiterhin einem weiter oben vor, gleich welcher Name.
- Eine Liste behält ihre Läufe, wenn sie von `X.testprotokoll.json` in `X.testprotocol.json` umbenannt
  wird. Umbenennen, nicht kopieren: zwei Listen gleichen Namens teilen sich ihre Läufe.
- Beide Formen führen zum selben Testlog.
- Ein Testlog in der deutschen Form lässt sich fortsetzen und ansehen wie jedes andere. Es wird erst
  beim nächsten Schreiben englisch; die Argumente seiner Aktionen bleiben, wie sie gesendet wurden.
  Tester bis v0.4.0 können ein englisches Testlog fortsetzen — Urteile, Bemerkungen und Bilder haben
  in beiden dieselben Schlüssel —, sehen aber `control`, `states` und `orphaned` nicht.

## 8. Laden nur bei `--testing`

Die Anwendung wird **nicht gegen die DLL gelinkt**. Der Kopf `sichttest_control.hpp` lädt
`SichttestControl2.dll` zur Laufzeit (`LoadLibrary`, Adressen der Aufrufe einzeln geholt), und
zwar nur dort, wo die Anwendung es verlangt — im Zweig `--testing`. Geladen wird mit **vollem
Pfad** aus dem Ordner der Exe, nie über den Suchpfad.

- Ein gewöhnlicher Start lädt nichts und öffnet nichts. Das ist durch den Aufbau gegeben, nicht
  durch eine Abfrage, die jemand vergessen kann.
- Fehlt die DLL, sagt `--testing` das in einem Satz, und die Anwendung läuft weiter.
- Die Anwendung braucht zum **Bauen nur die Köpfe**; DLL und Tester sind Laufzeit-Beigaben. Eine
  Import-Bibliothek und ein Linker-Schalter für verzögertes Laden entfallen.
- **Welche DLL geladen ist**, sagen `Session::version()` und `Control::version()`: S, die Spanne
  von P und das Produkt. Die Datei `VERSION` liegt nur in der Wurzel des Pakets, nicht neben der
  Exe.
- Der Kopf `sichttest_control.hpp` bindet `<windows.h>` ein und setzt davor
  `WIN32_LEAN_AND_MEAN` und `NOMINMAX`, falls sie fehlen; beide gelten dann für den Rest der
  einbindenden Datei. Deshalb gehört der Kopf in **eine** `.cpp` und nicht in einen Kopf der
  Anwendung.

**Fehlt das Paket, fehlen auch die Köpfe** (andere Plattform, D3; oder kein Netz beim ersten
Holen). Die Anwendung übersetzt dann ohne Steuerung. Ist das Paket da, setzt der Bezug (§9) am
Target neben dem Include-Pfad das Define `SICHTTEST_AVAILABLE=1`:

```cpp
#ifdef SICHTTEST_AVAILABLE
#  include <sichttest_control_qt.hpp>
#endif
```

Alles, was die Steuerung benutzt, steht hinter `#ifdef SICHTTEST_AVAILABLE` an **einer** Stelle
der Anwendung (dem Anmelden der Aktionen). Das Define kommt aus derselben Funktion wie der
Include-Pfad; welcher Zweig gilt, steht damit im Configure-Log.

## 9. Paket und Bezug

**Was eine Version liefert** (ein Paket je Tag `vX.Y.Z`, als Release auf GitHub):

```
sichttest-vX.Y.Z-win64/
├── include/    sichttest_control.h · sichttest_control.hpp · sichttest_control_qt.hpp
├── bin/        SichttestControl2.dll
├── sichttest/  Sichttest.exe mit seinem Qt
├── tools/  weighting_autoupdate.py, install_hooks.ps1 (Nachtest-Indikator)
└── VERSION     drei Zeilen: produkt=0.4.0 · s=2.0 · p=2 (von P nur die große Fassung)
```

Gebaut wird das Paket nur als Release, ohne `.pdb`. Verbindlich stehen S und P im Kopf
`sichttest_control.h`; die Datei `VERSION` entsteht aus der Schablone `packaging/VERSION.in`
(`@VERSION@` aus `Solution.json`, S und P von Hand), und der Selbsttest hält S und P der
Schablone gegen den Kopf. Die Produktversion steht nicht im Kopf: DLL und Tester bekommen sie
beim Bauen als Define `STS_PRODUCT` aus `Solution.json`, die Anwendung fragt sie mit
`sts_version()` ab.

**Pin:** jede Anwendung nennt in einer Datei `sichttest.pin` Version, Adresse und Prüfsumme
(Vorlage: [templates/sichttest.pin](../templates/sichttest.pin)). Die Prüfsumme ist die der
**veröffentlichten** Datei — sie ändert sich mit jedem Schnüren, auch bei gleichem Inhalt:

```cmake
set(SICHTTEST_VERSION "v0.4.0")
set(SICHTTEST_URL     "https://github.com/PatrikNeunteufel/SichtTest_Helper/releases/download/${SICHTTEST_VERSION}/sichttest-${SICHTTEST_VERSION}-win64.zip")
set(SICHTTEST_SHA256  "<64 Hex-Zeichen>")
set(SICHTTEST_FALLBACK_PATHS "../SichtTest_Helper/out/package")   # optional
```

Gesucht wird in dieser Reihenfolge: `SICHTTEST_LOCAL_DIR` (Entwicklung) → Zwischenspeicher
`.externals/sichttest/<version>/` → Herunterladen mit Prüfsumme → Fallback-Pfade.

**Ohne Netz baut die Anwendung weiter.** Zwei Fälle:

- Das Paket liegt schon im **Zwischenspeicher** (nach dem ersten Holen): kein Netz nötig, keine
  Warnung; Köpfe, Define und Laufzeitdateien sind da.
- Das Paket liegt **weder im Zwischenspeicher, noch lässt es sich holen:** es gibt eine Warnung
  (`[CraftPackage]`, W304), die Köpfe fehlen, das Define `SICHTTEST_AVAILABLE` wird nicht
  gesetzt, und es wird nichts kopiert. Die Anwendung übersetzt dann ohne Steuerung (§8), und
  `--testing` läuft ohne sie.

**Mit CMakeCraft** (ab v0.10.0; Vorlage:
[templates/integration/Solution.external.json](../templates/integration/Solution.external.json)):

| Bedarf | Wie |
|---|---|
| fertiges Paket in gepinnter Version holen | External mit `"archive": true` und `"pin": "sichttest.pin"`; Reihenfolge und Prüfsumme wie oben |
| Include-Pfad und Define, ohne zu linken | `include_dirs`, `define` — beides gilt **nur am Target, das das External nennt** (PRIVATE), nicht an denen, die davon abhängen |
| DLL und den Ordner des Testers neben die Exe legen | `runtime { files, dirs }`, je Konfiguration; abschaltbar je Target mit `external_options` |

**Ohne CMakeCraft** (Vorlage:
[templates/integration/sichttest.cmake](../templates/integration/sichttest.cmake)): die
eigenständige Datei `CMakeCraftPackage.cmake` aus dem Repo von CMakeCraft, als unveränderte Kopie
im Repo der Anwendung, mit `craft_package_fetch` und `craft_package_deploy`. Mindestversion von
CMake: 3.26.

Zwei Dinge, die eine Anwendung wissen muss:

- **Die Kopie neben die Exe läuft, wenn das Target gebaut wird.** Nach einem Wechsel der
  Paketversion die Exe bauen, sonst bleiben DLL und Tester daneben die alten.
- **Der Zwischenspeicher gilt über die Version, nicht über die Prüfsumme.** Wird unter derselben
  Version neu geschnürt, den Ordner `.externals/sichttest/<version>/` löschen.

**In diesem Projekt** steht das Paket im Block `packages` von `Solution.json`; das Target
`package_sichttest` (nicht in ALL, nur Release) legt `out/package/sichttest-v<version>-win64/`, die
`.zip` und die `.zip.sha256` an. Veröffentlichen: [Releasing.de.md](Releasing.de.md).

## 10. Grundentscheidungen

| # | Entscheidung | Warum |
|---|---|---|
| D1 | **Bezug:** Jede Version liefert ein fertiges Paket (Köpfe, DLL, Tester mit seinem Qt) als Release am Git-Tag; die Anwendung nennt die Version in `sichttest.pin` und holt das Paket beim Configure; `SICHTTEST_LOCAL_DIR` zeigt für die Entwicklung auf einen lokalen Stand. | Anwendungen bauen verschieden (mit und ohne CMakeCraft, clang und MSVC); ein fertiges Paket hängt nicht daran, wie sie bauen. |
| D2 | **Ort des Testers:** Er liegt im Paket und wird als Unterordner `sichttest\` neben die Exe der Anwendung gelegt, mit seinem eigenen Qt. Die DLL findet ihn dort. | Zwei Qt-Sätze in einem Ordner stoßen zusammen (§7.1). |
| D3 | **Plattform:** Die Steuerung gibt es zuerst nur unter Windows. Die Schnittstelle ist plattformneutral; auf anderen Plattformen fehlt die DLL, und `--testing` läuft ohne Steuerung. | — |
| D4 | **Laden:** Die Anwendung linkt nicht gegen die DLL. Der Kopf lädt sie zur Laufzeit im Zweig `--testing`; fehlt sie, läuft die Anwendung ohne Steuerung weiter (§8). | Ein gewöhnlicher Start darf nichts laden können; eine fehlende DLL darf weder den Bau noch den Start brechen. |
| D5 | **Kanal:** Der Tester lauscht. Die DLL verbindet sich bei `--testing` und startet den Tester, falls keiner läuft. Nach einem Neustart der Anwendung verbindet sie sich erneut, der Lauf geht beim selben Schritt weiter. | Die Anwendung öffnet nichts, was andere erreichen könnten; der Tester überlebt Absturz und Neustart. |
| D6 | **Projektdatei statt Quelltext:** Was der Tester über ein Projekt wissen muss (Listen, Ablage, Start, Gewichtung, Abbildung), steht in `.sichttest/sichttest.project.json`, nicht im Quelltext der Anwendung; die Pfade gelten ab dem Root. | Die Schnittstelle passt für heutige und künftige Anwendungen ohne Änderung; ein neuer Listenordner braucht keine Übersetzung. |
| D7 | **Keine C++-Typen an der Grenze**, nur C. | Schon ohne Qt bindet eine C++-Grenze beide Seiten an denselben Compiler, dieselbe Laufzeitbibliothek und dieselbe Bauart (Debug und Release legen `std::string` verschieden an); hier treffen clang, MSVC und Debug-Builds aufeinander. |
| D8 | **Kein Qt in der DLL.** | Zwei Qt in einem Prozess stoßen schon bei einer Qt-Fassung zusammen (eine Release-DLL zieht `Qt6Core.dll` in einen Debug-Prozess, der `Qt6Cored.dll` geladen hat), und eine gegen eine Qt-Fassung gebaute DLL läuft nicht gegen die andere Fassung einer Anwendung. Die DLL verlangt nur die Release-Laufzeit von Visual C++, die jede Qt-Anwendung mitbringt; weil kein Speicher den Besitzer wechselt (§3), darf sie auch in einem Debug-Prozess laufen. |
| D9 | **C-Schnittstelle plus zwei kleine Köpfe** (`.hpp` ohne Qt, `_qt.hpp` für die Zustellung im GUI-Thread), in der Anwendung übersetzt. | Sie sind damit immer mit Compiler und Qt der Anwendung gebaut. |
| D10 | **Aktionen im GUI-Thread durch Abholen mit Wecker** (§3). | „Zustellen“ durch die DLL ginge nur, wenn sie die Ereignisschleife kennte — also mit Qt. |
| D11 | **Drei Nummern** (§5): P und S werden geprüft, das Produkt wird gepinnt. | Ohne die Trennung würde jeder Fehlerbehebung im Tester ein Pin-Wechsel in allen Anwendungen folgen. |
| D12 | **Das Werkzeug kennt keinen Aktionsnamen.** Felder des JSON-Formats werden erst über `mapping` in der Projektdatei zu Aktionen. | Die Abhängigkeit zeigt in eine Richtung: die Anwendungen kennen das Werkzeug, das Werkzeug kennt keine Anwendung. |
