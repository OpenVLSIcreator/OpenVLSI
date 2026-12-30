#pragma once
// Shared deterministic measurement & MDL-style expression engine (P1 gaps S2 + W6):
// named aliases, parameterized macros, foreach loops, if guards, autostop, and Monte Carlo aggregation
// (n, mean, stddev, min, max, yield) built directly on sim::evaluate() so CLI and GUI produce identical results.
#include "sim/calc.h"
#include "sim/run.h"

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace sim {

struct MeasSpec {
    QString name;
    QString expression;
    std::optional<double> minSpec;
    std::optional<double> maxSpec;
    bool autostop = false;
};

struct MeasResult {
    QString name;
    QString expression;
    bool ok = false;
    bool isScalar = false;
    double value = 0.0;
    QString text;
    QString error;
    bool hasSpec = false;
    bool specPass = true;
    QStringList steps;

    QJsonObject toJson() const;
};

struct McAggregate {
    QString name;
    int n = 0;
    int passed = 0;
    double mean = 0.0;
    double stddev = 0.0;
    double minVal = 0.0;
    double maxVal = 0.0;
    double yieldPct = 0.0;

    QJsonObject toJson() const;
};

struct MeasProgramResult {
    bool ok = true;
    bool autostopped = false;
    QList<MeasResult> results;
    QStringList errors;
    QJsonObject toJson() const;
};

// Evaluates a single measurement spec identically for CLI and GUI.
MeasResult evaluateMeasSpec(const MeasSpec& spec, const Lookup& lookup,
                            const QMap<QString, QString>& aliases = {});

// Executes a mini MDL script supporting:
//   param k = expr_or_value
//   macro fn(a, b) = template
//   meas name = expr [min=X] [max=Y] [autostop]
//   if (cond_expr) { ... }
//   foreach var in v1,v2,v3 { meas ... }
MeasProgramResult runMeasScript(const QString& script, const Lookup& lookup,
                                const QMap<QString, double>& initialParams = {});

// Aggregates a named scalar measurement across Monte Carlo sample plot vectors.
McAggregate aggregateMonteCarlo(const QString& name, const std::vector<double>& samples,
                                std::optional<double> minSpec = std::nullopt,
                                std::optional<double> maxSpec = std::nullopt);

}  // namespace sim
