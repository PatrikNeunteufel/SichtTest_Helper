#include "Results.hpp"

#include "Language.hpp"
#include "Protocol.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace sichttest::result
{
    namespace
    {
        const QString kConnection = QStringLiteral("sichttest_results");
        const QString kOldConnection = QStringLiteral("sichttest_results_old");

        QString store(QSqlDatabase& db, const QString& name, const QJsonObject& log);

        QJsonObject readLog(const QString& path)
        {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        }

        QSet<QString> knownLogs(QSqlDatabase& db)
        {
            QSet<QString> known;
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("SELECT log_file FROM test_run")))
                while (q.next()) known.insert(q.value(0).toString().toLower());
            return known;
        }

        QString oldDbPath(const QString& storage)
        {
            return QDir(storage).filePath(QStringLiteral("testergebnisse.sqlite"));
        }

        bool hasDb(const QString& storage)
        {
            return QFileInfo::exists(dbPath(storage)) || QFileInfo::exists(oldDbPath(storage));
        }

        // Runs in the DB of testers up to v0.4.0, by the file name of their test log (oldest testers
        // wrote the full path). That DB is only read: other programs still write into it.
        QStringList oldRuns(const QString& storage)
        {
            QStringList names;
            if (!QFileInfo::exists(oldDbPath(storage))) return names;
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), kOldConnection);
                db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
                db.setDatabaseName(oldDbPath(storage));
                bool read = db.open();
                if (read)
                {
                    QSqlQuery q(db);
                    read = q.exec(QStringLiteral("SELECT log_datei FROM testlauf ORDER BY lauf_id"));
                    while (read && q.next())
                        names.append(q.value(0).toString().replace(QLatin1Char('\\'), QLatin1Char('/')).section(QLatin1Char('/'), -1));
                }
                // Not fatal: it is tried again the next time the storage is opened.
                if (!read) qWarning("result DB: %s cannot be read", qUtf8Printable(oldDbPath(storage)));
                db.close();
            }
            QSqlDatabase::removeDatabase(kOldConnection);
            return names;
        }

        // Take over what the old DB knows and this one does not — from the test logs, they are the
        // truth. A run whose test log is gone stays in the old DB only.
        void adoptOldRuns(QSqlDatabase& db, const QString& storage)
        {
            const QStringList names = oldRuns(storage);
            if (names.isEmpty()) return;
            QSet<QString> known = knownLogs(db);
            for (const QString& name : names)
            {
                if (known.contains(name.toLower())) continue;
                known.insert(name.toLower());
                const QJsonObject log = readLog(QDir(storage).filePath(name));
                if (!log.value(QStringLiteral("steps")).isArray()) continue;
                const QString error = store(db, name, log);
                if (!error.isEmpty()) qWarning("result DB: %s: %s", qUtf8Printable(name), qUtf8Printable(error));
            }
        }

        // Returns an open connection to the DB of the storage or sets *error.
        QSqlDatabase openDb(const QString& storage, QString* error)
        {
            QSqlDatabase db = QSqlDatabase::contains(kConnection)
                ? QSqlDatabase::database(kConnection, false)
                : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), kConnection);
            const QString path = dbPath(storage);
            if (db.isOpen() && db.databaseName() != path) db.close();   // another storage
            if (db.isOpen()) return db;

            QDir().mkpath(storage);
            db.setDatabaseName(path);
            if (!db.open())
            {
                if (error) *error = Texts::tr("The result DB cannot be opened (%1): %2")
                                          .arg(QDir::toNativeSeparators(path), db.lastError().text());
                return {};
            }
            QSqlQuery q(db);
            q.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS test_run ("
                " run_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                " protocol TEXT,"
                " protocol_file TEXT,"
                " log_file TEXT NOT NULL UNIQUE,"
                " build_exe TEXT,"
                " build_timestamp TEXT,"
                " started TEXT,"
                " finished TEXT,"
                " pass INTEGER, pass_remark INTEGER, fail INTEGER, skip INTEGER, open INTEGER)"));
            // build_exe, build_timestamp: the build at the verdict, empty for verdicts without a stamp
            // of their own. rated_at: the time of the verdict (ISO), empty for verdicts from before.
            q.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS test_step ("
                " run_id INTEGER NOT NULL,"
                " step_id TEXT NOT NULL,"
                " section TEXT,"
                " title TEXT,"
                " result TEXT,"
                " remark TEXT,"
                " screenshots TEXT,"
                " history TEXT,"
                " build_exe TEXT,"
                " build_timestamp TEXT,"
                " rated_at TEXT,"
                " PRIMARY KEY (run_id, step_id),"
                " FOREIGN KEY (run_id) REFERENCES test_run(run_id))"));
            adoptOldRuns(db, storage);
            return db;
        }

        QString asText(const QJsonValue& field)
        {
            return QString::fromUtf8(QJsonDocument(field.toArray()).toJson(QJsonDocument::Compact));
        }

        QString store(QSqlDatabase& db, const QString& name, const QJsonObject& log)
        {
            QString error;
            const QJsonObject build = log.value(QStringLiteral("build")).toObject();
            const QJsonObject summary = log.value(QStringLiteral("summary")).toObject();

            // Searched by name, case-insensitively — not with LIKE, the name contains `_`.
            int runId = -1;
            {
                QSqlQuery sel(db);
                if (sel.exec(QStringLiteral("SELECT run_id, log_file FROM test_run")))
                    while (sel.next())
                        if (sel.value(1).toString().compare(name, Qt::CaseInsensitive) == 0)
                        {
                            runId = sel.value(0).toInt();
                            break;
                        }
            }
            db.transaction();
            QSqlQuery q(db);
            if (runId > 0)
                q.prepare(QStringLiteral(
                    "UPDATE test_run SET protocol=?, protocol_file=?, build_exe=?, build_timestamp=?, started=?,"
                    " finished=?, pass=?, pass_remark=?, fail=?, skip=?, open=?, log_file=? WHERE run_id=?"));
            else
                q.prepare(QStringLiteral(
                    "INSERT INTO test_run (protocol, protocol_file, build_exe, build_timestamp, started, finished,"
                    " pass, pass_remark, fail, skip, open, log_file) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)"));
            q.addBindValue(log.value(QStringLiteral("protocol")).toString());
            q.addBindValue(log.value(QStringLiteral("protocol_file")).toString());
            q.addBindValue(build.value(QStringLiteral("exe")).toString());
            q.addBindValue(build.value(QStringLiteral("exe_timestamp")).toString());
            q.addBindValue(log.value(QStringLiteral("started")).toString());
            q.addBindValue(log.value(QStringLiteral("finished")).toString());
            q.addBindValue(summary.value(QStringLiteral("pass")).toInt());
            q.addBindValue(summary.value(QStringLiteral("pass_remark")).toInt());
            q.addBindValue(summary.value(QStringLiteral("fail")).toInt());
            q.addBindValue(summary.value(QStringLiteral("skip")).toInt());
            q.addBindValue(summary.value(QStringLiteral("open")).toInt());
            q.addBindValue(name);
            if (runId > 0) q.addBindValue(runId);
            if (!q.exec())
            {
                error = q.lastError().text();
                db.rollback();
                return error;
            }
            if (runId <= 0) runId = q.lastInsertId().toInt();

            QSqlQuery gone(db);
            gone.prepare(QStringLiteral("DELETE FROM test_step WHERE run_id = ?"));
            gone.addBindValue(runId);
            gone.exec();
            QSqlQuery ins(db);
            ins.prepare(QStringLiteral(
                "INSERT INTO test_step (run_id, step_id, section, title, result, remark, screenshots, history,"
                " build_exe, build_timestamp, rated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?)"));
            int n = 0;
            const QJsonArray steps = log.value(QStringLiteral("steps")).toArray();
            for (const QJsonValue& v : steps)
            {
                const QJsonObject s = v.toObject();
                ++n;
                if (isPreparation(s)) continue;   // without a verdict, does not belong in the history
                const QJsonObject b = s.value(QStringLiteral("build")).toObject();
                ins.addBindValue(runId);
                ins.addBindValue(s.value(QStringLiteral("id")).toString(QStringLiteral("step%1").arg(n)));
                ins.addBindValue(s.value(QStringLiteral("section")).toString());
                ins.addBindValue(s.value(QStringLiteral("title")).toString());
                ins.addBindValue(s.value(QStringLiteral("result")).toString());
                ins.addBindValue(s.value(QStringLiteral("remark")).toString());
                ins.addBindValue(asText(s.value(QStringLiteral("screenshots"))));
                ins.addBindValue(asText(s.value(QStringLiteral("history"))));
                ins.addBindValue(b.value(QStringLiteral("exe")).toString());
                ins.addBindValue(b.value(QStringLiteral("exe_timestamp")).toString());
                ins.addBindValue(s.value(QStringLiteral("rated_at")).toString());
                if (!ins.exec())
                {
                    error = ins.lastError().text();
                    db.rollback();
                    return error;
                }
            }
            db.commit();
            return {};
        }
    }

    QString dbPath(const QString& storage)
    {
        return QDir(storage).filePath(QStringLiteral("test-results.sqlite"));
    }

    QString mirror(const QString& logPath, const QJsonObject& log)
    {
        QString error;
        QSqlDatabase db = openDb(QFileInfo(logPath).absolutePath(), &error);
        if (!db.isOpen()) return error;
        return store(db, QFileInfo(logPath).fileName(), log);
    }

    int importLogs(const QString& storage, int* skipped, QString* error)
    {
        if (skipped) *skipped = 0;
        const QDir folder(storage);
        const QStringList logs = folder.entryList({ QStringLiteral("*.testlog.json") }, QDir::Files, QDir::Name);
        if (logs.isEmpty()) return 0;
        QSqlDatabase db = openDb(storage, error);
        if (!db.isOpen()) return 0;
        const QSet<QString> known = knownLogs(db);
        int fresh = 0;
        for (const QString& name : logs)
        {
            if (known.contains(name.toLower())) continue;
            const QJsonObject log = readLog(folder.filePath(name));
            // Without steps it is no test log (or not readable): skipped, not guessed.
            if (!log.value(QStringLiteral("steps")).isArray() || !mirror(folder.filePath(name), log).isEmpty())
            {
                if (skipped) ++*skipped;
                continue;
            }
            ++fresh;
        }
        return fresh;
    }

    QList<RunRow> runs(const QString& storage, const QString& protocol)
    {
        QList<RunRow> lines;
        if (!hasDb(storage)) return lines;
        QSqlDatabase db = openDb(storage, nullptr);
        if (!db.isOpen()) return lines;
        QSqlQuery q(db);
        q.prepare(QStringLiteral(
            "SELECT started, finished, build_timestamp, log_file, pass, pass_remark, fail, skip, open"
            " FROM test_run WHERE protocol = ? ORDER BY started DESC"));
        q.addBindValue(protocol.isNull() ? QString::fromLatin1("") : protocol);
        if (!q.exec()) return lines;
        while (q.next())
        {
            RunRow z;
            z.started = q.value(0).toString();
            z.ended = q.value(1).toString();
            z.buildStamp = q.value(2).toString();
            z.logFile = q.value(3).toString();
            z.pass = q.value(4).toInt();
            z.passRemark = q.value(5).toInt();
            z.fail = q.value(6).toInt();
            z.skip = q.value(7).toInt();
            z.open = q.value(8).toInt();
            lines.append(z);
        }
        return lines;
    }

    QList<StepSum> stepSums(const QString& storage)
    {
        QList<StepSum> sums;
        if (!hasDb(storage)) return sums;
        QSqlDatabase db = openDb(storage, nullptr);
        if (!db.isOpen()) return sums;
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral(
                "SELECT step_id, SUM(result IN ('pass','pass_remark')), SUM(result = 'fail')"
                " FROM test_step GROUP BY step_id")))
            return sums;
        while (q.next()) sums.append({ q.value(0).toString(), q.value(1).toInt(), q.value(2).toInt() });
        return sums;
    }

    QHash<QString, LatestResult> latestResults(const QString& storage)
    {
        QHash<QString, LatestResult> lastMark;
        if (!hasDb(storage)) return lastMark;
        QSqlDatabase db = openDb(storage, nullptr);
        if (!db.isOpen()) return lastMark;
        QSqlQuery q(db);
        // Later verdicts overwrite earlier ones: ordered by the time of the verdict, without it by the
        // start of the run. The build at the verdict counts, otherwise the one of the run.
        if (!q.exec(QStringLiteral(
                "SELECT s.step_id, s.result, l.started,"
                " CASE WHEN s.build_timestamp IS NULL OR s.build_timestamp = '' THEN l.build_timestamp"
                "      ELSE s.build_timestamp END,"
                " COALESCE(s.rated_at, '')"
                " FROM test_step s JOIN test_run l ON l.run_id = s.run_id"
                " WHERE s.result IN ('pass','fail','pass_remark')"
                " ORDER BY CASE WHEN s.rated_at IS NULL OR s.rated_at = '' THEN l.started ELSE s.rated_at END ASC,"
                "          l.started ASC")))
            return lastMark;
        while (q.next())
            lastMark.insert(q.value(0).toString(),
                          { q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString() });
        return lastMark;
    }

    void shutdown()
    {
        if (!QSqlDatabase::contains(kConnection)) return;
        {
            QSqlDatabase db = QSqlDatabase::database(kConnection, false);
            db.close();
        }
        QSqlDatabase::removeDatabase(kConnection);
    }
}
