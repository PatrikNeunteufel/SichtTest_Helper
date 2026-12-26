// Sichttest — the language of the window (docs/Specification.md §6.9).
//
// English is the language of the source; the other languages are translations
// (projects/exec/Sichttest/translations/*.ts) that lie in the program as resources.
// Chosen in the window, effective at the next start. Report and free texts of the
// test log follow the language, keys and status never do.
#pragma once

#include <QCoreApplication>
#include <QList>
#include <QString>

namespace sichttest
{
    // The texts outside the window class; all texts of the tester share one context.
    class Texts
    {
        Q_DECLARE_TR_FUNCTIONS(Sichttest)
    };

    namespace language
    {
        struct Choice
        {
            QString code;   // value of the setting `language`
            QString name;   // in its own language
        };

        // What the window offers; the first one is the default.
        QList<Choice> choices();

        // The setting; the default if it is missing or unknown.
        QString stored();
        void store(const QString& code);

        // Load the translations of a language, replacing the ones loaded before. false: they are
        // missing in the program — the texts stay English then.
        bool load(const QString& code);

        // The language the texts have now.
        QString current();
    }
}
