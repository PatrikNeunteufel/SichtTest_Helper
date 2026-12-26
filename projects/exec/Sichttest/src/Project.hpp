// Sichttest — the project file `sichttest.project.json` (docs/Specification.md §7).
// The German form `sichttest.projekt.json` (schema 1) is still read (Keys.hpp).
//
// One file per application, in the repository of the application. It holds what the
// tester must know about the project and what can change without anybody compiling:
// where the lists are, where the runs go, how the application is started and which
// action a field of the JSON format triggers.
//
// It is in the folder `.sichttest` in the root of the project; its paths count from
// the root, the folder above `.sichttest`.
//
// Without a project file the tool works with the folder alone.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace sichttest
{
    struct Project
    {
        struct List
        {
            QString path;      // folder with lists or a single list, absolute
            QString storage;    // absolute; empty = <folder of the list>/sichttest-logs
            QString pattern;    // file pattern; empty = every list (findProtocols)
        };

        QString      path;             // the project file; empty = no project
        QString      root;             // root of the project: the folder above `.sichttest`
        int          schema = 1;
        QString      application;        // name the application reports itself with
        QString      startExe;         // absolute; empty = the human starts it
        QStringList  startArguments;
        QList<List> lists;
        QJsonObject  weighting;       // { manual[], git[] }: files of the retest indicator, from the root (Indicator.hpp)
        bool         weightingNamed = false;   // the key is there (even empty): there is an indicator
        QJsonObject  mapping;        // field of the JSON format → "action key …"

        bool valid() const { return !path.isEmpty(); }
    };

    // Loads only a file that is in a folder `.sichttest`; its name is free.
    Project loadProject(const QString& path, QString* error = nullptr);

    // Root of a project file: the folder above `.sichttest`; empty = it is not in one.
    QString projectRoot(const QString& path);

    // From a folder upward the first `.sichttest/sichttest.project.json` (or the German
    // name); empty = none.
    QString findProjectFile(const QString& folder);

    // The project with which lists are being read and runs stored at the moment.
    const Project& project();
    void setProject(const Project& project);

    // All lists of the project. A named folder that does not exist is skipped.
    QStringList protocolsOfProject(const Project& project);
    // Storage of a list according to the project; empty = the project names none.
    QString storageOf(const Project& project, const QString& protocolPath);

    // Mapping of a field ("tab", "setup.open", …) to an action: "show_tab title"
    // becomes action = show_tab, keys = { title }.
    // A piece "when=<state>" is no key: it names the state of the application the action
    // is for (specification §6.2) and arrives in *condition.
    bool mapping(const Project& project, const QString& field, QString& action, QStringList& keys,
                   QString* condition = nullptr);
}
