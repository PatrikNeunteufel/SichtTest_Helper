**English** · [Deutsch](CHANGELOG.de.md)

# Changelog

Each version is a Git tag `vX.Y.Z`; from v0.2.0 on, a release on GitHub carries the package
`sichttest-vX.Y.Z-win64.zip` (headers, DLL, tester). Interface **S** and protocol **P** have their
own numbers ([Specification §5](docs/Specification.md#5-three-numbers-two-of-them-checked)).

## Unreleased

- Template `sichttest.pin` refers to v0.5.0. The integration guide points out that the compiler does not report the renamed
  argument keys `wert` and `fortgesetzt` ([From S 1 to S 2](docs/Integration_Guide.md#from-s-1-up-to-v040-to-s-2)).

## v0.5.0 — 2026-12-27 · S 2.0 · P 2.0

- Documentation in English by default, German next to it (`.de.md`). New: the
  [Specification](docs/Specification.md) (replaces `docs/Konzept_Steuerung.md`), the
  [Integration Guide](docs/Integration_Guide.md), [templates/](templates/) for applications, an
  example project in [examples/project/](examples/project/), [Releasing](docs/Releasing.md)
  (replaces `docs/GitHub_Einrichtung.md`). `beispiele/` is now `examples/`.
- Code in English: file names, identifiers and comments of the tool, the DLL, the self-test applications
  and the git hook, including the output of the self-test.
- **Window in German or English:** the box at the top right, effective at the next start; German stays the
  default. Report and free texts of the test log follow the language, keys and status do not
  ([Specification §6.9](docs/Specification.md#69-language)). The buttons of the dialogs (Yes, No) follow it too.
- **Interface S 2.0:** English names for headers, classes, calls and flags (`sichttest_control_qt.hpp`,
  `sichttest::Control::load`, `STS_ASKS_FIRST`, define `SICHTTEST_AVAILABLE`); the calls are those of S 1.1. The
  DLL is `SichttestControl2.dll` and gives its reasons in English. Applications change when they raise their pin
  ([table](docs/Integration_Guide.md#from-s-1-up-to-v040-to-s-2)).
- **Protocol P 2.0:** English names for messages, fields, flags and status. The tester speaks P 1 and P 2, so
  applications with v0.2.0 to v0.4.0 keep working ([Specification §4.1](docs/Specification.md#41-the-german-form-p-1)).
  Applications with P 2 receive `value` and `resumed` instead of `wert` and `fortgesetzt`. A tester up to v0.4.0
  refuses an application with P 2 and names the reason.
- **Project file and lists in English:** `sichttest.project.json` (`schema` 2) with `application`, `lists`,
  `mapping`, …; `*.testprotocol.json`; `` `action: …` ``, `**Application:**` and **Prepare** in Markdown. The
  German form is still read, file names included; existing files need no change
  ([Specification §7.2](docs/Specification.md#72-the-german-form)). New files need tester
  v0.5.0 or later. An item whose title begins with the word “Prepare” is now a preparation. Templates and
  examples use the English form; `test-gewichtung.json` is now `test-weighting.json` there.
- **Test log in English:** `control`, `states`, `step_actions`, `orphaned`; triggered actions with `action`
  and `arguments`; status `error`, `unknown`, `invalid`, `timeout`, `disconnected`, `skipped`, `cancelled`.
  Older test logs can be resumed and viewed; they become English at the next write.
- **New result database** `test-results.sqlite` with `test_run` and `test_step`. The runs of
  `testergebnisse.sqlite` are taken over from their test logs; that file is only read
  ([Specification §6.6](docs/Specification.md#66-result-database)). A `.gitignore` that names the
  database needs the new name.
- **Command line in English:** `--check`, `--snapshot`, `--selftest`, `--control` instead of `--pruefe`,
  `--schnapp`, `--selbsttest`, `--steuerung`; only the last one is still accepted. An unknown option prints
  the usage and exits with 2 instead of opening the window.
- **Package:** the folder `werkzeuge/` is now `tools/`, the hook `weighting_autoupdate.py`. Run
  `install_hooks.ps1` again after changing the version; it replaces the hooks of the earlier one.
- The DLL reads `SICHTTEST_CHANNEL`, and still `SICHTTEST_KANAL`. The settings of the window have English
  names and are taken over once. The self-test applications are `ControlProbe` and `ControlProbeQt`.
- Build: CMakeCraft v0.21.0 (builds the German texts into the tester; MSVC compiles in parallel with `/MP8` and with `/bigobj`; the configuration `Testing` is optimized with asserts and debug info). `CMakeLists.txt` now calls `project(SichtTest_Helper LANGUAGES NONE)`, required since v0.13.0. `CMakePresets.json` is at the state of v0.20.0: the Visual Studio presets name the generator `Visual Studio 18 2026` and need CMake 4.2 or newer. `CMakeCraftBootstrap.cmake` is the template from v0.20.0: if fetching fails, the message from git is shown.

## v0.4.0 — 2026-10-11 · S 1.1 · P 1.1

- **States of the application:** `sts_melde_zustand` / `meldeZustand` reports a named state (for
  example a test database); a teardown with `"wenn": "<state>"` is offered while it stands, also
  right after connecting. `sts_bei_ende` / `beiEnde` tells the application that the tester has
  gone. The test log records `zustaende`. Applications built with S 1.0 headers keep working.
- `{fortgesetzt}` as a value in the arguments of any action.
- **Build at the verdict:** every rated step carries the executable and its timestamp; orphaned
  verdicts (steps no longer in the list) stay in the test log.
- **Result database** `testergebnisse.sqlite` per storage; window **Statistik…**; older runs open
  read only and can be continued or edited; **Ältere Testlogs einlesen** imports test logs the
  database does not know.
- **Retest indicator** (🔴/🟡) from `gewichtung` in the project file, with hand and git layer,
  **↷ Unkritische überspringen** and a git hook in the package (`werkzeuge/`).
- **Finding archive:** `history[]` per step, filed by button and by itself; completed runs can be
  edited.
- **Links:** every key of the `abbildung` is a link in the step text; the tab of a step is a link
  below its title.
- `rated_at` (time of the verdict): the indicator compares against the day of the verdict; the last
  result of a step is its most recent verdict.
- Window: splitter between step text and remark; list selection and step list show the title
  first.
- One report per run; `summary.open` never counts preparations.

## v0.3.6 — 2026-10-10

- Closing after a preparation alone (nothing rated yet) offers the teardown.

## v0.3.5 — 2026-10-10

- `test_db.active` in the test log; predefined key `fortgesetzt` in the `abbildung`.
- Before every call the tester allows the application to come to the front.

## v0.3.4 — 2026-10-10

- A completed run is no longer resumed: opening its list starts a new run.
- `build` is kept when a run is resumed without a connection.

## v0.3.3 — 2026-10-09

- The test log names the connected application and the DLL (block `steuerung`).

## v0.3.2 — 2026-10-09

- The question before `STS_FRAGT_NACH` actions has the checkbox “In dieser Sitzung nicht mehr
  fragen”.
- After the application has exited, the tester offers **Tester beenden**.

## v0.3.1 — 2026-10-09

- The headers report the version of the loaded DLL (`fassung()`).

## v0.3.0 — 2026-10-09

- The project file lies in `.sichttest/sichttest.projekt.json`; its paths are relative to the
  project root.

## v0.2.0 — 2026-10-09 · S 1.0 · P 1

- **Control of the application under test:** DLL `SichttestSteuerung1.dll` with the C interface
  S 1.0, headers for C++ and Qt; the tester listens on a named pipe (P 1).
- Actions in lists (Markdown `aktion:`, JSON `vorbereitung` / `aktionen` / `nachbereitung`), buttons
  ▶, the manual step as fallback.
- Project file; fields of the JSON format that become actions through the `abbildung`.
- First package and release, built with CMakeCraft v0.10.0.

## v0.1.0 — 2026-10-08

- The tool as a project of its own: checking off Markdown checklists and `*.testprotokoll.json`,
  writing test log, report and screenshots.
