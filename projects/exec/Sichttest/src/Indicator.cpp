#include "Indicator.hpp"

#include "Protocol.hpp"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace sichttest::indicator
{
    namespace
    {
        QJsonObject readJsonFile(const QString& path)
        {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            return doc.isObject() ? doc.object() : QJsonObject();
        }

        // Two levels: objects (areas, retest_steps) are merged per key, everything else is
        // overwritten.
        void merge(QJsonObject& target, const QJsonObject& source)
        {
            for (auto it = source.constBegin(); it != source.constEnd(); ++it)
            {
                if (it->isObject() && target.value(it.key()).isObject())
                {
                    QJsonObject merged = target.value(it.key()).toObject();
                    const QJsonObject extra = it->toObject();
                    for (auto j = extra.constBegin(); j != extra.constEnd(); ++j) merged.insert(j.key(), j.value());
                    target.insert(it.key(), merged);
                }
                else
                    target.insert(it.key(), it.value());
            }
        }

        // A time stamp without a zone counts as local time; points in time are compared, not texts.
        QDateTime time(const QString& iso)
        {
            return QDateTime::fromString(iso, Qt::ISODate);
        }
    }

    Weighting load(const Project& project)
    {
        Weighting g;
        g.active = project.valid() && project.weightingNamed;
        if (!g.active) return g;
        const QDir root(project.root);
        const QJsonArray manual = project.weighting.value(QStringLiteral("manual")).toArray();
        for (const QJsonValue& v : manual) merge(g.manual, readJsonFile(root.absoluteFilePath(v.toString())));
        const QJsonArray git = project.weighting.value(QStringLiteral("git")).toArray();
        for (const QJsonValue& v : git) merge(g.git, readJsonFile(root.absoluteFilePath(v.toString())));
        return g;
    }

    Urgency rate(const QJsonObject& stepAt, const Weighting& weighting,
                          const QHash<QString, result::LatestResult>& latest)
    {
        if (!weighting.active || isOrphaned(stepAt)) return {};
        // A preparation is no test case and never gets into the result DB.
        if (isPreparation(stepAt)) return { 0.0, QStringLiteral("Vorbereitung, kein Testfall.") };

        const QString id = stepAt.value(QStringLiteral("id")).toString();
        const QJsonObject retest = weighting.manual.value(QStringLiteral("retest_steps")).toObject();
        if (retest.contains(id))
            return { 1.0, QStringLiteral("Nachtest angewiesen: %1").arg(retest.value(id).toString()) };
        const auto it = latest.constFind(id);
        if (it == latest.constEnd())
            return { 1.0, QStringLiteral("noch nie verifiziert (kein Pass oder Fail in der Ergebnis-DB).") };
        if (it->result == QLatin1String("fail"))
            return { 1.0, QStringLiteral("letzter Test FAIL (%1) — Fix nachtesten.").arg(it->when().left(10)) };

        // Last pass: urgent only if an area of the step has changed since — the highest such
        // weight counts.
        Urgency d{ 0.0, {} };
        const QJsonObject areas = weighting.manual.value(QStringLiteral("areas")).toObject();
        const QJsonArray own = stepAt.value(QStringLiteral("areas")).toArray();
        // The build the pass was given against: the one at the verdict, else that of the run, else its start.
        const QString referenceText = it->buildStamp.isEmpty() ? it->started : it->buildStamp;
        const QDateTime reference = time(referenceText);
        // Tested on the day of the verdict; a verdict without a time counts at the start of its run.
        const QDate tested = QDate::fromString(it->when().left(10), Qt::ISODate);
        for (const QJsonValue& av : own)
        {
            const QJsonObject a = areas.value(av.toString()).toObject();
            if (a.isEmpty()) continue;
            const QString changed = a.value(QStringLiteral("changed")).toString();
            const double w = a.value(QStringLiteral("weight")).toDouble();
            // With a time of day against the build of the verdict, with a mere date by day against the day of the verdict.
            bool newer = false;
            if (changed.contains(QLatin1Char('T')))
                newer = time(changed).isValid() && reference.isValid() && time(changed) > reference;
            else
            {
                const QDate day = QDate::fromString(changed, Qt::ISODate);
                newer = day.isValid() && tested.isValid() && day > tested;
            }
            if (newer && w > d.u)
            {
                d.u = w;
                d.why = QStringLiteral("Änderung »%1« vom %2 (Gewicht %3) nach letztem Pass (%4): %5")
                              .arg(av.toString(), changed).arg(w)
                              .arg(it->when().left(10), a.value(QStringLiteral("note")).toString());
            }
        }
        // git layer: a commit that touched the paths of an area after the build of the last pass
        // raises to auto_weight — never higher than the manual layer would, never lowering.
        const QJsonObject gitAreas = weighting.git.value(QStringLiteral("areas")).toObject();
        const double autoDefault = weighting.manual.value(QStringLiteral("auto_weight")).toDouble(0.5);
        for (const QJsonValue& av : own)
        {
            const QJsonObject ga = gitAreas.value(av.toString()).toObject();
            const QString changed = ga.value(QStringLiteral("changed")).toString();
            if (changed.isEmpty() || !time(changed).isValid() || !reference.isValid() || !(time(changed) > reference))
                continue;
            const double w = areas.value(av.toString()).toObject().value(QStringLiteral("auto_weight")).toDouble(autoDefault);
            if (w > d.u)
            {
                d.u = w;
                d.why = QStringLiteral("Code-Änderung (git) »%1« vom %2 (Commit %3, z. B. %4) nach dem Build des letzten Pass.")
                              .arg(av.toString(), changed.left(16), ga.value(QStringLiteral("commit")).toString(),
                                   ga.value(QStringLiteral("file")).toString());
            }
        }
        if (d.u <= 0.0)
            d.why = QStringLiteral("letzter Test Pass (%1), keine neuere Änderung an den Areas dieses Schritts.")
                          .arg(it->when().left(10));
        return d;
    }

    QString badge(double u)
    {
        return u >= kRed ? QStringLiteral("🔴") : u >= kYellow ? QStringLiteral("🟡") : QString();
    }
}
