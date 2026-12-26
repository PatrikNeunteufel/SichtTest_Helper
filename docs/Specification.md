**English** · [Deutsch](Specification.de.md)

# Sichttest control — Specification

> **Binding.** This document specifies how the tool `Sichttest.exe` drives an application under
> test: the C interface **S** of the DLL, the protocol **P** between DLL and tool, the version
> rules, the list formats, the project file, loading and the package. It describes interface
> **S 2.0** and protocol **P 2.0** and thus product version **v0.4.0** plus what the changelog lists
> as unreleased; v0.4.0 itself has S 1.1 and P 1.1, the same with German names (§4.1). The German translation ([Specification.de.md](Specification.de.md)) follows this
> text; where they differ, the English text applies.
>
> How to integrate an application step by step: [Integration_Guide.md](Integration_Guide.md).
> Templates: [templates/](../templates/). What each version added: [CHANGELOG.md](../CHANGELOG.md).
>
> All names are English. The earlier German form of the protocol is still spoken (§4.1), that of
> lists, project file and test log still read (§7.2). The window is in German or English (§6.9);
> this text quotes the English texts.

## 1. Principles

1. The tool is a program of its own. It is not linked into the applications as a library.
2. This project builds a **DLL** that provides the whole interface for controlling an
   application. Applications load it; tool, DLL and applications evolve separately, and
   compatibility is checked through version numbers (§5).
3. An application is driven only when it is started with an argument of its own, by convention
   `<Application>.exe --testing`.
4. The tool knows the list formats, but **no action name of any application**. Action names, their
   meaning and everything project-specific belong to the application: its source code registers
   the actions, its project file (§7) says where lists and results live.
5. **The run never stops, and the human always gives the verdict.** Every action has a text that
   describes the manual step; without a connection, or when an action fails, that text is what
   remains.

## 2. Parts and ownership

```
 Sichttest.exe (Qt, own process)                Application.exe --testing (its own Qt)
 ┌───────────────────────────────┐              ┌──────────────────────────────────────────┐
 │ lists, rating, log, report    │   channel    │ SichttestControl2.dll  (no Qt)          │
 │ triggers actions of a list    │◄────────────►│   channel, framing, queue                 │
 │ listens (server)              │  protocol P  │ ───────── C interface S ───────────────── │
 └───────────────────────────────┘              │ header sichttest_control.h (+ .hpp, Qt) │
                                                │   compiled in the application             │
                                                │ actions of the application (name → func)  │
                                                └──────────────────────────────────────────┘
```

| Part | Owned by | Content |
|---|---|---|
| `Sichttest.exe` | this project | lists, rating, test log, report; channel (listens), triggering actions, showing the manual step as text |
| `SichttestControl<S>.dll` | this project | channel, protocol P, queue; **no Qt, no C++ types at the boundary** |
| `sichttest_control.h` | this project | the C interface S (the only binding boundary) |
| `sichttest_control.hpp` | this project | small C++ header: loads the DLL at run time, RAII, lambdas as actions; **compiled in the application** |
| `sichttest_control_qt.hpp` | this project | Qt add-on: delivers callbacks in the GUI thread, `QString`/`QJsonObject` convenience; also compiled in the application |
| list formats, project file format | this project | §6, §7 |
| actions (names, effect, flags) | each application | registered at run time |
| project file, lists, weighting files | each application | in the application's repository |

## 3. Interface S of the DLL (C)

Principles: C types only; strings are UTF-8 and null-terminated; **memory never changes owner**
(what the DLL returns is valid until the next call or the end of the callback; what the
application passes in, the DLL copies at once); every structure starts with its size so that it
can grow in a minor version; no call throws.

```c
#define STS_S_MAJOR 2          /* version of interface S the application is compiled with */
#define STS_S_MINOR 0          /* 2.0: English names; the calls are those of S 1.1 */

typedef struct sts_session sts_session;        /* opaque */
typedef struct sts_reply sts_reply;            /* opaque, lives only during the callback */

typedef enum {
    STS_OK = 0,            /* done */
    STS_ERROR = 1,         /* action known but failed (the text says why) */
    STS_UNKNOWN = 2,       /* the application does not know this action */
    STS_INVALID = 3,       /* arguments do not fit */
    STS_INCOMPATIBLE = 4,  /* version S or P does not fit */
    STS_NO_TESTER = 5      /* no tester reachable */
} sts_status;

/* Flags of an action (sts_action.flags), meaning in §3. */
#define STS_ASKS_FIRST        0x1u   /* changes state that can be lost; the tester asks before */
#define STS_FIRST_RUN_ONLY    0x2u   /* tears down; skipped when a run is resumed */
#define STS_WAITS_FOR_HUMAN   0x4u   /* asks in the application; no time limit in the tester */
#define STS_ENDS_APPLICATION  0x8u   /* after the reply the application exits or restarts */

/* sts_state() */
#define STS_DISCONNECTED  0
#define STS_CONNECTING    1
#define STS_CONNECTED     2
#define STS_REJECTED      3

/* Callback of an action. Runs in the thread that calls sts_pump() — i.e. the GUI thread. */
typedef sts_status (*sts_callback)(void* user,
                                   const char* action,          /* name as registered */
                                   const char* arguments_json,  /* JSON object, UTF-8 */
                                   sts_reply* reply);           /* text for the tester */

typedef struct {
    uint32_t     size;           /* sizeof(sts_action) */
    const char*  name;           /* [a-z0-9_.], owned by the application */
    const char*  description;    /* one sentence, shown in the tester */
    const char*  parameters;     /* hint: "file=<path>" or similar, free text */
    uint32_t     flags;          /* STS_ASKS_FIRST | STS_FIRST_RUN_ONLY | STS_WAITS_FOR_HUMAN |
                                    STS_ENDS_APPLICATION */
    sts_callback callback;
    void*        user;
} sts_action;

typedef struct {
    uint32_t    size;            /* sizeof(sts_config) */
    uint16_t    s_major, s_minor;/* STS_S_MAJOR / STS_S_MINOR of the application */
    const char* application;     /* "MyApp" — the name the lists use */
    const char* version;         /* version of the application, goes into the test log */
    const char* project_file;    /* optional: path of the project file in a folder .sichttest; otherwise search rule §7 */
} sts_config;

/* Versions of the DLL, available without a session. Every pointer may be NULL. */
void       sts_version(uint16_t* s_major, uint16_t* s_minor,
                       uint16_t* p_major_min, uint16_t* p_major_max,
                       const char** product);                 /* "0.4.0" = tag of the repository */

/* Create a session; checks S (§5). Opens nothing yet. If it fails, sts_last_error(NULL)
   names the reason. */
sts_status sts_open(const sts_config* config, sts_session** session);
/* Register an action; before or after connecting (later ones are sent on). */
sts_status sts_register_action(sts_session* session, const sts_action* action);
/* Waker: called from the reader thread of the DLL as soon as something is waiting. May only
   post a nudge into the GUI thread (e.g. post an event). */
void       sts_set_waker(sts_session* session, void (*waker)(void* user), void* user);
/* Connect to the tester; starts it if none is listening. Returns at once, the result
   shows in the state. */
sts_status sts_connect(sts_session* session);
/* In the GUI thread: carry out waiting calls (callbacks run HERE). Returns their number. */
int        sts_pump(sts_session* session);
/* Attach a text to the reply (only inside the callback). */
void       sts_set_reply_text(sts_reply* reply, const char* text);
/* Free message to the tester; appears there in the status line and in the log. */
sts_status sts_notify(sts_session* session, const char* text);
/* Report a named state that the application sets up and tears down again (for example a test
   database). name: [a-z0-9_.]; standing: 0 or 1; text: free, may be NULL. Allowed at any time,
   also before sts_connect(): the DLL keeps the latest value per name and sends it on every
   change and after every connect. */
sts_status sts_report_state(sts_session* session, const char* name, int standing, const char* text);
/* Callback when an existing connection to the tester ends. orderly = 1: the tester said
   goodbye (it was closed); 0: connection lost. Runs like the callback of an action inside
   sts_pump(). The DLL does not reconnect by itself afterwards. */
void       sts_on_end(sts_session* session, void (*callback)(void* user, int orderly), void* user);
/* STS_DISCONNECTED, STS_CONNECTING, STS_CONNECTED or STS_REJECTED (version). */
int        sts_state(sts_session* session);
/* Reason of the last failure of this session. The text stays until a new failure replaces
   it; a success does not clear it. It is meaningful only right after a call that reported an
   error, or while the state is STS_DISCONNECTED or STS_REJECTED. */
const char* sts_last_error(sts_session* session);
/* Still writes out the goodbye (at most 2 s), then ends. Do not call from a callback. */
void       sts_close(sts_session* session);
```

**What is not in the interface:** paths to lists, storage, weighting, the location of the tester
and how the application is started. All of that is in the **project file** (§7), not in the
application's source code. The source code holds only the name, the version and the actions —
what only the source code can know. A new application therefore needs no change to the
interface, and a new list folder needs no recompilation.

**The four flags of an action** are set by the application when it registers the action:

| Flag | Meaning | What the tester does |
|---|---|---|
| `STS_ASKS_FIRST` | changes state that can be lost (closes tabs, discards unsaved work) but does **not ask itself** | asks before, once per preparation — also when resuming. The question carries the checkbox “Do not ask again in this session”: checked and answered yes, the tester asks no more until it is closed; this applies to all applications and lists |
| `STS_FIRST_RUN_ONLY` | tears down instead of setting up; belongs only at the start of a new run | skips the action when a run is **resumed** (§6.4) |
| `STS_WAITS_FOR_HUMAN` | the action asks **in the application** (dialogs); its duration depends on the human | no time limit; shows “waiting for the application” with **Cancel**: the tester stops waiting, a late answer is discarded |
| `STS_ENDS_APPLICATION` | after the answer the application exits or restarts | does not treat the end of the connection as an error, shows “Anwendung startet neu” (application restarting) and waits for the new connection |

An action carries `STS_ASKS_FIRST` **or** `STS_WAITS_FOR_HUMAN`, never both — the question is
asked in one place, where its text is right.

“Asks before” and “first run only” are separate flags because they do not always coincide: an
action that closes all tabs carries both; an action that loads a template and thereby replaces
unsaved work carries `STS_ASKS_FIRST`, but **is** the setting up and must run when resuming.

**No callback before `sts_connect()`.** Before it there is no connection and therefore no call;
afterwards callbacks run only inside `sts_pump()`. With the moment it calls `sts_connect()` the
application decides from when on it can be driven (for example only after it has restored its
start state).

**Re-entrancy.** A callback may open a modal dialog; that spins the event loop, and the wake-up
delivers `sts_pump()` again while the first callback is still running. Defined: per session **at
most one callback runs at a time**. An `sts_pump()` inside a callback runs nothing and returns 0;
what is waiting comes next after the callback ends (the DLL wakes again). No call is executed
twice. The tester sends only one call at a time per connection anyway.

**Callbacks in the GUI thread.** The DLL reads the channel in a thread of its own and puts every
call into a queue. Calls are executed **only** in `sts_pump()`, which the application calls in
its GUI thread. So that it need not poll, the DLL calls the **wake-up**; the Qt header sets it to
`QMetaObject::invokeMethod(…, Qt::QueuedConnection)`, so that `sts_pump()` runs in the next pass
of the event loop. The DLL knows neither Qt nor an event loop.

**In a Qt application** (with `sichttest_control_qt.hpp`):

```cpp
if (QCoreApplication::arguments().contains("--testing")) {
    m_control = sichttest::Control::load("MyApp", version);   // loads the DLL, else empty
    if (m_control) {
        m_control->registerAction("show_panel", "Brings a panel to the front", "name=<title>",
            [this](const QJsonObject& arg) -> sichttest::Result {
                return showPanel(arg["name"].toString())
                     ? sichttest::ok() : sichttest::error("no panel of this name");
            });
        m_control->connect();
    }
}
```

**The classes of the headers:** `sichttest::Session` in `sichttest_control.hpp` (no Qt; actions
as lambdas that receive the arguments as JSON text) and `sichttest::Control` in
`sichttest_control_qt.hpp` (arguments as `QJsonObject`, delivery in the GUI thread). Both are
created through `load(application, version, …)` and are empty when the DLL is missing or its version
does not fit; both offer `registerAction()`, `connect()`, `notify()`, `state()`, `lastError()`,
`version()`, `reportState()` and `onEnd()`. Results are built with
`sichttest::ok()`, `sichttest::error(text)` and `sichttest::invalid(text)`. An exception thrown
by an action becomes status `error` with its text.

**States of the application.** What an application sets up and tears down again, only the
application itself knows — a test database may still stand from an old run or may have been
removed by hand. The application therefore reports such states by name (`sts_report_state`, in
the headers `reportState(name, standing, text)`), and the tester does not keep its own idea of what
is true. Through `sts_on_end` (`onEnd`) the application learns that the tester has gone.

**Deliberately not included:** actions that complete later (answer after the callback has
returned), and events of the application as a condition of a step. Both can be added as a minor
version (new calls).

## 4. Channel and protocol P (tool ↔ DLL)

**The tester listens, the DLL connects** — not the other way round.

- The application opens nothing that could be accessed from outside; with `--testing` it builds a
  connection **outwards**.
- The tester survives a crash and restart of the application. The restarted application connects
  again, and the run continues at the same step, without the tester having to know anything about
  the restart.
- **Ending:** if the application says goodbye in order (`goodbye`) and it started the tester
  (`--control`), the tester shows below the status line “The application … has ended” with the
  button **Quit tester**. It does not close by itself and does not ask modally; if the application
  connects again, the notice disappears. No notice after a lost connection, after an action with
  `STS_ENDS_APPLICATION`, and for a tester started by hand. If the human closes the tester, the
  application keeps running; it learns of it through `sts_on_end`.
- Several applications can be connected at the same time; a list names its application (§6), and
  the tester chooses the connection by the name from `sts_config.application`.

**Start sequence** (`Application.exe --testing`):

1. The application loads the DLL (§8), registers its actions, calls `sts_connect()`.
2. The DLL looks for the tester's channel. If none is listening, it starts `Sichttest.exe`
   (search rule §7.1) with `--control` (up to v0.4.0 `--steuerung`, which the tester still accepts)
   and retries for up to 10 s.
3. `hello` → `welcome` (or `rejected`). From `hello` the tester knows the path of the
   executable; from there it finds the project file (§7) and opens its lists. Then calls follow.

The DLL reads no project file and knows no path except that of the tester.

A tester started by hand listens as well; a list without actions behaves exactly as without the
DLL.

**Channel:** on Windows a named pipe `\\.\pipe\sichttest-<user>`, accessible only to the logged-on
user (`QLocalServer::UserAccessOption`). That only one tester per user listens is ensured by a
named mutex `Global\sichttest-<user>`, which the tester takes before listening. A second tester
does not listen, says so in its status line and works without control. The DLL uses the Windows
API directly; the tester uses `QLocalServer` (on Windows the same pipe). Other platforms: §10, D3.

Two environment variables are read **only by the DLL**, both for development and the self-test:
`SICHTTEST_CHANNEL` replaces the name of the pipe, `SICHTTEST_EXE` the path of the tester the DLL
starts (otherwise `<folder of the DLL>\sichttest\Sichttest.exe`, §7.1). The DLL still reads the
earlier name `SICHTTEST_KANAL` if `SICHTTEST_CHANNEL` is not set. The tester itself reads
neither; it always listens on `sichttest-<user>`.

**Frame:** 4 bytes of length (little endian) + one JSON object in UTF-8. The DLL brings its own
small JSON reader; it passes the arguments of an action on as text without checking them. Which
message a frame carries is in the field **`message`** (`{"message":"hello", …}`).

| Message | Direction | Content |
|---|---|---|
| `hello` | DLL → tester | `p_min`, `p_max` (major versions of P the DLL speaks), `s`, `product`, `application`, `version`, `exe`, `pid`, `project_file` (if set), `actions[]` (`name`, `description`, `parameters`, `flags[]`). The flags are written as **words**: `asks_first`, `first_run_only`, `waits_for_human`, `ends_application` |
| `welcome` | tester → DLL | chosen version `p`, product version of the tester as `tester` |
| `rejected` | tester → DLL | reason as text (no common version) |
| `actions` | DLL → tester | actions registered later |
| `call` | tester → DLL | `id`, `action`, `arguments{}`, `base` (project root per §7, otherwise the folder of the list). The tester passes every value on **unchanged**, paths included; they are resolved in the application (which may, for example, accept only targets below its repository), `base` is only an offer |
| `reply` | DLL → tester | `id`, `status` (`ok`, `error`, `unknown`, `invalid`), `text` |
| `notice` | DLL → tester | free text |
| `state` | DLL → tester | `name`, `standing` (true/false), `text` — the latest value of a state, on every change and after every connect |
| `goodbye` | both | orderly end |

A message the DLL does not know is answered with `reply`, status `unknown` (with the `id` if
the message carried one); the tester ignores what it does not know (§5).

**Only the major version of P is reported and negotiated.** `sts_version`, `p_min` / `p_max` in
`hello` and `p=` in `VERSION` name it as a range; the minor version is only in the header
(`STS_P_MINOR`). A DLL that speaks P 2.0 therefore reports “2 to 2” — a minor version only adds
(as P 1.1 did with the message `state`), and whoever does not know it ignores it.

The tester waits 10 s per call (changeable per action in the list); for actions with
`STS_WAITS_FOR_HUMAN` there is no limit (§3). If the answer does not come, §6.3 applies: the
manual step appears as text, a late answer is discarded.

**Foreground:** before every call the tester allows the application to bring itself to the front
(`AllowSetForegroundWindow` with the `pid` from `hello`) — otherwise a dialog of the action would
stay behind the tester. Bringing itself to the front is the application's job.

### 4.1 The German form P 1

DLLs up to v0.4.0 speak P 1. It has the same messages with German names; the tester speaks it as
well and works with the names of P 2 inside. An application with P 1 receives only the names of P 1.

| P 2 | P 1 |
|---|---|
| field `message` | `nachricht` |
| messages `hello`, `welcome`, `rejected`, `goodbye` | `hallo`, `willkommen`, `abgelehnt`, `tschuess` |
| messages `actions`, `call`, `reply`, `notice`, `state` | `aktionen`, `aufruf`, `antwort`, `meldung`, `zustand` |
| fields `application`, `product`, `project_file`, `actions` | `anwendung`, `produkt`, `projekt_datei`, `aktionen` |
| fields `description`, `parameters`, `flags` | `beschreibung`, `parameter`, `schalter` |
| fields `action`, `arguments`, `base`, `standing`, `reason` | `aktion`, `argumente`, `basis`, `steht`, `grund` |
| flags `asks_first`, `first_run_only`, `waits_for_human`, `ends_application` | `fragt_nach`, `nur_erstlauf`, `wartet_auf_mensch`, `beendet_anwendung` |
| status `error`, `unknown`, `invalid` | `fehler`, `unbekannt`, `ungueltig` |
| arguments from the tester: `value` (value without a key), `resumed` (§7) | `wert`, `fortgesetzt` |

All other arguments belong to the application and are the same in both. So that both sides can
refuse each other in plain words, `hello` additionally carries `nachricht` and `anwendung`, and
`rejected` additionally `nachricht` and `grund`.

## 5. Three numbers, two of them checked

| Number | Where it is | When checked | By whom |
|---|---|---|---|
| **P** — protocol tester ↔ DLL, `major.minor` | compiled into tester and DLL | on connecting (`hello`) | tester |
| **S** — interface DLL ↔ application, `major.minor` | `STS_S_MAJOR/MINOR` in the header, i.e. in the application; in the DLL; the major number also **in the file name** `SichttestControl2.dll` | on loading (`sts_open`) | DLL |
| **Product** — repository tag, e.g. `v0.4.0` | `Solution.json`, Git tag | not at run time; it is the application's **pin** | — |

**What the major and the minor number change**

- **Minor number** (P and S): something is added, nothing changes its meaning. P: new messages,
  new fields. S: new calls, new fields at the end of a structure, new status values.
- **Major number**: something existing changes form or meaning, or is removed.
- Mandatory on both sides: unknown fields are ignored; an unknown message is answered with
  `unknown`, never with an abort.

**Compatibility rule**

- **S:** the DLL accepts an application if the major numbers are equal and the application's minor
  number is not above the DLL's. Otherwise `STS_INCOMPATIBLE` with plain text
  (`sts_last_error`); the application runs on without control. Because the major number is in
  the file name, an incompatible DLL cannot even be loaded.
- **P:** the **tester** carries the load, because it is the part kept current once per machine,
  while every application has its own, older pin. It speaks the current major version and the
  previous one. The highest common one is chosen.
  - Peer **older**, same major version: what it lacks, it answers with `unknown`; the tester
    shows the manual step as text.
  - Peer **older than the previous major version**: `rejected` with the advice to raise the
    application's pin. The run continues without control.
  - Peer **newer** than the tester (major version): `rejected` with the advice to update the
    tester. The run continues without control.
- **In no case does an incompatibility stop the run.** It shows in the tester's status line and in
  the test log (`control: { application, version, product, p, s, state }`). `state` is
  `connected` or `disconnected` — then the details of the application connected last remain — or
  `rejected`; then the block carries `reason` instead of the details. It names the application of the list. If no application ever connected
  during a run, the block is missing.

**Actions** carry no number of their own on this side: their names belong to the application, and
the tester learns on every connect which ones exist.

## 6. Lists

An **action** is: a name, arguments (key = value), and the **text** that describes the manual step
for a human. The text is always there — it is the fallback.

The names in this section are the English ones; the earlier German form is still read (§7.2).

### 6.1 Markdown

The list stays readable as a plain checklist. An action is a **code span starting with
`action:`**; it stands in the text of the item it belongs to:

```markdown
**Application:** MyApp · **Exe:** `out\build\MyApp.exe`

## M. The marker stays at its time

- [ ] **M0 Prepare:** In the panel Composer **Load...** → `presets\scene_A.tpl`.
      Then switch **Edit** on and click **Fit** once. You see: length 1:00 …
      `action: load_template file="presets\scene_A.tpl"`
      `action: edit on` `action: fit`
- [ ] **M1 The marker can be heard and seen:** *Do:* set the playhead to 0:20, Play …
      `action: playhead time=0:20`
```

- Form: `` `action: <name> [value] [key=value …]` ``; values with spaces in `"…"`. A single value
  without a key arrives as argument `value`.
- **Preparation:** an item whose title starts with the word **Prepare**. It gets no verdict,
  but **▶ Run** and **Next →**; its actions run in order. Placed before the
  first section, it applies to the whole list.
- **Per step:** the actions of an ordinary item do **not** run by themselves, but on the button
  **▶ Set up** — the human decides whether to do the manual step themselves (often
  the manual step is exactly what is being tested).
- **Reload:** every item additionally shows **↺ Preparation**, which repeats the preparation of
  its section (“if you changed something, simply reload the template”).
- The tool removes the `action:` snippets from the displayed text; in any other Markdown viewer
  they appear as inconspicuous code at the end of the item.
- **Reference:** `` `action: @G0` `` runs the actions of the item with identifier `G0` of the same
  list, at this position in the sequence; own actions may stand before and after it. So “like G0,
  but Edit on” is just `` `action: @G0` `action: edit on` `` and cannot drift apart. A reference
  to an unknown identifier, or a circular one, is reported when the list is loaded and treated
  like an unknown action (§6.3).
- `**Application:**` in the preamble names the name the application reports itself with. Without
  it, the only connected application applies.

### 6.2 `*.testprotocol.json`

General form:

```json
{
  "title": "…", "application": "MyApp",
  "preparation": [ { "action": "open_file", "arguments": { "path": "examples/demo.myproj" },
                      "text": "Open the demo project" } ],
  "steps": [
    { "id": "db-01", "section": "A", "title": "…", "text": "…",
      "actions": [ { "action": "show_tab", "arguments": { "title": "Database" } } ] },
    { "id": "db-00", "kind": "prep", "title": "Prepare", "text": "…", "actions": [ … ] }
  ],
  "teardown": [ { "action": "testdb_teardown", "when": "test_db", "text": "…" } ]
}
```

An action entry carries `action`, `arguments`, `text` (manual step) and optionally `timeout`
(time limit in seconds) and `when` (see below). The keys inside `arguments` belong to the application
and are passed on as they are. Keys starting with `_` are comments and are
ignored.

**`teardown`** at the root: actions the tester offers at the end of the run (on
completion and on closing), never while it waits for a restarting application. On closing it
offers them if the run carries a verdict **or an action of the preparation has run with `ok` in
this session** (otherwise what the preparation set up would be left standing); if the preparation
runs again after a teardown, the teardown becomes due again. In the test log the triggered
actions are recorded at the root under `teardown_actions`, in the same form as `actions[]` of a
step. (In a list `actions` are the actions of the step; in the test log those are `step_actions`,
and `actions` are the triggered ones.)

**`when` and the states of the application** (§3): a teardown action can name with `"when":
"<state>"` what it is for — `{ "action": "testdb_teardown", "when": "test_db" }`, in the `mapping`
as `"test_db.end": "testdb_teardown when=test_db"`. It belongs to the offer only as long as the
application has not reported this state as torn down; without `when`, or if the application never
reports the state, the rule above applies. If a state is standing for which the open list has a
teardown, the tester shows it as a line below the status line — “Still standing in MyApp 1.2.0:
test_db (mytest)” with the button **Run teardown** — right after connecting and without a dialog; on
closing it then offers the teardown in any case. If a run already carries a verdict, still has open
steps, and the application reports the state as torn down, the same line warns. The test log carries
at the root `states { name: { standing, text } }`: what the application reported last.

**`{resumed}`**: if this value stands in the arguments of any action — in Markdown
`action: x run={resumed}`, in `preparation`, `actions` or `teardown` — the tester
replaces it at call time with true or false (§6.4). The predefined key of the `mapping` (§7)
remains valid.

**Fields that become actions through `mapping`.** The JSON format knows a few fields that carry
meaning for a step or a list, but whose action belongs to the application. **Which action** a
field triggers is stated in the project file under `mapping` (§7); without a line there, the
field is read and shown as text.

| Field | Becomes |
|---|---|
| `setup.close_all_tabs` | preparation: one action, typically with `STS_ASKS_FIRST` and `STS_FIRST_RUN_ONLY` |
| `setup.open[]` | preparation: one action per entry, the entry as first argument |
| step `"tab"` and link `[…](tab://Title)` in the text | an action with the title as argument; also shown as link **Tab: …** below the step title |
| step `"restart": true` | an action, typically with `STS_ENDS_APPLICATION` |
| link `[…](sql:SELECT…)` in the text (without `//`) | an action with the query as argument; the tester fills the clipboard itself |
| `test_db { name, seed[] }` | preparation, runs **before** `setup`; with `test_db.end` as the teardown |
| step `"kind": "prep"` | a preparation item without verdict (as in 6.1) |
| step `"areas": […]` | no action; read and carried into the log (retest indicator, §6.7) |
| keys starting with `_` | comment, ignored |

**Links in general:** `tab` and `sql` are no special case. **Every key of the `mapping` is also
a link** in the text of a step — `[Text](<key>:<value>)` triggers the action named there, the value
goes along as its first argument (for example `"file": "open_file path"` and
`[Template](file:configs/a.json)`). A scheme that the `mapping` does not name opens outside. Only
two things remain tied to the names `tab` and `sql`: `sql` additionally fills the clipboard, and
both show the manual step without a `mapping` line instead of opening outside. Only a key that
is a valid URL scheme can serve as a link (lower-case letters, digits, `.`, `+`, `-`; thus not
`test_db`).

**`test_db.active` in the test log** follows the state that the teardown from `test_db.end` names
with `when`, as soon as the application has ever reported it. If the application reports no state
(headers S 1.0), it is `true` after an `ok` of the action from `test_db` and `false` after an `ok`
of the action from `test_db.end`. For this to be right, an action that sets up a state must
**never answer `ok` without having set it up** — `error` when the human declines and on every
failure (the preparation ends there, §6.3), `ok` otherwise; details belong in the answer text. A
teardown that finds nothing to tear down answers `ok`. Through the predefined key `resumed`
the setup action learns whether the run is being resumed and can reuse a standing state without
asking.

**Test log of older runs:** the tool also reads and writes the fields `history[]` per step,
`setup` and `test_db` including `test_db.active` at the root, and `pass_remark` in the summary, so
that runs written by earlier testers stay readable.

### 6.3 Unknown action, no connection, failure

One rule for all cases: **the run never stops, the manual step appears as text.**

| Case | What the tester does |
|---|---|
| no application connected | ▶ buttons are grey; the text of the item is there as in any list |
| action not in the list from `hello` | already when loading the list: notice “MyApp 1.2.0 does not know 3 actions of the list” with the names; at the item: “by hand:” + text |
| answer `unknown` / `invalid` / `error` | the application's message in red at the item, below it “by hand:” + text |
| no answer within the time limit | like an error, text “no reply after 10 s” |
| the tester started the application (`start`, §7), but no `hello` arrives within the limit | its own message: “started but not connected — is the application already running without `--testing`?”; typical for an application that allows only one instance per executable |
| action with `asks_first` (closes tabs, discards unsaved work) | the tester asks once per preparation what is about to happen |

Every triggered action is recorded with name, status and text in the test log of the step
(`actions[]`). The verdict always stays with the human — a failed action never turns an item into
Fail.

**Several actions on one item** run in order, and the sequence **ends at the first one that
fails**: the following ones do not run, since they usually build on the failed one. The tester
names the failed action and shows the manual step. Status in the test log: from the application
`ok`, `error`, `unknown`, `invalid`; from the
tester `timeout` (no answer), `disconnected` (no connection), `skipped` (`first_run_only` when
resuming) and `cancelled` (the human
cancelled during `waits_for_human`).

### 6.4 Resuming a run

When a run is resumed (new start of the tester, or the application has reconnected), the tester
offers the preparation again, but skips every action with `STS_FIRST_RUN_ONLY`: it only sets up,
never tears down. Actions with `STS_ASKS_FIRST` run, after the question. This requires the other
actions of the preparation to be repeatable — an action that opens a file answers `ok` if the file
is already open; one that sets up a test database, if it is already active.

**How the tester recognises resuming:** the run already carries at least one verdict (Pass, Pass
with finding, Fail or skipped). A run without a verdict counts as a first run, even if the
preparation has already run once.

**Which run the tester takes when opening a list:** the most recent one of the list, **as long as
it has open steps** (`summary.open` of the test log above zero). If the most recent one is
complete, a new run begins; the header says so, and the completed run stays unchanged. Runs are
sorted by their name, which carries the timestamp.

**The build belongs to the verdict:** every rated step carries `build { exe, exe_timestamp }` from
the moment of rating — the executable of the connected application from `hello`, otherwise that of
the list or `start.exe` of the project; the timestamp is ISO. If a verdict is taken back, its
`build` is removed. The block `build` at the root names the build used last; without a connection
it stays when resuming until something is rated again. A verdict without its own stamp (from an
older run) gets, when resuming, the one the run named at the root until then — so a Pass from June
remains a Pass against the June build, even if the run continues in October.

**Time of the verdict:** next to `rated` (day and time without year, for reading) every verdict
carries `rated_at` (ISO, local time). Taking a verdict back to open removes `rated_at` together
with `rated`.

**Orphaned verdicts:** texts, links, `areas` and the set of steps come from the current list when
resuming. If the test log carries a verdict, a remark or images for a step the list no longer
contains, it stays in `steps[]` with `"orphaned": true`, appears at the end under
“No longer in the list”, can be viewed but not rated, and counts neither
in the totals nor in the indicator.

**Rules for the test log:** one report per run, `<run>.report.md`, on every write; the generated
preparation `V0` stands in `steps[]` as `kind: prep`; `summary.open` never counts preparations.

**Opening and connecting change no test log**, also not that of a resumed run; a test log is
written only after a verdict, a screenshot, a change of step or on closing.

### 6.5 Storage

Without a project file the tool writes to `<folder of the list>/sichttest-logs/`. With a project
file (§7) every list folder names its storage (`storage`); test log, report, screenshots and the
result database go there.

The **identifier of a step** is unique per storage; the last results of a step are read per
storage across all lists, so that a step moved to another list keeps its history.

### 6.6 Result database

Per storage the tool keeps `test-results.sqlite`, mirrored on every write; **the test log remains
the truth**, the database is its index. Table `test_run` holds one row per run (`run_id`,
`protocol`, `log_file`, build, start, end and counters), `test_step` one per step of a run (verdict,
remark, images, history, `build_exe`, `build_timestamp`, `rated_at`). `log_file` is the file name of
the test log without folder. Columns are only ever added. Preparations are not mirrored, orphaned
verdicts are. A run is looked up by name, case-insensitive.

- **The database of testers up to v0.4.0** is `testergebnisse.sqlite`. The tool only reads it, so
  older testers and other programs can keep using it. Whenever the tool opens a storage, it takes
  over the runs that database knows and its own does not — from their test logs. A run whose test
  log is gone stays in the old database only.
- The database is created when a storage is first written, or first read if there is an older one.
  **Opening a storage can therefore write to the database**, but never to a test log.
- If an older tester continues a run that is already in `test-results.sqlite`, the row follows with
  the next write by this tool.
- A database error stops nothing; it is shown once in the window.
- **Read older test logs** mirrors every `*.testlog.json` of the
  storage whose name the database does not know — across all lists of the storage, **only on this
  click**, never when a list is opened, and without changing any test log. A file that cannot be
  read as a test log is skipped and counted.
- An older run opens from the statistics **read only**: nothing is written, neither test log nor
  database. **Resume this run** makes a run with open steps editable, **Edit this run** a completed
  one; the header then calls it “reopened”.

### 6.7 Retest indicator

**When it exists:** as soon as the project file names `weighting`, even empty — then only the
history counts (never verified, last Fail). Without the key, and without a project file, there is
no indicator.

**Urgency per step, 0 to 1:** preparation 0 · named in `retest_steps` 1.0 · never verified 1.0 ·
last result Fail 1.0 · otherwise the highest `weight` of an area of the step that was changed
after the last Pass. `skip` does not count as verified, `pass_remark` does. The git layer only
raises to `auto_weight` (default 0.5), never lowers.

- Thresholds: 🔴 from 0.7 · 🟡 from 0.3 · below that not critical.
- The reference of both layers is the build at the verdict, otherwise that of the run, otherwise
  its start. Timestamps are compared as points in time, not as text (the git file carries a zone,
  the build stamp does not; without a zone, local time applies). The hand layer compares by day
  when `changed` is a plain date — against the day of the verdict (`rated_at`); a verdict without
  `rated_at` counts at the start of its run.
- “The last result” of a step is the one with the most recent verdict, across all lists of the
  storage (by step identifier), not the one from the run started last.
- **↷ Skip uncritical** sets open steps below 0.3 to `skip` after a
  question, with the remark “Auto-Skip (retest indicator …): …” and the marker
  `"auto_skip": true`; the same button takes exactly these back without touching steps skipped by
  hand.
- In the window: 🔴 and 🟡 only at open steps; the reason in one line at the step; in the list
  selection the number of 🔴 and 🟡 per list. If a run is resumed against a different build than
  its test log names, the header says so.

**The hand file** (`weighting.manual[]`): `areas { <name>: { weight, changed, note?, auto_weight?,
paths[]? } }`, `retest_steps { <id>: <reason> }`, `auto_weight` at the root. `changed` is a date
or an ISO timestamp; `paths` are patterns (like `fnmatch`) for the git layer.
**The git file** (`weighting.git[]`): `areas { <name>: { changed, commit, file, commits } }`,
`changed` as ISO timestamp with zone. It is local to the machine. Several files per layer are
merged in the order of the list: `areas` and `retest_steps` per key, everything else overwritten. A
named file that is missing is skipped silently.

**The hook** `tools/weighting_autoupdate.py` (post-commit and
post-merge, installed by `install_hooks.ps1`, needs Python) takes `manual[i]` as the source of the
patterns and writes `git[i]`; if `git[i]` is missing, it writes nothing for `manual[i]`. It always
exits with 0.

### 6.8 Finding archive

`history[]` per step: `{ archived, result, remark, screenshots, rated, build }`.

- **🗄 Archive** takes the finding as it stands in the field, clears remark and
  images and leaves the verdict; without remark and image there is nothing to archive.
- **By itself** when the text of a step that is not open changes (compared without surrounding
  whitespace) — on re-rating, on saving the remark (also when moving to another step) and before a
  new screenshot.
- On every change of a verdict to another one, also when taking it back to open: the entry then
  carries verdict, `rated`, `build` and the remark of the old state, even if empty, and no images;
  remark and images stay at the step as long as the text stays the same. If the changed remark has
  already filed the old finding, no second entry arises. An image alone, and the same verdict
  again, archive nothing.
- The next image gets a number above the highest the step ever carried, archive included.
- At the step a line shows the two most recent entries, all of them in the tooltip; the report
  lists all per step, most recent first (section **History**). The result database mirrors
  `history`.

### 6.9 Language

The window is in German or English. **German is the default**; the box at the top right changes it,
effective at the next start of the tester (setting `language`: `de` or `en`).

- The language covers the window, the report and the free texts in the test log: messages of the
  tester at an action, the title of a generated preparation, the section of orphaned verdicts, the
  remark of skipped steps.
- **Keys, results and status never follow it.** A run can therefore be resumed in the other
  language; what is already written stays as it was written.
- Texts of a list are shown as the list has them. Texts of the application (`text`, state,
  reason) come from the application; the DLL gives its own reasons in English.
- English is the language of the source. The German texts are in
  `projects/exec/Sichttest/translations/sichttest_de.ts` and become part of the program; if they
  are missing in it, the window stays English and the self-test fails.

## 7. The project file

**One file per application, in the application's repository, versioned:**
`.sichttest/sichttest.project.json`. It carries everything the tester needs to know about the
project and that may change without anyone recompiling. Template:
[templates/.sichttest/sichttest.project.json](../templates/.sichttest/sichttest.project.json).

**Location and root:** the file lies in the folder `.sichttest` in the root of the project. **All
paths in the file are relative to the root** — the folder above `.sichttest` —, not to the file.

```json
{
  "schema": 2,
  "application": "MyApp",
  "start": { "exe": "out/build/release/MyApp.exe", "arguments": ["--testing"] },
  "lists": [
    { "folder": "tests/sichttest", "storage": "tests/sichttest-logs" },
    { "folder": "docs", "pattern": "Sichttest_*.md", "storage": "tests/sichttest-logs" }
  ],
  "weighting": {
    "manual": [ "tests/sichttest/test-weighting.json" ],
    "git":  [ "tests/sichttest/gitWeighting.json" ]
  },
  "mapping": {
    "setup.close_all_tabs": "close_all_tabs",
    "setup.open":           "open_file path",
    "tab":                  "show_tab title",
    "restart":              "restart",
    "sql":                  "insert_sql sql",
    "test_db":              "testdb_setup name seed resumed",
    "test_db.end":          "testdb_teardown when=test_db"
  }
}
```

| Key | Meaning | if missing |
|---|---|---|
| `schema` | version of this file; unknown keys are ignored | counts as 1 |
| `application` | the name the application reports itself with (`sts_config.application`) | the tester takes the only connected application |
| `start` | how the tester starts the application **if none has connected in its session yet**. If one had connected (crash, restart), it starts the executable from that application's `hello` — otherwise it would fetch the release build after a debug build crashed | it does not start it; the human does |
| `lists[]` | list folders (or single lists), each with `storage` and optionally `pattern` (file pattern, e.g. `"Sichttest_*.md"` — without it the tool takes every `*.md` with steps). A named folder that does not exist is skipped silently (for example a local folder missing in a fresh clone) | the project root; storage `sichttest-logs/` in the root |
| `weighting { manual[], git[] }` | **switches the retest indicator on** (§6.7), even empty. Files in **two layers** that are computed differently: `manual` carries `weight`, `changed`, `note` per area, plus `retest_steps` and `auto_weight`; `git` carries `changed`, `commit`, `file` and only raises to `auto_weight`. Within a layer the order of the list applies. A named file that is missing is skipped silently. Format and maintenance stay with the application | no indicator |
| `mapping` | which action a field of the JSON format triggers (§6.2): the name of the action, then the keys that go along unchanged from the field as arguments (an array like `seed` stays an array; what the line does not name does not go along). Every key is also a link in the text (`tab://…`, `sql:…`, `file:…`; §6.2). **The key `resumed` is predefined**: it is not a field of the list; the tester fills it at call time with `true` if the run already carries a verdict (§6.4), otherwise `false`, and the application receives it under this name (P 1: §4.1). A part `when=<state>` is not a key: it names the state of the application the action is for (§6.2) | the field is read and shown as text |

The smallest useful file names only the application, its start and its lists:

```json
{ "schema": 2, "application": "MyApp",
  "start": { "exe": "out/build/release/MyApp.exe", "arguments": ["--testing"] },
  "lists": [ { "folder": "docs/tests", "pattern": "Sichttest_*.md" } ] }
```

**How it is found**

- Start through the application: `hello` names the path of the executable. The tester searches
  **upwards** from there for the first folder `.sichttest` that contains a `sichttest.project.json`.
  `sts_config.project_file` sets the path explicitly, for an executable outside the repository.
- **Switching lists on `hello`:** if an application connects whose project file differs from the
  one currently open, the tester opens the lists of its project — even if it was started by hand
  with other lists. It does not switch while actions are running, and not if the application has
  no project file.
- Start by hand: `Sichttest <projectfile>` or `Sichttest <folder>` — in the second case it searches
  upwards from the folder. Without a project file it works with the folder alone.
- **A project file named explicitly** (`Sichttest <projectfile>`, `sts_config.project_file`) must
  also lie in a folder `.sichttest`; its name is free (on the command line it must end in
  `.project.json`, by which the tester recognises it). The root is the folder above `.sichttest`, as
  for the file found by searching. If it lies elsewhere, the tester does not load it, opens no list
  and reports: “The project file <path> is not in a folder .sichttest.”
- A project file that cannot be loaded (wrong place, not readable, not JSON) is reported and not
  bypassed: the tester then does not show the lists of the folder either.

**What the file brings together:** one place for lists, storage, weighting and start; the same for
a tester started by the application and one started by hand; and the action names stay with the
application. A new application writes such a file and registers actions; tool, DLL and interface
do not change for it.

### 7.1 Where the tester lies next to the application

`Sichttest.exe` brings **its own Qt**. It must therefore **not lie next to the application's
executable**: the application's Qt is there, and both sets are called `Qt6Core.dll` (the
application may use another Qt version, or a debug build loading `Qt6Cored.dll`).

Search rule of the DLL for the tester, in this order: environment variable `SICHTTEST_EXE` (for
development on the tool) → `<folder of the DLL>\sichttest\Sichttest.exe` (§10, D2).

### 7.2 The German form

Up to v0.4.0 the project file (`schema` 1), the lists and the test log had German names. The tester
keeps reading them; **existing files need no change**. Testers up to v0.4.0 read only the
German form of project file and lists.

| Now | Still read |
|---|---|
| `sichttest.project.json`, `….project.json` | `sichttest.projekt.json`, `….projekt.json` |
| `*.testprotocol.json` | `*.testprotokoll.json` |
| project file: `application`, `start.arguments`, `lists`, `folder`, `storage`, `pattern` | `anwendung`, `start.argumente`, `listen`, `ordner`, `ablage`, `muster` |
| project file: `weighting { manual, git }`, `mapping`, `test_db.end`, `when=`, `resumed` | `gewichtung { hand, git }`, `abbildung`, `test_db.ende`, `wenn=`, `fortgesetzt` |
| JSON list: `application`, `preparation`, `teardown`, `actions` | `anwendung`, `vorbereitung`, `nachbereitung`, `aktionen` |
| action: `action`, `arguments`, `timeout`, `when`; value `{resumed}` | `aktion`, `mit`, `frist`, `wenn`; `{fortgesetzt}` |
| Markdown: `**Application:**`, `` `action: …` ``, title **Prepare** | `**Anwendung:**`, `` `aktion: …` ``, title **Vorbereiten** |
| test log: `control { application, product, state, reason }`, `states { … { standing } }` | `steuerung { anwendung, produkt, zustand, grund }`, `zustaende { … { steht } }` |
| test log, step: `step_actions`, `orphaned` | `aktionen`, `verwaist` |
| test log, triggered action: `action`, `arguments` | `aktion`, `mit` |
| status: `error`, `unknown`, `invalid`, `timeout`, `disconnected`, `skipped`, `cancelled` | `fehler`, `unbekannt`, `ungueltig`, `frist`, `getrennt`, `ausgelassen`, `abgebrochen` |
| `control.state`: `connected`, `disconnected`, `rejected` | `verbunden`, `getrennt`, `abgelehnt` |

- The tester decides key by key, not by `schema`; if a file has both, the English key counts.
- If both project files are in the same `.sichttest`, `sichttest.project.json` counts. A folder further
  down still comes before one further up, whatever the name.
- A list keeps its runs when it is renamed from `X.testprotokoll.json` to `X.testprotocol.json`. Rename
  it, do not copy it: two lists of the same name share their runs.
- Both forms lead to the same test log.
- A test log in the German form can be resumed and viewed like any other. It is rewritten in
  English at the next write, not before; the arguments of its actions stay as they were sent.
  Testers up to v0.4.0 can resume an English test log — verdicts, remarks and images have the same
  keys in both —, but do not see `control`, `states` and `orphaned`.

## 8. Loading only with `--testing`

The application is **not linked against the DLL**. The header `sichttest_control.hpp` loads
`SichttestControl2.dll` at run time (`LoadLibrary`, the addresses of the calls fetched one by
one), and only where the application asks for it — in the `--testing` branch. It loads with the
**full path** from the folder of the executable, never through the search path.

- An ordinary start loads nothing and opens nothing. This follows from the structure, not from a
  check someone could forget.
- If the DLL is missing, `--testing` says so in one sentence and the application runs on.
- To **build**, the application needs **only the headers**; DLL and tester are run-time additions.
  An import library and a linker switch for delayed loading are not needed.
- **Which DLL is loaded** is told by `Session::version()` and `Control::version()`: S, the range
  of P and the product. The file `VERSION` lies only in the root of the package, not next to the
  executable.
- The header `sichttest_control.hpp` includes `<windows.h>` and defines `WIN32_LEAN_AND_MEAN` and
  `NOMINMAX` before it if they are missing; both then apply to the rest of the including file.
  Therefore the header belongs in **one** `.cpp`, not in a header of the application.

**If the package is missing, the headers are missing too** (another platform, D3; or no network on
the first fetch). The application then compiles without control. If the package is there, the
consumption (§9) sets the define `SICHTTEST_AVAILABLE=1` at the target, next to the include path:

```cpp
#ifdef SICHTTEST_AVAILABLE
#  include <sichttest_control_qt.hpp>
#endif
```

Everything that uses the control stands behind `#ifdef SICHTTEST_AVAILABLE` in **one** place of
the application (registering the actions). The define comes from the same function as the include
path, so the configure log shows which branch applies.

## 9. Package and consumption

**What a version delivers** (one package per tag `vX.Y.Z`, as a release on GitHub):

```
sichttest-vX.Y.Z-win64/
├── include/    sichttest_control.h · sichttest_control.hpp · sichttest_control_qt.hpp
├── bin/        SichttestControl2.dll
├── sichttest/  Sichttest.exe with its Qt
├── tools/  weighting_autoupdate.py, install_hooks.ps1 (retest indicator)
└── VERSION     three lines: produkt=0.4.0 · s=2.0 · p=2 (of P only the major version)
```

The package is built as Release only, without `.pdb`. S and P are binding in the header
`sichttest_control.h`; the file `VERSION` is generated from the template `packaging/VERSION.in`
(`@VERSION@` from `Solution.json`, S and P by hand), and the self-test checks S and P of the
template against the header. The product version is not in the header: DLL and tester receive it
at build time as define `STS_PRODUCT` from `Solution.json`; the application asks for it with
`sts_version()`.

**Pin:** every application names version, address and checksum in a file `sichttest.pin`
(template: [templates/sichttest.pin](../templates/sichttest.pin)). The checksum is that of the
**published** file — it changes with every package build, even with identical content:

```cmake
set(SICHTTEST_VERSION "v0.4.0")
set(SICHTTEST_URL     "https://github.com/PatrikNeunteufel/SichtTest_Helper/releases/download/${SICHTTEST_VERSION}/sichttest-${SICHTTEST_VERSION}-win64.zip")
set(SICHTTEST_SHA256  "<64 hex characters>")
set(SICHTTEST_FALLBACK_PATHS "../SichtTest_Helper/out/package")   # optional
```

Search order: `SICHTTEST_LOCAL_DIR` (development) → cache `.externals/sichttest/<version>/` →
download with checksum → fallback paths.

**Without network the application still builds.** Two cases:

- The package is already in the **cache** (after the first fetch): no network needed, no warning;
  headers, define and run-time files are there.
- The package is **neither in the cache nor can it be fetched:** a warning (`[CraftPackage]`,
  W304), the headers are missing, the define `SICHTTEST_AVAILABLE` is not set, and nothing is
  copied. The application then compiles without control (§8), and `--testing` runs without it.

**With CMakeCraft** (v0.10.0 or later; template:
[templates/integration/Solution.external.json](../templates/integration/Solution.external.json)):

| Need | How |
|---|---|
| fetch the finished package in the pinned version | external with `"archive": true` and `"pin": "sichttest.pin"`; order and checksum as above |
| include path and define, without linking | `include_dirs`, `define` — both apply **only to the target that names the external** (PRIVATE), not to targets depending on it |
| put the DLL and the tester folder next to the executable | `runtime { files, dirs }`, per configuration; can be switched off per target with `external_options` |

**Without CMakeCraft** (template:
[templates/integration/sichttest.cmake](../templates/integration/sichttest.cmake)): the standalone
file `CMakeCraftPackage.cmake` from the CMakeCraft repository, as an unchanged copy in the
application's repository, with `craft_package_fetch` and `craft_package_deploy`. Minimum CMake
version 3.26.

Two things an application must know:

- **The copy next to the executable runs when the target is built.** After changing the package
  version, build the executable, otherwise DLL and tester next to it stay the old ones.
- **The cache is keyed by version, not by checksum.** If a package is rebuilt under the same
  version, delete the folder `.externals/sichttest/<version>/`.

**In this project** the package is defined in the block `packages` of `Solution.json`; the target
`package_sichttest` (not in ALL, Release only) creates `out/package/sichttest-v<version>-win64/`,
the `.zip` and the `.zip.sha256`. Publishing: [Releasing.md](Releasing.md).

## 10. Design decisions

| # | Decision | Why |
|---|---|---|
| D1 | **Consumption:** every version delivers a finished package (headers, DLL, tester with its Qt) as a release on the Git tag; the application names the version in `sichttest.pin` and fetches the package at configure time; `SICHTTEST_LOCAL_DIR` points to a local state for development. | Applications build differently (with and without CMakeCraft, clang and MSVC); a finished package does not depend on how they build. |
| D2 | **Location of the tester:** it lies in the package and is placed as subfolder `sichttest\` next to the application's executable, with its own Qt. The DLL finds it there. | Two Qt sets in one folder collide (§7.1). |
| D3 | **Platform:** the control exists on Windows first. The interface is platform-neutral; on other platforms the DLL is missing and `--testing` runs without control. | — |
| D4 | **Loading:** the application does not link against the DLL. The header loads it at run time in the `--testing` branch; if it is missing, the application runs on without control (§8). | An ordinary start must not be able to load anything; a missing DLL must never break the build or the start. |
| D5 | **Channel:** the tester listens. The DLL connects with `--testing` and starts the tester if none is running. After a restart of the application it connects again; the run continues at the same step. | The application opens nothing others could reach; the tester survives crashes and restarts. |
| D6 | **Project file instead of source code:** what the tester must know about a project (lists, storage, start, weighting, mapping) stands in `.sichttest/sichttest.project.json`, not in the application's source; paths are relative to the root. | The interface fits today's and future applications without change; a new list folder needs no recompilation. |
| D7 | **No C++ types at the boundary**, only C. | Already without Qt a C++ boundary binds both sides to the same compiler, runtime library and build type (debug and release lay out `std::string` differently); clang, MSVC and debug builds meet here. |
| D8 | **No Qt in the DLL.** | Two Qt in one process collide already with a single Qt version (a release DLL pulls `Qt6Core.dll` into a debug process that loaded `Qt6Cored.dll`), and a DLL built against one Qt version does not run against an application's other version. The DLL needs only the Visual C++ release runtime, which every Qt application brings; since no memory changes owner (§3), it may run in a debug process. |
| D9 | **C interface plus two small headers** (`.hpp` without Qt, `_qt.hpp` for delivery in the GUI thread), compiled in the application. | They are always built with the application's compiler and Qt. |
| D10 | **Actions in the GUI thread by fetching with a wake-up** (§3). | “Delivering” by the DLL would only be possible if it knew the event loop — that is, with Qt. |
| D11 | **Three numbers** (§5): P and S are checked, the product is pinned. | Without the separation every bug fix in the tester would force a pin change in all applications. |
| D12 | **The tool knows no action name.** Fields of the JSON format become actions only through the project file's `mapping`. | The dependency points one way: applications know the tool, the tool knows no application. |
