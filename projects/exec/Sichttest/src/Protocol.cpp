#include "Protocol.hpp"

#include "Keys.hpp"
#include "Project.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <functional>

namespace sichttest
{
    namespace
    {
        QString resultFromMark(const QString& mark)
        {
            if (mark == QLatin1String("x") || mark == QLatin1String("X")) return QStringLiteral("pass");
            if (mark == QLatin1String("!")) return QStringLiteral("fail");
            if (mark == QLatin1String("-")) return QStringLiteral("skip");
            return QStringLiteral("open");
        }

        // Split the head of an item: `**A1 Title:** rest` → id, title, rest.
        void splitHeader(const QString& header, QString& id, QString& title, QString& rest)
        {
            static const QRegularExpression boldRe(QStringLiteral(R"(^\*\*(.+?)\*\*\s*(.*)$)"));
            static const QRegularExpression withIdRe(QStringLiteral(R"(^([A-Za-z]{1,3}\d+[a-z]?)\s+(.*)$)"));

            QString name;
            const auto f = boldRe.match(header);
            if (f.hasMatch())
            {
                name = f.captured(1).trimmed();
                rest = f.captured(2).trimmed();
            }
            else
            {
                // Without bold print the beginning up to the first end of a sentence is the title.
                const int end = header.indexOf(QRegularExpression(QStringLiteral(R"([.:?!](\s|$))")));
                name = (end > 0 && end < 90) ? header.left(end) : header.left(70);
                rest = header;
            }
            while (name.endsWith(QLatin1Char(':'))) name.chop(1);

            const auto i = withIdRe.match(name);
            if (i.hasMatch())
            {
                id = i.captured(1);
                title = i.captured(2).trimmed();
            }
            else
            {
                id.clear();
                title = name;
            }
        }

        // The first exe that stands in backticks in the description.
        QString findExe(const QString& text)
        {
            static const QRegularExpression re(QStringLiteral(R"(`([^`\n]+\.exe)`)"),
                                                QRegularExpression::CaseInsensitiveOption);
            const auto m = re.match(text);
            return m.hasMatch() ? m.captured(1).trimmed() : QString();
        }

        void makeIdsUnique(QJsonArray& steps)
        {
            QSet<QString> seen;
            int counter = 0;
            for (int n = 0; n < steps.size(); ++n)
            {
                QJsonObject s = steps.at(n).toObject();
                QString id = s.value(QStringLiteral("id")).toString();
                ++counter;
                if (id.isEmpty()) id = QStringLiteral("P%1").arg(counter);
                QString candidate = id;
                for (int k = 2; seen.contains(candidate); ++k)
                    candidate = QStringLiteral("%1-%2").arg(id).arg(k);
                seen.insert(candidate);
                s.insert(QStringLiteral("id"), candidate);
                steps.replace(n, s);
            }
        }

        QString line(const QJsonObject& s)
        {
            return QStringLiteral("**%1** %2")
                .arg(s.value(QStringLiteral("id")).toString(),
                     s.value(QStringLiteral("title")).toString());
        }

        // Take the code pieces `action: …` out of the text of an item (§6.1): they are not shown
        // in the window, in every other viewer they are unobtrusive code.
        QString takeActionsOut(QString text, QJsonArray& actions)
        {
            static const QRegularExpression piece(QStringLiteral(R"(`\s*(?:action|aktion):\s*([^`]*)`)"));
            static const QRegularExpression gapRe(QStringLiteral(R"([ \t]{2,})"));
            auto it = piece.globalMatch(text);
            while (it.hasNext())
            {
                const QJsonObject a = parseAction(it.next().captured(1));
                if (!a.isEmpty()) actions.append(a);
            }
            text.remove(piece);
            text.replace(gapRe, QStringLiteral(" "));
            return text.trimmed();
        }

        // "Prepare …" or "Vorbereiten …"; "Prepared …" is an ordinary item.
        bool isPreparationTitle(const QString& title)
        {
            static const QRegularExpression re(QStringLiteral(R"(^(?:prepare\b|vorbereiten))"),
                                               QRegularExpression::CaseInsensitiveOption);
            return re.match(title).hasMatch();
        }

        // Bring actions — of a JSON list or a test log — to the English form. Only the keys of the
        // entry itself: the arguments belong to the application.
        QJsonArray readActions(const QJsonValue& list)
        {
            struct Name { const char* german; const char* english; };
            static constexpr Name names[] = { { "aktion", "action" }, { "mit", "arguments" },
                                              { "frist", "timeout" }, { "wenn", "when" } };
            QJsonArray out;
            const QJsonArray actions = list.toArray();
            for (const QJsonValue& v : actions)
            {
                QJsonObject a = v.toObject();
                for (const Name& n : names)
                {
                    const QJsonValue value = a.take(QLatin1String(n.german));
                    if (!value.isUndefined() && !a.contains(QLatin1String(n.english)))
                        a.insert(QLatin1String(n.english), value);
                }
                out.append(a);
            }
            return out;
        }

        // Triggered actions of a test log: as above, plus the status.
        QJsonArray readTriggered(const QJsonValue& list)
        {
            QJsonArray out = readActions(list);
            for (int n = 0; n < out.size(); ++n)
            {
                QJsonObject a = out.at(n).toObject();
                const QString status = a.value(QStringLiteral("status")).toString();
                if (!status.isEmpty()) a.insert(QStringLiteral("status"), englishStatus(status));
                out.replace(n, a);
            }
            return out;
        }

        void rename(QJsonObject& o, const char* german, const char* english)
        {
            const QJsonValue value = o.take(QLatin1String(german));
            if (!value.isUndefined() && !o.contains(QLatin1String(english))) o.insert(QLatin1String(english), value);
        }

        // A test log of a tester up to v0.4.0 has German keys, and one that both an older and this
        // tester wrote has both forms. Everything else in it stays as it is.
        QJsonObject englishLog(QJsonObject log)
        {
            QJsonArray steps = log.value(QStringLiteral("steps")).toArray();
            for (int n = 0; n < steps.size(); ++n)
            {
                QJsonObject s = steps.at(n).toObject();
                if (s.contains(QStringLiteral("actions")))
                    s.insert(QStringLiteral("actions"), readTriggered(s.value(QStringLiteral("actions"))));
                rename(s, "aktionen", "step_actions");
                rename(s, "verwaist", "orphaned");
                steps.replace(n, s);
            }
            log.insert(QStringLiteral("steps"), steps);
            if (log.contains(QStringLiteral("teardown_actions")))
                log.insert(QStringLiteral("teardown_actions"), readTriggered(log.value(QStringLiteral("teardown_actions"))));

            rename(log, "steuerung", "control");
            QJsonObject control = log.value(QStringLiteral("control")).toObject();
            if (!control.isEmpty())
            {
                rename(control, "anwendung", "application");
                rename(control, "produkt", "product");
                rename(control, "grund", "reason");
                rename(control, "zustand", "state");
                const QString state = control.value(QStringLiteral("state")).toString();
                if (state == QLatin1String("verbunden")) control.insert(QStringLiteral("state"), QStringLiteral("connected"));
                if (state == QLatin1String("getrennt")) control.insert(QStringLiteral("state"), QStringLiteral("disconnected"));
                if (state == QLatin1String("abgelehnt")) control.insert(QStringLiteral("state"), QStringLiteral("rejected"));
                log.insert(QStringLiteral("control"), control);
            }

            rename(log, "zustaende", "states");
            QJsonObject states = log.value(QStringLiteral("states")).toObject();
            const QStringList names = states.keys();
            for (const QString& name : names)
            {
                QJsonObject state = states.value(name).toObject();
                rename(state, "steht", "standing");
                states.insert(name, state);
            }
            if (!states.isEmpty()) log.insert(QStringLiteral("states"), states);
            return log;
        }

        void makePreparation(QJsonObject& s)
        {
            s.insert(QStringLiteral("kind"), QStringLiteral("prep"));
            s.insert(QStringLiteral("result"), QStringLiteral("prep"));
        }

        int findStep(const Protocol& p, const QString& id)
        {
            for (int n = 0; n < p.steps.size(); ++n)
                if (p.steps.at(n).toObject().value(QStringLiteral("id")).toString() == id) return n;
            return -1;
        }

        void collectActions(const Protocol& p, int idx, QStringList& trail, QJsonArray& out, QStringList* notes)
        {
            const QJsonObject s = p.steps.at(idx).toObject();
            const QString id = s.value(QStringLiteral("id")).toString();
            trail.append(id);
            const QJsonArray actions = s.value(QStringLiteral("step_actions")).toArray();
            for (const QJsonValue& v : actions)
            {
                QJsonObject a = v.toObject();
                const QString name = a.value(QStringLiteral("action")).toString();
                if (!name.startsWith(QLatin1Char('@')))
                {
                    out.append(a);
                    continue;
                }
                const QString targetId = name.mid(1);
                const int target = findStep(p, targetId);
                if (target >= 0 && !trail.contains(targetId))
                {
                    collectActions(p, target, trail, out, notes);
                    continue;
                }
                if (notes)
                    notes->append(target < 0
                        ? QStringLiteral("%1: Verweis %2 nennt eine Kennung, die es in der Liste nicht gibt").arg(id, name)
                        : QStringLiteral("%1: Verweis %2 läuft im Kreis").arg(id, name));
                a.insert(QStringLiteral("unknown"), true);
                out.append(a);
            }
            trail.removeLast();
        }

        void checkReferences(Protocol& p)
        {
            for (int n = 0; n < p.steps.size(); ++n) actionsOf(p, n, &p.notes);
            p.notes.removeDuplicates();
        }
    }

    QJsonObject parseAction(const QString& piece)
    {
        // Cut into parts: blanks separate, except inside "…"; the first = outside of quotation
        // marks separates key and value.
        struct Part { QString text; int equalsAt = -1; };
        QList<Part> parts;
        Part t;
        bool quoted = false;
        bool begun = false;
        auto closePart = [&]() {
            if (begun) parts.append(t);
            t = {};
            begun = false;
        };
        for (const QChar c : piece)
        {
            if (c == QLatin1Char('"')) { quoted = !quoted; begun = true; continue; }
            if (c.isSpace() && !quoted) { closePart(); continue; }
            if (c == QLatin1Char('=') && !quoted && t.equalsAt < 0) t.equalsAt = int(t.text.size());
            t.text += c;
            begun = true;
        }
        closePart();
        if (parts.isEmpty() || parts.first().text.isEmpty()) return {};

        QJsonObject args;
        QStringList loose;
        for (int n = 1; n < parts.size(); ++n)
        {
            const Part& e = parts.at(n);
            if (e.equalsAt > 0) args.insert(e.text.left(e.equalsAt), e.text.mid(e.equalsAt + 1));
            else loose.append(e.text);
        }
        QJsonObject a;
        if (!loose.isEmpty()) a.insert(QStringLiteral("loose"), loose.join(QLatin1Char(' ')));
        a.insert(QStringLiteral("action"), parts.first().text);
        a.insert(QStringLiteral("arguments"), args);
        return a;
    }

    QJsonObject argumentsFor(const QJsonObject& action, int p, bool resuming)
    {
        const bool german = p == 1;
        QJsonObject args = action.value(QStringLiteral("arguments")).toObject();
        if (action.contains(QStringLiteral("field")) && args.contains(QStringLiteral("resumed")))
        {
            args.remove(QStringLiteral("resumed"));
            args.insert(german ? QStringLiteral("fortgesetzt") : QStringLiteral("resumed"), resuming);
        }
        const QStringList keys = args.keys();
        for (const QString& k : keys)
            if (isResumedPlaceholder(args.value(k).toString())) args.insert(k, resuming);
        if (action.contains(QStringLiteral("loose")))
            args.insert(german ? QStringLiteral("wert") : QStringLiteral("value"), action.value(QStringLiteral("loose")));
        return args;
    }

    bool isOrphaned(const QJsonObject& stepAt)
    {
        return stepAt.value(QStringLiteral("orphaned")).toBool();
    }

    bool isPreparation(const QJsonObject& stepAt)
    {
        return stepAt.value(QStringLiteral("kind")).toString() == QLatin1String("prep");
    }

    QJsonArray actionsOf(const Protocol& protocol, int idx, QStringList* notes)
    {
        QJsonArray out;
        if (idx < 0 || idx >= protocol.steps.size()) return out;
        QStringList trail;
        collectActions(protocol, idx, trail, out, notes);
        return out;
    }

    int preparationOf(const Protocol& protocol, int idx)
    {
        if (idx < 0 || idx >= protocol.steps.size()) return -1;
        const QString section = protocol.steps.at(idx).toObject().value(QStringLiteral("section")).toString();
        int forAll = -1;
        for (int n = 0; n < protocol.steps.size(); ++n)
        {
            const QJsonObject s = protocol.steps.at(n).toObject();
            if (!isPreparation(s)) continue;
            const QString sectionOfStep = s.value(QStringLiteral("section")).toString();
            if (sectionOfStep == section && !section.isEmpty()) return n;
            if (sectionOfStep.isEmpty() && forAll < 0) forAll = n;
        }
        return forAll;
    }

    Protocol fromMarkdown(const QString& text, const QString& path)
    {
        static const QRegularExpression itemRe(QStringLiteral(R"(^\s*[-*]\s+\[( |x|X|!|-)\]\s+(.*)$)"));
        static const QRegularExpression sectionRe(QStringLiteral(R"(^(#{2,})\s+(.*)$)"));
        static const QRegularExpression titleRe(QStringLiteral(R"(^#\s+(.*)$)"));

        Protocol p;
        p.path = path;
        p.title = QFileInfo(path).completeBaseName();

        QString section;
        QStringList preamble;
        bool open = false;       // an item is being collected
        bool blankLine = false;
        QString mark, header;

        auto closePart = [&]() {
            if (!open) return;
            open = false;
            QString id, title, rest;
            splitHeader(header.trimmed(), id, title, rest);
            QJsonArray actions;
            rest = takeActionsOut(rest, actions);
            QJsonObject s;
            s.insert(QStringLiteral("id"), id);
            s.insert(QStringLiteral("section"), section);
            s.insert(QStringLiteral("title"), title);
            s.insert(QStringLiteral("text"), rest);
            s.insert(QStringLiteral("result"), resultFromMark(mark));
            s.insert(QStringLiteral("remark"), QString());
            s.insert(QStringLiteral("screenshots"), QJsonArray());
            if (!actions.isEmpty()) s.insert(QStringLiteral("step_actions"), actions);
            if (isPreparationTitle(title)) makePreparation(s);
            p.steps.append(s);
        };

        const QStringList lines = text.split(QLatin1Char('\n'));
        for (QString z : lines)
        {
            if (z.endsWith(QLatin1Char('\r'))) z.chop(1);

            const auto mp = itemRe.match(z);
            if (mp.hasMatch())
            {
                closePart();
                open = true;
                blankLine = false;
                mark = mp.captured(1);
                header = mp.captured(2);
                continue;
            }
            const auto ma = sectionRe.match(z);
            if (ma.hasMatch())
            {
                closePart();
                section = ma.captured(2).trimmed();
                continue;
            }
            const auto mh = titleRe.match(z);
            if (mh.hasMatch())
            {
                closePart();
                if (p.steps.isEmpty()) p.title = mh.captured(1).trimmed();
                continue;
            }
            if (z.trimmed().isEmpty())
            {
                blankLine = open;
                if (!open && section.isEmpty()) preamble.append(QString());
                continue;
            }
            const bool indented = z.at(0).isSpace();
            if (open && indented)
            {
                // Continuation of the item; a paragraph stays a paragraph.
                header += (blankLine ? QStringLiteral("\n\n") : QStringLiteral(" ")) + z.trimmed();
                blankLine = false;
                continue;
            }
            closePart();
            if (section.isEmpty() && z.trimmed() != QLatin1String("---"))
                preamble.append(z);
        }
        closePart();

        p.description = preamble.join(QLatin1Char('\n')).trimmed();
        p.exe = findExe(p.description);
        static const QRegularExpression application(QStringLiteral(R"(\*\*(?:Application|Anwendung):\*\*\s*([^\s·`*]+))"));
        p.application = application.match(p.description).captured(1);
        makeIdsUnique(p.steps);
        checkReferences(p);
        return p;
    }

    Protocol fromJsonObject(const QJsonObject& root_, const QString& path)
    {
        Protocol p;
        p.path = path;
        p.title = root_.value(QStringLiteral("title")).toString(QFileInfo(path).completeBaseName());
        p.description = root_.value(QStringLiteral("description")).toString();
        p.exe = root_.value(QStringLiteral("exe")).toString(findExe(p.description));
        p.application = pick(root_, "application", "anwendung").toString();
        p.teardown = readActions(pick(root_, "teardown", "nachbereitung"));

        // What has to be set up for the whole list becomes an item before the first section.
        // The fields of the JSON format (§6.2) always stand there as text; they trigger an action
        // only if the project file names one under "mapping".
        QJsonArray preparation;
        QStringList texts;
        auto makeAction = [](const char* field, const QString& text, const std::function<QJsonValue(const QString&)>& value) {
            QString action;
            QString condition;
            QStringList keys;
            if (!mapping(project(), QLatin1String(field), action, keys, &condition)) return QJsonObject();
            // "resumed" is predefined: no field of the list, the tester fills it at the call (§7).
            QJsonObject args;
            for (const QString& k : std::as_const(keys))
            {
                if (isResumedKey(k)) args.insert(QStringLiteral("resumed"), false);
                else args.insert(k, value(k));
            }
            QJsonObject a{ { QStringLiteral("action"), action }, { QStringLiteral("arguments"), args },
                           { QStringLiteral("text"), text }, { QStringLiteral("field"), QLatin1String(field) } };
            if (!condition.isEmpty()) a.insert(QStringLiteral("when"), condition);
            return a;
        };

        // The test DB first: the tabs from "setup" already query the database when they open.
        p.testDb = root_.value(QStringLiteral("test_db")).toObject();
        if (!p.testDb.isEmpty())
        {
            const QString text = QStringLiteral("Test-DB »%1« einrichten")
                                     .arg(p.testDb.value(QStringLiteral("name")).toString());
            texts.append(QStringLiteral("- ") + text);
            const QJsonObject a = makeAction("test_db", text, [&p](const QString& k) { return p.testDb.value(k); });
            if (!a.isEmpty()) preparation.append(a);
            const QJsonObject end = makeAction("test_db.end", QStringLiteral("Test-DB abbauen"),
                                           [](const QString&) { return QJsonValue(); });
            if (!end.isEmpty()) p.teardown.append(end);
        }
        p.setup = root_.value(QStringLiteral("setup")).toObject();
        if (p.setup.value(QStringLiteral("close_all_tabs")).toBool())
        {
            const QString text = QStringLiteral("Alle offenen Tabs und das aktive Projekt schließen (ohne Speichern-Nachfragen)");
            texts.append(QStringLiteral("- ") + text);
            const QJsonObject a = makeAction("setup.close_all_tabs", text, [](const QString&) { return QJsonValue(); });
            if (!a.isEmpty()) preparation.append(a);
        }
        const QJsonArray openCount = p.setup.value(QStringLiteral("open")).toArray();
        for (const QJsonValue& v : openCount)
        {
            const QString text = QStringLiteral("Öffnen: %1").arg(v.toString());
            texts.append(QStringLiteral("- ") + text);
            const QJsonObject a = makeAction("setup.open", text, [&v](const QString&) { return v; });
            if (!a.isEmpty()) preparation.append(a);
        }
        const QJsonArray own = readActions(pick(root_, "preparation", "vorbereitung"));
        for (const QJsonValue& v : own)
        {
            const QString t = v.toObject().value(QStringLiteral("text")).toString();
            if (!t.isEmpty()) texts.append(QStringLiteral("- ") + t);
            preparation.append(v);
        }
        if (!texts.isEmpty() || !preparation.isEmpty())
        {
            QJsonObject s;
            s.insert(QStringLiteral("id"), QStringLiteral("V0"));
            s.insert(QStringLiteral("section"), QString());
            s.insert(QStringLiteral("title"), QStringLiteral("Vorbereiten"));
            s.insert(QStringLiteral("text"), texts.join(QLatin1Char('\n')));
            s.insert(QStringLiteral("remark"), QString());
            s.insert(QStringLiteral("screenshots"), QJsonArray());
            s.insert(QStringLiteral("step_actions"), preparation);
            makePreparation(s);
            p.steps.append(s);
        }

        const QJsonArray steps = root_.value(QStringLiteral("steps")).toArray();
        for (const QJsonValue& v : steps)
        {
            QJsonObject s = v.toObject();
            if (isPreparation(s)) makePreparation(s);
            // "tab" and "restart": an action if there is a mapping, otherwise only shown.
            // In a list "actions" are the actions of the step; in the test log those are
            // "step_actions", and "actions" the triggered ones.
            QJsonArray actions = readActions(pick(s, "actions", "aktionen"));
            s.remove(QStringLiteral("actions"));
            s.remove(QLatin1String("aktionen"));
            const QString tab = s.value(QStringLiteral("tab")).toString();
            if (!tab.isEmpty())
            {
                const QJsonObject a = makeAction("tab", QStringLiteral("Tab »%1« nach vorn holen").arg(tab),
                                            [&tab](const QString&) { return QJsonValue(tab); });
                if (!a.isEmpty()) actions.prepend(a);
            }
            if (s.value(QStringLiteral("restart")).toBool())
            {
                const QJsonObject a = makeAction("restart", QStringLiteral("Anwendung neu starten"),
                                            [](const QString&) { return QJsonValue(); });
                if (!a.isEmpty()) actions.append(a);
            }
            if (!actions.isEmpty()) s.insert(QStringLiteral("step_actions"), actions);
            if (!s.contains(QStringLiteral("result")))
                s.insert(QStringLiteral("result"), QStringLiteral("open"));
            if (!s.contains(QStringLiteral("remark")))
                s.insert(QStringLiteral("remark"), QString());
            if (!s.contains(QStringLiteral("screenshots")))
                s.insert(QStringLiteral("screenshots"), QJsonArray());
            p.steps.append(s);
        }
        makeIdsUnique(p.steps);
        checkReferences(p);
        return p;
    }

    Protocol load(const QString& path, QString* error)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            if (error) *error = QStringLiteral("Datei nicht lesbar: %1").arg(path);
            return {};
        }
        const QByteArray raw = f.readAll();
        Protocol p;
        if (path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive))
        {
            QJsonParseError pe;
            const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
            if (pe.error != QJsonParseError::NoError)
            {
                if (error) *error = QStringLiteral("%1: %2").arg(path, pe.errorString());
                return {};
            }
            p = fromJsonObject(doc.object(), path);
        }
        else
        {
            p = fromMarkdown(QString::fromUtf8(raw), path);
        }
        if (p.steps.isEmpty() && error)
            *error = QStringLiteral("Keine Schritte in %1 gefunden.").arg(path);
        return p;
    }

    void adoptRun(Protocol& protocol, const QJsonObject& written)
    {
        const QJsonObject log = englishLog(written);
        QHash<QString, QJsonObject> old;
        const QJsonArray steps = log.value(QStringLiteral("steps")).toArray();
        for (const QJsonValue& v : steps)
        {
            const QJsonObject s = v.toObject();
            old.insert(s.value(QStringLiteral("id")).toString(), s);
        }
        // The build belongs to the verdict (§6.4): a verdict without a stamp of its own — from a run
        // before v0.4.0 or by an older tester — gets the one the run named so far.
        const QJsonObject runBuild = log.value(QStringLiteral("build")).toObject();
        const bool hasRunBuild = !runBuild.value(QStringLiteral("exe")).toString().isEmpty()
                                 || !runBuild.value(QStringLiteral("exe_timestamp")).toString().isEmpty();
        auto stampBuild = [&](QJsonObject& s) {
            const QString r = s.value(QStringLiteral("result")).toString();
            const bool verdict = r == QLatin1String("pass") || r == QLatin1String("pass_remark")
                                || r == QLatin1String("fail") || r == QLatin1String("skip");
            if (verdict && hasRunBuild && !s.contains(QStringLiteral("build")))
                s.insert(QStringLiteral("build"), runBuild);
        };
        QSet<QString> inList;
        for (int n = 0; n < protocol.steps.size(); ++n)
        {
            QJsonObject s = protocol.steps.at(n).toObject();
            inList.insert(s.value(QStringLiteral("id")).toString());
            const auto it = old.constFind(s.value(QStringLiteral("id")).toString());
            if (it == old.constEnd()) continue;
            // history: the archive of findings (§6.8) — carried along so that old runs stay complete.
            for (const char* field : { "result", "remark", "screenshots", "rated", "rated_at", "actions", "history", "build" })
                if (it->contains(QLatin1String(field)))
                    s.insert(QLatin1String(field), it->value(QLatin1String(field)));
            if (isPreparation(s)) s.insert(QStringLiteral("result"), QStringLiteral("prep"));
            else stampBuild(s);
            protocol.steps.replace(n, s);
        }
        // Orphaned verdicts: the step is no longer in the list, its finding stays.
        for (const QJsonValue& v : steps)
        {
            QJsonObject s = v.toObject();
            if (inList.contains(s.value(QStringLiteral("id")).toString())) continue;
            const QString r = s.value(QStringLiteral("result")).toString();
            const bool verdict = !r.isEmpty() && r != QLatin1String("open") && r != QLatin1String("prep");
            const bool evidence = !s.value(QStringLiteral("remark")).toString().trimmed().isEmpty()
                               || !s.value(QStringLiteral("screenshots")).toArray().isEmpty()
                               || !s.value(QStringLiteral("history")).toArray().isEmpty();
            if (!verdict && !evidence) continue;
            if (r.isEmpty() || r == QLatin1String("prep")) s.insert(QStringLiteral("result"), QStringLiteral("open"));
            stampBuild(s);
            s.remove(QStringLiteral("step_actions"));
            s.remove(QStringLiteral("kind"));
            s.insert(QStringLiteral("orphaned"), true);
            s.insert(QStringLiteral("section"), QStringLiteral("Nicht mehr in der Liste"));
            protocol.steps.append(s);
        }
        protocol.states = log.value(QStringLiteral("states")).toObject();
        protocol.teardownLog = log.value(QStringLiteral("teardown_actions")).toArray();
        protocol.control = log.value(QStringLiteral("control")).toObject();
        protocol.build = log.value(QStringLiteral("build")).toObject();
        const QJsonValue active = log.value(QStringLiteral("test_db")).toObject().value(QStringLiteral("active"));
        if (!active.isUndefined() && !protocol.testDb.isEmpty())
            protocol.testDb.insert(QStringLiteral("active"), active);
    }

    Counts countSteps(const QJsonArray& steps)
    {
        Counts z;
        for (const QJsonValue& v : steps)
        {
            if (isPreparation(v.toObject())) continue;   // without a verdict, does not count
            if (isOrphaned(v.toObject())) continue;       // no longer in the list, does not count
            const QString r = v.toObject().value(QStringLiteral("result")).toString();
            if (r == QLatin1String("pass")) ++z.pass;
            else if (r == QLatin1String("pass_remark")) ++z.passRemark;
            else if (r == QLatin1String("fail")) ++z.fail;
            else if (r == QLatin1String("skip")) ++z.skip;
            else ++z.open;
        }
        return z;
    }

    QString symbol(const QString& result)
    {
        if (result == QLatin1String("pass"))        return QStringLiteral("✓");
        if (result == QLatin1String("pass_remark")) return QStringLiteral("✓⚠");
        if (result == QLatin1String("fail"))        return QStringLiteral("✗");
        if (result == QLatin1String("skip"))        return QStringLiteral("↷");
        if (result == QLatin1String("prep"))        return QStringLiteral("▷");
        return QStringLiteral("○");
    }

    namespace
    {
        // An entry for history[]: the state of `from`, with the given images.
        void fileAway(QJsonObject& stepAt, const QJsonObject& from, const QJsonArray& images)
        {
            QJsonObject entry{
                { QStringLiteral("archived"), QDateTime::currentDateTime().toString(Qt::ISODate) },
                { QStringLiteral("result"), from.value(QStringLiteral("result")).toString() },
                { QStringLiteral("remark"), from.value(QStringLiteral("remark")).toString() },
                { QStringLiteral("screenshots"), images } };
            // Beyond the original format: when and against which build the verdict was given.
            for (const char* field : { "rated", "rated_at", "build" })
                if (from.contains(QLatin1String(field)))
                    entry.insert(QLatin1String(field), from.value(QLatin1String(field)));
            QJsonArray archive = stepAt.value(QStringLiteral("history")).toArray();
            archive.append(entry);
            stepAt.insert(QStringLiteral("history"), archive);
        }
    }

    bool archiveFinding(QJsonObject& stepAt)
    {
        const QJsonArray images = stepAt.value(QStringLiteral("screenshots")).toArray();
        if (stepAt.value(QStringLiteral("remark")).toString().trimmed().isEmpty() && images.isEmpty()) return false;
        fileAway(stepAt, stepAt, images);
        stepAt.insert(QStringLiteral("remark"), QString());
        stepAt.insert(QStringLiteral("screenshots"), QJsonArray());
        return true;
    }

    void archiveVerdict(QJsonObject& stepAt, const QJsonObject& before)
    {
        fileAway(stepAt, before, {});
    }

    int nextImageNumber(const QJsonObject& stepAt)
    {
        int highest = 0;
        auto scan = [&highest](const QJsonArray& images) {
            for (const QJsonValue& b : images)
            {
                const QString stem = QFileInfo(b.toString()).completeBaseName();
                bool isNumber = false;
                const int n = stem.mid(stem.lastIndexOf(QLatin1Char('_')) + 1).toInt(&isNumber);
                if (isNumber && n > highest) highest = n;
            }
        };
        scan(stepAt.value(QStringLiteral("screenshots")).toArray());
        const QJsonArray archive = stepAt.value(QStringLiteral("history")).toArray();
        for (const QJsonValue& h : archive)
            scan(h.toObject().value(QStringLiteral("screenshots")).toArray());
        return highest + 1;
    }

    QJsonObject toLog(const Protocol& protocol, const QString& started)
    {
        const Counts z = countSteps(protocol.steps);
        QJsonObject build;
        build.insert(QStringLiteral("exe"), protocol.build.value(QStringLiteral("exe")).toString());
        build.insert(QStringLiteral("exe_timestamp"),
                     protocol.build.value(QStringLiteral("exe_timestamp")).toString());
        QJsonObject summary;
        summary.insert(QStringLiteral("pass"), z.pass);
        summary.insert(QStringLiteral("pass_remark"), z.passRemark);
        summary.insert(QStringLiteral("fail"), z.fail);
        summary.insert(QStringLiteral("skip"), z.skip);
        summary.insert(QStringLiteral("open"), z.open);

        QJsonObject log;
        log.insert(QStringLiteral("protocol"), protocol.title);
        log.insert(QStringLiteral("protocol_file"), protocol.path);
        log.insert(QStringLiteral("build"), build);
        log.insert(QStringLiteral("started"), started);
        log.insert(QStringLiteral("finished"),
                   z.open == 0 ? QDateTime::currentDateTime().toString(Qt::ISODate) : QString());
        log.insert(QStringLiteral("steps"), protocol.steps);
        log.insert(QStringLiteral("summary"), summary);
        if (!protocol.setup.isEmpty()) log.insert(QStringLiteral("setup"), protocol.setup);
        if (!protocol.testDb.isEmpty()) log.insert(QStringLiteral("test_db"), protocol.testDb);
        if (!protocol.teardownLog.isEmpty())
            log.insert(QStringLiteral("teardown_actions"), protocol.teardownLog);
        if (!protocol.control.isEmpty()) log.insert(QStringLiteral("control"), protocol.control);
        if (!protocol.states.isEmpty()) log.insert(QStringLiteral("states"), protocol.states);
        return log;
    }

    QString toReport(const Protocol& protocol, const QString& started,
                      const QString& exeTime)
    {
        const Counts z = countSteps(protocol.steps);
        QString r;
        r += QStringLiteral("# Sichttest-Report — %1\n\n").arg(protocol.title);
        r += QStringLiteral("- Protokoll: `%1`\n").arg(protocol.path);
        r += QStringLiteral("- Lauf seit: %1 · Stand: %2\n")
                 .arg(started, QDateTime::currentDateTime().toString(Qt::ISODate));
        if (!protocol.exe.isEmpty())
            r += QStringLiteral("- Exe: `%1` (%2)\n")
                     .arg(protocol.exe, exeTime.isEmpty() ? QStringLiteral("nicht gefunden") : exeTime);
        r += QStringLiteral("- Ergebnis: ✓ %1 · ✓⚠ %2 · ✗ %3 · ↷ %4 · ○ %5\n")
                 .arg(z.pass).arg(z.passRemark).arg(z.fail).arg(z.skip).arg(z.open);

        // In detail: fail and pass with a remark, with remark and images.
        auto block = [&](const QString& result, const QString& header) {
            bool first = true;
            for (const QJsonValue& v : protocol.steps)
            {
                const QJsonObject s = v.toObject();
                if (s.value(QStringLiteral("result")).toString() != result) continue;
                if (first) { r += QStringLiteral("\n## %1\n").arg(header); first = false; }
                r += QStringLiteral("\n### %1 %2\n\n")
                         .arg(s.value(QStringLiteral("id")).toString(),
                              s.value(QStringLiteral("title")).toString());
                const QString section = s.value(QStringLiteral("section")).toString();
                if (!section.isEmpty()) r += QStringLiteral("*%1*\n\n").arg(section);
                const QString remark = s.value(QStringLiteral("remark")).toString().trimmed();
                r += (remark.isEmpty() ? QStringLiteral("(keine Bemerkung)") : remark)
                     + QStringLiteral("\n");
                const QJsonArray images = s.value(QStringLiteral("screenshots")).toArray();
                for (const QJsonValue& b : images)
                    r += QStringLiteral("\n![%1](%1)\n").arg(b.toString());
            }
        };
        block(QStringLiteral("fail"), QStringLiteral("✗ Fail"));
        block(QStringLiteral("pass_remark"), QStringLiteral("✓⚠ Pass mit Befund"));

        // In brief: the rest as a list; a remark stands behind it.
        auto list = [&](const QString& result, const QString& header) {
            bool first = true;
            for (const QJsonValue& v : protocol.steps)
            {
                const QJsonObject s = v.toObject();
                if (s.value(QStringLiteral("result")).toString() != result) continue;
                if (first) { r += QStringLiteral("\n## %1\n\n").arg(header); first = false; }
                r += QStringLiteral("- ") + line(s);
                const QString remark = s.value(QStringLiteral("remark")).toString().trimmed();
                if (!remark.isEmpty())
                    r += QStringLiteral(" — ") + QString(remark).replace(QLatin1Char('\n'), QLatin1Char(' '));
                const QJsonArray images = s.value(QStringLiteral("screenshots")).toArray();
                for (const QJsonValue& b : images)
                    r += QStringLiteral(" · `%1`").arg(b.toString());
                r += QLatin1Char('\n');
            }
        };
        list(QStringLiteral("skip"), QStringLiteral("↷ Übersprungen"));
        list(QStringLiteral("open"), QStringLiteral("○ Offen"));
        list(QStringLiteral("pass"), QStringLiteral("✓ Pass"));

        // Archive of findings (§6.8): earlier findings per step, the newest first.
        bool first = true;
        for (const QJsonValue& v : protocol.steps)
        {
            const QJsonObject s = v.toObject();
            const QJsonArray archive = s.value(QStringLiteral("history")).toArray();
            if (archive.isEmpty()) continue;
            if (first) { r += QStringLiteral("\n## 🗄 Historie (archivierte Befunde)\n"); first = false; }
            r += QStringLiteral("\n### %1 %2 (jetzt: %3)\n")
                     .arg(s.value(QStringLiteral("id")).toString(), s.value(QStringLiteral("title")).toString(),
                          symbol(s.value(QStringLiteral("result")).toString()));
            for (int n = int(archive.size()) - 1; n >= 0; --n)
            {
                const QJsonObject h = archive.at(n).toObject();
                r += QStringLiteral("\n**%1** [%2]\n\n")
                         .arg(h.value(QStringLiteral("archived")).toString().left(16).replace(QLatin1Char('T'), QLatin1Char(' ')),
                              symbol(h.value(QStringLiteral("result")).toString()));
                const QString remark = h.value(QStringLiteral("remark")).toString().trimmed();
                r += (remark.isEmpty() ? QStringLiteral("(keine Bemerkung)") : remark) + QStringLiteral("\n");
                const QJsonArray images = h.value(QStringLiteral("screenshots")).toArray();
                for (const QJsonValue& b : images)
                    r += QStringLiteral("\n![%1](%1)\n").arg(b.toString());
            }
        }
        return r;
    }

    QString logFolder(const QString& protocolPath)
    {
        const QString storage = storageOf(project(), protocolPath);
        if (!storage.isEmpty()) return storage;
        return QFileInfo(protocolPath).absolutePath() + QStringLiteral("/sichttest-logs");
    }

    QString logStem(const QString& protocolPath)
    {
        QString name = QFileInfo(protocolPath).fileName();
        for (const char* suffix : { ".testprotocol.json", ".testprotokoll.json", ".json", ".md" })
            if (name.endsWith(QLatin1String(suffix), Qt::CaseInsensitive))
            {
                name.chop(int(qstrlen(suffix)));
                break;
            }
        return name;
    }

    QString newestRun(const QString& protocolPath)
    {
        const QDir folder(logFolder(protocolPath));
        const QStringList logs = folder.entryList(
            { logStem(protocolPath) + QStringLiteral("_*.testlog.json") },
            QDir::Files, QDir::Name | QDir::Reversed);
        return logs.isEmpty() ? QString() : folder.filePath(logs.first());
    }

    bool isFinished(const QJsonObject& log)
    {
        return log.value(QStringLiteral("summary")).toObject().value(QStringLiteral("open")).toInt() == 0;
    }

    QStringList findProtocols(const QString& folder, const QString& pattern)
    {
        QStringList found;
        const QDir d(folder);
        const QStringList names = d.entryList(
            pattern.isEmpty() ? QStringList{ QStringLiteral("*.testprotocol.json"),
                                             QStringLiteral("*.testprotokoll.json"), QStringLiteral("*.md") }
                             : QStringList{ pattern },
            QDir::Files, QDir::Name | QDir::Reversed);
        for (const QString& name : names)
        {
            const QString path = d.filePath(name);
            if (!load(path).steps.isEmpty()) found.append(path);
        }
        return found;
    }
}
