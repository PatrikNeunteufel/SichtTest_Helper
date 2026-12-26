// Retest indicator (specification §6.7): how urgently a step has to be tested
// again. From three sources — the last verified result per step (result DB of
// the storage), the manual layer of the weighting (weight, changed,
// retest_steps) and the git layer (newest commit per area).
//
// The specification describes the calculation in §6.7.

#pragma once

#include "Results.hpp"
#include "Project.hpp"

#include <QHash>
#include <QJsonObject>
#include <QString>

namespace sichttest::indicator
{
    struct Weighting
    {
        bool active = false;   // the project file names `gewichtung` (even empty): there is an indicator
        QJsonObject manual;     // merged from gewichtung.hand[]: areas, retest_steps, auto_weight
        QJsonObject git;      // merged from gewichtung.git[]: areas
    };

    // Read the files the project file names and merge them per layer: `areas` and
    // `retest_steps` per key, everything else overwritten, in the order of the list.
    // A missing file is skipped.
    Weighting load(const Project& project);

    constexpr double kRed = 0.7;    // urgent from here on
    constexpr double kYellow = 0.3;   // recommended from here on; uncritical below

    struct Urgency
    {
        double u = -1.0;   // -1: no indicator for this step
        QString why;
    };

    Urgency rate(const QJsonObject& stepAt, const Weighting& weighting,
                          const QHash<QString, result::LatestResult>& latest);

    // "🔴", "🟡" or empty.
    QString badge(double u);
}
