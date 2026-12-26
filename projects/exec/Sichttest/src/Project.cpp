#include "Project.hpp"

#include "Protocol.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace sichttest
{
    namespace
    {
        const QString kFolderName = QStringLiteral(".sichttest");
        const QString kFileName = QStringLiteral("sichttest.projekt.json");

        Project& current()
        {
            static Project p;
            return p;
        }
    }

    QString projectRoot(const QString& path)
    {
        QDir d(QFileInfo(path).absolutePath());
        if (d.dirName().compare(kFolderName, Qt::CaseInsensitive) != 0 || !d.cdUp()) return {};
        return d.absolutePath();
    }

    Project loadProject(const QString& path, QString* error)
    {
        const QString root = projectRoot(path);
        if (root.isEmpty())
        {
            if (error)
                *error = QStringLiteral("Die Projektdatei %1 liegt nicht in einem Ordner %2.")
                              .arg(QDir::toNativeSeparators(path), kFolderName);
            return {};
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            if (error) *error = QStringLiteral("Projektdatei nicht lesbar: %1").arg(path);
            return {};
        }
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject())
        {
            if (error) *error = QStringLiteral("%1: %2").arg(path, pe.errorString());
            return {};
        }
        const QJsonObject o = doc.object();
        const QFileInfo fi(path);
        const QDir d(root);   // paths count from the root (§7)
        auto absolute = [&d](const QString& p) { return QDir::cleanPath(d.absoluteFilePath(p)); };

        // Unknown keys are ignored (§7).
        Project p;
        p.path = fi.absoluteFilePath();
        p.root = d.absolutePath();
        p.schema = o.value(QStringLiteral("schema")).toInt(1);
        p.application = o.value(QStringLiteral("anwendung")).toString();
        const QJsonObject start = o.value(QStringLiteral("start")).toObject();
        if (!start.value(QStringLiteral("exe")).toString().isEmpty())
            p.startExe = absolute(start.value(QStringLiteral("exe")).toString());
        const QJsonArray arguments = start.value(QStringLiteral("argumente")).toArray();
        for (const QJsonValue& a : arguments) p.startArguments.append(a.toString());
        const QJsonArray lists = o.value(QStringLiteral("listen")).toArray();
        for (const QJsonValue& v : lists)
        {
            const QJsonObject l = v.toObject();
            const QString place = l.value(QStringLiteral("ordner")).toString();
            if (place.isEmpty()) continue;
            Project::List list;
            list.path = absolute(place);
            if (!l.value(QStringLiteral("ablage")).toString().isEmpty())
                list.storage = absolute(l.value(QStringLiteral("ablage")).toString());
            list.pattern = l.value(QStringLiteral("muster")).toString();
            p.lists.append(list);
        }
        // Without "listen": the root, storage sichttest-logs.
        if (p.lists.isEmpty()) p.lists.append({ p.root, QString(), QString() });
        p.weighting = o.value(QStringLiteral("gewichtung")).toObject();
        p.weightingNamed = o.contains(QStringLiteral("gewichtung"));
        p.mapping = o.value(QStringLiteral("abbildung")).toObject();
        return p;
    }

    QString findProjectFile(const QString& folder)
    {
        if (folder.isEmpty()) return {};
        const QString file = kFolderName + QLatin1Char('/') + kFileName;
        QDir d(folder);
        for (int n = 0; n < 16; ++n)
        {
            if (d.exists(file)) return d.absoluteFilePath(file);
            if (!d.cdUp()) break;
        }
        return {};
    }

    const Project& project()
    {
        return current();
    }

    void setProject(const Project& project)
    {
        current() = project;
    }

    QStringList protocolsOfProject(const Project& project)
    {
        QStringList found;
        for (const Project::List& l : project.lists)
        {
            const QFileInfo fi(l.path);
            QStringList paths;
            if (fi.isDir()) paths = findProtocols(l.path, l.pattern);
            else if (fi.isFile() && !load(l.path).steps.isEmpty()) paths.append(l.path);
            for (const QString& p : std::as_const(paths))
                if (!found.contains(p)) found.append(p);
        }
        return found;
    }

    QString storageOf(const Project& project, const QString& protocolPath)
    {
        if (!project.valid()) return {};
        const QFileInfo fi(protocolPath);
        for (const Project::List& l : project.lists)
            if (QFileInfo(l.path) == fi || QFileInfo(l.path) == QFileInfo(fi.absolutePath())) return l.storage;
        return {};
    }

    bool mapping(const Project& project, const QString& field, QString& action, QStringList& keys,
                   QString* condition)
    {
        QStringList parts = project.mapping.value(field).toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.isEmpty()) return false;
        action = parts.takeFirst();
        keys.clear();
        for (const QString& t : std::as_const(parts))
        {
            if (!t.contains(QLatin1Char('='))) keys.append(t);
            else if (condition && t.startsWith(QLatin1String("wenn="))) *condition = t.mid(5);
        }
        return true;
    }
}
