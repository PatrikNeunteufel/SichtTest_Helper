// Sichttest — protocol and test log.
//
// A protocol is a list of steps. It comes from a Markdown checklist
// (`- [ ] **A1 Title:** text`, sections as `## …`) or from a
// `*.testprotocol.json` (specification §6.2: title, description, steps
// with id / section / title / text). The German form of both is still read (Keys.hpp).
//
// An item can carry actions that the tool triggers in the application under test
// (docs/Specification.md §6): in Markdown as a code piece
// `action: name key=value`, in JSON as "actions". An item whose title begins
// with "Prepare" (JSON: "kind": "prep") is a preparation: it gets no verdict
// and does not count.
//
// The test log (`*.testlog.json`) has a fixed format (specification §6) and is
// written after every verdict; next to it is a report in Markdown for people
// and for Claude to read.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace sichttest
{
    struct Protocol
    {
        QString    path;
        QString    title;
        QString    description;
        QString    exe;        // read from the description, can be empty
        QJsonArray steps;   // id, section, title, text, result, remark, screenshots;
                               // plus kind ("prep" = preparation, without a verdict), step_actions[]
                               // (from the list) and actions[] (what was triggered in the run)
        QString    application;  // name the application reports itself with; empty = the only one connected
        QJsonArray teardown; // actions for the end of the run (JSON only)
        QJsonArray teardownLog; // which of them were triggered in the run (test log: teardown_actions)
        QJsonObject control; // application and DLL of the run (specification §5)
        QJsonObject build;     // exe the run was made against: exe, exe_timestamp (ISO) (test log: build)
        QJsonObject states; // what the application reported last: name -> { standing, text }
        QJsonObject setup;     // fields of the JSON format (§6.2) as they are in the list; they go into
        QJsonObject testDb;    // the test log unchanged (test_db.active stays from an old run)
        QStringList notes;  // noticed while loading: reference to an unknown id, circular reference
    };

    struct Counts
    {
        int pass = 0;
        int passRemark = 0;
        int fail = 0;
        int skip = 0;
        int open = 0;
    };

    // Read a Markdown checklist. Marks in the file are taken over:
    // [x] = pass, [!] = fail, [-] = skip.
    Protocol fromMarkdown(const QString& text, const QString& path);
    Protocol fromJsonObject(const QJsonObject& root_, const QString& path);

    // --- Actions (specification §6) -----------------------------------------
    // After loading, an action is an object { "action": name, "arguments": { key: value }, "text"?,
    // "timeout"? } whatever form the list has; the test log carries it like this.
    // A name with @ in front refers to the actions of the item with this id.

    // Read the content of a code piece `action: <name> [value] [key=value …]` (without
    // the leading "action:"). Values with blanks in "…"; values without a key arrive as
    // the argument "value"; until the call they stand in "loose" (argumentsFor).
    QJsonObject parseAction(const QString& piece);

    // The arguments of an action as they go to an application that speaks major version p of P.
    // Two names come from the tester: a value without a key arrives as "value" (P 1: "wert"),
    // the predefined key of the mapping as "resumed" (P 1: "fortgesetzt"). All others belong to
    // the application. The placeholder {resumed} is filled here as well.
    QJsonObject argumentsFor(const QJsonObject& action, int p, bool resuming);

    bool isPreparation(const QJsonObject& stepAt);
    // A verdict from a resumed run whose step the list no longer knows. It stays in the
    // test log but does not count and cannot be given anew.
    bool isOrphaned(const QJsonObject& stepAt);
    // Actions of an item, references resolved. What cannot be resolved is in the row with
    // "unknown": true and is treated like an unknown action.
    QJsonArray actionsOf(const Protocol& protocol, int idx, QStringList* notes = nullptr);
    // Preparation that belongs to an item: the one of its section, otherwise the one of the
    // whole list (before the first section). -1 = none.
    int preparationOf(const Protocol& protocol, int idx);

    // Load a file by its suffix; an empty list of steps = nothing usable found.
    Protocol load(const QString& path, QString* error = nullptr);

    // Take over result, remark and images of an earlier run per step id.
    void adoptRun(Protocol& protocol, const QJsonObject& log);

    Counts countSteps(const QJsonArray& steps);
    QString symbol(const QString& result);

    // --- Archive of findings (specification §6.8) ----------------------------
    // Remark and images of the step move to history[] with time, verdict and its build; the
    // field becomes free, the verdict stays. false = there was nothing to archive.
    // The image files stay where they are.
    bool archiveFinding(QJsonObject& stepAt);
    // One verdict is replaced by another without a finding having been filed away: verdict,
    // its build and the remark of `before` go to history[], without images. Everything stays
    // at the step.
    void archiveVerdict(QJsonObject& stepAt, const QJsonObject& before);
    // Number of the next image: one above the highest the step ever had — in the archive too.
    int nextImageNumber(const QJsonObject& stepAt);

    QJsonObject toLog(const Protocol& protocol, const QString& started);
    QString toReport(const Protocol& protocol, const QString& started,
                      const QString& exeTime);

    // Storage of the runs of a protocol: what the project names for its folder
    // (Project.hpp), otherwise <folder of the protocol>/sichttest-logs.
    QString logFolder(const QString& protocolPath);
    QString logStem(const QString& protocolPath);
    QString newestRun(const QString& protocolPath);
    // A run without open steps (summary.open of the test log) is not resumed.
    bool isFinished(const QJsonObject& log);

    // Protocols of a folder: *.testprotocol.json, *.testprotokoll.json and every *.md with steps;
    // with a pattern only the files that match it.
    QStringList findProtocols(const QString& folder, const QString& pattern = {});
}
