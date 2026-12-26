// Sichttest — stand-alone window for ticking off a list of visual tests.
//
// Step by step pass / pass with remark / fail / skip, plus a remark and
// screenshots from the clipboard. The window runs next to the program under
// test and can trigger actions in it through the DLL.
//
// Usage:   Sichttest [file|folder]
//          Sichttest --check <file>                   (steps to standard output)
//          Sichttest --snapshot <png> [file|folder]   (image of the window)
//          Sichttest --selftest <empty folder>        (exit = failed checks)
//          Sichttest --control [file|folder]          (how the DLL of the application starts it)

#include "Results.hpp"
#include "Indicator.hpp"
#include "Keys.hpp"
#include "Project.hpp"
#include "Protocol.hpp"
#include "AppControl.hpp"

#include <sichttest_control.h>

#include <QAction>
#include <QApplication>
#include <QHash>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <cstdio>

namespace
{
    using namespace sichttest;

    constexpr int kStepRole = Qt::UserRole;

    QString colour(const QString& result)
    {
        if (result == QLatin1String("pass"))        return QStringLiteral("#3fa34d");
        if (result == QLatin1String("pass_remark")) return QStringLiteral("#c9a227");
        if (result == QLatin1String("fail"))        return QStringLiteral("#d64545");
        if (result == QLatin1String("skip"))        return QStringLiteral("#8a8a8a");
        return QString();
    }

    // Resolve the exe named by the protocol: absolute, otherwise searched from the folder
    // of the protocol upward (the lists name the path from the repository root).
    QString findExeFile(const QString& spec, const QString& protocolPath)
    {
        if (spec.isEmpty()) return {};
        const QString clean = QDir::fromNativeSeparators(spec);
        if (QFileInfo(clean).isAbsolute())
            return QFileInfo::exists(clean) ? clean : QString();
        QDir d(QFileInfo(protocolPath).absolutePath());
        for (int n = 0; n < 8; ++n)
        {
            if (d.exists(clean)) return d.absoluteFilePath(clean);
            if (!d.cdUp()) break;
        }
        return {};
    }

    QString findHandoverFolder()
    {
        for (const QString& start : { QDir::currentPath(), QCoreApplication::applicationDirPath() })
        {
            QDir d(start);
            for (int n = 0; n < 10; ++n)
            {
                if (d.exists(QStringLiteral(".claude/handover")))
                    return d.absoluteFilePath(QStringLiteral(".claude/handover"));
                if (!d.cdUp()) break;
            }
        }
        return {};
    }

    // The folder the window shows for a named project file: its root. If it is not in
    // `.sichttest`, its own folder — it is not loaded then.
    QString folderOfProjectFile(const QString& file)
    {
        const QString root = projectRoot(file);
        return root.isEmpty() ? QFileInfo(file).absolutePath() : root;
    }

    // Settings up to v0.4.0 had German names. Taken over where the new one is missing; the old ones stay,
    // because an older tester of another repository uses the same place.
    void adoptOldSettings(QSettings& settings)
    {
        struct Name { const char* german; const char* english; };
        static constexpr Name names[] = { { "ordner", "folder" }, { "protokoll", "protocol" }, { "geometrie", "geometry" },
                                          { "teiler", "splitter" }, { "vorn", "on_top" } };
        for (const Name& n : names)
            if (!settings.contains(QLatin1String(n.english)) && settings.contains(QLatin1String(n.german)))
                settings.setValue(QLatin1String(n.english), settings.value(QLatin1String(n.german)));
    }

    class TesterWindow : public QWidget
    {
    public:
        TesterWindow()
        {
            setWindowTitle(QStringLiteral("Sichttest"));
            setAcceptDrops(true);
            resize(1040, 680);
            buildUi();
        }

        void launch(const QString& target, bool startedByApplication = false)
        {
            m_startedByApplication = startedByApplication;
            QSettings settings;
            QString folder;
            QString file;
            if (!target.isEmpty())
            {
                const QFileInfo fi(target);
                if (fi.isDir()) folder = fi.absoluteFilePath();
                else if (fi.fileName().endsWith(QLatin1String(".project.json"), Qt::CaseInsensitive)
                         || fi.fileName().endsWith(QLatin1String(".projekt.json"), Qt::CaseInsensitive))
                {
                    // Sichttest <project file>: its lists (specification §7).
                    m_projectNamed = fi.absoluteFilePath();
                    folder = folderOfProjectFile(m_projectNamed);
                }
                else { file = fi.absoluteFilePath(); folder = fi.absolutePath(); }
            }
            else
            {
                folder = settings.value(QStringLiteral("folder")).toString();
                file = settings.value(QStringLiteral("protocol")).toString();
                if (folder.isEmpty() || !QFileInfo::exists(folder))
                {
                    folder = findHandoverFolder();
                    file.clear();
                }
            }
            setFolder(folder, file);

            // The tester always listens (specification §4); the self-test does not call launch()
            // and takes a channel of its own.
            m_control.startListening(ChannelServer::channelName());
        }

        // Self-test: create a small list in the folder, rate it through the buttons and
        // check what is in the log and the report. Returns the number of failed checks.
        int selfTest(const QString& folder)
        {
            QTextStream out(stdout);
            out.setEncoding(QStringConverter::Utf8);
            int error = 0;
            auto check = [&](bool good, const QString& what) {
                out << (good ? "ok   " : "FAIL ") << what << "\n";
                if (!good) ++error;
            };
            auto click = [this](const QString& text) {
                const auto buttons = findChildren<QPushButton*>();
                for (QPushButton* k : buttons)
                    if (k->text() == text) { k->click(); return true; }
                return false;
            };

            QDir d(folder);
            d.mkpath(QStringLiteral("."));
            QDir(d.filePath(QStringLiteral("sichttest-logs"))).removeRecursively();
            const QString list = d.filePath(QStringLiteral("Selbsttest.md"));
            {
                QFile f(list);
                if (!f.open(QIODevice::WriteOnly)) { out << "Ordner nicht beschreibbar\n"; return 1; }
                f.write("# Selbsttest\n\n## A. Erster\n\n- [ ] **A1 Eins:** Text eins,\n"
                        "      zweite Zeile.\n- [x] **A2 Zwei:** schon abgehakt.\n\n"
                        "## B. Zweiter\n\n- [ ] **B1 Drei:** Text drei.\n- [ ] ohne Fettdruck. Rest.\n");
            }
            setFolder(d.absolutePath(), list);
            check(m_p.steps.size() == 4, QStringLiteral("vier Schritte gelesen"));
            check(m_idx == 0, QStringLiteral("erster offener Schritt gezeigt"));
            check(stepAt(1).value(QStringLiteral("result")).toString() == QLatin1String("pass"),
                   QStringLiteral("Haken [x] als Pass übernommen"));
            check(stepAt(0).value(QStringLiteral("text")).toString() == QLatin1String("Text eins, zweite Zeile."),
                   QStringLiteral("Fortsetzungszeile gehört zum Punkt"));
            check(!QFileInfo::exists(m_logPath), QStringLiteral("vor der ersten Bewertung liegt kein Log"));

            check(click(QStringLiteral("✓ Pass")), QStringLiteral("Knopf Pass gefunden"));
            check(stepAt(0).value(QStringLiteral("result")).toString() == QLatin1String("pass")
                   && m_idx == 2, QStringLiteral("Pass gesetzt, weiter zum nächsten offenen (B1)"));

            m_remark->setPlainText(QStringLiteral("flackert beim Wechsel"));
            QImage image(40, 30, QImage::Format_RGB32);
            image.fill(Qt::red);
            attachImage(image);
            click(QStringLiteral("✗ Fail"));
            check(stepAt(2).value(QStringLiteral("result")).toString() == QLatin1String("fail")
                   && m_idx == 3, QStringLiteral("Fail mit Bemerkung gesetzt, weiter zu P4"));
            const QString imageName = stepAt(2).value(QStringLiteral("screenshots")).toArray().at(0).toString();
            check(QFileInfo::exists(QDir(logFolder(list)).filePath(imageName)),
                   QStringLiteral("Screenshot liegt als Datei: %1").arg(imageName));

            check(stepAt(3).value(QStringLiteral("id")).toString() == QLatin1String("P4"),
                   QStringLiteral("Punkt ohne Kennung heißt P4"));

            // Resuming: reading the list again continues the same run as long as a step is open.
            const QString run = m_logPath;
            setFolder(d.absolutePath(), list);
            check(m_logPath == run && m_idx == 3
                   && stepAt(2).value(QStringLiteral("remark")).toString() == QLatin1String("flackert beim Wechsel"),
                   QStringLiteral("Neu-Einlesen setzt den Lauf mit offenem Schritt fort, Bemerkung ist da"));
            click(QStringLiteral("↷ Überspringen"));
            check(stepAt(3).value(QStringLiteral("result")).toString() == QLatin1String("skip"),
                   QStringLiteral("Überspringen gesetzt"));

            const QJsonObject log = readJson(m_logPath);
            const QJsonObject summary = log.value(QStringLiteral("summary")).toObject();
            check(summary.value(QStringLiteral("pass")).toInt() == 2
                   && summary.value(QStringLiteral("fail")).toInt() == 1
                   && summary.value(QStringLiteral("skip")).toInt() == 1
                   && summary.value(QStringLiteral("open")).toInt() == 0,
                   QStringLiteral("Summe im Log: 2 Pass, 1 Fail, 1 übersprungen, 0 offen"));
            check(!log.value(QStringLiteral("finished")).toString().isEmpty(),
                   QStringLiteral("Lauf als beendet vermerkt"));
            QFile rf(reportPath());
            const QString report = rf.open(QIODevice::ReadOnly) ? QString::fromUtf8(rf.readAll()) : QString();
            check(report.contains(QStringLiteral("### B1 Drei"))
                   && report.contains(QStringLiteral("flackert beim Wechsel"))
                   && report.contains(imageName),
                   QStringLiteral("Report nennt den Fail mit Bemerkung und Bild"));

            // A finished run is not resumed: a new one begins, the old one stays.
            auto bytes = [](const QString& path) {
                QFile f(path);
                return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            };
            const QByteArray finished = bytes(run);
            setFolder(d.absolutePath(), list);
            check(m_logPath != run && !QFileInfo::exists(m_logPath)
                   && stepAt(2).value(QStringLiteral("result")).toString() == QLatin1String("open")
                   && m_headline->text().contains(QStringLiteral("ist abgeschlossen")),
                   QStringLiteral("nach dem letzten Urteil beginnt beim Neu-Einlesen ein neuer Lauf, die Kopfzeile sagt es"));
            check(!finished.isEmpty() && bytes(run) == finished,
                   QStringLiteral("der abgeschlossene Lauf ist unverändert"));
            QFile original(list);
            check(original.open(QIODevice::ReadOnly) && original.readAll().contains("- [ ] **A1 Eins:**"),
                   QStringLiteral("die Liste selbst ist unverändert"));

            selfTestBuild(d, check, click);
            selfTestResults(d, check, click);
            selfTestArchive(d, check, click);
            selfTestIndicator(d, check, click);
            selfTestLists(d, check);
            selfTestForms(d, check);
            selfTestOldLog(d, check, click);
            selfTestSettings(d, check);
#ifdef Q_OS_WIN
            error += selfTestControl(out);
            selfTestActions(d, check, click);
            selfTestProject(d, check, click);
#endif

            out << (error == 0 ? "Selbsttest bestanden" : "Selbsttest GESCHEITERT") << "\n";
            return error;
        }

    protected:
        void closeEvent(QCloseEvent* e) override
        {
            if (keepRemark()) writeRun();
            // Offer the teardown when a begun run is closed; if it runs, the window closes by
            // itself afterwards. A run has begun with a verdict or when an action of the
            // preparation has run in this session — otherwise what it set up would be left
            // standing.
            if (!m_closesAfter && (hasVerdict() || m_prepared || !statesOfList(1).isEmpty())
                && offerTeardown())
            {
                m_closesAfter = true;
                e->ignore();
                return;
            }
            QSettings().setValue(QStringLiteral("geometry"), saveGeometry());
            QSettings().setValue(QStringLiteral("splitter"), m_splitter->saveState());
            e->accept();
        }

        // Ctrl+V in the remark field attaches an image from the clipboard; text is still
        // pasted by the field itself.
        bool eventFilter(QObject* o, QEvent* e) override
        {
            if (o == m_remark && e->type() == QEvent::KeyPress)
            {
                auto* k = static_cast<QKeyEvent*>(e);
                const QMimeData* md = QGuiApplication::clipboard()->mimeData();
                if (k->matches(QKeySequence::Paste) && md && md->hasImage() && !md->hasText())
                {
                    attachFromClipboard();
                    return true;
                }
            }
            return QWidget::eventFilter(o, e);
        }

        void dragEnterEvent(QDragEnterEvent* e) override
        {
            if (e->mimeData()->hasUrls() && m_idx >= 0) e->acceptProposedAction();
        }

        void dropEvent(QDropEvent* e) override
        {
            const QList<QUrl> urls = e->mimeData()->urls();
            for (const QUrl& u : urls)
            {
                const QImage image(u.toLocalFile());
                if (!image.isNull()) attachImage(image);
            }
        }

    private:
        void buildUi()
        {
            auto* lay = new QVBoxLayout(this);

            auto* header = new QHBoxLayout();
            header->addWidget(new QLabel(QStringLiteral("Liste wählen:"), this));
            m_combo = new QComboBox(this);
            m_combo->setFocusPolicy(Qt::StrongFocus);
            m_combo->setToolTip(QStringLiteral("Alle Listen des Ordners oder Projekts — aufklappen, um eine andere zu öffnen."));
            header->addWidget(m_combo, 1);
            auto* reloadBtn = new QPushButton(QStringLiteral("↻"), this);
            reloadBtn->setFixedWidth(32);
            reloadBtn->setToolTip(QStringLiteral("Ordner und Protokoll neu einlesen — Bewertungen bleiben."));
            header->addWidget(reloadBtn);
            auto* folderBtn = new QPushButton(QStringLiteral("Ordner…"), this);
            header->addWidget(folderBtn);
            auto* newRun = new QPushButton(QStringLiteral("▶ Neuer Lauf"), this);
            newRun->setToolTip(QStringLiteral(
                "Beginnt einen frischen Lauf für dieses Protokoll. Der bisherige Lauf bleibt als Datei liegen."));
            header->addWidget(newRun);
            m_onTop = new QCheckBox(QStringLiteral("Im Vordergrund"), this);
            m_onTop->setToolTip(QStringLiteral("Hält das Fenster über dem Programm, das geprüft wird."));
            header->addWidget(m_onTop);
            lay->addLayout(header);

            m_headline = new QLabel(this);
            m_headline->setWordWrap(true);
            m_headline->setTextInteractionFlags(Qt::TextSelectableByMouse);
            lay->addWidget(m_headline);

            auto* split = new QSplitter(Qt::Horizontal, this);
            lay->addWidget(split, 1);

            auto* leftPane = new QWidget(split);
            auto* leftLayout = new QVBoxLayout(leftPane);
            leftLayout->setContentsMargins(0, 0, 0, 0);
            m_list = new QListWidget(leftPane);
            leftLayout->addWidget(m_list, 1);
            m_openOnly = new QCheckBox(QStringLiteral("Nur offene und Fail zeigen"), leftPane);
            leftLayout->addWidget(m_openOnly);
            // Retest indicator (§6.7): skip open steps that need no retest.
            m_autoSkip = new QPushButton(leftPane);
            m_autoSkip->hide();
            leftLayout->addWidget(m_autoSkip);
            connect(m_autoSkip, &QPushButton::clicked, this, [this]() { skipUncritical(); });

            auto* rightPane = new QWidget(split);
            auto* col = new QVBoxLayout(rightPane);
            col->setContentsMargins(8, 0, 0, 0);

            m_title = new QLabel(rightPane);
            m_title->setWordWrap(true);
            m_title->setStyleSheet(QStringLiteral("font-weight:bold; font-size:14pt;"));
            col->addWidget(m_title);
            m_stateLabel = new QLabel(rightPane);
            m_stateLabel->setTextFormat(Qt::RichText);
            connect(m_stateLabel, &QLabel::linkActivated, this, [this](const QString& target) { followLink(QUrl(target)); });
            col->addWidget(m_stateLabel);
            m_why = new QLabel(rightPane);   // reason given by the retest indicator
            m_why->setWordWrap(true);
            m_why->setStyleSheet(QStringLiteral("color:#8a8a8a;"));
            m_why->hide();
            col->addWidget(m_why);

            // Step text and remark share the height through a splitter; the window remembers
            // its position.
            m_splitter = new QSplitter(Qt::Vertical, rightPane);
            m_splitter->setChildrenCollapsible(false);
            m_text = new QTextBrowser(m_splitter);
            // Links `<key>:<value>` trigger the action that the `mapping` gives to the key.
            m_text->setOpenLinks(false);
            connect(m_text, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) { followLink(url); });

            auto* bottomPane = new QWidget(m_splitter);
            auto* bottomLayout = new QVBoxLayout(bottomPane);
            bottomLayout->setContentsMargins(0, 0, 0, 0);
            bottomLayout->addWidget(new QLabel(
                QStringLiteral("Bemerkung (bei Fail: was war erwartet, was ist passiert?):"), bottomPane));
            m_remark = new QPlainTextEdit(bottomPane);
            m_remark->installEventFilter(this);
            bottomLayout->addWidget(m_remark, 1);
            m_splitter->setStretchFactor(0, 2);
            m_splitter->setStretchFactor(1, 1);
            col->addWidget(m_splitter, 1);

            auto* imageRow = new QHBoxLayout();
            auto* imageBtn = new QPushButton(QStringLiteral("📋 Screenshot anhängen"), rightPane);
            imageBtn->setToolTip(QStringLiteral(
                "Win+Shift+S, Bereich wählen, dann hier klicken (oder Strg+Shift+V, oder Strg+V im "
                "Bemerkungsfeld). Bilddateien lassen sich auch ins Fenster ziehen."));
            imageRow->addWidget(imageBtn);
            m_images = new QListWidget(rightPane);
            m_images->setFlow(QListView::LeftToRight);
            m_images->setFixedHeight(34);
            m_images->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            m_images->setContextMenuPolicy(Qt::ActionsContextMenu);
            auto* deleteKey = new QAction(QStringLiteral("Screenshot löschen"), m_images);
            deleteKey->setShortcut(QKeySequence::Delete);
            deleteKey->setShortcutContext(Qt::WidgetShortcut);
            m_images->addAction(deleteKey);
            imageRow->addWidget(m_images, 1);
            // Archive of findings (§6.8).
            m_archiveBtn = new QPushButton(QStringLiteral("🗄 Archivieren"), rightPane);
            m_archiveBtn->setToolTip(QStringLiteral(
                "Heftet Bemerkung und Screenshots mit Zeitpunkt und Urteil in die Historie dieses Schritts "
                "und leert das Feld für den nächsten Befund. Das Urteil bleibt. Ändert sich die Bemerkung "
                "eines schon bewerteten Schritts, geschieht das von selbst."));
            imageRow->addWidget(m_archiveBtn);
            col->addLayout(imageRow);
            m_history = new QLabel(rightPane);
            m_history->setWordWrap(true);
            m_history->setStyleSheet(QStringLiteral("color:#8a8a8a;"));
            m_history->hide();
            col->addWidget(m_history);
            connect(m_archiveBtn, &QPushButton::clicked, this, [this]() { archiveCurrent(); });

            // Actions of the item (specification §6): never run by themselves, only on the button.
            auto* actionRow = new QHBoxLayout();
            m_establishBtn = new QPushButton(QStringLiteral("▶ Herstellen"), rightPane);
            m_preparationBtn = new QPushButton(QStringLiteral("↺ Vorbereitung"), rightPane);
            m_preparationBtn->setToolTip(QStringLiteral(
                "Wiederholt die Vorbereitung dieses Abschnitts — hast du etwas verstellt, lade die Vorlage einfach neu."));
            m_actionState = new QLabel(rightPane);
            m_actionState->setWordWrap(true);
            m_actionState->setTextFormat(Qt::RichText);
            m_actionState->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            actionRow->addWidget(m_establishBtn);
            actionRow->addWidget(m_preparationBtn);
            actionRow->addWidget(m_actionState, 1);
            col->addLayout(actionRow);
            m_reconnectTimer.setSingleShot(true);

            auto* buttons = new QHBoxLayout();
            auto* backCount = new QPushButton(QStringLiteral("◀ Zurück"), rightPane);
            auto* next = new QPushButton(QStringLiteral("Weiter ▶"), rightPane);
            auto* openBtn = new QPushButton(QStringLiteral("○ Offen"), rightPane);
            openBtn->setToolTip(QStringLiteral("Nimmt die Bewertung zurück."));
            auto* skip = new QPushButton(QStringLiteral("↷ Überspringen"), rightPane);
            auto* fail = new QPushButton(QStringLiteral("✗ Fail"), rightPane);
            auto* passRemark = new QPushButton(QStringLiteral("✓⚠ Pass mit Befund"), rightPane);
            passRemark->setToolTip(QStringLiteral(
                "Der Punkt selbst passt, dabei ist aber etwas aufgefallen — Bemerkung oder Screenshot ist Pflicht."));
            auto* pass = new QPushButton(QStringLiteral("✓ Pass"), rightPane);
            pass->setStyleSheet(QStringLiteral("font-weight:bold;"));
            pass->setToolTip(QStringLiteral("Strg+1"));
            passRemark->setToolTip(passRemark->toolTip() + QStringLiteral(" Strg+2"));
            fail->setToolTip(QStringLiteral("Bemerkung oder Screenshot ist Pflicht. Strg+3"));
            skip->setToolTip(QStringLiteral("Strg+4"));
            buttons->addWidget(backCount);
            buttons->addWidget(next);
            buttons->addStretch();
            // A preparation gets no verdict but »Weiter →« (next).
            m_continuePrep = new QPushButton(QStringLiteral("Weiter →"), rightPane);
            m_continuePrep->setVisible(false);
            buttons->addWidget(m_continuePrep);
            m_verdictBtns = { openBtn, skip, fail, passRemark, pass };
            buttons->addWidget(openBtn);
            buttons->addWidget(skip);
            buttons->addWidget(fail);
            buttons->addWidget(passRemark);
            buttons->addWidget(pass);
            col->addLayout(buttons);

            split->setStretchFactor(0, 2);
            split->setStretchFactor(1, 3);
            split->setSizes({ 420, 620 });

            auto* footer = new QHBoxLayout();
            m_summary = new QLabel(this);
            m_summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            footer->addWidget(m_summary, 1);
            m_exeBtn = new QPushButton(QStringLiteral("▶ Exe starten"), this);
            footer->addWidget(m_exeBtn);
            auto* reportBtn = new QPushButton(QStringLiteral("Report öffnen"), this);
            footer->addWidget(reportBtn);
            auto* pathBtn = new QPushButton(QStringLiteral("Report-Pfad kopieren"), this);
            pathBtn->setToolTip(QStringLiteral("Den Pfad des Reports in die Zwischenablage — zum Einfügen im Chat."));
            footer->addWidget(pathBtn);
            auto* statisticsBtn = new QPushButton(QStringLiteral("Statistik…"), this);
            statisticsBtn->setToolTip(QStringLiteral("Alle Läufe dieser Liste und ihre Problemschritte, aus der Ergebnis-DB der Ablage."));
            footer->addWidget(statisticsBtn);
            connect(statisticsBtn, &QPushButton::clicked, this, [this]() { showStatistics(true); });
            lay->addLayout(footer);

            m_controlLine = new QLabel(this);
            m_controlLine->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            m_controlLine->setStyleSheet(QStringLiteral("color:#8a8a8a;"));
            m_controlLine->setTextInteractionFlags(Qt::TextSelectableByMouse);
            lay->addWidget(m_controlLine);

            // After the orderly end of the application that started the tester (§4): a notice with
            // a button. It does not interrupt — the application may just be restarting.
            m_endNotice = new QWidget(this);
            auto* endRow = new QHBoxLayout(m_endNotice);
            endRow->setContentsMargins(0, 0, 0, 0);
            m_endText = new QLabel(m_endNotice);
            auto* endBtn = new QPushButton(QStringLiteral("Tester beenden"), m_endNotice);
            endRow->addWidget(m_endText, 1);
            endRow->addWidget(endBtn);
            m_endNotice->hide();
            lay->addWidget(m_endNotice);
            connect(endBtn, &QPushButton::clicked, this, &QWidget::close);

            // The application reports a state for which the list has a teardown (§6.2): one line
            // with a button, no dialog — also right after connecting.
            m_standingNotice = new QWidget(this);
            auto* standingRow = new QHBoxLayout(m_standingNotice);
            standingRow->setContentsMargins(0, 0, 0, 0);
            m_standingText = new QLabel(m_standingNotice);
            m_standingText->setWordWrap(true);
            m_standingBtn = new QPushButton(QStringLiteral("Nachbereitung ausführen"), m_standingNotice);
            standingRow->addWidget(m_standingText, 1);
            standingRow->addWidget(m_standingBtn);
            m_standingNotice->hide();
            lay->addWidget(m_standingNotice);
            connect(m_standingBtn, &QPushButton::clicked, this, [this]() {
                m_teardownOffered = false;
                offerTeardown();
            });

            // An older run, opened from the statistics: view only, nothing is written.
            m_viewNotice = new QWidget(this);
            auto* viewRow = new QHBoxLayout(m_viewNotice);
            viewRow->setContentsMargins(0, 0, 0, 0);
            m_viewText = new QLabel(m_viewNotice);
            m_resumeBtn = new QPushButton(QStringLiteral("Diesen Lauf fortsetzen"), m_viewNotice);
            auto* backBtn = new QPushButton(QStringLiteral("Zurück zum aktuellen Lauf"), m_viewNotice);
            viewRow->addWidget(m_viewText, 1);
            viewRow->addWidget(m_resumeBtn);
            viewRow->addWidget(backBtn);
            m_viewNotice->hide();
            lay->addWidget(m_viewNotice);
            connect(m_resumeBtn, &QPushButton::clicked, this, [this]() { resumeRun(); });
            connect(backBtn, &QPushButton::clicked, this, [this]() { openList(m_p.path, false); });
            m_control.onEnd = [this](const QString& application, bool orderly) {
                // An action with ends_application wanted the end: no notice.
                const bool intended = m_endByAction;
                m_endByAction = false;
                if (!orderly || intended || !m_startedByApplication || (m_run.active && m_run.waitsForReconnect)) return;
                m_endText->setText(QStringLiteral("Die Anwendung %1 wurde beendet.").arg(application));
                m_endNotice->show();
            };
            m_control.onChange = [this]() {
                if (!m_control.applications().isEmpty()) m_endNotice->hide();
                noticeApplications();
                keepControl();
                keepBuild();
                keepStates();
                showStanding();
                showControl();
                updateActions();
                continueAfterRestart();
            };
            m_control.onMessage = [this](const QString& application, const QString& text) {
                m_controlLine->setText(QStringLiteral("%1 — %2: %3")
                                              .arg(m_control.stateText(), application, text));
            };
            connect(m_establishBtn, &QPushButton::clicked, this, [this]() {
                if (m_run.active) cancelRun();
                else startActions(m_idx, actionsOf(m_p, m_idx));
            });
            connect(m_preparationBtn, &QPushButton::clicked, this, [this]() {
                const int v = preparationOf(m_p, m_idx);
                startActions(v, actionsOf(m_p, v));
            });
            connect(m_continuePrep, &QPushButton::clicked, this, [this]() { step(+1); });
            connect(&m_reconnectTimer, &QTimer::timeout, this, [this]() {
                if (m_run.active && m_run.waitsForReconnect)
                    finishRun(QStringLiteral("die Anwendung hat sich nach 60 s nicht wieder verbunden"));
            });

            connect(m_combo, &QComboBox::activated, this, [this](int i) {
                openList(m_combo->itemData(i).toString(), false);
            });
            connect(reloadBtn, &QPushButton::clicked, this, [this]() {
                setFolder(m_folder, m_p.path);
            });
            connect(folderBtn, &QPushButton::clicked, this, [this]() {
                const QString o = QFileDialog::getExistingDirectory(
                    this, QStringLiteral("Ordner mit Sichttest-Listen"), m_folder);
                if (!o.isEmpty()) setFolder(o, {});
            });
            connect(newRun, &QPushButton::clicked, this, [this]() {
                if (m_p.path.isEmpty()) return;
                if (QMessageBox::question(this, QStringLiteral("Neuer Lauf"),
                        QStringLiteral("Einen frischen Lauf beginnen? Der bisherige bleibt als Datei liegen."))
                    == QMessageBox::Yes)
                    openList(m_p.path, true);
            });
            connect(m_onTop, &QCheckBox::toggled, this, [this](bool on) {
                setWindowFlag(Qt::WindowStaysOnTopHint, on);
                show();
                QSettings().setValue(QStringLiteral("on_top"), on);
            });
            connect(m_openOnly, &QCheckBox::toggled, this, [this]() { fillList(); });
            connect(m_list, &QListWidget::currentItemChanged, this,
                    [this](QListWidgetItem* fresh, QListWidgetItem*) {
                if (m_filling || !fresh) return;
                const QVariant v = fresh->data(kStepRole);
                if (v.isValid()) showStep(v.toInt());
            });
            connect(imageBtn, &QPushButton::clicked, this, [this]() { attachFromClipboard(); });
            connect(deleteKey, &QAction::triggered, this, [this]() { deleteImage(); });
            connect(m_images, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
                QDesktopServices::openUrl(QUrl::fromLocalFile(
                    QDir(logFolder(m_p.path)).filePath(it->text())));
            });
            connect(backCount, &QPushButton::clicked, this, [this]() { step(-1); });
            connect(next, &QPushButton::clicked, this, [this]() { step(+1); });
            connect(openBtn, &QPushButton::clicked, this, [this]() { rate(QStringLiteral("open")); });
            connect(skip, &QPushButton::clicked, this, [this]() { rate(QStringLiteral("skip")); });
            connect(fail, &QPushButton::clicked, this, [this]() { rate(QStringLiteral("fail")); });
            connect(passRemark, &QPushButton::clicked, this, [this]() { rate(QStringLiteral("pass_remark")); });
            connect(pass, &QPushButton::clicked, this, [this]() { rate(QStringLiteral("pass")); });
            connect(m_exeBtn, &QPushButton::clicked, this, [this]() { startApplication(); });
            m_startTimer.setSingleShot(true);
            connect(&m_startTimer, &QTimer::timeout, this, [this]() {
                if (m_control.application(m_p.application)) return;
                m_actionState->setText(QStringLiteral(
                    "<span style='color:#d64545;'>gestartet, aber nicht verbunden — läuft die Anwendung schon "
                    "ohne <code>--testing</code>?</span>"));
            });
            connect(reportBtn, &QPushButton::clicked, this, [this]() {
                if (keepRemark() || !QFileInfo::exists(reportPath())) writeRun();
                QDesktopServices::openUrl(QUrl::fromLocalFile(reportPath()));
            });
            connect(pathBtn, &QPushButton::clicked, this, [this]() {
                if (keepRemark() || !QFileInfo::exists(reportPath())) writeRun();
                QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(reportPath()));
            });

            auto shortcut = [this](const QString& keySequence, const QString& result) {
                auto* s = new QShortcut(QKeySequence(keySequence), this);
                connect(s, &QShortcut::activated, this, [this, result]() { rate(result); });
            };
            shortcut(QStringLiteral("Ctrl+1"), QStringLiteral("pass"));
            shortcut(QStringLiteral("Ctrl+2"), QStringLiteral("pass_remark"));
            shortcut(QStringLiteral("Ctrl+3"), QStringLiteral("fail"));
            shortcut(QStringLiteral("Ctrl+4"), QStringLiteral("skip"));
            auto* insertAll = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+V")), this);
            connect(insertAll, &QShortcut::activated, this, [this]() { attachFromClipboard(); });

            const QSettings settings;
            restoreGeometry(settings.value(QStringLiteral("geometry")).toByteArray());
            m_splitter->restoreState(settings.value(QStringLiteral("splitter")).toByteArray());
            if (settings.value(QStringLiteral("on_top")).toBool())
            {
                const QSignalBlocker blocker(m_onTop);
                m_onTop->setChecked(true);
                setWindowFlag(Qt::WindowStaysOnTopHint, true);
            }
        }

        void setFolder(const QString& folder, const QString& preselect)
        {
            m_folder = folder;
            m_combo->clear();

            // Project file (specification §7): named explicitly, otherwise searched from the folder upward.
            // With it, its list folders and its storage count; without it the folder as before.
            if (!m_projectNamed.isEmpty() && folderOfProjectFile(m_projectNamed) != folder)
                m_projectNamed.clear();
            const QString projectFile = !m_projectNamed.isEmpty() ? m_projectNamed : findProjectFile(folder);
            QString projectError;
            setProject(projectFile.isEmpty() ? Project() : loadProject(projectFile, &projectError));
            const Project& pr = project();

            // A project file that cannot be loaded is reported, not worked around.
            const QStringList paths = pr.valid() ? protocolsOfProject(pr)
                                    : folder.isEmpty() || !projectError.isEmpty() ? QStringList()
                                    : findProtocols(folder);
            const indicator::Weighting weighting = indicator::load(pr);
            for (const QString& p : paths)
            {
                const Protocol brief = load(p);
                const Counts z = countWithRun(brief);
                // The title in front — people search for what the list tests. The path is in the
                // tooltip of the entry.
                const QString file = QFileInfo(p).fileName();
                m_combo->addItem(QStringLiteral("%1   ·   ○ %2  ✗ %3%4   (%5)")
                                     .arg(brief.title.trimmed().isEmpty() ? file : brief.title.trimmed())
                                     .arg(z.open).arg(z.fail)
                                     .arg(badgesOfList(brief, weighting), file), p);
                m_combo->setItemData(m_combo->count() - 1,
                                     QDir::toNativeSeparators(pr.valid() ? QDir(pr.root).relativeFilePath(p) : p),
                                     Qt::ToolTipRole);
            }
            if (paths.isEmpty())
            {
                m_p = {};
                m_idx = -1;
                fillList();
                m_headline->setText(!projectError.isEmpty() ? projectError
                    : pr.valid()
                    ? QStringLiteral("Die Projektdatei %1 nennt keinen Ordner, in dem Listen liegen.")
                          .arg(QDir::toNativeSeparators(pr.path))
                    : folder.isEmpty()
                    ? QStringLiteral("Kein Ordner gewählt — über »Ordner…« einen Ordner mit Sichttest-Listen öffnen.")
                    : QStringLiteral("In %1 liegt keine Liste mit Punkten der Form »- [ ] **A1 Titel:** Text«.")
                          .arg(QDir::toNativeSeparators(folder)));
                updateActions();
                return;
            }
            QSettings().setValue(QStringLiteral("folder"), folder);
            int i = m_combo->findData(preselect);
            if (i < 0) i = 0;
            m_combo->setCurrentIndex(i);
            openList(m_combo->itemData(i).toString(), false);
        }

        // For the list selection: how many open steps of the list urgently (🔴) need a retest or
        // should get one (🟡) — against the run that opening would show.
        static QString badgesOfList(Protocol p, const indicator::Weighting& weighting)
        {
            if (!weighting.active) return {};
            const QString run = newestRun(p.path);
            if (!run.isEmpty())
            {
                const QJsonObject log = readJson(run);
                if (!isFinished(log)) adoptRun(p, log);
            }
            const QHash<QString, result::LatestResult> latest = result::latestResults(logFolder(p.path));
            int red = 0, yellow = 0;
            for (const QJsonValue& v : std::as_const(p.steps))
            {
                const QJsonObject s = v.toObject();
                if (s.value(QStringLiteral("result")).toString() != QLatin1String("open") || isOrphaned(s)) continue;
                const double u = indicator::rate(s, weighting, latest).u;
                if (u >= indicator::kRed) ++red;
                else if (u >= indicator::kYellow) ++yellow;
            }
            QString t;
            if (red > 0) t += QStringLiteral("  %1🔴").arg(red);
            if (yellow > 0) t += QStringLiteral("  %1🟡").arg(yellow);
            return t;
        }

        static Counts countWithRun(Protocol p)
        {
            const QString run = newestRun(p.path);
            if (!run.isEmpty()) adoptRun(p, readJson(run));
            return countSteps(p.steps);
        }

        static QJsonObject readJson(const QString& path)
        {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            return QJsonDocument::fromJson(f.readAll()).object();
        }

        // viewRun: a certain test log of this list, view only (from the statistics).
        void openList(const QString& path, bool newRun, const QString& viewRun = {})
        {
            if (keepRemark()) writeRun();
            m_viewOnly = !viewRun.isEmpty();
            QString error;
            Protocol p = load(path, &error);
            if (p.steps.isEmpty())
            {
                QMessageBox::warning(this, QStringLiteral("Sichttest"), error);
                return;
            }
            // The newest run is resumed only as long as it has open steps; a finished one stays as
            // it is, and a new one begins.
            const QString newest = m_viewOnly ? viewRun : newRun ? QString() : newestRun(path);
            const QJsonObject log = newest.isEmpty() ? QJsonObject() : readJson(newest);
            const bool previousFinished = !m_viewOnly && !newest.isEmpty() && isFinished(log);
            const QString run = previousFinished ? QString() : newest;
            if (!run.isEmpty())
            {
                adoptRun(p, log);
                m_logPath = run;
                m_started = log.value(QStringLiteral("started")).toString();
            }
            else
            {
                // The name carries the second; if a run is already there, the new one takes the next free second.
                QDateTime time = QDateTime::currentDateTime();
                do
                {
                    m_logPath = QStringLiteral("%1/%2_%3.testlog.json")
                        .arg(logFolder(path), logStem(path), time.toString(QStringLiteral("yyyyMMdd-HHmmss")));
                    time = time.addSecs(1);
                } while (QFileInfo::exists(m_logPath));
                m_started = QDateTime::currentDateTime().toString(Qt::ISODate);
            }
            // If the list names no application and no exe, those of the project count.
            const Project& pr = project();
            if (p.application.isEmpty()) p.application = pr.application;
            if (p.exe.isEmpty() && !pr.startExe.isEmpty()) p.exe = pr.startExe;
            m_p = p;
            keepControl();
            m_saved.clear();
            m_teardownOffered = false;
            m_prepared = false;
            m_exeFile = findExeFile(m_p.exe, path);
            m_exeTime = m_exeFile.isEmpty() ? QString()
                : QFileInfo(m_exeFile).lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm"));
            keepBuild();
            m_exeBtn->setVisible(!m_exeFile.isEmpty());
            m_exeBtn->setToolTip(QDir::toNativeSeparators(m_exeFile)
                                 + (pr.startArguments.isEmpty() ? QString()
                                        : QLatin1Char(' ') + pr.startArguments.join(QLatin1Char(' '))));
            QSettings().setValue(QStringLiteral("protocol"), path);

            QString header = QStringLiteral("<b>%1</b>").arg(m_p.title.toHtmlEscaped());
            if (pr.valid())
                header += QStringLiteral(" · Projekt %1").arg(QDir::toNativeSeparators(pr.path).toHtmlEscaped());
            if (!m_p.exe.isEmpty())
                header += m_exeFile.isEmpty()
                    ? QStringLiteral(" · Exe nicht gefunden: %1").arg(m_p.exe.toHtmlEscaped())
                    : QStringLiteral(" · Exe vom %1").arg(m_exeTime);
            header += m_viewOnly ? QStringLiteral(" · Lauf vom %1 (nur ansehen)").arg(m_started)
                  : !run.isEmpty() ? QStringLiteral(" · Lauf vom %1 fortgesetzt").arg(m_started)
                  : previousFinished ? QStringLiteral(" · neuer Lauf (der vorige vom %1 ist abgeschlossen)")
                                        .arg(log.value(QStringLiteral("started")).toString())
                                  : QStringLiteral(" · neuer Lauf");
            // Resumed against another build than the one the test log names: what the old
            // verdicts are still worth is shown by the retest indicator.
            const QString oldBuild = log.value(QStringLiteral("build")).toObject().value(QStringLiteral("exe_timestamp")).toString();
            const QString newBuild = currentBuild().value(QStringLiteral("exe_timestamp")).toString();
            if (!run.isEmpty() && !m_viewOnly && !oldBuild.isEmpty() && !newBuild.isEmpty() && oldBuild != newBuild)
                header += QStringLiteral("<br><span style='color:#c9a227;'>⚠ Der Lauf lief zuletzt gegen den Build vom %1, "
                                       "jetzt gilt der vom %2.</span>")
                            .arg(QString(oldBuild).left(16).replace(QLatin1Char('T'), QLatin1Char(' ')),
                                 QString(newBuild).left(16).replace(QLatin1Char('T'), QLatin1Char(' ')));
            for (const QString& h : std::as_const(m_p.notes))
                header += QStringLiteral("<br><span style='color:#d64545;'>⚠ %1</span>").arg(h.toHtmlEscaped());
            m_headline->setText(header);
            m_headline->setToolTip(m_p.description);

            m_run = {};
            m_reconnectTimer.stop();
            m_actionState->clear();
            m_idx = -1;
            computeIndicator();
            fillList();
            const int first = nextOpen(-1);
            showStep(first >= 0 ? withPreparation(first, -1) : 0);
            updateSummary();
            showControl();
            keepStates();
            showStanding();
            showViewNotice();
            showStatistics(false);
        }

        // --- Retest indicator (§6.7) --------------------------------------------

        // Read the weighting of the project and calculate the urgency per step. The last result
        // per id comes from the result DB of the storage, over all lists.
        void computeIndicator()
        {
            m_urgencies.clear();
            m_weighting = indicator::load(project());
            if (m_weighting.active && !m_p.path.isEmpty())
            {
                const QHash<QString, result::LatestResult> latest = result::latestResults(logFolder(m_p.path));
                for (const QJsonValue& v : std::as_const(m_p.steps))
                    m_urgencies.insert(v.toObject().value(QStringLiteral("id")).toString(),
                                       indicator::rate(v.toObject(), m_weighting, latest));
            }
            showAutoSkip();
        }

        static bool isAutoSkip(const QJsonObject& s)
        {
            return s.value(QStringLiteral("result")).toString() == QLatin1String("skip")
                   && (s.value(QStringLiteral("auto_skip")).toBool()
                       || s.value(QStringLiteral("remark")).toString().startsWith(QLatin1String("Auto-Skip (")));
        }

        // Open steps that need no retest (urgency below 0.3).
        QList<int> uncritical() const
        {
            QList<int> hits;
            for (int n = 0; n < m_p.steps.size(); ++n)
            {
                const QJsonObject s = stepAt(n);
                if (s.value(QStringLiteral("result")).toString() != QLatin1String("open") || isOrphaned(s)) continue;
                const double u = m_urgencies.value(s.value(QStringLiteral("id")).toString()).u;
                if (u >= 0.0 && u < indicator::kYellow) hits.append(n);
            }
            return hits;
        }

        void showAutoSkip()
        {
            if (!m_autoSkip) return;
            m_autoSkip->setVisible(m_weighting.active && !m_p.path.isEmpty());
            int backCount = 0;
            for (const QJsonValue& v : std::as_const(m_p.steps))
                if (isAutoSkip(v.toObject())) ++backCount;
            if (backCount > 0)
            {
                m_autoSkip->setText(QStringLiteral("↺ Übersprungene wieder aufnehmen (%1)").arg(backCount));
                m_autoSkip->setToolTip(QStringLiteral("Setzt die Schritte, die »Unkritische überspringen« markiert hat, wieder auf offen. "
                                                      "Von Hand übersprungene bleiben."));
                m_autoSkip->setEnabled(!m_viewOnly);
                return;
            }
            const int n = int(uncritical().size());
            m_autoSkip->setText(QStringLiteral("↷ Unkritische überspringen (%1)").arg(n));
            m_autoSkip->setToolTip(QStringLiteral("Markiert alle offenen Schritte ohne Nachtest-Bedarf als übersprungen (letzter Test Pass, "
                                                  "seither keine Änderung an den Areas des Schritts). 🔴 und 🟡 bleiben offen. "
                                                  "Übersprungene zählen nicht als verifiziert."));
            m_autoSkip->setEnabled(n > 0 && !m_viewOnly);
        }

        void skipUncritical()
        {
            if (m_viewOnly || m_run.active) return;
            keepRemark();
            bool backCount = false;
            for (int n = 0; n < m_p.steps.size(); ++n)
            {
                QJsonObject s = stepAt(n);
                if (!isAutoSkip(s)) continue;
                s.insert(QStringLiteral("result"), QStringLiteral("open"));
                s.insert(QStringLiteral("remark"), QString());
                s.remove(QStringLiteral("auto_skip"));
                s.remove(QStringLiteral("rated"));
                s.remove(QStringLiteral("rated_at"));
                m_p.steps.replace(n, s);
                backCount = true;
            }
            if (!backCount)
            {
                const QList<int> hits = uncritical();
                if (hits.isEmpty()) return;
                QStringList title;
                for (int n : hits) title.append(stepAt(n).value(QStringLiteral("title")).toString());
                if (!m_withoutAsking
                    && QMessageBox::question(this, QStringLiteral("Unkritische überspringen"),
                           QStringLiteral("%1 offene Schritte ohne Nachtest-Bedarf als »übersprungen« markieren?\n\n• %2\n\n"
                                          "Übersprungene zählen nicht als verifiziert — der nächste Lauf rechnet weiter mit dem "
                                          "letzten echten Ergebnis.").arg(hits.size()).arg(title.join(QStringLiteral("\n• "))))
                       != QMessageBox::Yes)
                    return;
                for (int n : hits)
                {
                    QJsonObject s = stepAt(n);
                    const indicator::Urgency d = m_urgencies.value(s.value(QStringLiteral("id")).toString());
                    s.insert(QStringLiteral("result"), QStringLiteral("skip"));
                    s.insert(QStringLiteral("remark"), QStringLiteral("Auto-Skip (Nachtest-Indikator %1): %2").arg(d.u, 0, 'f', 1).arg(d.why));
                    s.insert(QStringLiteral("auto_skip"), true);
                    s.insert(QStringLiteral("rated"), QDateTime::currentDateTime().toString(QStringLiteral("dd.MM. HH:mm")));
                    s.insert(QStringLiteral("rated_at"), QDateTime::currentDateTime().toString(Qt::ISODate));
                    m_p.steps.replace(n, s);
                }
            }
            writeRun();
            const int shown = m_idx;
            m_idx = -1;
            fillList();
            const int next = nextOpen(-1);
            showStep(next >= 0 ? withPreparation(next, -1) : qMax(0, shown));
            showAutoSkip();
            showStanding();
            if (countSteps(m_p.steps).open == 0) offerTeardown();
        }

        // The line for a run that is only viewed; its content cannot be changed.
        void showViewNotice()
        {
            m_remark->setReadOnly(m_viewOnly);
            m_viewNotice->setVisible(m_viewOnly);
            if (!m_viewOnly) return;
            const bool open = countSteps(m_p.steps).open > 0;
            m_viewText->setText(open
                ? QStringLiteral("Älterer Lauf vom %1 — nur zum Ansehen, es wird nichts geschrieben.").arg(m_started)
                : QStringLiteral("Abgeschlossener Lauf vom %1 — nur zum Ansehen, es wird nichts geschrieben.").arg(m_started));
            m_resumeBtn->setText(open ? QStringLiteral("Diesen Lauf fortsetzen") : QStringLiteral("Diesen Lauf bearbeiten"));
        }

        // From viewing: edit the run again. A finished one too — what would be overwritten is
        // kept by the archive of findings (§6.8).
        void resumeRun()
        {
            if (!m_viewOnly) return;
            m_viewOnly = false;
            QString header = m_headline->text();
            header.replace(QStringLiteral("(nur ansehen)"),
                         countSteps(m_p.steps).open > 0 ? QStringLiteral("fortgesetzt") : QStringLiteral("wieder geöffnet"));
            m_headline->setText(header);
            showViewNotice();
            updateActions();
            showAutoSkip();
        }

        // --- Statistics (§6.6) --------------------------------------------------

        // A window of its own: overview, runs of the list, steps of the list. doShow = false only
        // refreshes it if it is already open.
        void showStatistics(bool doShow)
        {
            if (!m_statistics)
            {
                if (!doShow && !m_statisticsInTest) return;
                m_statistics = new QDialog(this);
                m_statistics->setWindowTitle(QStringLiteral("Sichttest — Statistik"));
                m_statistics->resize(900, 620);
                auto* lay = new QVBoxLayout(m_statistics);
                m_statSummary = new QLabel(m_statistics);
                m_statSummary->setWordWrap(true);
                lay->addWidget(m_statSummary);
                m_statRuns = new QTableWidget(0, 8, m_statistics);
                m_statRuns->setHorizontalHeaderLabels({ QStringLiteral("Start"), QStringLiteral("Build (zuletzt)"),
                    QStringLiteral("✓"), QStringLiteral("✓⚠"), QStringLiteral("✗"), QStringLiteral("↷"),
                    QStringLiteral("○"), QStringLiteral("Testlog") });
                m_statRuns->setEditTriggers(QAbstractItemView::NoEditTriggers);
                m_statRuns->setSelectionBehavior(QAbstractItemView::SelectRows);
                m_statRuns->setSelectionMode(QAbstractItemView::SingleSelection);
                lay->addWidget(m_statRuns, 2);
                auto* line = new QHBoxLayout();
                m_statOpen = new QPushButton(QStringLiteral("Lauf öffnen"), m_statistics);
                m_statOpen->setToolTip(QStringLiteral("Den gewählten Lauf im Hauptfenster zeigen — nur zum Ansehen."));
                line->addWidget(m_statOpen);
                auto* importBtn = new QPushButton(QStringLiteral("Ältere Testlogs einlesen"), m_statistics);
                importBtn->setToolTip(QStringLiteral("Testlogs dieser Ablage, die die Ergebnis-DB noch nicht kennt, in die DB aufnehmen. "
                                                     "Die Testlogs selbst bleiben, wie sie sind."));
                line->addWidget(importBtn);
                m_statNotice = new QLabel(m_statistics);
                m_statNotice->setStyleSheet(QStringLiteral("color:#8a8a8a;"));
                line->addWidget(m_statNotice);
                line->addStretch(1);
                lay->addLayout(line);
                connect(importBtn, &QPushButton::clicked, this, [this]() { importOlder(); });
                m_statSteps = new QTableWidget(0, 5, m_statistics);
                m_statSteps->setHorizontalHeaderLabels({ QStringLiteral("Schritt"), QStringLiteral("Pässe"),
                    QStringLiteral("Fails"), QStringLiteral("zuletzt"), QStringLiteral("wann") });
                m_statSteps->setEditTriggers(QAbstractItemView::NoEditTriggers);
                lay->addWidget(m_statSteps, 3);
                connect(m_statOpen, &QPushButton::clicked, this, [this]() { openChosenRun(); });
                connect(m_statRuns, &QTableWidget::cellDoubleClicked, this, [this](int, int) { openChosenRun(); });
            }
            if (doShow) { m_statistics->show(); m_statistics->raise(); }
            else if (m_statistics->isHidden() && !m_statisticsInTest) return;
            fillStatistics();
        }

        void fillStatistics()
        {
            if (!m_statistics || m_p.path.isEmpty()) return;
            const QString storage = logFolder(m_p.path);
            const QList<result::RunRow> runs = result::runs(storage, m_p.title);
            auto brief = [](const QString& iso) { return QString(iso).left(16).replace(QLatin1Char('T'), QLatin1Char(' ')); };
            QSet<QString> builds;
            int finished = 0;
            m_statRuns->setRowCount(int(runs.size()));
            for (int r = 0; r < runs.size(); ++r)
            {
                const result::RunRow& l = runs.at(r);
                builds.insert(l.buildStamp);
                if (l.open == 0) ++finished;
                const QStringList cells{ brief(l.started), brief(l.buildStamp), QString::number(l.pass),
                    QString::number(l.passRemark), QString::number(l.fail), QString::number(l.skip),
                    QString::number(l.open), QFileInfo(l.logFile).fileName() };
                for (int c = 0; c < cells.size(); ++c) m_statRuns->setItem(r, c, new QTableWidgetItem(cells.at(c)));
            }
            m_statRuns->resizeColumnsToContents();

            // Summed up per id over all lists of the storage, but only the steps of this list are shown.
            QHash<QString, QString> title;
            for (const QJsonValue& v : std::as_const(m_p.steps))
                if (!isPreparation(v.toObject()))
                    title.insert(v.toObject().value(QStringLiteral("id")).toString(),
                                 v.toObject().value(QStringLiteral("title")).toString());
            QList<result::StepSum> sums = result::stepSums(storage);
            sums.erase(std::remove_if(sums.begin(), sums.end(),
                             [&title](const result::StepSum& s) { return !title.contains(s.id); }),
                         sums.end());
            std::sort(sums.begin(), sums.end(), [](const result::StepSum& a, const result::StepSum& b) {
                return a.fails != b.fails ? a.fails > b.fails : a.passes < b.passes;
            });
            const QHash<QString, result::LatestResult> latest = result::latestResults(storage);
            m_statSteps->setRowCount(int(sums.size()));
            for (int r = 0; r < sums.size(); ++r)
            {
                const result::StepSum& s = sums.at(r);
                const auto it = latest.constFind(s.id);
                const QStringList cells{ QStringLiteral("%1  %2").arg(s.id, title.value(s.id)), QString::number(s.passes),
                    QString::number(s.fails), it == latest.constEnd() ? QStringLiteral("—") : symbol(it->result),
                    it == latest.constEnd() ? QString() : it->when().left(10) };
                for (int c = 0; c < cells.size(); ++c) m_statSteps->setItem(r, c, new QTableWidgetItem(cells.at(c)));
            }
            m_statSteps->resizeColumnsToContents();

            int verified = 0;
            for (auto it = title.constBegin(); it != title.constEnd(); ++it)
                if (latest.contains(it.key())) ++verified;
            int urgent = 0;
            for (const QJsonValue& v : std::as_const(m_p.steps))
                if (v.toObject().value(QStringLiteral("result")).toString() == QLatin1String("open")
                    && m_urgencies.value(v.toObject().value(QStringLiteral("id")).toString()).u >= indicator::kRed)
                    ++urgent;
            m_statSummary->setText(QStringLiteral("<b>%1</b> — %2 Läufe (%3 abgeschlossen) über %4 Build-Stände · "
                                               "%5 von %6 Schritten je verifiziert%8<br>"
                                               "<span style='color:#8a8a8a;'>%7</span>")
                .arg(m_p.title.toHtmlEscaped()).arg(runs.size()).arg(finished).arg(builds.size())
                .arg(verified).arg(title.size())
                .arg(QDir::toNativeSeparators(result::dbPath(storage)).toHtmlEscaped())
                .arg(m_weighting.active ? QStringLiteral(" · aktuell %1 offene 🔴-Nachtests").arg(urgent) : QString()));
        }

        // Button of the statistics: add test logs of the storage that the DB does not know. Happens
        // only on this click — opening a list changes nothing in the storage.
        int importOlder()
        {
            if (!m_statistics || m_p.path.isEmpty()) return 0;
            int skipped = 0;
            QString error;
            const int fresh = result::importLogs(logFolder(m_p.path), &skipped, &error);
            QString t = !error.isEmpty() ? error
                : fresh == 0 ? QStringLiteral("Nichts einzulesen — die Ergebnis-DB kennt alle Testlogs der Ablage.")
                : fresh == 1 ? QStringLiteral("1 Testlog eingelesen.")
                           : QStringLiteral("%1 Testlogs eingelesen.").arg(fresh);
            if (skipped > 0) t += QStringLiteral(" %1 nicht lesbar, übergangen.").arg(skipped);
            m_statNotice->setText(t);
            if (fresh > 0)
            {
                computeIndicator();   // it calculates with the new results
                fillList();
                if (m_idx >= 0) showStep(m_idx);
                fillStatistics();
            }
            return fresh;
        }

        void openChosenRun()
        {
            const int r = m_statRuns ? m_statRuns->currentRow() : -1;
            if (r < 0 || m_run.active) return;
            const QString file = QDir(logFolder(m_p.path)).filePath(m_statRuns->item(r, 7)->text());
            if (!QFileInfo::exists(file))
            {
                m_statSummary->setText(QStringLiteral("<span style='color:#d64545;'>Das Testlog liegt nicht mehr in der Ablage: %1</span>")
                                        .arg(QDir::toNativeSeparators(file).toHtmlEscaped()));
                return;
            }
            // The run being edited is the current one: it stays as it is.
            if (!m_viewOnly && QFileInfo(file) == QFileInfo(m_logPath)) return;
            openList(m_p.path, false, file);
        }

        QJsonObject stepAt(int idx) const { return m_p.steps.at(idx).toObject(); }

        bool isShown(const QJsonObject& s) const
        {
            if (!m_openOnly->isChecked()) return true;
            const QString r = s.value(QStringLiteral("result")).toString();
            return r == QLatin1String("open") || r == QLatin1String("fail");
        }

        void fillList()
        {
            m_filling = true;
            m_list->clear();
            QString section;
            for (int n = 0; n < m_p.steps.size(); ++n)
            {
                const QJsonObject s = stepAt(n);
                if (!isShown(s) && n != m_idx) continue;
                const QString sectionOfStep = s.value(QStringLiteral("section")).toString();
                if (sectionOfStep != section)
                {
                    section = sectionOfStep;
                    auto* header = new QListWidgetItem(sectionOfStep, m_list);
                    header->setFlags(Qt::NoItemFlags);
                    QFont f = header->font();
                    f.setBold(true);
                    header->setFont(f);
                    header->setForeground(palette().color(QPalette::Text));
                }
                auto* it = new QListWidgetItem(m_list);
                it->setData(kStepRole, n);
                label(it, s);
                if (n == m_idx) m_list->setCurrentItem(it);
            }
            m_filling = false;
        }

        void label(QListWidgetItem* it, const QJsonObject& s)
        {
            const QString r = s.value(QStringLiteral("result")).toString();
            const bool image = !s.value(QStringLiteral("screenshots")).toArray().isEmpty();
            const bool text = !s.value(QStringLiteral("remark")).toString().trimmed().isEmpty();
            // Retest indicator: 🔴 urgent, 🟡 recommended — only at open steps.
            const QString badge = r == QLatin1String("open")
                ? indicator::badge(m_urgencies.value(s.value(QStringLiteral("id")).toString()).u) : QString();
            // The title in front, the id behind it — people search for the title, as in the list
            // selection. Without a title the id stands alone.
            const QString id = s.value(QStringLiteral("id")).toString();
            const QString title = s.value(QStringLiteral("title")).toString().trimmed();
            it->setText(QStringLiteral("%1  %2%3%4")
                .arg(symbol(r) + (badge.isEmpty() ? QString() : QLatin1Char(' ') + badge),
                     title.isEmpty() ? id : QStringLiteral("%1  ·  %2").arg(title, id),
                     text ? QStringLiteral("  ✎") : QString(),
                     image ? QStringLiteral("  🖼") : QString()));
            it->setToolTip(title.isEmpty() ? id : QStringLiteral("%1  %2").arg(id, title));
            const QString f = colour(r);
            it->setForeground(f.isEmpty() ? palette().color(QPalette::Text) : QColor(f));
        }

        QListWidgetItem* entry(int idx) const
        {
            for (int r = 0; r < m_list->count(); ++r)
                if (m_list->item(r)->data(kStepRole).isValid()
                    && m_list->item(r)->data(kStepRole).toInt() == idx)
                    return m_list->item(r);
            return nullptr;
        }

        void showStep(int idx)
        {
            if (idx < 0 || idx >= m_p.steps.size()) return;
            if (m_idx != idx && keepRemark()) writeRun();
            m_idx = idx;
            const QJsonObject s = stepAt(idx);
            m_title->setText(QStringLiteral("%1  %2")
                .arg(s.value(QStringLiteral("id")).toString(),
                     s.value(QStringLiteral("title")).toString()));
            m_text->setMarkdown(s.value(QStringLiteral("text")).toString());
            m_remark->setPlainText(s.value(QStringLiteral("remark")).toString());
            showState(s);
            showImages(s);
            showHistory(s);
            if (QListWidgetItem* it = entry(idx))
            {
                m_filling = true;
                m_list->setCurrentItem(it);
                m_list->scrollToItem(it);
                m_filling = false;
            }
            if (!m_run.active) m_actionState->clear();
            updateActions();
        }

        void showState(const QJsonObject& s)
        {
            const QString r = s.value(QStringLiteral("result")).toString();
            static const QHash<QString, QString> names = {
                { QStringLiteral("pass"), QStringLiteral("Pass") },
                { QStringLiteral("pass_remark"), QStringLiteral("Pass mit Befund") },
                { QStringLiteral("fail"), QStringLiteral("Fail") },
                { QStringLiteral("skip"), QStringLiteral("übersprungen") },
                { QStringLiteral("prep"), QStringLiteral("Vorbereitung, ohne Urteil") },
            };
            QString t = QStringLiteral("%1 · %2 von %3 · ")
                .arg(s.value(QStringLiteral("section")).toString())
                .arg(m_idx + 1).arg(m_p.steps.size());
            t += symbol(r) + QLatin1Char(' ') + names.value(r, QStringLiteral("offen"));
            const QString when = s.value(QStringLiteral("rated")).toString();
            if (!when.isEmpty()) t += QStringLiteral(" (%1)").arg(when);
            t = t.toHtmlEscaped();
            // Fields of the JSON format (§6.2) that belong to the manual step. The tab is a link: a
            // click does the same as `tab:<title>` in the text.
            const QString tab = s.value(QStringLiteral("tab")).toString();
            if (!tab.isEmpty())
                t += QStringLiteral(" · <a href=\"tab:%1\">Tab: %2</a>")
                         .arg(QString::fromLatin1(QUrl::toPercentEncoding(tab)), tab.toHtmlEscaped());
            if (s.value(QStringLiteral("restart")).toBool()) t += QStringLiteral(" · mit Neustart der Anwendung");
            m_stateLabel->setText(t);
            const QString f = colour(r);
            m_stateLabel->setStyleSheet(f.isEmpty() ? QString() : QStringLiteral("color:%1;").arg(f));
            const indicator::Urgency d = m_urgencies.value(s.value(QStringLiteral("id")).toString());
            m_why->setVisible(d.u >= 0.0 && !d.why.isEmpty() && !isPreparation(s));
            const QString badge = indicator::badge(d.u);
            m_why->setText((badge.isEmpty() ? QString() : badge + QLatin1Char(' ')) + QStringLiteral("Nachtest: ") + d.why);
        }

        void showImages(const QJsonObject& s)
        {
            m_images->clear();
            const QDir folder(logFolder(m_p.path));
            const QJsonArray images = s.value(QStringLiteral("screenshots")).toArray();
            for (const QJsonValue& b : images)
            {
                auto* it = new QListWidgetItem(b.toString(), m_images);
                it->setToolTip(QStringLiteral("<img src='%1' width='520'>")
                    .arg(QUrl::fromLocalFile(folder.filePath(b.toString())).toString()));
            }
        }

        // The archived findings of the step in one line, the newest first; all of them in the tooltip.
        void showHistory(const QJsonObject& s)
        {
            const QJsonArray archive = s.value(QStringLiteral("history")).toArray();
            m_history->setVisible(!archive.isEmpty());
            if (archive.isEmpty()) return;
            QStringList brief, all;
            for (int n = int(archive.size()) - 1; n >= 0; --n)
            {
                const QJsonObject h = archive.at(n).toObject();
                const QString when = h.value(QStringLiteral("archived")).toString().left(16).replace(QLatin1Char('T'), QLatin1Char(' '));
                const QString verdict = symbol(h.value(QStringLiteral("result")).toString());
                const QString remark = h.value(QStringLiteral("remark")).toString().trimmed();
                const qsizetype images = h.value(QStringLiteral("screenshots")).toArray().size();
                if (brief.size() < 2)
                    brief.append(QStringLiteral("%1 [%2] %3").arg(when, verdict,
                        remark.size() > 70 ? remark.left(70) + QStringLiteral("…") : remark));
                all.append(QStringLiteral("%1 [%2]%3\n%4").arg(when, verdict,
                    images > 0 ? QStringLiteral(" (%1 Screenshots)").arg(images) : QString(), remark));
            }
            m_history->setText(QStringLiteral("🗄 %1 archivierte Befunde:  %2")
                                    .arg(archive.size()).arg(brief.join(QStringLiteral("   ·   "))));
            m_history->setToolTip(all.join(QStringLiteral("\n\n")));
        }

        // Take over the remark of the shown step; true = it has changed.
        bool keepRemark()
        {
            if (m_viewOnly || m_idx < 0 || m_idx >= m_p.steps.size()) return false;
            QJsonObject s = stepAt(m_idx);
            const QString old = s.value(QStringLiteral("remark")).toString();
            const QString fresh = m_remark->toPlainText().trimmed();
            if (old == fresh) return false;
            // Archive of findings (§6.8): if the text of an already rated step changes, the old
            // finding moves to the history first, together with its images. A difference only in the
            // leading or trailing blanks (as in a test log of an older tester) is no change.
            const QString r = s.value(QStringLiteral("result")).toString();
            const bool archived = r != QLatin1String("open") && !isPreparation(s) && old.trimmed() != fresh
                                    && archiveFinding(s);
            s.insert(QStringLiteral("remark"), fresh);
            m_p.steps.replace(m_idx, s);
            if (archived) { showImages(s); showHistory(s); }
            if (QListWidgetItem* it = entry(m_idx)) label(it, s);
            return true;
        }

        // Button »Archivieren« (archive): the finding as it is in the field, with the current verdict.
        void archiveCurrent()
        {
            if (m_viewOnly || m_idx < 0 || m_idx >= m_p.steps.size()) return;
            QJsonObject s = stepAt(m_idx);
            if (isPreparation(s) || isOrphaned(s)) return;
            s.insert(QStringLiteral("remark"), m_remark->toPlainText().trimmed());
            if (!archiveFinding(s))
            {
                m_actionState->setText(QStringLiteral("Nichts zu archivieren — der Schritt trägt weder Bemerkung noch Screenshot."));
                return;
            }
            m_p.steps.replace(m_idx, s);
            writeRun();
            showStep(m_idx);
        }

        void rate(const QString& result)
        {
            if (m_viewOnly || m_idx < 0 || isPreparation(stepAt(m_idx)) || isOrphaned(stepAt(m_idx))) return;
            const QJsonObject before = stepAt(m_idx);
            keepRemark();
            QJsonObject s = stepAt(m_idx);
            const bool evidence = !s.value(QStringLiteral("remark")).toString().isEmpty()
                               || !s.value(QStringLiteral("screenshots")).toArray().isEmpty();
            if (!evidence && (result == QLatin1String("fail") || result == QLatin1String("pass_remark")))
            {
                QMessageBox::information(this, QStringLiteral("Sichttest"),
                    QStringLiteral("Dazu gehört eine Bemerkung oder ein Screenshot — sonst lässt sich der Befund nicht beheben."));
                m_remark->setFocus();
                return;
            }
            // Archive of findings (§6.8): a verdict that gives way to another one stays in the
            // history — even without a remark. If the changed remark has already filed the old
            // finding away, it is there.
            const QString oldVerdict = before.value(QStringLiteral("result")).toString();
            if (oldVerdict != QLatin1String("open") && oldVerdict != result
                && s.value(QStringLiteral("history")).toArray().size() == before.value(QStringLiteral("history")).toArray().size())
                archiveVerdict(s, before);
            s.insert(QStringLiteral("result"), result);
            if (result == QLatin1String("open"))
            {
                s.remove(QStringLiteral("rated"));
                s.remove(QStringLiteral("rated_at"));
                s.remove(QStringLiteral("build"));
            }
            else
            {
                s.insert(QStringLiteral("rated"),
                         QDateTime::currentDateTime().toString(QStringLiteral("dd.MM. HH:mm")));
                // The time of the verdict with its year: the retest indicator calculates against it,
                // not against the start of the run — a resumed run can be weeks old.
                s.insert(QStringLiteral("rated_at"), QDateTime::currentDateTime().toString(Qt::ISODate));
                // The build belongs to the verdict (§6.4); at the root is the one used last.
                m_p.build = currentBuild();
                s.insert(QStringLiteral("build"), m_p.build);
            }
            m_p.steps.replace(m_idx, s);
            writeRun();
            showStanding();
            showAutoSkip();
            if (QListWidgetItem* it = entry(m_idx)) label(it, s);
            // DONE: offer the teardown of the list (§6.2).
            if (countSteps(m_p.steps).open == 0) offerTeardown();

            int next = result == QLatin1String("open") ? -1 : nextOpen(m_idx);
            if (next >= 0)
            {
                next = withPreparation(next, m_idx);
                if (m_openOnly->isChecked()) { m_idx = next; fillList(); m_idx = -1; }
                showStep(next);
            }
            else
            {
                showState(s);
            }
        }

        int nextOpen(int after) const
        {
            const int n = int(m_p.steps.size());
            for (int k = 1; k <= n; ++k)
            {
                const int i = (after + k + n) % n;
                if (stepAt(i).value(QStringLiteral("result")).toString() == QLatin1String("open")
                    && !isOrphaned(stepAt(i)))
                    return i;
            }
            return -1;
        }

        void step(int direction)
        {
            // Through the visible entries of the list, so that the filter applies.
            QListWidgetItem* now = entry(m_idx);
            int r = now ? m_list->row(now) : -1;
            for (r += direction; r >= 0 && r < m_list->count(); r += direction)
                if (m_list->item(r)->data(kStepRole).isValid())
                {
                    showStep(m_list->item(r)->data(kStepRole).toInt());
                    return;
                }
        }

        QString runStem() const
        {
            QString name = QFileInfo(m_logPath).fileName();
            name.chop(int(qstrlen(".testlog.json")));
            return name;
        }

        QString reportPath() const
        {
            return QDir(logFolder(m_p.path)).filePath(runStem() + QStringLiteral(".report.md"));
        }

        void attachFromClipboard()
        {
            const QImage image = QGuiApplication::clipboard()->image();
            if (image.isNull())
            {
                QMessageBox::information(this, QStringLiteral("Screenshot"),
                    QStringLiteral("In der Zwischenablage liegt kein Bild. Win+Shift+S, Bereich wählen, dann noch einmal."));
                return;
            }
            attachImage(image);
        }

        void attachImage(const QImage& image)
        {
            if (m_idx < 0 || m_viewOnly) return;
            keepRemark();
            QJsonObject s = stepAt(m_idx);
            QDir folder(logFolder(m_p.path));
            folder.mkpath(QStringLiteral("."));
            // The counter goes on over the archive: a new image never takes the name of an
            // archived one, even if its file is missing.
            QString name;
            for (int n = nextImageNumber(s); ; ++n)
            {
                name = QStringLiteral("%1_%2_%3.png")
                    .arg(runStem(), s.value(QStringLiteral("id")).toString()).arg(n);
                if (!folder.exists(name)) break;
            }
            if (!image.save(folder.filePath(name), "PNG"))
            {
                QMessageBox::warning(this, QStringLiteral("Screenshot"),
                    QStringLiteral("Das Bild ließ sich nicht speichern: %1").arg(folder.filePath(name)));
                return;
            }
            QJsonArray images = s.value(QStringLiteral("screenshots")).toArray();
            images.append(name);
            s.insert(QStringLiteral("screenshots"), images);
            m_p.steps.replace(m_idx, s);
            writeRun();
            showImages(s);
            if (QListWidgetItem* it = entry(m_idx)) label(it, s);
        }

        void deleteImage()
        {
            QListWidgetItem* chosen = m_images->currentItem();
            if (!chosen || m_idx < 0 || m_viewOnly) return;
            const QString name = chosen->text();
            QJsonObject s = stepAt(m_idx);
            QJsonArray images = s.value(QStringLiteral("screenshots")).toArray();
            for (int n = 0; n < images.size(); ++n)
                if (images.at(n).toString() == name) { images.removeAt(n); break; }
            s.insert(QStringLiteral("screenshots"), images);
            m_p.steps.replace(m_idx, s);
            QFile::remove(QDir(logFolder(m_p.path)).filePath(name));
            writeRun();
            showImages(s);
            if (QListWidgetItem* it = entry(m_idx)) label(it, s);
        }

        void writeRun()
        {
            if (m_p.path.isEmpty() || m_viewOnly) return;
            QDir().mkpath(logFolder(m_p.path));
            bool good = true;
            const QJsonObject log = toLog(m_p, m_started);
            {
                QSaveFile f(m_logPath);
                good = f.open(QIODevice::WriteOnly)
                      && f.write(QJsonDocument(log).toJson()) >= 0
                      && f.commit();
            }
            // The result DB of the storage mirrors every state (§6.6). An error there stops
            // nothing; it appears once in the status line of the actions.
            if (good)
            {
                const QString dbError = result::mirror(m_logPath, log);
                if (!dbError.isEmpty() && !m_dbWarned)
                {
                    m_dbWarned = true;
                    m_actionState->setText(QStringLiteral("<span style='color:#d64545;'>Ergebnis-DB: %1</span>")
                                               .arg(dbError.toHtmlEscaped()));
                }
                showStatistics(false);
            }
            {
                QSaveFile f(reportPath());
                good = f.open(QIODevice::WriteOnly)
                      && f.write(toReport(m_p, m_started, m_exeTime).toUtf8()) >= 0
                      && f.commit() && good;
            }
            m_saved = good ? QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))
                                : QStringLiteral("FEHLER beim Schreiben");
            updateSummary();
        }

        void updateSummary()
        {
            const Counts z = countSteps(m_p.steps);
            QString t = QStringLiteral("✓ %1 · ✓⚠ %2 · ✗ %3 · ↷ %4 · ○ %5")
                .arg(z.pass).arg(z.passRemark).arg(z.fail).arg(z.skip).arg(z.open);
            if (!m_saved.isEmpty())
                t += QStringLiteral("   ·   gespeichert %1").arg(m_saved);
            t += QStringLiteral("   ·   %1").arg(QDir::toNativeSeparators(reportPath()));
            m_summary->setText(t);
            m_summary->setToolTip(QDir::toNativeSeparators(reportPath()));
        }

        // --- Actions (specification §6) -----------------------------------------

        struct ActionRun
        {
            bool active = false;
            int idx = -1;                // item whose log holds the actions
            QJsonArray list;
            int pos = 0;
            quint64 token = 0;           // a reply with an old token is dropped
            bool resuming = false;     // preparation of an already rated run (§6.4)
            bool cancellable = false;     // the running action waits for the human
            bool ended = false;        // the running action ends the application …
            bool waitsForReconnect = false;   // … and more actions are due afterwards
            qint64 oldPid = 0;
        };

        // If the next open item is in another section, the preparation of that section comes first.
        int withPreparation(int open, int from) const
        {
            const auto section = [this](int i) { return stepAt(i).value(QStringLiteral("section")).toString(); };
            if (from >= 0 && section(from) == section(open)) return open;
            while (open > 0 && isPreparation(stepAt(open - 1))) --open;
            return open;
        }

        // Test log (§5): application and DLL the run was made with, and how the connection stands.
        // If no application was ever connected, the test log does not have the block.
        void keepControl()
        {
            if (m_p.path.isEmpty()) return;
            if (const AppControl::Application* a = m_control.application(m_p.application))
            {
                m_p.control = QJsonObject{
                    { QStringLiteral("application"), a->name }, { QStringLiteral("version"), a->version },
                    { QStringLiteral("product"), a->product }, { QStringLiteral("p"), a->p },
                    { QStringLiteral("s"), a->s }, { QStringLiteral("state"), QStringLiteral("connected") } };
            }
            else if (!m_control.lastRejection().isEmpty())
            {
                // An incompatible version does not stop the run but is noted in the test log.
                m_p.control = QJsonObject{ { QStringLiteral("state"), QStringLiteral("rejected") },
                                             { QStringLiteral("reason"), m_control.lastRejection() } };
            }
            else if (!m_p.control.isEmpty())
            {
                m_p.control.insert(QStringLiteral("state"), QStringLiteral("disconnected"));
            }
        }

        // Test log, block build: the exe the run was made against. The connected application names
        // its exe itself (hello); without a connection a resumed run keeps what the test log
        // already carries, and only a new run takes the exe from the list or the project.
        static QJsonObject asBuild(const QString& exe, const QString& file)
        {
            return QJsonObject{
                { QStringLiteral("exe"), exe },
                { QStringLiteral("exe_timestamp"),
                  file.isEmpty() ? QString() : QFileInfo(file).lastModified().toString(Qt::ISODate) } };
        }

        // The build of now: the exe of the connected application, otherwise the one from list or project.
        QJsonObject currentBuild() const
        {
            const AppControl::Application* a = m_control.application(m_p.application);
            if (a && !a->exe.isEmpty()) return asBuild(a->exe, QFileInfo::exists(a->exe) ? a->exe : QString());
            return asBuild(m_p.exe, m_exeFile);
        }

        void keepBuild()
        {
            if (m_p.path.isEmpty()) return;
            const AppControl::Application* a = m_control.application(m_p.application);
            if ((a && !a->exe.isEmpty()) || m_p.build.value(QStringLiteral("exe")).toString().isEmpty())
                m_p.build = currentBuild();
        }

        // --- States of the application (§3) ------------------------------

        QJsonObject reported() const
        {
            const AppControl::Application* a = m_control.application(m_p.application);
            return a ? a->states : QJsonObject();
        }

        // -1: the application never reported this state · 0: does not stand · 1: stands
        int stateOf(const QString& name) const
        {
            const QJsonObject z = reported();
            if (name.isEmpty() || !z.contains(name)) return -1;
            return z.value(name).toObject().value(QStringLiteral("standing")).toBool() ? 1 : 0;
        }

        // What to offer of the teardown of the list right now: an action with "when" only as long
        // as its state is not reported as cleared.
        QJsonArray dueTeardown() const
        {
            QJsonArray due;
            for (const QJsonValue& v : std::as_const(m_p.teardown))
                if (stateOf(v.toObject().value(QStringLiteral("when")).toString()) != 0) due.append(v);
            return due;
        }

        // States that stand (wanted = 1) or are reported as cleared (wanted = 0) and for which the
        // list has a teardown.
        QStringList statesOfList(int wanted) const
        {
            QStringList names;
            const QJsonObject z = reported();
            for (const QJsonValue& v : std::as_const(m_p.teardown))
            {
                const QString name = v.toObject().value(QStringLiteral("when")).toString();
                if (stateOf(name) != wanted) continue;
                const QString text = z.value(name).toObject().value(QStringLiteral("text")).toString();
                const QString entry = wanted == 1 && !text.isEmpty() ? QStringLiteral("%1 (%2)").arg(name, text) : name;
                if (!names.contains(entry)) names.append(entry);
            }
            return names;
        }

        // Test log: states is what the application reported last. test_db.active follows the
        // state that the teardown from test_db.end names — otherwise the rule from v0.3.5 applies.
        void keepStates()
        {
            if (m_p.path.isEmpty()) return;
            const QJsonObject z = reported();
            if (z.isEmpty()) return;
            bool differs = m_p.states != z;
            m_p.states = z;
            const int s = testDbState();
            if (s >= 0 && !m_p.testDb.isEmpty()
                && (!m_p.testDb.contains(QStringLiteral("active"))
                    || m_p.testDb.value(QStringLiteral("active")).toBool() != (s == 1)))
            {
                m_p.testDb.insert(QStringLiteral("active"), s == 1);
                differs = true;
            }
            // Nothing is written here: opening a list and connecting an application change no test
            // log. The state goes out with the next verdict or the next action.
            Q_UNUSED(differs);
        }

        int testDbState() const
        {
            for (const QJsonValue& v : std::as_const(m_p.teardown))
                if (v.toObject().value(QStringLiteral("field")).toString() == QLatin1String("test_db.end"))
                    return stateOf(v.toObject().value(QStringLiteral("when")).toString());
            return -1;
        }

        // The line below the status line: what still stands (with a button), or what a resumed
        // run lacks.
        void showStanding()
        {
            if (!m_standingNotice) return;
            const QStringList standing = m_run.active ? QStringList() : statesOfList(1);
            if (!standing.isEmpty())
            {
                m_standingText->setText(QStringLiteral("In %1 steht noch: %2")
                                         .arg(applicationLabel(), standing.join(QStringLiteral(", "))));
                m_standingBtn->show();
                m_standingNotice->show();
                return;
            }
            const QStringList missing = m_run.active || !hasVerdict() || countSteps(m_p.steps).open == 0
                                           ? QStringList() : statesOfList(0);
            if (!missing.isEmpty())
            {
                m_standingText->setText(QStringLiteral("<span style='color:#d64545;'>⚠ Der Lauf ist begonnen, aber in %1 steht "
                                                    "nicht mehr: %2. ↺ Vorbereitung stellt es wieder her.</span>")
                                         .arg(applicationLabel().toHtmlEscaped(), missing.join(QStringLiteral(", ")).toHtmlEscaped()));
                m_standingBtn->hide();
                m_standingNotice->show();
                return;
            }
            m_standingNotice->hide();
        }

        QString applicationLabel() const
        {
            const AppControl::Application* a = m_control.application(m_p.application);
            return a ? QStringLiteral("%1 %2").arg(a->name, a->version) : m_p.application;
        }

        QStringList flagsOf(const QString& action) const
        {
            const AppControl::Application* a = m_control.application(m_p.application);
            if (!a) return {};
            for (const QJsonValue& v : a->actions)
                if (v.toObject().value(QStringLiteral("name")).toString() == action)
                    return v.toObject().value(QStringLiteral("flags")).toVariant().toStringList();
            return {};
        }

        bool hasVerdict() const
        {
            const Counts z = countSteps(m_p.steps);
            return z.pass + z.passRemark + z.fail + z.skip > 0;
        }

        // Status line: state of the control, plus the actions of the list the application does not know.
        void showControl()
        {
            QString t = m_control.stateText();
            if (m_control.application(m_p.application))
            {
                QStringList foreign;
                for (int n = 0; n < m_p.steps.size(); ++n)
                {
                    const QJsonArray actions = actionsOf(m_p, n);
                    for (const QJsonValue& v : actions)
                    {
                        const QString name = v.toObject().value(QStringLiteral("action")).toString();
                        if (!v.toObject().value(QStringLiteral("unknown")).toBool() && !foreign.contains(name)
                            && !m_control.knows(m_p.application, name))
                            foreign.append(name);
                    }
                }
                if (!foreign.isEmpty())
                    t += (foreign.size() == 1 ? QStringLiteral(" · 1 Aktion der Liste kennt %2 nicht: %3")
                                            : QStringLiteral(" · %1 Aktionen der Liste kennt %2 nicht: %3")
                                                  .arg(foreign.size()))
                             .arg(applicationLabel(), foreign.join(QStringLiteral(", ")));
            }
            m_controlLine->setText(t);
        }

        void updateActions()
        {
            const bool present = m_idx >= 0 && m_idx < m_p.steps.size();
            const bool prep = present && isPreparation(stepAt(m_idx));
            const bool connected = m_control.application(m_p.application) != nullptr;
            const QJsonArray own = present ? actionsOf(m_p, m_idx) : QJsonArray();
            const int v = present && !prep ? preparationOf(m_p, m_idx) : -1;

            for (QPushButton* k : std::as_const(m_verdictBtns))
                k->setVisible(!prep && !m_viewOnly && !(present && isOrphaned(stepAt(m_idx))));
            m_archiveBtn->setVisible(!prep && !m_viewOnly && !(present && isOrphaned(stepAt(m_idx))));
            m_continuePrep->setVisible(prep);
            m_establishBtn->setVisible(!own.isEmpty() || prep || m_run.active);
            m_preparationBtn->setVisible(v >= 0 && !actionsOf(m_p, v).isEmpty());
            if (m_run.active)
            {
                m_establishBtn->setText(QStringLiteral("Abbrechen"));
                m_establishBtn->setEnabled(m_run.cancellable || m_run.waitsForReconnect);
                m_preparationBtn->setEnabled(false);
                return;
            }
            m_establishBtn->setText(prep ? QStringLiteral("▶ Ausführen") : QStringLiteral("▶ Herstellen"));
            m_establishBtn->setEnabled(connected && !own.isEmpty());
            m_preparationBtn->setEnabled(connected);
            QStringList names;
            for (const QJsonValue& a : own) names.append(a.toObject().value(QStringLiteral("action")).toString());
            m_establishBtn->setToolTip(connected
                ? QStringLiteral("Löst in %1 aus: %2").arg(applicationLabel(), names.join(QStringLiteral(", ")))
                : QStringLiteral("Keine Anwendung verbunden — der Handgriff steht im Text."));
        }

        void startActions(int logIdx, const QJsonArray& list)
        {
            if (m_run.active || list.isEmpty() || (logIdx < 0 && logIdx != kTeardown)) return;
            if (m_viewOnly && logIdx != kTeardown) return;   // a viewed run gets no entries
            if (!m_control.application(m_p.application)) return;

            // What can discard state, the tester asks about beforehand — once for all (§3, asks_first).
            QStringList risky;
            for (const QJsonValue& v : list)
            {
                const QString name = v.toObject().value(QStringLiteral("action")).toString();
                if (flagsOf(name).contains(QLatin1String("asks_first"))) risky.append(name);
            }
            if (!risky.isEmpty() && !m_withoutAsking && !askBeforeRisky(risky)) return;

            m_endByAction = false;
            m_run = {};
            m_run.active = true;
            m_run.idx = logIdx;
            m_run.list = list;
            m_run.token = ++m_token;
            m_run.resuming = logIdx >= 0 && isPreparation(stepAt(logIdx)) && hasVerdict();
            nextAction();
        }

        // Question before actions with asks_first. The check mark holds until the tester ends (§3).
        bool askBeforeRisky(const QStringList& risky)
        {
            if (m_dontAskAgain) return true;
            QMessageBox box(QMessageBox::Question, QStringLiteral("Sichttest"),
                            QStringLiteral("Gleich verändert %1 seinen Zustand — Ungespeichertes kann verloren gehen:\n\n%2\n\n"
                                           "Ausführen?").arg(applicationLabel(), risky.join(QStringLiteral(", "))),
                            QMessageBox::Yes | QMessageBox::No, this);
            auto* mark = new QCheckBox(QStringLiteral("In dieser Sitzung nicht mehr fragen"), &box);
            box.setCheckBox(mark);
            if (box.exec() != QMessageBox::Yes) return false;
            m_dontAskAgain = mark->isChecked();
            return true;
        }

        // Teardown of the list (§6.2): offered at the end of the run and when closing, never while
        // a sequence of actions still waits for the application. true = running.
        bool offerTeardown()
        {
            const QJsonArray due = dueTeardown();
            if (due.isEmpty() || m_teardownOffered || m_run.active
                || !m_control.application(m_p.application))
                return false;
            m_teardownOffered = true;   // ask once per run, not again at every occasion
            QStringList names;
            for (const QJsonValue& v : due)
                names.append(v.toObject().value(QStringLiteral("action")).toString());
            if (!m_withoutAsking
                && QMessageBox::question(this, QStringLiteral("Sichttest"),
                       QStringLiteral("Nachbereitung in %1 ausführen?\n\n%2")
                           .arg(applicationLabel(), names.join(QStringLiteral(", "))))
                   != QMessageBox::Yes)
                return false;
            startActions(kTeardown, due);
            return m_run.active;
        }

        // Start the application: with a project its exe and arguments; if it has already reported
        // in this session, the exe from its hello (§7) — otherwise the tester would fetch the
        // release exe after the crash of a debug exe.
        void startApplication()
        {
            const Project& pr = project();
            QString exe = m_exeFile;
            QStringList arguments;
            if (pr.valid() && !pr.startExe.isEmpty())
            {
                exe = m_reportedExe.value(m_p.application, m_exeFile);
                arguments = pr.startArguments;
            }
            if (exe.isEmpty()) return;
            if (!QProcess::startDetached(exe, arguments, QFileInfo(exe).absolutePath()))
            {
                m_actionState->setText(QStringLiteral("<span style='color:#d64545;'>ließ sich nicht starten: %1</span>")
                                           .arg(QDir::toNativeSeparators(exe).toHtmlEscaped()));
                return;
            }
            // Only a start with arguments of the project expects a connection (§6.3).
            if (!arguments.isEmpty() && m_control.isListening()) m_startTimer.start(m_startTimeoutMs);
        }

        // Newly connected applications: remember their exe and open the lists of their project.
        void noticeApplications()
        {
            const QList<AppControl::Application> all = m_control.applications();
            for (const AppControl::Application& a : all)
            {
                m_reportedExe.insert(a.name, a.exe);
                if (m_seen.contains(a.pid)) continue;
                m_seen.insert(a.pid);
                m_startTimer.stop();
                // hello names the project file explicitly, otherwise it is searched from the exe upward.
                const QString file = !a.projectFile.isEmpty() ? a.projectFile
                                                                : findProjectFile(QFileInfo(a.exe).absolutePath());
                if (file.isEmpty() || m_run.active || QFileInfo(file) == QFileInfo(project().path)) continue;
                m_projectNamed = QFileInfo(file).absoluteFilePath();
                setFolder(folderOfProjectFile(file), {});
            }
        }

        // A link triggers an action if its scheme is a key of the `mapping` (§6.2). `tab` and
        // `sql` count even without a line there: then the manual step is shown.
        bool linkIsAction(const QString& kind) const
        {
            return kind == QLatin1String("tab") || kind == QLatin1String("sql")
                   || !project().mapping.value(kind).toString().trimmed().isEmpty();
        }

        // Links in the text: `<key>:<value>`, the value goes along as the first argument of the action.
        void followLink(const QUrl& url)
        {
            const QString kind = url.scheme();
            if (kind.isEmpty() || !linkIsAction(kind))
            {
                QDesktopServices::openUrl(url);
                return;
            }
            QString value = QUrl::fromPercentEncoding(url.toEncoded());
            value.remove(0, value.indexOf(QLatin1Char(':')) + 1);
            while (value.startsWith(QLatin1Char('/'))) value.remove(0, 1);
            value = value.trimmed();
            if (value.isEmpty()) return;
            // The tester fills the clipboard itself (§6.2).
            if (kind == QLatin1String("sql"))
            {
                m_copied = value;
                if (!m_withoutClipboard) QGuiApplication::clipboard()->setText(value);
            }
            const QString manual = kind == QLatin1String("tab")
                ? QStringLiteral("Tab »%1« nach vorn holen").arg(value)
                : kind == QLatin1String("sql")
                    ? QStringLiteral("Die Abfrage liegt in der Zwischenablage — im SQL-Terminal einfügen")
                    : QStringLiteral("%1 »%2«").arg(kind, value);
            QString action;
            QStringList keys;
            if (m_run.active) return;
            if (!mapping(project(), kind, action, keys) || !m_control.application(m_p.application))
            {
                m_actionState->setText(QStringLiteral("von Hand: %1").arg(manual.toHtmlEscaped()));
                return;
            }
            QJsonObject a{ { QStringLiteral("action"), action }, { QStringLiteral("text"), manual } };
            if (keys.isEmpty()) a.insert(QStringLiteral("loose"), value);
            else a.insert(QStringLiteral("arguments"), QJsonObject{ { keys.first(), value } });
            startActions(m_idx, QJsonArray{ a });
        }

        void logAction(const QJsonObject& action, const QString& status, const QString& text)
        {
            QJsonObject entry;
            entry.insert(QStringLiteral("action"), action.value(QStringLiteral("action")));
            entry.insert(QStringLiteral("arguments"), action.value(QStringLiteral("arguments")).toObject());
            entry.insert(QStringLiteral("status"), status);
            entry.insert(QStringLiteral("text"), text);
            entry.insert(QStringLiteral("at"), QDateTime::currentDateTime().toString(Qt::ISODate));
            if (m_run.idx == kTeardown)
            {
                m_p.teardownLog.append(entry);
                return;
            }
            QJsonObject s = stepAt(m_run.idx);
            QJsonArray log = s.value(QStringLiteral("actions")).toArray();
            log.append(entry);
            s.insert(QStringLiteral("actions"), log);
            m_p.steps.replace(m_run.idx, s);
        }

        void nextAction()
        {
            for (;;)
            {
                if (m_run.pos >= m_run.list.size())
                {
                    finishRun({});
                    return;
                }
                QJsonObject a = m_run.list.at(m_run.pos).toObject();
                const QString name = a.value(QStringLiteral("action")).toString();
                const AppControl::Application* app = m_control.application(m_p.application);
                // Filled at the call: whether the run already carries a verdict (§6.4, §7), and the
                // names the protocol of the application has for it. The log shows what was sent.
                a.insert(QStringLiteral("arguments"), argumentsFor(a, app ? app->p : STS_P_MAJOR, m_run.resuming));
                a.remove(QStringLiteral("loose"));
                m_run.list.replace(m_run.pos, a);
                if (!app)
                {
                    actionDone(QStringLiteral("disconnected"), QStringLiteral("keine Anwendung verbunden"));
                    return;
                }
                if (a.value(QStringLiteral("unknown")).toBool() || !m_control.knows(m_p.application, name))
                {
                    actionDone(QStringLiteral("unknown"),
                                 QStringLiteral("%1 kennt diese Aktion nicht").arg(applicationLabel()));
                    return;
                }
                const QStringList flags = flagsOf(name);
                if (m_run.resuming && flags.contains(QLatin1String("first_run_only")))
                {
                    logAction(a, QStringLiteral("skipped"),
                          QStringLiteral("nur im ersten Lauf — beim Fortsetzen wird nicht abgeräumt"));
                    ++m_run.pos;
                    continue;
                }

                // Time limit per call 10 s, in JSON changeable per action as "timeout" in seconds;
                // if the action waits for the human, there is none.
                m_run.cancellable = flags.contains(QLatin1String("waits_for_human"));
                m_run.ended = flags.contains(QLatin1String("ends_application"));
                m_run.oldPid = app->pid;
                const int timeoutMs = m_run.cancellable ? 0 : a.value(QStringLiteral("timeout")).toInt(10) * 1000;
                m_actionState->setText((m_run.cancellable ? QStringLiteral("wartet auf die Anwendung: %1")
                                                          : QStringLiteral("läuft: %1 …")).arg(name.toHtmlEscaped()));
                updateActions();
                const quint64 token = m_run.token;
                // Base folder: root of the project, otherwise the folder of the list — an offer, the application resolves.
                m_control.call(m_p.application, name, a.value(QStringLiteral("arguments")).toObject(),
                                 project().valid() ? project().root : QFileInfo(m_p.path).absolutePath(), timeoutMs,
                                 [this, token](const QString& status, const QString& text) {
                                     if (m_run.active && m_run.token == token) actionDone(status, text);
                                 });
                return;
            }
        }

        // For the window, if the application gave no text. The test log carries the status itself.
        static QString statusLabel(const QString& status)
        {
            if (status == QLatin1String("error")) return QStringLiteral("Fehler");
            if (status == QLatin1String("unknown")) return QStringLiteral("unbekannte Aktion");
            if (status == QLatin1String("invalid")) return QStringLiteral("ungültige Argumente");
            return status;
        }

        void actionDone(const QString& status, const QString& text)
        {
            const QJsonObject a = m_run.list.at(m_run.pos).toObject();
            logAction(a, status, text);
            // If the application ends before its reply is there, that was intended for this action.
            const bool good = status == QLatin1String("ok") || (m_run.ended && status == QLatin1String("disconnected"));
            if (!good)
            {
                finishRun(text.isEmpty() ? statusLabel(status) : text);
                return;
            }
            // test_db.active (test log): the test DB stands after an ok of the setup and is gone
            // after an ok of the teardown — the application never answers ok without a test DB.
            if (status == QLatin1String("ok") && !m_p.testDb.isEmpty() && testDbState() < 0)
            {
                const QString field = a.value(QStringLiteral("field")).toString();
                if (field == QLatin1String("test_db")) m_p.testDb.insert(QStringLiteral("active"), true);
                else if (field == QLatin1String("test_db.end")) m_p.testDb.insert(QStringLiteral("active"), false);
            }
            // A preparation that ran has set something up: the teardown becomes due (again).
            if (status == QLatin1String("ok") && m_run.idx >= 0 && isPreparation(stepAt(m_run.idx)))
            {
                m_prepared = true;
                m_teardownOffered = false;
            }
            if (m_run.ended) m_endByAction = true;
            ++m_run.pos;
            if (m_run.ended && m_run.pos < m_run.list.size())
            {
                m_run.ended = false;
                m_run.waitsForReconnect = true;
                m_reconnectTimer.start(60000);
                m_actionState->setText(QStringLiteral("Anwendung startet neu — warte auf die neue Verbindung …"));
                updateActions();
                continueAfterRestart();
                return;
            }
            nextAction();
        }

        void continueAfterRestart()
        {
            if (!m_run.active || !m_run.waitsForReconnect) return;
            const AppControl::Application* app = m_control.application(m_p.application);
            if (!app || app->pid == m_run.oldPid) return;
            m_run.waitsForReconnect = false;
            m_reconnectTimer.stop();
            nextAction();
        }

        void cancelRun()
        {
            if (!m_run.active) return;
            if (m_run.pos < m_run.list.size())
                logAction(m_run.list.at(m_run.pos).toObject(), QStringLiteral("cancelled"),
                      QStringLiteral("im Tester abgebrochen"));
            finishRun(QStringLiteral("abgebrochen — eine späte Antwort wird verworfen"));
        }

        // error empty = everything carried out. Otherwise the message is shown in red at the item,
        // below it the manual step as text — the run never stops, the verdict stays with the human (§6.3).
        void finishRun(const QString& error)
        {
            const QJsonObject a = m_run.list.at(m_run.pos).toObject();
            const int idx = m_run.idx;
            const int handled = m_run.pos;
            m_run.active = false;
            m_reconnectTimer.stop();
            writeRun();
            if (error.isEmpty())
            {
                m_actionState->setText(handled == 1 ? QStringLiteral("✓ 1 Aktion ausgeführt")
                                                     : QStringLiteral("✓ %1 Aktionen ausgeführt").arg(handled));
            }
            else
            {
                QString manual = a.value(QStringLiteral("text")).toString();
                if (manual.isEmpty() && idx >= 0) manual = stepAt(idx).value(QStringLiteral("text")).toString();
                if (manual.size() > 300) manual = manual.left(300) + QStringLiteral(" …");
                m_actionState->setText(QStringLiteral("<span style='color:#d64545;'>%1: %2</span><br>von Hand: %3")
                    .arg(a.value(QStringLiteral("action")).toString().toHtmlEscaped(), error.toHtmlEscaped(),
                         manual.toHtmlEscaped()));
            }
            updateActions();
            keepStates();
            showStanding();
            if (idx == kTeardown && m_closesAfter) QTimer::singleShot(0, this, &QWidget::close);
        }

        // --- Self-test of the actions -------------------------------------------

        using Check = std::function<void(bool, const QString&)>;

        static bool waitUntil(const std::function<bool()>& finished, int ms)
        {
            QElapsedTimer clock;
            clock.start();
            while (!finished() && clock.elapsed() < ms)
            {
                QCoreApplication::processEvents();
                QThread::msleep(5);
            }
            return finished();
        }

        int findStep(const QString& id) const
        {
            for (int n = 0; n < m_p.steps.size(); ++n)
                if (stepAt(n).value(QStringLiteral("id")).toString() == id) return n;
            return -1;
        }

        QJsonArray triggeredActions(const QString& id) const
        {
            return stepAt(findStep(id)).value(QStringLiteral("actions")).toArray();
        }

        static QString actionList()
        {
            return QStringLiteral(
                "# Aktionen\n\n"
                "**Anwendung:** ControlProbe · **Exe:** `ControlProbe.exe`\n\n"
                "- [ ] **V0 Vorbereiten:** Alles herrichten. `aktion: echo text=\"für alle\"`\n\n"
                "## G. Gruppe\n\n"
                "- [ ] **G0 Vorbereiten:** Vorlage laden, dann Edit an.\n"
                "      `aktion: echo datei=\"asset\\sicht test\\a.lvcomp\"` `aktion: echo an`\n"
                "- [ ] **G1 Eins:** Marke setzen. `aktion: echo zeit=0:20`\n"
                "- [ ] **G2 Zwei:** Wie G0, dazu mehr. `aktion: @G0` `aktion: echo edit=an`\n"
                "- [ ] **G3 Scheitert:** Von Hand zu tun. `aktion: scheitert`\n"
                "- [ ] **G4 Unbekannt:** Auch von Hand. `aktion: gibt_es_nicht`\n"
                "- [ ] **G5 Kreis:** Verweist auf sich. `aktion: @G5`\n"
                "- [ ] **G6 Neustart:** Beendet die Anwendung, danach weiter. `aktion: ende` `aktion: echo nach=neustart`\n"
                "- [ ] **G7 Ohne:** Ein Punkt wie bisher.\n");
        }

        // Block build in the test log, without a connection: stamp as ISO; a resumed run keeps what
        // its test log names (such as the debug exe of a run that an older tester wrote).
        void selfTestBuild(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            const QString own = QDir::fromNativeSeparators(QCoreApplication::applicationFilePath());
            const QString list = d.filePath(QStringLiteral("Build.md"));
            {
                QFile f(list);
                if (!f.open(QIODevice::WriteOnly)) { check(false, QStringLiteral("Build.md schreiben")); return; }
                f.write(QStringLiteral("# Build\n\n**Exe:** `%1`\n\n- [ ] **A1 Eins:** Text.\n- [ ] **A2 Zwei:** Text.\n")
                            .arg(own).toUtf8());
            }
            openList(list, true);
            click(QStringLiteral("✓ Pass"));
            QJsonObject log = readJson(m_logPath);
            const QString stamp = log.value(QStringLiteral("build")).toObject().value(QStringLiteral("exe_timestamp")).toString();
            check(log.value(QStringLiteral("build")).toObject().value(QStringLiteral("exe")).toString() == own
                   && stamp.contains(QLatin1Char('T')) && QDateTime::fromString(stamp, Qt::ISODate).isValid(),
                   QStringLiteral("build im Testlog: Exe der Liste, Stempel als ISO (%1)").arg(stamp));

            check(log.value(QStringLiteral("steps")).toArray().at(0).toObject().value(QStringLiteral("build")).toObject()
                           .value(QStringLiteral("exe")).toString() == own,
                   QStringLiteral("der Build hängt am Urteil: der bewertete Schritt trägt Exe und Stempel"));

            // A run as written by an older tester: build only at the root, plus a verdict on a step
            // that the list no longer knows.
            const QJsonObject foreign{ { QStringLiteral("exe"), QStringLiteral("C:/fremd/Debug/app.exe") },
                                     { QStringLiteral("exe_timestamp"), QStringLiteral("2026-09-01T14:14:08") } };
            log.insert(QStringLiteral("build"), foreign);
            QJsonArray oldSteps = log.value(QStringLiteral("steps")).toArray();
            QJsonObject first = oldSteps.at(0).toObject();
            first.remove(QStringLiteral("build"));
            oldSteps.replace(0, first);
            oldSteps.append(QJsonObject{ { QStringLiteral("id"), QStringLiteral("X9") }, { QStringLiteral("section"), QStringLiteral("A") },
                                             { QStringLiteral("title"), QStringLiteral("Gibt es nicht mehr") },
                                             { QStringLiteral("result"), QStringLiteral("fail") },
                                             { QStringLiteral("remark"), QStringLiteral("alter Befund") } });
            log.insert(QStringLiteral("steps"), oldSteps);
            const QString run = m_logPath;
            check(writeFile(run, QJsonDocument(log).toJson()), QStringLiteral("Testlog mit fremdem build ablegen"));
            openList(list, false);
            check(m_logPath == run && m_p.build == foreign && stepAt(0).value(QStringLiteral("build")).toObject() == foreign,
                   QStringLiteral("fortgesetzter Lauf ohne Verbindung: build bleibt, und das alte Urteil bekommt ihn als seinen"));
            const int orphan = findStep(QStringLiteral("X9"));
            check(m_p.steps.size() == 3 && orphan == 2 && isOrphaned(stepAt(orphan))
                   && stepAt(orphan).value(QStringLiteral("section")).toString() == QStringLiteral("Nicht mehr in der Liste")
                   && countSteps(m_p.steps).fail == 0 && countSteps(m_p.steps).open == 1,
                   QStringLiteral("verwaistes Urteil: bleibt im Lauf, steht am Ende, zählt nicht"));
            showStep(orphan);
            check(m_verdictBtns.first()->isHidden(), QStringLiteral("verwaistes Urteil: lässt sich ansehen, nicht bewerten"));
            showStep(findStep(QStringLiteral("A2")));
            click(QStringLiteral("✓ Pass"));
            log = readJson(run);
            const QJsonArray afterwards = log.value(QStringLiteral("steps")).toArray();
            check(log.value(QStringLiteral("build")).toObject().value(QStringLiteral("exe")).toString() == own
                   && afterwards.at(0).toObject().value(QStringLiteral("build")).toObject() == foreign
                   && afterwards.at(1).toObject().value(QStringLiteral("build")).toObject().value(QStringLiteral("exe")).toString() == own
                   && log.value(QStringLiteral("summary")).toObject().value(QStringLiteral("open")).toInt() == 0,
                   QStringLiteral("zwei Builds in einem Lauf: jedes Urteil behält seinen, die Wurzel nennt den letzten"));
            check(afterwards.size() == 3 && afterwards.at(2).toObject().value(QStringLiteral("orphaned")).toBool()
                   && afterwards.at(2).toObject().value(QStringLiteral("remark")).toString() == QStringLiteral("alter Befund")
                   && log.value(QStringLiteral("summary")).toObject().value(QStringLiteral("fail")).toInt() == 0,
                   QStringLiteral("verwaistes Urteil: steht mit Bemerkung weiter im Testlog"));
        }

        // Settings of a tester up to v0.4.0: taken over once, and left where they are for that tester.
        void selfTestSettings(const QDir& d, const Check& check)
        {
            const QString path = d.filePath(QStringLiteral("einstellungen.ini"));
            QFile::remove(path);
            QSettings s(path, QSettings::IniFormat);
            s.setValue(QStringLiteral("ordner"), QStringLiteral("C:/alt"));
            s.setValue(QStringLiteral("protokoll"), QStringLiteral("C:/alt/L.md"));
            s.setValue(QStringLiteral("geometrie"), QByteArray("g"));
            s.setValue(QStringLiteral("teiler"), QByteArray("t"));
            s.setValue(QStringLiteral("vorn"), true);
            adoptOldSettings(s);
            const bool taken = s.value(QStringLiteral("folder")).toString() == QLatin1String("C:/alt")
                && s.value(QStringLiteral("protocol")).toString() == QLatin1String("C:/alt/L.md")
                && s.value(QStringLiteral("geometry")).toByteArray() == "g" && s.value(QStringLiteral("splitter")).toByteArray() == "t"
                && s.value(QStringLiteral("on_top")).toBool() && s.value(QStringLiteral("ordner")).toString() == QLatin1String("C:/alt");
            s.setValue(QStringLiteral("folder"), QStringLiteral("C:/neu"));
            s.setValue(QStringLiteral("on_top"), false);
            adoptOldSettings(s);
            check(taken && s.value(QStringLiteral("folder")).toString() == QLatin1String("C:/neu") && !s.value(QStringLiteral("on_top")).toBool(),
                   QStringLiteral("Einstellungen: die alten Namen werden einmal übernommen, danach gelten die neuen"));
        }

        // A test log in the German form (testers up to v0.4.0): resumed with everything in it, and
        // written in English. One that both testers wrote has both forms.
        void selfTestOldLog(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            const QString list = d.filePath(QStringLiteral("AltesLog.md"));
            const QString logs = d.filePath(QStringLiteral("sichttest-logs"));
            QDir().mkpath(logs);
            const QString run = QDir(logs).filePath(QStringLiteral("AltesLog_20261001-100000.testlog.json"));
            bool good = writeFile(list, "# AltesLog\n\n- [ ] **A1 Eins:** Text. `action: go x=1`\n- [ ] **A2 Zwei:** Text.\n");
            good = good && writeFile(run, QByteArray(R"({ "protocol": "AltesLog", "started": "2026-10-01T10:00:00",
                "steuerung": { "anwendung": "MyApp", "produkt": "0.4.0", "p": 1, "s": "1.1", "version": "2", "zustand": "getrennt" },
                "zustaende": { "db": { "steht": true, "text": "offen" } },
                "teardown_actions": [ { "aktion": "down", "mit": {}, "status": "frist", "text": "T", "at": "Z" } ],
                "summary": { "pass": 1, "open": 1 },
                "steps": [
                  { "id": "A1", "result": "pass", "aktionen": [ { "aktion": "go", "mit": { "x": "1" } } ], "actions": [
                      { "aktion": "go", "mit": { "mit": "1", "frist": "2" }, "status": "fehler", "text": "t", "at": "z" },
                      { "aktion": "go", "mit": {}, "status": "ausgelassen" }, { "aktion": "go", "mit": {}, "status": "abgebrochen" },
                      { "aktion": "go", "mit": {}, "status": "getrennt" }, { "aktion": "go", "mit": {}, "status": "unbekannt" },
                      { "aktion": "go", "mit": {}, "status": "ungueltig" }, { "aktion": "go", "mit": {}, "status": "ok" },
                      { "action": "go", "arguments": {}, "status": "timeout" } ] },
                  { "id": "A2", "result": "open" },
                  { "id": "X1", "result": "fail", "remark": "alt", "verwaist": true, "aktionen": [ { "aktion": "go", "mit": {} } ] } ] })"));
            check(good, QStringLiteral("Testlog eines älteren Testers angelegt"));
            openList(list, false);
            const bool resumed = QFileInfo(m_logPath) == QFileInfo(run) && isOrphaned(stepAt(2));
            showStep(1);
            click(QStringLiteral("✓ Pass"));
            const QJsonObject log = readJson(run);
            const QJsonArray steps = log.value(QStringLiteral("steps")).toArray();
            const QJsonArray actions = steps.at(0).toObject().value(QStringLiteral("actions")).toArray();
            QStringList status;
            for (const QJsonValue& v : actions) status.append(v.toObject().value(QStringLiteral("status")).toString());
            const QJsonObject first = actions.at(0).toObject();
            check(resumed && status.join(QLatin1Char(' ')) == QLatin1String("error skipped cancelled disconnected unknown invalid ok timeout")
                   && first.value(QStringLiteral("action")).toString() == QLatin1String("go")
                   && first.value(QStringLiteral("arguments")).toObject() == QJsonObject{ { QStringLiteral("mit"), QStringLiteral("1") }, { QStringLiteral("frist"), QStringLiteral("2") } }
                   && first.value(QStringLiteral("text")).toString() == QLatin1String("t") && first.value(QStringLiteral("at")).toString() == QLatin1String("z"),
                   QStringLiteral("altes Testlog: ausgelöste Aktionen mit englischen Schlüsseln und Status, Argumente unverändert (%1)").arg(status.join(QLatin1Char(' '))));
            const QJsonObject control = log.value(QStringLiteral("control")).toObject();
            const QJsonObject db = log.value(QStringLiteral("states")).toObject().value(QStringLiteral("db")).toObject();
            const QJsonObject down = log.value(QStringLiteral("teardown_actions")).toArray().at(0).toObject();
            check(control.value(QStringLiteral("application")).toString() == QLatin1String("MyApp") && control.value(QStringLiteral("product")).toString() == QLatin1String("0.4.0")
                   && control.value(QStringLiteral("state")).toString() == QLatin1String("disconnected") && control.size() == 6
                   && db.value(QStringLiteral("standing")).toBool() && db.value(QStringLiteral("text")).toString() == QLatin1String("offen")
                   && down.value(QStringLiteral("action")).toString() == QLatin1String("down") && down.value(QStringLiteral("status")).toString() == QLatin1String("timeout")
                   && steps.at(2).toObject().value(QStringLiteral("orphaned")).toBool() && steps.at(2).toObject().value(QStringLiteral("remark")).toString() == QLatin1String("alt"),
                   QStringLiteral("altes Testlog: control, states, teardown_actions und orphaned übernommen"));
            const QByteArray text = QJsonDocument(log).toJson();
            QStringList german;
            for (const char* key : { "steuerung", "anwendung", "produkt", "zustand", "zustaende", "steht", "aktion", "aktionen", "verwaist" })
                if (text.contains(QByteArray("\"") + key + "\":")) german.append(QLatin1String(key));
            check(german.isEmpty() && steps.at(0).toObject().value(QStringLiteral("step_actions")).toArray().size() == 1,
                   QStringLiteral("altes Testlog: weitergeschrieben ohne deutsche Schlüssel (%1)").arg(german.join(QLatin1Char(' '))));
        }

        // Result DB, statistics and viewing an older run (§6.6).
        void selfTestResults(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            auto bytes = [](const QString& path) {
                QFile f(path);
                return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            };
            const QString storage = d.filePath(QStringLiteral("sichttest-logs"));
            const QString list = d.filePath(QStringLiteral("Selbsttest.md"));

            // 1. What the first tests wrote is in the DB of the storage.
            QList<result::RunRow> l = result::runs(storage, QStringLiteral("Selbsttest"));
            check(l.size() == 1 && l.first().pass == 2 && l.first().fail == 1 && l.first().skip == 1 && l.first().open == 0
                   && !l.first().logFile.contains(QLatin1Char('/')) && !l.first().logFile.contains(QLatin1Char('\\')),
                   QStringLiteral("Ergebnis-DB: der Lauf steht mit seiner Summe darin, log_file ist der Dateiname"));
            QHash<QString, result::LatestResult> latest = result::latestResults(storage);
            check(latest.value(QStringLiteral("B1")).result == QLatin1String("fail") && !latest.contains(QStringLiteral("P4")),
                   QStringLiteral("Ergebnis-DB: letztes verifiziertes Ergebnis je Schritt; übersprungen zählt nicht"));
            check(latest.value(QStringLiteral("X9")).result == QLatin1String("fail")
                   && latest.value(QStringLiteral("X9")).buildStamp == QLatin1String("2026-09-01T14:14:08"),
                   QStringLiteral("Ergebnis-DB: ein verwaistes Urteil wird gespiegelt, mit dem Build am Urteil"));

            // 2. The DB of an older tester: full paths, a storage that was copied once, a run whose test
            // log is gone. It is only read; the runs come from their test logs.
            result::shutdown();
            const QString old = d.filePath(QStringLiteral("db-alt"));
            QDir(old).removeRecursively();
            QDir().mkpath(old);
            const QString oldDb = QDir(old).filePath(QStringLiteral("testergebnisse.sqlite"));
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("selbsttest_alt"));
                db.setDatabaseName(oldDb);
                bool good = db.open();
                QSqlQuery q(db);
                good = good && q.exec(QStringLiteral("CREATE TABLE testlauf (lauf_id INTEGER PRIMARY KEY AUTOINCREMENT, protokoll TEXT,"
                    " log_datei TEXT NOT NULL UNIQUE)"));
                good = good && q.exec(QStringLiteral("INSERT INTO testlauf (protokoll, log_datei) VALUES"
                    " ('Liste', 'C:/alt/Testlogs/Liste_20260613-122846.testlog.json'),"
                    " ('Liste', 'D:\\kopie\\Testlogs\\Liste_20260613-122846.testlog.json'),"
                    " ('Liste', 'Liste_20260901-101010.testlog.json'),"
                    " ('Liste', 'Liste_20260101-000000.testlog.json')"));
                const auto oldLog = [&](const char* stamp, const char* text) {
                    return writeFile(QDir(old).filePath(QStringLiteral("Liste_%1.testlog.json").arg(QLatin1String(stamp))), QByteArray(text));
                };
                good = good && oldLog("20260613-122846", R"({ "protocol": "Liste", "started": "2026-06-13T12:28:46",
                    "build": { "exe_timestamp": "2026-06-01T08:00:00" }, "summary": { "pass": 0, "fail": 1, "open": 4 },
                    "steps": [ { "id": "a-01", "result": "fail" } ] })");
                good = good && oldLog("20260901-101010", R"({ "protocol": "Liste", "started": "2026-09-01T10:10:10",
                    "build": { "exe_timestamp": "2026-09-01T14:14:08" }, "summary": { "pass": 1, "fail": 0, "open": 6 },
                    "steps": [ { "id": "a-02", "result": "pass" } ] })");
                good = good && oldLog("20260902-000000", R"({ "protocol": "Liste", "started": "2026-09-02T00:00:00",
                    "summary": { "pass": 1 }, "steps": [ { "id": "a-03", "result": "pass" } ] })");
                check(good, QStringLiteral("Ergebnis-DB: Ablage eines älteren Testers angelegt"));
                db.close();
            }
            QSqlDatabase::removeDatabase(QStringLiteral("selbsttest_alt"));
            const QByteArray oldDbBefore = bytes(oldDb);
            l = result::runs(old, QStringLiteral("Liste"));
            check(l.size() == 2 && l.first().logFile == QLatin1String("Liste_20260901-101010.testlog.json") && l.first().pass == 1
                   && l.last().logFile == QLatin1String("Liste_20260613-122846.testlog.json") && l.last().fail == 1,
                   QStringLiteral("Ergebnis-DB: die neue entsteht aus den Testlogs der Läufe, die die alte kennt — jeder einmal, sonst keiner (%1)").arg(l.size()));
            latest = result::latestResults(old);
            check(latest.value(QStringLiteral("a-01")).result == QLatin1String("fail") && !latest.contains(QStringLiteral("a-03"))
                   && latest.value(QStringLiteral("a-02")).buildStamp == QLatin1String("2026-09-01T14:14:08"),
                   QStringLiteral("Ergebnis-DB: letzte Ergebnisse der übernommenen Läufe; ohne Build am Urteil gilt der des Laufs"));
            // The older tester goes on writing into its DB: its new run is there after the next opening.
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("selbsttest_alt"));
                db.setDatabaseName(oldDb);
                bool good = !oldDbBefore.isEmpty() && bytes(oldDb) == oldDbBefore && db.open();
                QSqlQuery q(db);
                good = good && q.exec(QStringLiteral("INSERT INTO testlauf (protokoll, log_datei) VALUES ('Spät', 'Spaet_20260903-000000.testlog.json')"));
                db.close();
                good = good && writeFile(QDir(old).filePath(QStringLiteral("Spaet_20260903-000000.testlog.json")),
                    QStringLiteral("{ \"protocol\": \"Spät\", \"started\": \"2026-09-03T00:00:00\", \"steps\": [ { \"id\": \"s\", \"result\": \"pass\" } ] }").toUtf8());
                result::shutdown();
                check(good && result::runs(old, QStringLiteral("Spät")).size() == 1 && result::runs(old, QStringLiteral("Liste")).size() == 2,
                       QStringLiteral("Ergebnis-DB: die alte bleibt Byte für Byte; was ein älterer Tester danach einträgt, kommt beim nächsten Öffnen dazu"));
            }
            QSqlDatabase::removeDatabase(QStringLiteral("selbsttest_alt"));

            // 3. Mirroring hits the row that is there (no second run); preparations stay out.
            const QJsonObject log{
                { QStringLiteral("protocol"), QStringLiteral("Liste") }, { QStringLiteral("started"), QStringLiteral("2026-09-01T10:10:10") },
                { QStringLiteral("build"), QJsonObject{ { QStringLiteral("exe_timestamp"), QStringLiteral("2026-10-10T20:00:00") } } },
                { QStringLiteral("summary"), QJsonObject{ { QStringLiteral("pass"), 1 }, { QStringLiteral("fail"), 1 }, { QStringLiteral("open"), 5 } } },
                { QStringLiteral("steps"), QJsonArray{
                      QJsonObject{ { QStringLiteral("id"), QStringLiteral("V0") }, { QStringLiteral("kind"), QStringLiteral("prep") }, { QStringLiteral("result"), QStringLiteral("prep") } },
                      QJsonObject{ { QStringLiteral("id"), QStringLiteral("a-02") }, { QStringLiteral("result"), QStringLiteral("fail") },
                                   { QStringLiteral("build"), QJsonObject{ { QStringLiteral("exe_timestamp"), QStringLiteral("2026-10-09T09:09:09") } } } } } } };
            const QString error = result::mirror(QDir(old).filePath(QStringLiteral("LISTE_20260901-101010.testlog.json")), log);
            l = result::runs(old, QStringLiteral("Liste"));
            latest = result::latestResults(old);
            bool withoutV0 = true;
            const QList<result::StepSum> sums = result::stepSums(old);
            for (const result::StepSum& s : sums) withoutV0 = withoutV0 && s.id != QLatin1String("V0");
            check(error.isEmpty() && l.size() == 2 && l.first().fail == 1 && withoutV0
                   && latest.value(QStringLiteral("a-02")).result == QLatin1String("fail")
                   && latest.value(QStringLiteral("a-02")).buildStamp == QLatin1String("2026-10-09T09:09:09"),
                   QStringLiteral("Ergebnis-DB: Spiegeln findet den Lauf über den Namen (ohne Groß/Klein), Vorbereitungen nicht, Build am Urteil gilt (»%1«)").arg(error));

            // 3b. The last result is the newest verdict: a fail of today in an old, resumed run takes
            // precedence over a pass from a run that began later.
            {
                auto run = [](const char* started, const char* result, const char* rated) {
                    QJsonObject s{ { QStringLiteral("id"), QStringLiteral("z-01") }, { QStringLiteral("result"), QLatin1String(result) } };
                    if (*rated) s.insert(QStringLiteral("rated_at"), QLatin1String(rated));
                    return QJsonObject{ { QStringLiteral("protocol"), QStringLiteral("Zeit") }, { QStringLiteral("started"), QLatin1String(started) },
                                        { QStringLiteral("steps"), QJsonArray{ s } } };
                };
                const QString f1 = result::mirror(QDir(old).filePath(QStringLiteral("Zeit_20260901-100000.testlog.json")),
                                                      run("2026-09-01T10:00:00", "fail", "2026-10-11T12:00:00"));
                const QString f2 = result::mirror(QDir(old).filePath(QStringLiteral("Zeit_20261001-100000.testlog.json")),
                                                      run("2026-10-01T10:00:00", "pass", "2026-10-02T08:00:00"));
                const result::LatestResult z1 = result::latestResults(old).value(QStringLiteral("z-01"));
                // Without a verdict time in the newer run its start counts — that is before the fail of today.
                const QString f3 = result::mirror(QDir(old).filePath(QStringLiteral("Zeit_20261001-100000.testlog.json")),
                                                      run("2026-10-01T10:00:00", "pass", ""));
                const result::LatestResult z2 = result::latestResults(old).value(QStringLiteral("z-01"));
                check(f1.isEmpty() && f2.isEmpty() && f3.isEmpty()
                       && z1.result == QLatin1String("fail") && z1.rated == QLatin1String("2026-10-11T12:00:00")
                       && z1.started == QLatin1String("2026-09-01T10:00:00") && z1.when().startsWith(QLatin1String("2026-10-11"))
                       && z2.result == QLatin1String("fail"),
                       QStringLiteral("Ergebnis-DB: das letzte Ergebnis ist das jüngste Urteil (rated_at), nicht das aus dem zuletzt begonnenen Lauf (»%1«)").arg(f1 + f2 + f3));
            }

            // 4. Statistics and viewing: the finished run of the first list.
            setFolder(d.absolutePath(), list);
            m_statisticsInTest = true;
            showStatistics(false);
            const QString finished = m_statRuns && m_statRuns->rowCount() == 1 ? QDir(storage).filePath(m_statRuns->item(0, 7)->text()) : QString();
            check(!finished.isEmpty() && m_statSteps->rowCount() == 4 && m_statSteps->item(0, 0)->text().startsWith(QLatin1String("B1"))
                   && m_statSummary->text().contains(QStringLiteral("1 Läufe (1 abgeschlossen)")),
                   QStringLiteral("Statistik: ein Lauf, vier Schritte, der Fail zuerst"));
            const QByteArray before = bytes(finished);
            m_statRuns->selectRow(0);
            openChosenRun();
            check(m_viewOnly && QFileInfo(m_logPath) == QFileInfo(finished) && m_headline->text().contains(QStringLiteral("(nur ansehen)"))
                   && !m_viewNotice->isHidden() && m_resumeBtn->text() == QStringLiteral("Diesen Lauf bearbeiten")
                   && stepAt(2).value(QStringLiteral("remark")).toString() == QStringLiteral("flackert beim Wechsel"),
                   QStringLiteral("älterer Lauf: öffnet zum Ansehen, mit seinen Urteilen und Bemerkungen"));
            showStep(0);
            click(QStringLiteral("✗ Fail"));
            m_remark->setPlainText(QStringLiteral("darf nicht ankommen"));
            showStep(2);
            check(m_verdictBtns.first()->isHidden() && m_remark->isReadOnly() && bytes(finished) == before
                   && result::runs(storage, QStringLiteral("Selbsttest")).size() == 1,
                   QStringLiteral("älterer Lauf: beim Ansehen wird nichts geschrieben, weder Testlog noch DB"));
            click(QStringLiteral("Zurück zum aktuellen Lauf"));
            check(!m_viewOnly && m_viewNotice->isHidden() && QFileInfo(m_logPath) != QFileInfo(finished),
                   QStringLiteral("älterer Lauf: »Zurück zum aktuellen Lauf« öffnet wieder den aktuellen"));

            // An older run with open steps can be resumed from viewing.
            click(QStringLiteral("✓ Pass"));
            const QString openRun = m_logPath;
            openList(list, true);
            showStatistics(false);
            int line = -1;
            for (int r = 0; r < m_statRuns->rowCount(); ++r)
                if (m_statRuns->item(r, 7)->text() == QFileInfo(openRun).fileName()) line = r;
            m_statRuns->selectRow(line);
            openChosenRun();
            const bool offered = m_viewOnly && m_resumeBtn->text() == QStringLiteral("Diesen Lauf fortsetzen");
            click(QStringLiteral("Diesen Lauf fortsetzen"));
            showStep(findStep(QStringLiteral("P4")));
            click(QStringLiteral("↷ Überspringen"));
            check(m_statRuns->rowCount() == 2 && line >= 0 && offered && !m_viewOnly
                   && readJson(openRun).value(QStringLiteral("summary")).toObject().value(QStringLiteral("skip")).toInt() == 1,
                   QStringLiteral("älterer Lauf mit offenen Schritten: »Diesen Lauf fortsetzen« macht ihn bearbeitbar"));

            // 5. Reading older test logs: what is in the storage and missing in the DB is added on the
            // button — not by itself, and without touching the test log.
            const QString legacyLog = QDir(storage).filePath(QStringLiteral("Altlast_20250101-000000.testlog.json"));
            writeFile(legacyLog, QByteArray(R"({ "protocol": "Altlast", "started": "2025-01-01T00:00:00",
                "summary": { "pass": 1, "fail": 0, "skip": 0, "open": 0 },
                "steps": [ { "id": "alt-01", "title": "Alt", "result": "pass" } ] })"));
            writeFile(QDir(storage).filePath(QStringLiteral("Kaputt_20250101-000000.testlog.json")), "kein json");
            const QByteArray oldBefore = bytes(legacyLog);
            showStatistics(false);
            const bool notByItself = result::runs(storage, QStringLiteral("Altlast")).isEmpty();
            const int readBack = importOlder();
            const QList<result::RunRow> olds = result::runs(storage, QStringLiteral("Altlast"));
            check(notByItself && readBack == 1 && olds.size() == 1 && olds.first().pass == 1
                   && result::latestResults(storage).value(QStringLiteral("alt-01")).result == QLatin1String("pass")
                   && m_statNotice->text().contains(QStringLiteral("1 Testlog eingelesen"))
                   && m_statNotice->text().contains(QStringLiteral("1 nicht lesbar")) && bytes(legacyLog) == oldBefore,
                   QStringLiteral("Ältere Testlogs einlesen: nur auf den Knopf, das Testlog bleibt Byte für Byte, Unlesbares wird übergangen (gelesen %1)").arg(readBack));
            check(importOlder() == 0 && m_statNotice->text().contains(QStringLiteral("Nichts einzulesen"))
                   && result::runs(storage, QStringLiteral("Altlast")).size() == 1,
                   QStringLiteral("Ältere Testlogs einlesen: ein zweiter Klick liest nichts doppelt"));
        }

        // Archive of findings and editing a finished run (§6.8).
        void selfTestArchive(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            const QString list = d.filePath(QStringLiteral("Archiv.md"));
            check(writeFile(list, QByteArray("# Archiv\n\n- [ ] **A1 Eins:** Text.\n- [ ] **A2 Zwei:** Text.\n")),
                   QStringLiteral("Archiv.md schreiben"));
            const QDir storage(d.filePath(QStringLiteral("sichttest-logs")));
            auto archive = [this](int idx) { return stepAt(idx).value(QStringLiteral("history")).toArray(); };
            auto images = [this](int idx) { return stepAt(idx).value(QStringLiteral("screenshots")).toArray(); };
            QImage image(40, 30, QImage::Format_RGB32);
            image.fill(Qt::blue);

            openList(list, true);
            m_remark->setPlainText(QStringLiteral("erster Befund"));
            attachImage(image);
            const QString imageOne = images(0).at(0).toString();
            click(QStringLiteral("✗ Fail"));
            check(archive(0).isEmpty() && m_history->isHidden(),
                   QStringLiteral("Befund-Archiv: das erste Urteil archiviert nichts"));

            // Rated again with another text: the old finding moves to the archive with its image.
            showStep(0);
            m_remark->setPlainText(QStringLiteral("zweiter Befund"));
            click(QStringLiteral("✓⚠ Pass mit Befund"));
            QJsonObject h = archive(0).at(0).toObject();
            check(archive(0).size() == 1 && h.value(QStringLiteral("result")).toString() == QLatin1String("fail")
                   && h.value(QStringLiteral("remark")).toString() == QLatin1String("erster Befund")
                   && h.value(QStringLiteral("screenshots")).toArray() == QJsonArray{ imageOne }
                   && QDateTime::fromString(h.value(QStringLiteral("archived")).toString(), Qt::ISODate).isValid()
                   && !h.value(QStringLiteral("rated")).toString().isEmpty() && h.contains(QStringLiteral("build"))
                   && stepAt(0).value(QStringLiteral("result")).toString() == QLatin1String("pass_remark")
                   && stepAt(0).value(QStringLiteral("remark")).toString() == QLatin1String("zweiter Befund") && images(0).isEmpty(),
                   QStringLiteral("Befund-Archiv: Neubewerten mit geändertem Text heftet den alten Befund ab — Urteil, Bemerkung, Bild, Build"));

            // The counter of the images goes on over the archive, even if the old file is missing.
            QFile::remove(storage.filePath(imageOne));
            showStep(0);
            attachImage(image);
            const QString imageTwo = images(0).at(0).toString();
            check(imageOne.endsWith(QLatin1String("_A1_1.png")) && imageTwo.endsWith(QLatin1String("_A1_2.png"))
                   && archive(0).size() == 1,
                   QStringLiteral("Befund-Archiv: das nächste Bild nimmt die nächste Nummer (%1), ein Bild allein archiviert nichts").arg(imageTwo));
            showStep(1);
            showStep(0);
            check(archive(0).size() == 1, QStringLiteral("Befund-Archiv: Hin- und Herblättern ohne Änderung archiviert nichts"));

            // The button: field empty, verdict stays; a second click finds nothing more.
            click(QStringLiteral("🗄 Archivieren"));
            h = archive(0).at(1).toObject();
            check(archive(0).size() == 2 && h.value(QStringLiteral("result")).toString() == QLatin1String("pass_remark")
                   && h.value(QStringLiteral("remark")).toString() == QLatin1String("zweiter Befund")
                   && h.value(QStringLiteral("screenshots")).toArray() == QJsonArray{ imageTwo }
                   && stepAt(0).value(QStringLiteral("result")).toString() == QLatin1String("pass_remark")
                   && stepAt(0).value(QStringLiteral("remark")).toString().isEmpty() && images(0).isEmpty()
                   && m_remark->toPlainText().isEmpty() && m_images->count() == 0
                   && !m_history->isHidden() && m_history->text().contains(QStringLiteral("2 archivierte Befunde"))
                   && m_history->text().indexOf(QStringLiteral("zweiter Befund")) < m_history->text().indexOf(QStringLiteral("erster Befund")),
                   QStringLiteral("Befund-Archiv: »Archivieren« leert das Feld, das Urteil bleibt, die Zeile nennt den jüngsten zuerst"));
            click(QStringLiteral("🗄 Archivieren"));
            check(archive(0).size() == 2, QStringLiteral("Befund-Archiv: ohne Bemerkung und Bild gibt es nichts zu archivieren"));

            // A difference only in the leading or trailing blanks is no change (as in the test log of an older tester).
            showStep(1);
            m_remark->setPlainText(QStringLiteral("mit Rand"));
            click(QStringLiteral("✓ Pass"));
            QJsonObject two = stepAt(1);
            two.insert(QStringLiteral("remark"), QStringLiteral("mit Rand \n"));
            m_p.steps.replace(1, two);
            showStep(1);
            showStep(0);
            check(archive(1).isEmpty(), QStringLiteral("Befund-Archiv: eine Bemerkung, die sich nur im Rand unterscheidet, wird nicht archiviert"));

            const QString finished = m_logPath;
            const QJsonObject log = readJson(finished);
            QFile rf(reportPath());
            const QString report = rf.open(QIODevice::ReadOnly) ? QString::fromUtf8(rf.readAll()) : QString();
            const qsizetype header = report.indexOf(QStringLiteral("## 🗄 Historie"));
            check(log.value(QStringLiteral("steps")).toArray().at(0).toObject().value(QStringLiteral("history")).toArray().size() == 2
                   && header >= 0 && report.indexOf(QStringLiteral("zweiter Befund"), header) > header
                   && report.indexOf(QStringLiteral("zweiter Befund"), header) < report.indexOf(QStringLiteral("erster Befund"), header)
                   && report.indexOf(imageOne, header) > header,
                   QStringLiteral("Befund-Archiv: Testlog und Report tragen die Historie, im Report der jüngste zuerst"));

            // A finished run can be edited from viewing; the old verdict stays in the archive.
            openList(list, true);
            showStatistics(false);
            int line = -1;
            for (int r = 0; m_statRuns && r < m_statRuns->rowCount(); ++r)
                if (m_statRuns->item(r, 7)->text() == QFileInfo(finished).fileName()) line = r;
            if (line < 0) { check(false, QStringLiteral("abgeschlossener Lauf: steht in der Statistik")); return; }
            m_statRuns->selectRow(line);
            openChosenRun();
            const bool viewed = m_viewOnly && m_archiveBtn->isHidden();
            click(QStringLiteral("Diesen Lauf bearbeiten"));
            showStep(1);
            m_remark->setPlainText(QStringLiteral("doch nicht"));
            click(QStringLiteral("✗ Fail"));
            const QJsonObject afterwards = readJson(finished).value(QStringLiteral("steps")).toArray().at(1).toObject();
            check(viewed && !m_viewOnly && m_headline->text().contains(QStringLiteral("wieder geöffnet"))
                   && QFileInfo(m_logPath) == QFileInfo(finished)
                   && afterwards.value(QStringLiteral("result")).toString() == QLatin1String("fail")
                   && afterwards.value(QStringLiteral("history")).toArray().size() == 1
                   && afterwards.value(QStringLiteral("history")).toArray().at(0).toObject().value(QStringLiteral("result")).toString() == QLatin1String("pass")
                   && readJson(finished).value(QStringLiteral("summary")).toObject().value(QStringLiteral("fail")).toInt() == 1,
                   QStringLiteral("abgeschlossener Lauf: »Diesen Lauf bearbeiten« öffnet ihn wieder, das überschriebene Urteil steht im Archiv"));

            // A verdict gives way to another, the text stays: the old verdict is in the archive,
            // remark and images stay at the step.
            attachImage(image);
            click(QStringLiteral("✓⚠ Pass mit Befund"));
            h = archive(1).last().toObject();
            check(archive(1).size() == 2 && h.value(QStringLiteral("result")).toString() == QLatin1String("fail")
                   && h.value(QStringLiteral("remark")).toString() == QLatin1String("doch nicht")
                   && h.value(QStringLiteral("screenshots")).toArray().isEmpty() && h.contains(QStringLiteral("build"))
                   && stepAt(1).value(QStringLiteral("remark")).toString() == QLatin1String("doch nicht") && images(1).size() == 1,
                   QStringLiteral("Befund-Archiv: Urteilswechsel bei gleichem Text heftet das alte Urteil ab, Bemerkung und Bild bleiben am Schritt"));
            click(QStringLiteral("✓⚠ Pass mit Befund"));
            check(archive(1).size() == 2, QStringLiteral("Befund-Archiv: dasselbe Urteil noch einmal archiviert nichts"));
            // A verdict without a remark and image is not lost either, also when it is taken back.
            showStep(0);
            click(QStringLiteral("✓ Pass"));
            h = archive(0).last().toObject();
            const bool withoutText = archive(0).size() == 3 && h.value(QStringLiteral("result")).toString() == QLatin1String("pass_remark")
                                  && h.value(QStringLiteral("remark")).toString().isEmpty();
            click(QStringLiteral("○ Offen"));
            check(withoutText && archive(0).size() == 4 && archive(0).last().toObject().value(QStringLiteral("result")).toString() == QLatin1String("pass")
                   && readJson(finished).value(QStringLiteral("steps")).toArray().at(0).toObject().value(QStringLiteral("history")).toArray().size() == 4,
                   QStringLiteral("Befund-Archiv: ein Urteil ohne Bemerkung bleibt beim Wechsel und beim Zurücknehmen in der Historie"));
        }

        // Retest indicator, »Unkritische überspringen« (skip uncritical) and the list selection (§6.7).
        void selfTestIndicator(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            // 1. The calculation alone.
            indicator::Weighting g;
            g.active = true;
            g.manual = QJsonDocument::fromJson(QByteArray(R"({
                "auto_weight": 0.5,
                "retest_steps": { "s-nach": "Fix prüfen" },
                "areas": { "tag":  { "weight": 0.8, "changed": "2026-09-02", "note": "tageweise" },
                           "uhr":  { "weight": 0.9, "changed": "2026-09-01T15:00:00" },
                           "leise": { "weight": 0.2, "changed": "2026-09-02" },
                           "eigen": { "weight": 0.1, "changed": "2026-01-01", "auto_weight": 0.7 } } })")).object();
            g.git = QJsonDocument::fromJson(QByteArray(R"({
                "areas": { "code":  { "changed": "2026-09-01T16:00:00+02:00", "commit": "abc", "file": "a.cpp" },
                           "alt":   { "changed": "2026-08-01T16:00:00+02:00" },
                           "eigen": { "changed": "2026-09-05T10:00:00+02:00" } } })")).object();
            const QHash<QString, result::LatestResult> latest{
                { QStringLiteral("s-fail"), { QStringLiteral("fail"), QStringLiteral("2026-09-01T10:00:00"), QStringLiteral("2026-09-01T14:00:00") } },
                { QStringLiteral("s-nach"), { QStringLiteral("pass"), QStringLiteral("2026-09-01T10:00:00"), QStringLiteral("2026-09-01T14:00:00") } },
                { QStringLiteral("s-pass"), { QStringLiteral("pass"), QStringLiteral("2026-09-01T10:00:00"), QStringLiteral("2026-09-01T14:00:00") } },
                { QStringLiteral("s-spaet"), { QStringLiteral("pass_remark"), QStringLiteral("2026-09-02T10:00:00"), QStringLiteral("2026-09-02T09:00:00") } },
                // Like s-pass, but rated only on 3 September in the old run.
                { QStringLiteral("s-fort"), { QStringLiteral("pass"), QStringLiteral("2026-09-01T10:00:00"), QStringLiteral("2026-09-01T14:00:00"),
                                              QStringLiteral("2026-09-03T09:00:00") } } };
            auto u = [&](const char* id, const QStringList& areas, bool prep = false) {
                QJsonObject s{ { QStringLiteral("id"), QLatin1String(id) }, { QStringLiteral("areas"), QJsonArray::fromStringList(areas) } };
                if (prep) s.insert(QStringLiteral("kind"), QStringLiteral("prep"));
                return indicator::rate(s, g, latest).u;
            };
            check(u("s-neu", {}) == 1.0 && u("s-fail", {}) == 1.0 && u("s-nach", {}) == 1.0 && u("s-prep", {}, true) == 0.0,
                   QStringLiteral("Indikator: nie verifiziert, letzter Fail und retest_steps sind 1,0; eine Vorbereitung ist 0"));
            check(u("s-pass", { QStringLiteral("tag") }) == 0.8 && u("s-spaet", { QStringLiteral("tag") }) == 0.0
                   && u("s-pass", { QStringLiteral("leise"), QStringLiteral("tag") }) == 0.8,
                   QStringLiteral("Indikator: Hand-Schicht tageweise — Änderung nach dem Tag des Laufs zählt, am selben Tag nicht; das höchste Gewicht gilt"));
            {
                const QJsonObject resumedStep{ { QStringLiteral("id"), QStringLiteral("s-fort") },
                                        { QStringLiteral("areas"), QJsonArray{ QStringLiteral("tag") } } };
                check(u("s-fort", { QStringLiteral("tag") }) == 0.0 && u("s-pass", { QStringLiteral("tag") }) == 0.8
                       && indicator::rate(resumedStep, g, latest).why.contains(QStringLiteral("2026-09-03")),
                       QStringLiteral("Indikator: Hand-Schicht misst gegen den Tag des Urteils, nicht den Start des Laufs; ohne Urteilszeit gilt der Start"));
            }
            check(u("s-pass", { QStringLiteral("uhr") }) == 0.9 && u("s-spaet", { QStringLiteral("uhr") }) == 0.0,
                   QStringLiteral("Indikator: Hand-Schicht mit Uhrzeit — verglichen wird gegen den Build am Urteil"));
            check(u("s-pass", { QStringLiteral("code") }) == 0.5 && u("s-pass", { QStringLiteral("alt") }) == 0.0
                   && u("s-pass", { QStringLiteral("eigen") }) == 0.7 && u("s-pass", { QStringLiteral("tag"), QStringLiteral("code") }) == 0.8,
                   QStringLiteral("Indikator: git-Schicht hebt auf auto_weight (Area vor Wurzel), ältere Commits nicht, und senkt nie"));
            check(indicator::badge(0.7) == QStringLiteral("🔴") && indicator::badge(0.3) == QStringLiteral("🟡")
                   && indicator::badge(0.29).isEmpty() && u("s-pass", {}) == 0.0,
                   QStringLiteral("Indikator: 🔴 ab 0,7, 🟡 ab 0,3, darunter unkritisch"));
            g.active = false;
            check(u("s-neu", {}) < 0.0, QStringLiteral("Indikator: ohne gewichtung in der Projektdatei gibt es keinen"));

            // 2. In the window: a project with a weighting in two files.
            const QDir projectDir(d.filePath(QStringLiteral("projekt-ind")));
            QDir(projectDir.absolutePath()).removeRecursively();
            const QString list = projectDir.filePath(QStringLiteral("listen/ind.testprotokoll.json"));
            bool written = writeFile(projectDir.filePath(QStringLiteral(".sichttest/sichttest.projekt.json")), QByteArray(R"({
                "schema": 1, "listen": [ { "ordner": "listen" } ],
                "gewichtung": { "hand": [ "gew/eins.json", "gew/zwei.json", "gew/fehlt.json" ], "git": [ "gew/git.json" ] } })"));
            written = written && writeFile(projectDir.filePath(QStringLiteral("gew/eins.json")), QByteArray(R"({
                "areas": { "a": { "weight": 0.2, "changed": "2099-01-01" }, "b": { "weight": 0.2, "changed": "2099-01-01" } } })"));
            written = written && writeFile(projectDir.filePath(QStringLiteral("gew/zwei.json")), QByteArray(R"({
                "areas": { "a": { "weight": 0.8, "changed": "2099-01-01", "note": "zweite Datei" } } })"));
            written = written && writeFile(list, QByteArray(R"({
                "title": "Indikator", "steps": [
                  { "id": "i-01", "section": "A", "title": "Eins", "text": "…", "areas": ["a"] },
                  { "id": "i-02", "section": "A", "title": "Zwei", "text": "…", "areas": ["b"] },
                  { "id": "i-03", "section": "A", "title": "Drei", "text": "…", "areas": [] } ] })"));
            check(written, QStringLiteral("Indikator: Projekt mit Gewichtung angelegt"));
            m_withoutAsking = true;
            result::shutdown();
            setFolder(projectDir.filePath(QStringLiteral("listen")), list);
            check(m_weighting.active && m_urgencies.value(QStringLiteral("i-01")).u == 1.0
                   && entry(0) && entry(0)->text().contains(QStringLiteral("🔴"))
                   && !m_why->isHidden() && m_why->text().contains(QStringLiteral("noch nie verifiziert"))
                   && !m_autoSkip->isHidden() && !m_autoSkip->isEnabled()
                   && m_combo->itemText(0).contains(QStringLiteral("3🔴")),
                   QStringLiteral("Indikator im Fenster: neue Liste — drei 🔴, Begründung am Schritt, Listenwahl zählt mit"));
            click(QStringLiteral("✓ Pass"));
            click(QStringLiteral("✓ Pass"));
            click(QStringLiteral("✓ Pass"));
            setFolder(projectDir.filePath(QStringLiteral("listen")), list);
            check(m_urgencies.value(QStringLiteral("i-01")).u == 0.8 && m_urgencies.value(QStringLiteral("i-02")).u == 0.2
                   && m_urgencies.value(QStringLiteral("i-03")).u == 0.0
                   && m_urgencies.value(QStringLiteral("i-01")).why.contains(QStringLiteral("zweite Datei"))
                   && m_combo->itemText(0).contains(QStringLiteral("1🔴")) && !m_combo->itemText(0).contains(QStringLiteral("🟡"))
                   && m_autoSkip->isEnabled() && m_autoSkip->text() == QStringLiteral("↷ Unkritische überspringen (2)"),
                   QStringLiteral("Indikator im Fenster: nach drei Pass gilt die Gewichtung — zwei Dateien verschmolzen, die zweite überlagert, eine fehlende stört nicht"));
            m_autoSkip->click();
            const QJsonObject two = stepAt(findStep(QStringLiteral("i-02")));
            check(two.value(QStringLiteral("result")).toString() == QLatin1String("skip") && two.value(QStringLiteral("auto_skip")).toBool()
                   && two.value(QStringLiteral("remark")).toString().startsWith(QStringLiteral("Auto-Skip (Nachtest-Indikator 0.2): "))
                   && stepAt(findStep(QStringLiteral("i-01"))).value(QStringLiteral("result")).toString() == QLatin1String("open")
                   && m_idx == findStep(QStringLiteral("i-01"))
                   && m_autoSkip->text() == QStringLiteral("↺ Übersprungene wieder aufnehmen (2)"),
                   QStringLiteral("Unkritische überspringen: zwei Schritte übersprungen mit Begründung, der 🔴 bleibt offen"));
            click(QStringLiteral("↷ Überspringen"));
            m_autoSkip->click();
            check(stepAt(findStep(QStringLiteral("i-01"))).value(QStringLiteral("result")).toString() == QLatin1String("skip")
                   && stepAt(findStep(QStringLiteral("i-02"))).value(QStringLiteral("result")).toString() == QLatin1String("open")
                   && stepAt(findStep(QStringLiteral("i-02"))).value(QStringLiteral("remark")).toString().isEmpty()
                   && !stepAt(findStep(QStringLiteral("i-02"))).contains(QStringLiteral("auto_skip"))
                   && m_autoSkip->text() == QStringLiteral("↷ Unkritische überspringen (2)"),
                   QStringLiteral("Übersprungene wieder aufnehmen: nur die automatisch übersprungenen, der von Hand übersprungene bleibt"));
        }

        // The reader alone, without a connection.
        void selfTestLists(const QDir& d, const Check& check)
        {
            const Protocol p = fromMarkdown(actionList(), d.filePath(QStringLiteral("Aktionen.md")));
            auto idx = [&](const char* id) {
                for (int n = 0; n < p.steps.size(); ++n)
                    if (p.steps.at(n).toObject().value(QStringLiteral("id")).toString() == QLatin1String(id)) return n;
                return -1;
            };
            auto s = [&](const char* id) { return p.steps.at(idx(id)).toObject(); };
            check(p.steps.size() == 9 && isPreparation(s("V0")) && isPreparation(s("G0"))
                   && !isPreparation(s("G1")) && countSteps(p.steps).open == 7,
                   QStringLiteral("Liste mit Aktionen: neun Punkte, zwei Vorbereitungen zählen nicht mit"));
            check(p.application == QLatin1String("ControlProbe") && p.exe == QLatin1String("ControlProbe.exe"),
                   QStringLiteral("Vorspann nennt die Anwendung (»%1«)").arg(p.application));
            check(s("G1").value(QStringLiteral("text")).toString() == QLatin1String("Marke setzen."),
                   QStringLiteral("das Stück `aktion: …` steht nicht im gezeigten Text"));
            const QJsonArray g0 = actionsOf(p, idx("G0"));
            check(g0.size() == 2
                   && g0.at(0).toObject().value(QStringLiteral("arguments")).toObject().value(QStringLiteral("datei")).toString()
                          == QLatin1String("asset\\sicht test\\a.lvcomp")
                   && argumentsFor(g0.at(1).toObject(), 2, false).value(QStringLiteral("value")).toString()
                          == QLatin1String("an"),
                   QStringLiteral("Werte in \"…\" behalten Leerzeichen und \\; ein Wert ohne Schlüssel heißt value"));
            const QJsonObject mapped{ { QStringLiteral("field"), QStringLiteral("test_db") }, { QStringLiteral("loose"), QStringLiteral("an") },
                { QStringLiteral("arguments"), QJsonObject{ { QStringLiteral("resumed"), false }, { QStringLiteral("lauf"), QStringLiteral("{resumed}") } } } };
            const QJsonObject own{ { QStringLiteral("arguments"), QJsonObject{ { QStringLiteral("resumed"), QStringLiteral("x") }, { QStringLiteral("value"), 1 } } } };
            check(argumentsFor(mapped, 1, true) == QJsonObject{ { QStringLiteral("wert"), QStringLiteral("an") }, { QStringLiteral("fortgesetzt"), true }, { QStringLiteral("lauf"), true } }
                   && argumentsFor(mapped, 2, true) == QJsonObject{ { QStringLiteral("value"), QStringLiteral("an") }, { QStringLiteral("resumed"), true }, { QStringLiteral("lauf"), true } }
                   && argumentsFor(own, 1, true) == own.value(QStringLiteral("arguments")).toObject(),
                   QStringLiteral("Argumente je Protokoll: P 1 bekommt wert und fortgesetzt, P 2 value und resumed; eigene Schlüssel der Anwendung bleiben"));
            const QJsonArray g2 = actionsOf(p, idx("G2"));
            check(g2.size() == 3
                   && g2.at(2).toObject().value(QStringLiteral("arguments")).toObject().value(QStringLiteral("edit")).toString()
                          == QLatin1String("an"),
                   QStringLiteral("Verweis @G0 fügt dessen Aktionen an seiner Stelle ein"));
            check(p.notes.size() == 1 && p.notes.first().contains(QLatin1String("Kreis"))
                   && actionsOf(p, idx("G5")).at(0).toObject().value(QStringLiteral("unknown")).toBool(),
                   QStringLiteral("ein Verweis im Kreis wird beim Laden gemeldet (»%1«)").arg(p.notes.join(QLatin1Char(' '))));
            check(preparationOf(p, idx("G1")) == idx("G0") && preparationOf(p, idx("G0")) == idx("G0"),
                   QStringLiteral("zu einem Punkt gehört die Vorbereitung seines Abschnitts"));

            const QJsonObject projectDir = QJsonDocument::fromJson(QByteArray(R"({
                "title": "J", "anwendung": "MyApp",
                "vorbereitung": [ { "aktion": "datei_oeffnen", "mit": { "pfad": "examples/demo.project.json" },
                                    "text": "Projekt demo öffnen" } ],
                "nachbereitung": [ { "aktion": "testdb_abbauen" } ],
                "steps": [
                  { "id": "db-00", "kind": "prep", "section": "A", "title": "Vorbereiten", "text": "…",
                    "aktionen": [ { "aktion": "tab_zeigen", "mit": { "titel": "Datenbank" }, "frist": 20 } ] },
                  { "id": "db-01", "section": "A", "title": "Eins", "text": "…",
                    "aktionen": [ { "aktion": "@db-00" } ] },
                  { "id": "db-02", "section": "B", "title": "Zwei", "text": "…" } ] })")).object();
            const Protocol j = fromJsonObject(projectDir, d.filePath(QStringLiteral("J.testprotokoll.json")));
            check(j.steps.size() == 4 && j.application == QLatin1String("MyApp") && j.teardown.size() == 1
                   && isPreparation(j.steps.at(0).toObject()) && isPreparation(j.steps.at(1).toObject())
                   && countSteps(j.steps).open == 2,
                   QStringLiteral("JSON: vorbereitung wird ein Punkt vor dem ersten Abschnitt, kind prep zählt nicht mit"));
            check(actionsOf(j, 2).size() == 1
                   && actionsOf(j, 2).at(0).toObject().value(QStringLiteral("timeout")).toInt() == 20
                   && preparationOf(j, 3) == 0 && preparationOf(j, 2) == 1,
                   QStringLiteral("JSON: aktionen mit Verweis und Frist; Abschnitt ohne eigene Vorbereitung nimmt die der Liste"));
        }

        // The English form and the German one lead to the same list and the same project (§6, §7).
        void selfTestForms(const QDir& d, const Check& check)
        {
            const QString mdPath = d.filePath(QStringLiteral("Aktionen.md"));
            const QByteArray german = actionList().toUtf8();
            QByteArray english = german;
            english.replace("**Anwendung:**", "**Application:**").replace("`aktion: ", "`action: ").replace("Vorbereiten", "Prepare");
            const Protocol mg = fromMarkdown(QString::fromUtf8(german), mdPath);
            const Protocol me = fromMarkdown(QString::fromUtf8(english), mdPath);
            QByteArray meSteps = QJsonDocument(me.steps).toJson();
            meSteps.replace("Prepare", "Vorbereiten");
            check(!english.contains("aktion:") && me.steps.size() == 9 && meSteps == QJsonDocument(mg.steps).toJson()
                   && me.application == mg.application && me.notes == mg.notes,
                   QStringLiteral("Markdown: Application, action und Prepare lesen sich wie Anwendung, aktion und Vorbereiten"));
            const Protocol word = fromMarkdown(QStringLiteral(
                "- [ ] **P1 Prepared data:** a\n- [ ] **P2 prepare it:** b\n- [ ] **P3 Prepare:** c\n"), mdPath);
            check(word.steps.size() == 3 && !isPreparation(word.steps.at(0).toObject())
                   && isPreparation(word.steps.at(1).toObject()) && isPreparation(word.steps.at(2).toObject()),
                   QStringLiteral("Prepare gilt als ganzes Wort: »Prepared data« bleibt ein gewöhnlicher Punkt"));

            const QDir folder(d.filePath(QStringLiteral("formen")));
            QDir(folder.absolutePath()).removeRecursively();
            const QString fileG = folder.filePath(QStringLiteral(".sichttest/sichttest.projekt.json"));
            const QString fileE = folder.filePath(QStringLiteral(".sichttest/sichttest.project.json"));
            const QString listG = folder.filePath(QStringLiteral("listen/form.testprotokoll.json"));
            const QString listE = folder.filePath(QStringLiteral("listen/form.testprotocol.json"));
            bool written = writeFile(fileG, QByteArray(R"({ "schema": 1, "anwendung": "MyApp",
                "start": { "exe": "bin/my.exe", "argumente": [ "--testing" ] },
                "listen": [ { "ordner": "listen", "ablage": "logs" }, { "ordner": "md", "muster": "A_*.md" } ],
                "gewichtung": { "hand": [ "h.json" ], "git": [ "g.json" ] },
                "abbildung": { "tab": "show_tab title", "test_db": "db_setup name fortgesetzt", "test_db.ende": "db_down wenn=db" } })"));
            written = written && writeFile(fileE, QByteArray(R"({ "schema": 2, "application": "MyApp",
                "start": { "exe": "bin/my.exe", "arguments": [ "--testing" ] },
                "lists": [ { "folder": "listen", "storage": "logs" }, { "folder": "md", "pattern": "A_*.md" } ],
                "weighting": { "manual": [ "h.json" ], "git": [ "g.json" ] },
                "mapping": { "tab": "show_tab title", "test_db": "db_setup name resumed", "test_db.end": "db_down when=db" } })"));
            written = written && writeFile(listG, QByteArray(R"({ "title": "F", "anwendung": "Other", "test_db": { "name": "t" },
                "vorbereitung": [ { "aktion": "open", "mit": { "when": "1", "action": "x" }, "text": "O", "frist": 60 } ],
                "nachbereitung": [ { "aktion": "down", "wenn": "db", "text": "D" } ],
                "steps": [ { "id": "f-01", "title": "E", "text": "…", "tab": "T", "aktionen": [ { "aktion": "go", "mit": {}, "frist": 5 } ] },
                           { "id": "f-02", "title": "Z", "text": "…", "aktionen": [ { "aktion": "@f-01" } ] } ] })"));
            written = written && writeFile(listE, QByteArray(R"({ "title": "F", "application": "Other", "test_db": { "name": "t" },
                "preparation": [ { "action": "open", "arguments": { "when": "1", "action": "x" }, "text": "O", "timeout": 60 } ],
                "teardown": [ { "action": "down", "when": "db", "text": "D" } ],
                "steps": [ { "id": "f-01", "title": "E", "text": "…", "tab": "T", "actions": [ { "action": "go", "arguments": {}, "timeout": 5 } ] },
                           { "id": "f-02", "title": "Z", "text": "…", "actions": [ { "action": "@f-01" } ] } ] })"));

            const Project g = loadProject(fileG);
            const Project e = loadProject(fileE);
            bool same = written && g.valid() && e.valid() && g.schema == 1 && e.schema == 2 && e.application == QLatin1String("MyApp")
                        && g.application == e.application && g.startExe == e.startExe && g.startArguments == e.startArguments
                        && e.startArguments.size() == 1 && g.lists.size() == 2 && e.lists.size() == 2
                        && g.weightingNamed && e.weightingNamed && g.weighting == e.weighting
                        && e.weighting.value(QStringLiteral("manual")).toArray().size() == 1;
            for (int n = 0; same && n < 2; ++n)
                same = g.lists.at(n).path == e.lists.at(n).path && g.lists.at(n).storage == e.lists.at(n).storage
                       && g.lists.at(n).pattern == e.lists.at(n).pattern;
            check(same && e.lists.at(0).storage.endsWith(QLatin1String("/logs")) && e.lists.at(1).pattern == QLatin1String("A_*.md"),
                   QStringLiteral("Projektdatei: schema 2 (englisch) und schema 1 (deutsch) ergeben dasselbe Projekt"));
            check(QFileInfo(findProjectFile(folder.filePath(QStringLiteral("listen")))) == QFileInfo(fileE),
                   QStringLiteral("Projektdatei: liegen beide Namen nebeneinander, gilt sichttest.project.json"));

            const Project before = project();
            setProject(g);
            const Protocol pg = sichttest::load(listG);
            setProject(e);
            const Protocol pe = sichttest::load(listE);
            const QStringList found = protocolsOfProject(e);
            const bool sameRun = logStem(listG) == logStem(listE) && logStem(listE) == QLatin1String("form")
                                 && logFolder(listG) == logFolder(listE);
            setProject(before);
            const QJsonArray prep = actionsOf(pe, 0);
            check(pe.steps.size() == 3 && pe.steps == pg.steps && pe.teardown == pg.teardown && pe.teardown.size() == 2
                   && pe.application == QLatin1String("Other") && pg.application == pe.application
                   && pe.notes.isEmpty() && actionsOf(pe, 2).size() == 2 && !pe.steps.at(1).toObject().contains(QStringLiteral("actions"))
                   && pe.teardown.at(1).toObject().value(QStringLiteral("when")).toString() == QLatin1String("db"),
                   QStringLiteral("JSON-Liste: englische und deutsche Form ergeben dieselben Schritte, Aktionen und Nachbereitung"));
            check(prep.size() == 2 && prep.at(0).toObject().value(QStringLiteral("arguments")).toObject().contains(QStringLiteral("resumed"))
                   && prep.at(1).toObject().value(QStringLiteral("arguments")).toObject()
                          == QJsonObject{ { QStringLiteral("when"), QStringLiteral("1") }, { QStringLiteral("action"), QStringLiteral("x") } },
                   QStringLiteral("Argumente gehören der Anwendung: ihre Schlüssel bleiben, daneben steht resumed"));
            check(found.size() == 2 && found.contains(QFileInfo(listE).absoluteFilePath()) && sameRun,
                   QStringLiteral("*.testprotocol.json wird gefunden; eine umbenannte Liste behält ihre Läufe"));
        }

        // The buttons ▶ against the probe.
        void selfTestActions(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            const QString list = d.filePath(QStringLiteral("Aktionen.md"));
            {
                QFile f(list);
                if (!f.open(QIODevice::WriteOnly)) { check(false, QStringLiteral("Aktionen.md schreiben")); return; }
                f.write(actionList().toUtf8());
            }
            m_withoutAsking = true;
            openList(list, true);
            check(m_idx == findStep(QStringLiteral("V0")),
                   QStringLiteral("eine Liste beginnt bei ihrer Vorbereitung"));
            check(!m_establishBtn->isEnabled() && m_establishBtn->text() == QStringLiteral("▶ Ausführen")
                   && !m_continuePrep->isHidden() && m_verdictBtns.first()->isHidden(),
                   QStringLiteral("Vorbereitung: Ausführen und Weiter statt Urteil; ohne Anwendung ist ▶ grau"));

            const QString channel = QStringLiteral("sichttest-selftest-%1-liste").arg(QCoreApplication::applicationPid());
            m_selfTestChannel = channel;
            const QString g = QStringLiteral("ControlProbe");
            QProcess app;
            check(m_control.startListening(channel) && startProbe(app, QStringLiteral("application"), channel)
                   && waitUntil([&] { return m_control.application(g) != nullptr; }, 10000),
                   QStringLiteral("Fenster lauscht, ControlProbe ist verbunden"));
            check(m_establishBtn->isEnabled(), QStringLiteral("mit Anwendung ist ▶ Ausführen bereit"));
            check(m_controlLine->text().contains(QLatin1String("1 Aktion der Liste kennt ControlProbe 1.2.3 nicht: gibt_es_nicht")),
                   QStringLiteral("Statuszeile nennt die Aktion, die die Anwendung nicht kennt"));

            auto runActions = [&](const QString& id, const QString& button) {
                showStep(findStep(id));
                const bool clicked = click(button);
                waitUntil([&] { return !m_run.active; }, 15000);
                return clicked && !m_run.active;
            };
            auto status = [](const QJsonArray& log, int n) { return log.at(n).toObject().value(QStringLiteral("status")).toString(); };

            check(runActions(QStringLiteral("G0"), QStringLiteral("▶ Ausführen")), QStringLiteral("G0: Ausführen läuft durch"));
            QJsonArray log = triggeredActions(QStringLiteral("G0"));
            check(log.size() == 2 && status(log, 0) == QLatin1String("ok") && status(log, 1) == QLatin1String("ok")
                   && log.at(0).toObject().value(QStringLiteral("text")).toString().contains(QLatin1String("a.lvcomp")),
                   QStringLiteral("G0: zwei Aktionen der Reihe nach, im Log des Punkts mit Status und Text"));
            check(m_actionState->text().contains(QStringLiteral("2 Aktionen ausgeführt")),
                   QStringLiteral("G0: das Fenster meldet den Erfolg"));

            check(runActions(QStringLiteral("G2"), QStringLiteral("▶ Herstellen")) && triggeredActions(QStringLiteral("G2")).size() == 3,
                   QStringLiteral("G2: Herstellen führt den Verweis und die eigene Aktion aus (drei)"));

            runActions(QStringLiteral("G3"), QStringLiteral("▶ Herstellen"));
            log = triggeredActions(QStringLiteral("G3"));
            check(log.size() == 1 && status(log, 0) == QLatin1String("error")
                   && m_actionState->text().contains(QLatin1String("absichtlich gescheitert"))
                   && m_actionState->text().contains(QLatin1String("von Hand: Von Hand zu tun.")),
                   QStringLiteral("G3: Meldung der Anwendung am Punkt, darunter der Handgriff als Text"));
            check(stepAt(findStep(QStringLiteral("G3"))).value(QStringLiteral("result")).toString() == QLatin1String("open"),
                   QStringLiteral("G3: eine gescheiterte Aktion macht den Punkt nicht zu Fail"));

            runActions(QStringLiteral("G4"), QStringLiteral("▶ Herstellen"));
            log = triggeredActions(QStringLiteral("G4"));
            check(log.size() == 1 && status(log, 0) == QLatin1String("unknown")
                   && m_actionState->text().contains(QLatin1String("von Hand")),
                   QStringLiteral("G4: unbekannte Aktion fällt auf den Text zurück"));

            check(runActions(QStringLiteral("G1"), QStringLiteral("↺ Vorbereitung")) && triggeredActions(QStringLiteral("G0")).size() == 4,
                   QStringLiteral("G1: ↺ Vorbereitung wiederholt die Vorbereitung des Abschnitts"));

            showStep(findStep(QStringLiteral("G7")));
            check(m_establishBtn->isHidden() && !m_preparationBtn->isHidden(),
                   QStringLiteral("G7: ein Punkt ohne Aktionen zeigt kein ▶ Herstellen, aber ↺ Vorbereitung"));

            const QJsonObject onDisk = readJson(m_logPath);
            check(onDisk.value(QStringLiteral("steps")).toArray().at(findStep(QStringLiteral("G0"))).toObject()
                       .value(QStringLiteral("actions")).toArray().size() == 4
                   && onDisk.value(QStringLiteral("summary")).toObject().value(QStringLiteral("open")).toInt() == 7,
                   QStringLiteral("das Testlog trägt actions[] je Punkt; die Summe zählt sieben offene Punkte"));
            const QJsonObject st = onDisk.value(QStringLiteral("control")).toObject();
            check(st.value(QStringLiteral("application")).toString() == g
                   && st.value(QStringLiteral("version")).toString() == QLatin1String("1.2.3")
                   && st.value(QStringLiteral("product")).toString() == QLatin1String(STS_PRODUCT)
                   && st.value(QStringLiteral("p")).toInt() == STS_P_MAJOR && st.value(QStringLiteral("s")).toString() == QStringLiteral("%1.%2").arg(STS_S_MAJOR).arg(STS_S_MINOR)
                   && st.value(QStringLiteral("state")).toString() == QLatin1String("connected"),
                   QStringLiteral("das Testlog trägt den Block steuerung: Anwendung, Version, Produkt, P, S, Zustand"));
            const QJsonObject build = onDisk.value(QStringLiteral("build")).toObject();
            const AppControl::Application* connected = m_control.application(g);
            check(connected && !connected->exe.isEmpty()
                   && build.value(QStringLiteral("exe")).toString() == connected->exe
                   && QDateTime::fromString(build.value(QStringLiteral("exe_timestamp")).toString(), Qt::ISODate).isValid(),
                   QStringLiteral("build im Testlog nennt die Exe der verbundenen Anwendung aus hello (%1)")
                       .arg(build.value(QStringLiteral("exe")).toString()));

            // Restart: the first action ends the application, the second runs after reconnecting.
            showStep(findStep(QStringLiteral("G6")));
            click(QStringLiteral("▶ Herstellen"));
            check(waitUntil([&] { return m_run.active && m_run.waitsForReconnect; }, 10000)
                   && waitUntil([&] { return app.state() == QProcess::NotRunning; }, 5000),
                   QStringLiteral("G6: nach »ende« wartet der Tester auf die neue Verbindung, statt einen Fehler zu melden"));
            QProcess fresh;
            startProbe(fresh, QStringLiteral("application"), channel);
            waitUntil([&] { return !m_run.active; }, 15000);
            log = triggeredActions(QStringLiteral("G6"));
            check(!m_run.active && log.size() == 2 && status(log, 1) == QLatin1String("ok")
                   && log.at(1).toObject().value(QStringLiteral("text")).toString().contains(QLatin1String("neustart")),
                   QStringLiteral("G6: die neu gestartete Anwendung verbindet sich, die zweite Aktion läuft"));

            bool ended = false;
            m_control.call(g, QStringLiteral("ende"), {}, {}, 5000, [&ended](const QString&, const QString&) { ended = true; });
            waitUntil([&] { return ended && fresh.state() == QProcess::NotRunning; }, 5000);
            if (fresh.state() != QProcess::NotRunning) fresh.kill();
            fresh.waitForFinished(2000);
            app.waitForFinished(2000);
            waitUntil([&] { return m_control.application(g) == nullptr; }, 2000);
            check(m_p.control.value(QStringLiteral("state")).toString() == QLatin1String("disconnected")
                   && m_p.control.value(QStringLiteral("application")).toString() == g,
                   QStringLiteral("nach dem Ende der Anwendung nennt der Block steuerung den Zustand getrennt"));
        }

        static bool writeFile(const QString& path, const QByteArray& content)
        {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(content) == content.size();
        }

        // Project file (§7), fields of the JSON format (§6.2) and teardown, against the probe.
        // Runs after selfTestActions(): the window is already listening.
        void selfTestProject(const QDir& d, const Check& check, const std::function<bool(const QString&)>& click)
        {
            QString probeExe, dll;
            if (!probePaths(probeExe, dll)) { check(false, QStringLiteral("ControlProbe ist gebaut")); return; }
            const QString g = QStringLiteral("ControlProbe");
            m_startedByApplication = true;   // as after --control; counts for the notice at the end (§4)
            const QDir projectDir(d.filePath(QStringLiteral("projekt")));
            QDir(projectDir.absolutePath()).removeRecursively();

            // All fields point to actions of the probe: echo sends the arguments back, ende ends it
            // (like an action with STS_ENDS_APPLICATION).
            const QJsonObject projectJson{
                { QStringLiteral("schema"), 1 },
                { QStringLiteral("anwendung"), g },
                { QStringLiteral("unbekannter_schluessel"), true },
                { QStringLiteral("start"), QJsonObject{ { QStringLiteral("exe"), probeExe },
                      { QStringLiteral("argumente"), QJsonArray{ dll, QStringLiteral("application") } } } },
                { QStringLiteral("listen"), QJsonArray{
                      QJsonObject{ { QStringLiteral("ordner"), QStringLiteral("listen") },
                                   { QStringLiteral("ablage"), QStringLiteral("ablage/felder") } },
                      QJsonObject{ { QStringLiteral("ordner"), QStringLiteral("md") },
                                   { QStringLiteral("muster"), QStringLiteral("Ansicht_*.md") } },
                      QJsonObject{ { QStringLiteral("ordner"), QStringLiteral("fehlt") } } } },
                { QStringLiteral("abbildung"), QJsonObject{
                      { QStringLiteral("setup.close_all_tabs"), QStringLiteral("echo") },
                      { QStringLiteral("setup.open"), QStringLiteral("echo pfad") },
                      { QStringLiteral("tab"), QStringLiteral("echo titel") },
                      { QStringLiteral("restart"), QStringLiteral("ende") },
                      { QStringLiteral("sql"), QStringLiteral("echo sql") },
                      { QStringLiteral("datei"), QStringLiteral("echo pfad") },
                      { QStringLiteral("test_db"), QStringLiteral("stellt_her name seed fortgesetzt") },
                      { QStringLiteral("test_db.ende"), QStringLiteral("raeumt wenn=probe") } } } };
            const QString projectFile = projectDir.filePath(QStringLiteral(".sichttest/sichttest.projekt.json"));
            const QString fieldsFile = projectDir.filePath(QStringLiteral("listen/felder.testprotokoll.json"));
            const QString viewList = projectDir.filePath(QStringLiteral("md/Ansicht_1.md"));
            bool written = writeFile(projectFile, QJsonDocument(projectJson).toJson());
            written = written && writeFile(fieldsFile, QByteArray(R"({
                "title": "Felder", "description": "Felder des JSON-Formats, die über die abbildung zu Aktionen werden",
                "test_db": { "name": "meinetestdb", "_hinweis": "Kommentar", "seed": [ { "projekt": "P" } ] },
                "setup": { "close_all_tabs": true, "open": [ "examples/demo.project.json" ] },
                "steps": [
                  { "id": "s-00", "kind": "prep", "section": "A", "title": "Vorbereiten", "text": "Tab öffnen.", "areas": ["db"] },
                  { "id": "s-01", "section": "A", "title": "Eins", "tab": "Datenbank", "areas": ["db", "csv"],
                    "text": "Siehe [Tab](tab:Datenbank), [Abfrage](sql:SELECT%20*%20FROM%20t) und [Vorlage](datei:configs/a%20b.json)." },
                  { "id": "s-02", "section": "A", "title": "Zwei", "restart": true, "areas": [], "text": "Neustart." } ] })"));
            written = written && writeFile(viewList, "# Ansicht\n\n- [ ] **C1 Eins:** Text.\n");
            written = written && writeFile(projectDir.filePath(QStringLiteral("md/Notiz.md")),
                                                       "# Notiz\n\n- [ ] **N1 Eins:** passt nicht auf das Muster.\n");
            check(written, QStringLiteral("Projekt für den Selbsttest angelegt"));

            // A loose project file does not count: neither searched nor named explicitly.
            const QDir loose(d.filePath(QStringLiteral("projekt-lose")));
            QDir(loose.absolutePath()).removeRecursively();
            const QString looseFile = loose.filePath(QStringLiteral("sichttest.projekt.json"));
            writeFile(looseFile, QJsonDocument(projectJson).toJson());
            writeFile(loose.filePath(QStringLiteral("Lose.md")), "# Lose\n\n- [ ] **L1 Eins:** Text.\n");
            QString looseError;
            const bool looseLoaded = loadProject(looseFile, &looseError).valid();
            check(findProjectFile(loose.absolutePath()).isEmpty() && !looseLoaded
                   && looseError.contains(QLatin1String("nicht in einem Ordner .sichttest")),
                   QStringLiteral("eine Projektdatei außerhalb von .sichttest wird nicht gefunden und nicht geladen"));
            m_projectNamed = looseFile;
            setFolder(folderOfProjectFile(looseFile), {});
            check(!project().valid() && m_combo->count() == 0
                   && m_headline->text().contains(QLatin1String("nicht in einem Ordner .sichttest")),
                   QStringLiteral("ausdrücklich genannt und lose: der Tester meldet es und öffnet keine Liste"));
            m_projectNamed.clear();

            // The folder of a list is enough: the project file is found upward.
            setFolder(projectDir.filePath(QStringLiteral("listen")), fieldsFile);
            check(project().valid() && QFileInfo(project().path) == QFileInfo(projectFile)
                   && QFileInfo(project().root) == QFileInfo(projectDir.absolutePath()),
                   QStringLiteral("Projektdatei vom Listenordner aufwärts in .sichttest gefunden; Root ist der Ordner darüber"));
            check(m_combo->count() == 2 && m_combo->findData(fieldsFile) >= 0 && m_combo->findData(viewList) >= 0,
                   QStringLiteral("Listen aus zwei Ordnern; das Muster gilt, ein fehlender Ordner wird übergangen (gezählt %1)")
                       .arg(m_combo->count()));
            {
                const int i = m_combo->findData(fieldsFile);
                const QString entry = m_combo->itemText(i);
                const QString tip = m_combo->itemData(i, Qt::ToolTipRole).toString();
                check(entry.startsWith(QStringLiteral("Felder   ·")) && entry.endsWith(QStringLiteral("(felder.testprotokoll.json)"))
                       && !entry.contains(QStringLiteral("listen")) && QDir::fromNativeSeparators(tip) == QLatin1String("listen/felder.testprotokoll.json"),
                       QStringLiteral("Listenwahl: der Titel steht vorn, der Dateiname hinten, der Pfad im Tooltip (»%1«)").arg(entry));
            }
            {
                // The splitter: step text above, remark below; a changed position comes back from the
                // remembered state.
                const bool layoutText = m_splitter->orientation() == Qt::Vertical && m_splitter->count() == 2
                                    && m_splitter->indexOf(m_text) == 0 && m_remark->parentWidget() == m_splitter->widget(1);
                const QByteArray remembered = m_splitter->saveState();
                m_splitter->setSizes({ 100, 300 });
                const QList<int> adjusted = m_splitter->sizes();
                const QByteArray state = m_splitter->saveState();
                m_splitter->setSizes({ 300, 100 });
                const bool again = m_splitter->restoreState(state) && m_splitter->sizes() == adjusted;
                m_splitter->restoreState(remembered);
                check(layoutText && again,
                       QStringLiteral("Teiler: Schritttext und Bemerkung lassen sich gegeneinander verschieben, die Stellung wird gemerkt"));
                const QListWidgetItem* line = entry(findStep(QStringLiteral("s-01")));
                check(line && line->text().contains(QStringLiteral("Eins  ·  s-01")) && line->toolTip() == QStringLiteral("s-01  Eins"),
                       QStringLiteral("Schrittliste: der Titel steht vorn, die Kennung dahinter, beide im Tooltip (»%1«)")
                           .arg(line ? line->text() : QString()));
            }
            check(QFileInfo(logFolder(fieldsFile)) == QFileInfo(projectDir.filePath(QStringLiteral("ablage/felder")))
                   && QFileInfo(logFolder(viewList)) == QFileInfo(projectDir.filePath(QStringLiteral("md/sichttest-logs"))),
                   QStringLiteral("Ablage je Listenordner; ohne Angabe sichttest-logs neben der Liste"));

            const int v0 = findStep(QStringLiteral("V0"));
            check(m_p.path == fieldsFile && m_p.application == g && v0 == 0 && m_idx == 0
                   && actionsOf(m_p, v0).size() == 3 && m_p.teardown.size() == 1
                   && stepAt(v0).value(QStringLiteral("text")).toString().contains(QStringLiteral("Test-DB »meinetestdb« einrichten"))
                   && stepAt(v0).value(QStringLiteral("text")).toString().contains(QStringLiteral("Öffnen: examples/demo.project.json")),
                   QStringLiteral("test_db und setup werden die Vorbereitung der Liste: Text und drei Aktionen; Anwendung aus dem Projekt"));
            check(actionsOf(m_p, findStep(QStringLiteral("s-01"))).size() == 1
                   && actionsOf(m_p, findStep(QStringLiteral("s-02"))).at(0).toObject()
                          .value(QStringLiteral("action")).toString() == QLatin1String("ende")
                   && countSteps(m_p.steps).open == 2,
                   QStringLiteral("tab und restart werden Aktionen des Schritts; zwei Vorbereitungen zählen nicht mit"));
            {
                const Project remembered = project();
                setProject({});
                const Protocol without = load(fieldsFile);
                setProject(remembered);
                check(without.steps.size() == 4 && actionsOf(without, 0).isEmpty() && actionsOf(without, 2).isEmpty()
                       && without.teardown.isEmpty()
                       && without.steps.at(0).toObject().value(QStringLiteral("text")).toString().contains(QLatin1String("meinetestdb")),
                       QStringLiteral("ohne Abbildung werden die Felder gelesen und als Text gezeigt, ohne Aktion"));
            }

            // Start through the project; the probe inherits the channel from the environment.
            qputenv("SICHTTEST_CHANNEL", m_selfTestChannel.toUtf8());
            qputenv("SICHTTEST_EXE", "gibt-es-nicht.exe");
            check(click(QStringLiteral("▶ Exe starten"))
                   && waitUntil([&] { return m_control.application(g) != nullptr; }, 10000),
                   QStringLiteral("»Exe starten« startet die Anwendung mit den Argumenten des Projekts, sie verbindet sich"));

            auto status = [](const QJsonArray& log, int n) { return log.at(n).toObject().value(QStringLiteral("status")).toString(); };
            auto text = [](const QJsonArray& log, int n) { return log.at(n).toObject().value(QStringLiteral("text")).toString(); };
            // The probe reports »probe« as standing even before connecting.
            check(waitUntil([&] { return stateOf(QStringLiteral("probe")) == 1; }, 3000)
                   && !m_standingNotice->isHidden() && !m_standingBtn->isHidden()
                   && m_standingText->text().contains(QStringLiteral("steht noch: probe (steht schon)")),
                   QStringLiteral("Zustand: steht beim Verbinden schon etwas, sagt es eine Zeile mit Knopf"));
            check(m_p.testDb.value(QStringLiteral("active")).toBool(),
                   QStringLiteral("Zustand: test_db.active folgt dem gemeldeten Zustand, noch bevor etwas eingerichtet wurde"));
            check(!QFileInfo::exists(m_logPath),
                   QStringLiteral("Zustand: Öffnen und Verbinden allein schreiben kein Testlog"));
            showStep(v0);
            click(QStringLiteral("▶ Ausführen"));
            waitUntil([&] { return !m_run.active; }, 15000);
            QJsonArray log = triggeredActions(QStringLiteral("V0"));
            check(log.size() == 3 && status(log, 2) == QLatin1String("ok")
                   && text(log, 0).contains(QLatin1String("\"projekt\":\"P\"")) && text(log, 0).contains(QLatin1String("meinetestdb"))
                   && text(log, 2).contains(QLatin1String("examples/demo.project.json")),
                   QStringLiteral("Vorbereitung: Test-DB (mit seed) zuerst, dann Tabs schließen, dann öffnen"));
            check(text(log, 0).contains(QLatin1String("\"resumed\":false"))
                   && !text(log, 2).contains(QLatin1String("resumed"))
                   && m_p.testDb.value(QStringLiteral("active")).toBool(),
                   QStringLiteral("Test-DB: der vorbelegte Schlüssel resumed ist im neuen Lauf false; nach ok steht test_db.active"));

            m_withoutClipboard = true;
            showStep(findStep(QStringLiteral("s-01")));
            followLink(QUrl(QStringLiteral("tab:Datenbank")));
            waitUntil([&] { return !m_run.active; }, 5000);
            followLink(QUrl(QStringLiteral("sql:SELECT%20*%20FROM%20t")));
            waitUntil([&] { return !m_run.active; }, 5000);
            log = triggeredActions(QStringLiteral("s-01"));
            check(log.size() == 2 && text(log, 0).contains(QLatin1String("\"titel\":\"Datenbank\""))
                   && text(log, 1).contains(QLatin1String("SELECT * FROM t")) && m_copied == QLatin1String("SELECT * FROM t"),
                   QStringLiteral("Links tab: und sql: im Text lösen die abgebildete Aktion aus; die Abfrage geht in die Zwischenablage"));
            const bool asLink = m_stateLabel->text().contains(QStringLiteral("<a href=\"tab:Datenbank\">Tab: Datenbank</a>"));
            emit m_stateLabel->linkActivated(QStringLiteral("tab:Datenbank"));
            waitUntil([&] { return !m_run.active; }, 5000);
            log = triggeredActions(QStringLiteral("s-01"));
            check(asLink && log.size() == 3 && text(log, 2).contains(QLatin1String("\"titel\":\"Datenbank\"")),
                   QStringLiteral("Feld tab: der Tab in der Kopfzeile des Schritts ist ein Link und löst dieselbe Aktion aus"));
            // Every key of the abbildung is a link.
            const bool inText = m_text->toHtml().contains(QLatin1String("href=\"datei:configs/a%20b.json\""));
            const QString copiedBefore = m_copied;
            followLink(QUrl(QStringLiteral("datei:configs/a%20b.json")));
            waitUntil([&] { return !m_run.active; }, 5000);
            log = triggeredActions(QStringLiteral("s-01"));
            check(inText && log.size() == 4 && text(log, 3).contains(QLatin1String("\"pfad\":\"configs/a b.json\""))
                   && m_copied == copiedBefore,
                   QStringLiteral("Links allgemein: ein weiterer Schlüssel der abbildung (datei:) löst seine Aktion aus, der Wert als erstes Argument"));
            check(linkIsAction(QStringLiteral("datei")) && linkIsAction(QStringLiteral("setup.open"))
                   && !linkIsAction(QStringLiteral("https")) && !linkIsAction(QStringLiteral("mailto")),
                   QStringLiteral("Links allgemein: ein Schema ohne Zeile der abbildung ist kein Aktions-Link und öffnet sich außerhalb"));

            // Closing after a mere preparation, without a verdict: the teardown is offered and runs
            // before the window closes.
            QCloseEvent closing;
            const bool withoutVerdict = !hasVerdict();
            closeEvent(&closing);
            check(withoutVerdict && !closing.isAccepted() && waitUntil([&] { return !m_run.active; }, 5000)
                   && m_p.teardownLog.size() == 1 && status(m_p.teardownLog, 0) == QLatin1String("ok"),
                   QStringLiteral("Schließen nach bloßer Vorbereitung bietet die Nachbereitung an; sie läuft und steht im Lauf"));
            QCoreApplication::processEvents();   // the closing afterwards
            m_closesAfter = false;
            check(stateOf(QStringLiteral("probe")) == 0 && m_standingNotice->isHidden(),
                   QStringLiteral("Zustand: nach der Nachbereitung steht nichts mehr, die Zeile ist weg"));
            const QJsonObject onDisk = readJson(m_logPath);
            check(QFileInfo(m_logPath).absolutePath() == QFileInfo(projectDir.filePath(QStringLiteral("ablage/felder"))).absoluteFilePath()
                   && onDisk.value(QStringLiteral("teardown_actions")).toArray().size() == 1
                   && onDisk.value(QStringLiteral("setup")).toObject().value(QStringLiteral("close_all_tabs")).toBool()
                   && onDisk.value(QStringLiteral("test_db")).toObject().value(QStringLiteral("name")).toString() == QLatin1String("meinetestdb")
                   && onDisk.value(QStringLiteral("steps")).toArray().at(2).toObject().value(QStringLiteral("areas")).toArray().size() == 2,
                   QStringLiteral("Testlog liegt in der Ablage des Projekts und trägt setup, test_db, areas und teardown_actions"));
            check(onDisk.value(QStringLiteral("test_db")).toObject().contains(QStringLiteral("active"))
                   && !onDisk.value(QStringLiteral("test_db")).toObject().value(QStringLiteral("active")).toBool(),
                   QStringLiteral("Test-DB: nach dem ok der Nachbereitung steht test_db.active im Testlog auf false"));

            check(onDisk.value(QStringLiteral("states")).toObject().value(QStringLiteral("probe")).toObject()
                           .contains(QStringLiteral("standing"))
                   && !onDisk.value(QStringLiteral("states")).toObject().value(QStringLiteral("probe")).toObject()
                           .value(QStringLiteral("standing")).toBool(),
                   QStringLiteral("Zustand: das Testlog trägt unter zustaende, was die Anwendung zuletzt gemeldet hat"));
            check(dueTeardown().isEmpty(),
                   QStringLiteral("wenn: eine Nachbereitung, deren Zustand nicht steht, gehört nicht zum Angebot"));

            // With a verdict the run counts as resumed; the application is told.
            showStep(findStep(QStringLiteral("s-01")));
            click(QStringLiteral("✓ Pass"));
            {
                const QString now = stepAt(findStep(QStringLiteral("s-01"))).value(QStringLiteral("rated_at")).toString();
                const QString onDiskTime = readJson(m_logPath).value(QStringLiteral("steps")).toArray()
                                                  .at(findStep(QStringLiteral("s-01"))).toObject().value(QStringLiteral("rated_at")).toString();
                check(QDateTime::fromString(now, Qt::ISODate).isValid() && now.startsWith(QDate::currentDate().toString(Qt::ISODate))
                       && onDiskTime == now
                       && result::latestResults(logFolder(m_p.path)).value(QStringLiteral("s-01")).rated == now,
                       QStringLiteral("Urteilszeit: ein Urteil trägt rated_at mit Jahr, im Testlog und in der Ergebnis-DB (»%1«)").arg(now));
            }
            check(!m_standingNotice->isHidden() && m_standingBtn->isHidden()
                   && m_standingText->text().contains(QStringLiteral("steht nicht mehr: probe")),
                   QStringLiteral("Zustand: ein begonnener Lauf, dem sein Zustand fehlt, bekommt eine Warnung"));
            showStep(v0);
            click(QStringLiteral("▶ Ausführen"));
            waitUntil([&] { return !m_run.active; }, 15000);
            log = triggeredActions(QStringLiteral("V0"));
            check(log.size() == 6 && text(log, 3).contains(QLatin1String("\"resumed\":true"))
                   && readJson(m_logPath).value(QStringLiteral("test_db")).toObject().value(QStringLiteral("active")).toBool(),
                   QStringLiteral("Test-DB: nach einer Bewertung ist resumed true; test_db.active steht wieder"));
            check(!m_standingNotice->isHidden() && m_standingText->text().contains(QStringLiteral("steht noch: probe (hergestellt)")),
                   QStringLiteral("Zustand: nach der Vorbereitung steht er wieder, die Zeile sagt es"));
            startActions(v0, QJsonArray{ QJsonObject{ { QStringLiteral("action"), QStringLiteral("echo") },
                { QStringLiteral("arguments"), QJsonObject{ { QStringLiteral("lauf"), QStringLiteral("{fortgesetzt}") },
                                                      { QStringLiteral("run"), QStringLiteral("{resumed}") } } } } });
            waitUntil([&] { return !m_run.active; }, 5000);
            log = triggeredActions(QStringLiteral("V0"));
            check(text(log, int(log.size()) - 1).contains(QLatin1String("\"lauf\":true"))
                   && text(log, int(log.size()) - 1).contains(QLatin1String("\"run\":true")),
                   QStringLiteral("{resumed} und {fortgesetzt}: der Platzhalter wird in jeder Aktion gefüllt"));

            showStep(findStep(QStringLiteral("s-02")));
            click(QStringLiteral("▶ Herstellen"));
            check(waitUntil([&] { return !m_run.active && m_control.application(g) == nullptr; }, 10000)
                   && status(triggeredActions(QStringLiteral("s-02")), 0) == QLatin1String("ok"),
                   QStringLiteral("restart: die abgebildete Aktion beendet die Anwendung, ohne dass der Tester einen Fehler meldet"));
            check(m_endNotice->isHidden(),
                   QStringLiteral("Beenden: nach einer Aktion mit ends_application bietet der Tester das Beenden nicht an"));

            // A begun run is opened again, then the application connects and reports its state: both
            // leave the test log on disk byte for byte as it is.
            {
                auto bytes = [](const QString& path) {
                    QFile f(path);
                    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
                };
                const QString logBefore = m_logPath;
                const QByteArray before = bytes(logBefore);
                setFolder(projectDir.filePath(QStringLiteral("listen")), fieldsFile);
                const bool resumed = m_logPath == logBefore && hasVerdict() && !before.isEmpty();
                const bool afterOpen = bytes(logBefore) == before;
                QProcess again;
                startProbe(again, QStringLiteral("application"), m_selfTestChannel);
                const bool connected = waitUntil([&] { return m_control.application(g) != nullptr; }, 10000)
                                       && waitUntil([&] { return stateOf(QStringLiteral("probe")) == 1; }, 3000);
                check(resumed && afterOpen && connected && bytes(logBefore) == before,
                       QStringLiteral("Zustand: Öffnen und Verbinden schreiben auch ein fortgesetztes Testlog nicht neu"));
                again.kill();
                again.waitForFinished(2000);
                waitUntil([&] { return m_control.application(g) == nullptr; }, 5000);
            }

            // If an application reports with a project file in its hello, the tester opens its lists.
            const QDir two(d.filePath(QStringLiteral("projekt2")));
            QDir(two.absolutePath()).removeRecursively();
            const QString projectTwo = two.filePath(QStringLiteral(".sichttest/zwei.projekt.json"));
            const QJsonObject twoJson{
                { QStringLiteral("anwendung"), g },
                { QStringLiteral("start"), QJsonObject{ { QStringLiteral("exe"), probeExe },
                      { QStringLiteral("argumente"), QJsonArray{ QStringLiteral("keine.dll"), QStringLiteral("nichts") } } } } };
            writeFile(projectTwo, QJsonDocument(twoJson).toJson());
            writeFile(two.filePath(QStringLiteral("Zwei.md")), "# Zwei\n\n- [ ] **Z1 Eins:** Text.\n");
            QProcess app;
            startProbe(app, QStringLiteral("application"), m_selfTestChannel, projectTwo);
            check(waitUntil([&] { return m_control.application(g) != nullptr; }, 10000)
                   && QFileInfo(project().path) == QFileInfo(projectTwo) && m_p.path.endsWith(QLatin1String("Zwei.md")),
                   QStringLiteral("hello nennt eine Projektdatei: der Tester öffnet deren Listen (Name frei; ohne listen: der Root)"));
            bool ended = false;
            m_control.call(g, QStringLiteral("ende"), {}, {}, 5000, [&ended](const QString&, const QString&) { ended = true; });
            waitUntil([&] { return ended && app.state() == QProcess::NotRunning; }, 5000);
            if (app.state() != QProcess::NotRunning) app.kill();
            app.waitForFinished(2000);
            waitUntil([&] { return m_control.application(g) == nullptr; }, 2000);

            // Ending (§4): the application started the tester and has just said goodbye in an orderly
            // way (»ende« did not come from a list here, so it counts like closing by hand).
            const auto endButtons = m_endNotice->findChildren<QPushButton*>();
            check(!m_endNotice->isHidden() && m_endText->text().contains(g)
                   && endButtons.size() == 1 && endButtons.first()->text() == QStringLiteral("Tester beenden"),
                   QStringLiteral("Beenden: nach dem geordneten Ende der Anwendung steht der Hinweis mit dem Knopf »Tester beenden«"));
            {
                QProcess again;
                startProbe(again, QStringLiteral("application"), m_selfTestChannel, projectTwo);
                check(waitUntil([&] { return m_control.application(g) != nullptr; }, 10000) && m_endNotice->isHidden(),
                       QStringLiteral("Beenden: verbindet sich die Anwendung wieder, verschwindet der Hinweis"));
                again.kill();
                again.waitForFinished(2000);
                check(waitUntil([&] { return m_control.application(g) == nullptr; }, 5000) && m_endNotice->isHidden(),
                       QStringLiteral("Beenden: nach einem Abriss (kein goodbye) kein Hinweis"));
            }
            {
                m_startedByApplication = false;
                QProcess byHand;
                startProbe(byHand, QStringLiteral("application"), m_selfTestChannel, projectTwo);
                waitUntil([&] { return m_control.application(g) != nullptr; }, 10000);
                bool finished = false;
                m_control.call(g, QStringLiteral("ende"), {}, {}, 5000, [&finished](const QString&, const QString&) { finished = true; });
                waitUntil([&] { return finished && byHand.state() == QProcess::NotRunning; }, 5000);
                if (byHand.state() != QProcess::NotRunning) byHand.kill();
                byHand.waitForFinished(2000);
                check(waitUntil([&] { return m_control.application(g) == nullptr; }, 2000) && m_endNotice->isHidden(),
                       QStringLiteral("Beenden: ein von Hand gestarteter Tester bietet das Beenden nicht an"));
            }

            // Question before asks_first (§3): the check mark holds until the tester ends.
            {
                bool seen = false;
                auto respond = [&](bool mark) {
                    QTimer::singleShot(150, this, [&seen, mark]() {
                        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                        if (!box) return;
                        seen = box->checkBox()
                                  && box->checkBox()->text() == QStringLiteral("In dieser Sitzung nicht mehr fragen");
                        if (box->checkBox()) box->checkBox()->setChecked(mark);
                        box->button(QMessageBox::Yes)->click();
                    });
                };
                const QStringList risky{ QStringLiteral("tabs_schliessen") };
                respond(false);
                check(askBeforeRisky(risky) && seen && !m_dontAskAgain,
                       QStringLiteral("Rückfrage: sie trägt den Haken »In dieser Sitzung nicht mehr fragen«; ohne Haken bleibt sie"));
                seen = false;
                respond(true);
                check(askBeforeRisky(risky) && seen && m_dontAskAgain,
                       QStringLiteral("Rückfrage: Ja mit Haken merkt sich der Tester"));
                // If another dialog came now, the call would hang — the guard would close it with No.
                bool cameAnyway = false;
                QTimer watch;
                watch.setSingleShot(true);
                connect(&watch, &QTimer::timeout, this, [&cameAnyway]() {
                    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                    {
                        cameAnyway = true;
                        box->button(QMessageBox::No)->click();
                    }
                });
                watch.start(150);
                check(askBeforeRisky(risky) && !cameAnyway,
                       QStringLiteral("Rückfrage: mit gesetztem Haken fragt der Tester in dieser Sitzung nicht mehr"));
                m_dontAskAgain = false;
            }

            // Started but no hello: a message of its own (§6.3). Here the exe ends at once.
            m_startTimeoutMs = 300;
            m_reportedExe.clear();
            click(QStringLiteral("▶ Exe starten"));
            check(waitUntil([&] { return m_actionState->text().contains(QLatin1String("gestartet, aber nicht verbunden")); }, 3000),
                   QStringLiteral("gestartet, aber nicht verbunden: der Tester sagt es"));

            setProject({});
            m_control.onChange = nullptr;
            m_control.onMessage = nullptr;
            m_control.onEnd = nullptr;
        }

        static constexpr int kTeardown = -2;   // Run.idx: the actions belong to the list, not to an item

        QString   m_copied;                  // query put into the clipboard last
        bool      m_withoutClipboard = false;   // self-test only: the clipboard of the human stays
        QString   m_selfTestChannel;
        bool      m_teardownOffered = false;     // already offered in this run
        bool      m_prepared = false;      // an action of the preparation ran with ok in this session
        bool      m_closesAfter = false;
        QString   m_projectNamed;           // project file named explicitly (command line or hello)
        bool      m_dontAskAgain = false;  // check mark of the question before asks_first; holds until the tester ends
        bool      m_startedByApplication = false;   // called with --control
        bool      m_endByAction = false;  // an action with ends_application has run: the end is intended
        QWidget*  m_endNotice = nullptr;
        QLabel*   m_endText = nullptr;
        indicator::Weighting m_weighting;   // manual and git layer of the project
        QHash<QString, indicator::Urgency> m_urgencies;   // per step id of the opened list
        QLabel*   m_why = nullptr;          // reason given by the retest indicator at the step
        QPushButton* m_autoSkip = nullptr;    // »Unkritische überspringen« / »Übersprungene wieder aufnehmen«
        bool      m_viewOnly = false;      // an older run from the statistics: nothing is written
        QWidget*  m_viewNotice = nullptr;
        QLabel*   m_viewText = nullptr;
        QPushButton* m_resumeBtn = nullptr;
        QPushButton* m_archiveBtn = nullptr;   // archive of findings: »Archivieren«
        QLabel*   m_history = nullptr;       // archived findings of the shown step
        QDialog*  m_statistics = nullptr;     // a window of its own, built only when first opened
        QLabel*   m_statSummary = nullptr;
        QTableWidget* m_statRuns = nullptr;
        QLabel*   m_statNotice = nullptr;    // what »Ältere Testlogs einlesen« (read older test logs) did
        QSplitter* m_splitter = nullptr;        // between step text and remark
        QTableWidget* m_statSteps = nullptr;
        QPushButton* m_statOpen = nullptr;
        bool      m_statisticsInTest = false;  // self-test: fill without showing the window
        bool      m_dbWarned = false;        // an error of the result DB has already been reported
        QWidget*  m_standingNotice = nullptr;   // »In … steht noch: …« (still standing) with a button, or the warning when resuming
        QLabel*   m_standingText = nullptr;
        QPushButton* m_standingBtn = nullptr;
        QHash<QString, QString> m_reportedExe;   // application → exe from its last hello
        QSet<qint64> m_seen;               // pids whose connection has already been evaluated
        QTimer    m_startTimer;
        int       m_startTimeoutMs = 15000;

        ActionRun      m_run;
        quint64   m_token = 0;
        bool      m_withoutAsking = false;   // self-test only: no question before asks_first
        QTimer    m_reconnectTimer;
        QPushButton* m_establishBtn = nullptr;
        QPushButton* m_preparationBtn = nullptr;
        QPushButton* m_continuePrep = nullptr;
        QLabel*      m_actionState = nullptr;
        QList<QPushButton*> m_verdictBtns;

        Protocol m_p;
        QString   m_folder;
        QString   m_logPath;
        QString   m_started;
        QString   m_saved;
        QString   m_exeFile;
        QString   m_exeTime;
        int       m_idx = -1;
        bool      m_filling = false;

        QComboBox*      m_combo = nullptr;
        QCheckBox*      m_onTop = nullptr;
        QCheckBox*      m_openOnly = nullptr;
        QLabel*         m_headline = nullptr;
        QListWidget*    m_list = nullptr;
        QLabel*         m_title = nullptr;
        QLabel*         m_stateLabel = nullptr;
        QTextBrowser*   m_text = nullptr;
        QPlainTextEdit* m_remark = nullptr;
        QListWidget*    m_images = nullptr;
        QLabel*         m_summary = nullptr;
        QPushButton*    m_exeBtn = nullptr;
        QLabel*         m_controlLine = nullptr;

        AppControl m_control;
    };

    // Print the steps of a file — to see what the reader recognises.
    int check(const QString& path)
    {
        QString error;
        const Protocol p = load(path, &error);
        QTextStream out(stdout);
        out.setEncoding(QStringConverter::Utf8);
        if (p.steps.isEmpty())
        {
            out << error << "\n";
            return 1;
        }
        out << "Titel: " << p.title << "\nExe:   " << p.exe << "\nSchritte: " << p.steps.size() << "\n";
        for (const QJsonValue& v : p.steps)
        {
            const QJsonObject s = v.toObject();
            out << symbol(s.value(QStringLiteral("result")).toString()) << " ["
                << s.value(QStringLiteral("section")).toString() << "] "
                << s.value(QStringLiteral("id")).toString() << " | "
                << s.value(QStringLiteral("title")).toString() << " | "
                << s.value(QStringLiteral("text")).toString().left(60).replace(QLatin1Char('\n'), QLatin1Char(' '))
                << "\n";
        }
        return 0;
    }
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SichtTestHelper"));
    QCoreApplication::setApplicationName(QStringLiteral("Sichttest"));

    {
        QSettings settings;
        adoptOldSettings(settings);
    }

    // --control: this is how the DLL starts the tester when nobody listens (specification §4);
    // the DLL up to v0.4.0 says --steuerung. It listens anyway; the argument is no target.
    QStringList args = QCoreApplication::arguments();
    const bool startedByApplication = args.removeAll(QStringLiteral("--control"))
                                      + args.removeAll(QStringLiteral("--steuerung")) > 0;
    if (args.size() >= 3 && args.at(1) == QLatin1String("--check"))
        return check(args.at(2));

    if (args.size() >= 3 && args.at(1) == QLatin1String("--selftest"))
    {
        // Settings of its own, so that the test does not change the remembered folder.
        QCoreApplication::setApplicationName(QStringLiteral("Sichttest-Selftest"));
        TesterWindow window;
        return window.selfTest(args.at(2));
    }

    // --snapshot <png> [file|folder]: build the window, save it as an image, quit.
    if (args.size() >= 3 && args.at(1) == QLatin1String("--snapshot"))
    {
        TesterWindow window;
        window.launch(args.size() >= 4 ? args.at(3) : QString());
        window.show();
        QApplication::processEvents();
        return window.grab().save(args.at(2)) ? 0 : 1;
    }

    // Without this, a call with an option that does not exist (any more) would open a window and wait.
    if (args.size() >= 2 && args.at(1).startsWith(QLatin1String("--")))
    {
        QTextStream(stderr) << "Sichttest [file|folder|projectfile]\n"
                               "Sichttest --check <file>\n"
                               "Sichttest --snapshot <png> [file|folder]\n"
                               "Sichttest --selftest <empty folder>\n"
                               "Sichttest --control [file|folder]\n";
        return 2;
    }

    TesterWindow window;
    window.launch(args.size() >= 2 ? args.at(1) : QString(), startedByApplication);
    window.show();
    return QApplication::exec();
}
