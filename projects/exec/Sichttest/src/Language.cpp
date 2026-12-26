#include "Language.hpp"

#include <QSettings>
#include <QTranslator>

#include <memory>
#include <vector>

namespace sichttest::language
{
    namespace
    {
        const QString kSettingKey = QStringLiteral("language");
        const QString kSource = QStringLiteral("en");   // the texts in the source, needs no file

        struct State
        {
            QString code = kSource;
            std::vector<std::unique_ptr<QTranslator>> translators;
        };

        State& state()
        {
            static State s;
            return s;
        }

        void unload()
        {
            for (const auto& t : state().translators) QCoreApplication::removeTranslator(t.get());
            state().translators.clear();
            state().code = kSource;
        }
    }

    QList<Choice> choices()
    {
        return { { QStringLiteral("de"), QStringLiteral("Deutsch") }, { kSource, QStringLiteral("English") } };
    }

    QString stored()
    {
        const QString code = QSettings().value(kSettingKey).toString();
        const QList<Choice> all = choices();
        for (const Choice& c : all)
            if (c.code == code) return code;
        return all.first().code;
    }

    void store(const QString& code) { QSettings().setValue(kSettingKey, code); }

    bool load(const QString& code)
    {
        unload();
        if (code == kSource) return true;

        // Qt first (buttons such as Yes and No): the translator installed last is asked first.
        std::vector<std::unique_ptr<QTranslator>> translators;
        for (const QString& name : { QStringLiteral("qtbase"), QStringLiteral("sichttest") })
        {
            const QString file = QStringLiteral(":/i18n/%1_%2.qm").arg(name, code);
            auto t = std::make_unique<QTranslator>();
            if (!t->load(file))
            {
                qWarning("language: %s is missing in the program, the texts stay English", qUtf8Printable(file));
                return false;
            }
            translators.push_back(std::move(t));
        }
        for (const auto& t : translators) QCoreApplication::installTranslator(t.get());
        state().translators = std::move(translators);
        state().code = code;
        return true;
    }

    QString current() { return state().code; }
}
