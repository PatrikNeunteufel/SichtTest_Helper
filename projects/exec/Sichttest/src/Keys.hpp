// Sichttest — the two forms of project file and lists (docs/Specification.md §6, §7).
//
// The files are written in English (project file: schema 2). The German form of the first
// version is still read, key by key; if a file has both, the English key counts.
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QLatin1String>

namespace sichttest
{
    inline QJsonValue pick(const QJsonObject& o, const char* english, const char* german)
    {
        const QJsonValue v = o.value(QLatin1String(english));
        return v.isUndefined() ? o.value(QLatin1String(german)) : v;
    }

    // The predefined key of the mapping: the tester fills it with whether the run is resumed (§7).
    inline bool isResumedKey(const QString& key)
    {
        return key == QLatin1String("resumed") || key == QLatin1String("fortgesetzt");
    }

    // The same as a value in the arguments of any action (§6.2).
    inline bool isResumedPlaceholder(const QString& value)
    {
        return value == QLatin1String("{resumed}") || value == QLatin1String("{fortgesetzt}");
    }
}
