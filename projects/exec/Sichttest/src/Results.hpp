// Result DB (specification §6.6): one small SQLite file `testergebnisse.sqlite`
// per storage, into which every run is mirrored each time the test log is
// written. The test log remains the truth; the DB is the index over all runs and
// builds — for the statistics and the retest indicator.
//
// Tables testlauf, testschritt, protokoll; columns are only added. Two things
// differ from the original schema: `log_datei` holds the file name without a
// folder, and `testschritt` has added columns for the build at the verdict and
// its time.

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace sichttest::result
{
    QString dbPath(const QString& storage);

    // Mirror run and steps from the test log (upsert by the file name of the test log,
    // steps replaced). Preparations are not mirrored.
    // Returns empty = good, otherwise the text of the error.
    QString mirror(const QString& logPath, const QJsonObject& log);

    // Mirror test logs of the storage that the DB does not know yet (written by an older
    // version). The test logs themselves stay untouched. Returns how many were added;
    // *skipped counts files that could not be read as a test log.
    int importLogs(const QString& storage, int* skipped = nullptr, QString* error = nullptr);

    struct RunRow
    {
        QString started, ended, buildStamp, logFile;
        int pass = 0, passRemark = 0, fail = 0, skip = 0, open = 0;
    };
    // All runs of a list (by its title), newest first.
    QList<RunRow> runs(const QString& storage, const QString& protocol);

    struct StepSum
    {
        QString id;
        int passes = 0;   // pass and pass_remark
        int fails = 0;
    };
    // Per step id over all runs and lists of the storage.
    QList<StepSum> stepSums(const QString& storage);

    struct LatestResult
    {
        QString result;       // pass, pass_remark or fail — skip is not verified
        QString started;      // start of the run that gave it
        QString buildStamp;   // build at the verdict, otherwise the one of the run
        QString rated;       // time of the verdict (rated_at); empty for verdicts without it
        // When it was tested: the time of the verdict, otherwise the start of the run.
        const QString& when() const { return rated.isEmpty() ? started : rated; }
    };
    // The last verified result per step id, over all lists of the storage — the newest
    // by the time of the verdict, not by the start of its run.
    QHash<QString, LatestResult> latestResults(const QString& storage);

    // Close the connection (self-test: otherwise the file is held).
    void shutdown();
}
