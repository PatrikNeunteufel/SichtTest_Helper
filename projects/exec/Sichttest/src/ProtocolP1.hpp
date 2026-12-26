// ProtocolP1 — protocol P 1 (DLL up to v0.4.0) has German names, otherwise it is P 2
// (docs/Specification.md §4). The tester works with the names of P 2 and turns messages of a
// P 1 connection around where they arrive and where they leave (AppControl).
#pragma once

#include "Keys.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace sichttest::p1
{
    struct Name { const char* german; const char* english; };

    inline constexpr Name kMessages[] = {
        { "hallo", "hello" }, { "willkommen", "welcome" }, { "abgelehnt", "rejected" }, { "aktionen", "actions" },
        { "aufruf", "call" }, { "antwort", "reply" }, { "meldung", "notice" }, { "zustand", "state" },
        { "tschuess", "goodbye" } };
    inline constexpr Name kFields[] = {
        { "nachricht", "message" }, { "anwendung", "application" }, { "produkt", "product" },
        { "projekt_datei", "project_file" }, { "aktionen", "actions" }, { "aktion", "action" },
        { "argumente", "arguments" }, { "basis", "base" }, { "grund", "reason" }, { "steht", "standing" },
        { "beschreibung", "description" }, { "parameter", "parameters" }, { "schalter", "flags" } };
    inline constexpr Name kFlags[] = {
        { "fragt_nach", "asks_first" }, { "nur_erstlauf", "first_run_only" },
        { "wartet_auf_mensch", "waits_for_human" }, { "beendet_anwendung", "ends_application" } };

    template <size_t N>
    QString toEnglish(const Name (&names)[N], const QString& word)
    {
        for (const Name& n : names)
            if (word == QLatin1String(n.german)) return QLatin1String(n.english);
        return word;
    }

    template <size_t N>
    QString toGerman(const Name (&names)[N], const QString& word)
    {
        for (const Name& n : names)
            if (word == QLatin1String(n.english)) return QLatin1String(n.german);
        return word;
    }

    // P 1 names the kind of a message in "nachricht" only; a hello of P 2 carries both.
    inline bool isP1(const QJsonObject& message)
    {
        return !message.contains(QLatin1String("message")) && message.contains(QLatin1String("nachricht"));
    }

    inline QJsonObject toP2(const QJsonObject& message)
    {
        auto fields = [](const QJsonObject& o) {
            QJsonObject out;
            for (auto it = o.begin(); it != o.end(); ++it) out.insert(toEnglish(kFields, it.key()), it.value());
            return out;
        };
        QJsonObject out = fields(message);
        const QString kind = QStringLiteral("message");
        out.insert(kind, toEnglish(kMessages, out.value(kind).toString()));
        if (out.contains(QLatin1String("status")))
            out.insert(QStringLiteral("status"), englishStatus(out.value(QLatin1String("status")).toString()));
        if (out.contains(QLatin1String("actions")))
        {
            QJsonArray actions;
            const QJsonArray given = out.value(QLatin1String("actions")).toArray();
            for (const QJsonValue& v : given)
            {
                QJsonObject a = fields(v.toObject());
                QJsonArray flags;
                const QJsonArray words = a.value(QLatin1String("flags")).toArray();
                for (const QJsonValue& w : words) flags.append(toEnglish(kFlags, w.toString()));
                a.insert(QStringLiteral("flags"), flags);
                actions.append(a);
            }
            out.insert(QStringLiteral("actions"), actions);
        }
        return out;
    }

    // Messages of the tester. Only the outer names: the arguments of a call belong to the application.
    inline QJsonObject fromP2(const QJsonObject& message)
    {
        QJsonObject out;
        for (auto it = message.begin(); it != message.end(); ++it)
            out.insert(toGerman(kFields, it.key()),
                       it.key() == QLatin1String("message") ? QJsonValue(toGerman(kMessages, it.value().toString()))
                                                            : QJsonValue(it.value()));
        return out;
    }
}
