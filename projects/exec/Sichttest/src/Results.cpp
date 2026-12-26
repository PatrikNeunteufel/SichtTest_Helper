#include "Results.hpp"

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
        const QString kConnection = QStringLiteral("sichttest_ergebnisse");

        // Existing rows carry the full path of the test log (older testers). They are cut to the
        // file name once. If two rows then carry the same name (the storage was copied once and
        // used further), the newer one stays.
        void convertOld(QSqlDatabase& db)
        {
            struct Row { int id; QString logFile; };
            QList<Row> lines;
            bool needed = false;
            {
                QSqlQuery q(db);
                if (!q.exec(QStringLiteral("SELECT lauf_id, log_datei FROM testlauf ORDER BY lauf_id DESC"))) return;
                while (q.next())
                {
                    lines.append({ q.value(0).toInt(), q.value(1).toString() });
                    needed = needed || lines.last().logFile.contains(QLatin1Char('/'))
                             || lines.last().logFile.contains(QLatin1Char('\\'));
                }
            }
            if (!needed) return;
            db.transaction();
            QSet<QString> taken;
            QList<Row> kept;
            for (const Row& z : std::as_const(lines))
            {
                const QString name = QFileInfo(z.logFile).fileName();
                if (!taken.contains(name.toLower()))
                {
                    taken.insert(name.toLower());
                    kept.append({ z.id, name });
                    continue;
                }
                QSqlQuery gone(db);
                gone.prepare(QStringLiteral("DELETE FROM testschritt WHERE lauf_id = ?"));
                gone.addBindValue(z.id);
                gone.exec();
                gone.prepare(QStringLiteral("DELETE FROM testlauf WHERE lauf_id = ?"));
                gone.addBindValue(z.id);
                gone.exec();
            }
            for (const Row& z : std::as_const(kept))
            {
                QSqlQuery renamed(db);
                renamed.prepare(QStringLiteral("UPDATE testlauf SET log_datei = ? WHERE lauf_id = ? AND log_datei <> ?"));
                renamed.addBindValue(z.logFile);
                renamed.addBindValue(z.id);
                renamed.addBindValue(z.logFile);
                renamed.exec();
            }
            db.commit();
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
                if (error) *error = QStringLiteral("Ergebnis-DB lässt sich nicht öffnen (%1): %2")
                                          .arg(QDir::toNativeSeparators(path), db.lastError().text());
                return {};
            }
            // The original schema, word for word; what was added comes as a silent ALTER
            // (fails if the column is already there).
            QSqlQuery q(db);
            q.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS testlauf ("
                " lauf_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                " protokoll TEXT,"
                " protokoll_datei TEXT,"
                " log_datei TEXT NOT NULL UNIQUE,"
                " build_exe TEXT,"
                " build_timestamp TEXT,"
                " started TEXT,"
                " finished TEXT,"
                " pass INTEGER, fail INTEGER, skip INTEGER, open INTEGER)"));
            q.exec(QStringLiteral("ALTER TABLE testlauf ADD COLUMN pass_remark INTEGER"));
            q.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS protokoll ("
                " datei TEXT PRIMARY KEY,"
                " titel TEXT,"
                " status TEXT,"
                " registriert TEXT)"));
            q.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS testschritt ("
                " lauf_id INTEGER NOT NULL,"
                " step_id TEXT NOT NULL,"
                " section TEXT,"
                " title TEXT,"
                " result TEXT,"
                " remark TEXT,"
                " screenshots TEXT,"
                " history TEXT,"
                " PRIMARY KEY (lauf_id, step_id),"
                " FOREIGN KEY (lauf_id) REFERENCES testlauf(lauf_id))"));
            q.exec(QStringLiteral("ALTER TABLE testschritt ADD COLUMN history TEXT"));
            // The build at the verdict (part A): per step, empty for verdicts without a stamp of their own.
            q.exec(QStringLiteral("ALTER TABLE testschritt ADD COLUMN build_exe TEXT"));
            q.exec(QStringLiteral("ALTER TABLE testschritt ADD COLUMN build_timestamp TEXT"));
            // The time of the verdict (ISO), empty for verdicts from before.
            q.exec(QStringLiteral("ALTER TABLE testschritt ADD COLUMN rated_at TEXT"));
            convertOld(db);
            return db;
        }

        QString asText(const QJsonValue& field)
        {
            return QString::fromUtf8(QJsonDocument(field.toArray()).toJson(QJsonDocument::Compact));
        }
    }

    QString dbPath(const QString& storage)
    {
        return QDir(storage).filePath(QStringLiteral("testergebnisse.sqlite"));
    }

    QString mirror(const QString& logPath, const QJsonObject& log)
    {
        QString error;
        QSqlDatabase db = openDb(QFileInfo(logPath).absolutePath(), &error);
        if (!db.isOpen()) return error;

        const QJsonObject build = log.value(QStringLiteral("build")).toObject();
        const QJsonObject summary = log.value(QStringLiteral("summary")).toObject();
        const QString name = QFileInfo(logPath).fileName();

        // Searched by name, case-insensitively — not with LIKE, the name contains `_`.
        int runId = -1;
        {
            QSqlQuery sel(db);
            if (sel.exec(QStringLiteral("SELECT lauf_id, log_datei FROM testlauf")))
                while (sel.next())
                    if (QFileInfo(sel.value(1).toString()).fileName().compare(name, Qt::CaseInsensitive) == 0)
                    {
                        runId = sel.value(0).toInt();
                        break;
                    }
        }
        db.transaction();
        QSqlQuery q(db);
        if (runId > 0)
            q.prepare(QStringLiteral(
                "UPDATE testlauf SET protokoll=?, protokoll_datei=?, build_exe=?, build_timestamp=?, started=?,"
                " finished=?, pass=?, pass_remark=?, fail=?, skip=?, open=?, log_datei=? WHERE lauf_id=?"));
        else
            q.prepare(QStringLiteral(
                "INSERT INTO testlauf (protokoll, protokoll_datei, build_exe, build_timestamp, started, finished,"
                " pass, pass_remark, fail, skip, open, log_datei) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)"));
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
        gone.prepare(QStringLiteral("DELETE FROM testschritt WHERE lauf_id = ?"));
        gone.addBindValue(runId);
        gone.exec();
        QSqlQuery ins(db);
        ins.prepare(QStringLiteral(
            "INSERT INTO testschritt (lauf_id, step_id, section, title, result, remark, screenshots, history,"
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

    int importLogs(const QString& storage, int* skipped, QString* error)
    {
        if (skipped) *skipped = 0;
        const QDir folder(storage);
        const QStringList logs = folder.entryList({ QStringLiteral("*.testlog.json") }, QDir::Files, QDir::Name);
        if (logs.isEmpty()) return 0;
        QSqlDatabase db = openDb(storage, error);
        if (!db.isOpen()) return 0;
        QSet<QString> known;
        {
            QSqlQuery sel(db);
            if (sel.exec(QStringLiteral("SELECT log_datei FROM testlauf")))
                while (sel.next()) known.insert(QFileInfo(sel.value(0).toString()).fileName().toLower());
        }
        int fresh = 0;
        for (const QString& name : logs)
        {
            if (known.contains(name.toLower())) continue;
            QFile f(folder.filePath(name));
            const QJsonObject log = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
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
        if (!QFileInfo::exists(dbPath(storage))) return lines;
        QSqlDatabase db = openDb(storage, nullptr);
        if (!db.isOpen()) return lines;
        QSqlQuery q(db);
        q.prepare(QStringLiteral(
            "SELECT started, finished, build_timestamp, log_datei, pass, pass_remark, fail, skip, open"
            " FROM testlauf WHERE protokoll = ? ORDER BY started DESC"));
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
        if (!QFileInfo::exists(dbPath(storage))) return sums;
        QSqlDatabase db = openDb(storage, nullptr);
        if (!db.isOpen()) return sums;
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral(
                "SELECT step_id, SUM(result IN ('pass','pass_remark')), SUM(result = 'fail')"
                " FROM testschritt GROUP BY step_id")))
            return sums;
        while (q.next()) sums.append({ q.value(0).toString(), q.value(1).toInt(), q.value(2).toInt() });
        return sums;
    }

    QHash<QString, LatestResult> latestResults(const QString& storage)
    {
        QHash<QString, LatestResult> lastMark;
        if (!QFileInfo::exists(dbPath(storage))) return lastMark;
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
                " FROM testschritt s JOIN testlauf l ON l.lauf_id = s.lauf_id"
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
