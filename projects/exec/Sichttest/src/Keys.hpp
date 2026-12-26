// Sichttest — the two forms of project file, lists and test log (docs/Specification.md §6, §7).
//
// The files are written in English (project file: schema 2). The German form of the first
// version is still read, key by key; if a file has both, the English key counts. Protocol P 1 is
// German; the tester turns its words into the English ones where they arrive (AppControl).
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

    // Status of an action as test log and tester name it. `ok` and a status nobody knows stay.
    inline QString englishStatus(const QString& status)
    {
        struct Name { const char* german; const char* english; };
        static constexpr Name names[] = {
            { "fehler", "error" }, { "unbekannt", "unknown" }, { "ungueltig", "invalid" },
            { "frist", "timeout" }, { "getrennt", "disconnected" }, { "ausgelassen", "skipped" },
            { "abgebrochen", "cancelled" } };
        for (const Name& n : names)
            if (status == QLatin1String(n.german)) return QLatin1String(n.english);
        return status;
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
