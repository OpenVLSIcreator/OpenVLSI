#pragma once
// Delay-calc diagnostics and block Liberty (.lib) stub export (P2 gap C19):
// generates a syntactically valid Liberty timing model for a characterized block with pin directions,
// input capacitance, and cell/setup/hold delay arcs (supports multibit bus widths per D1).
#include <QJsonObject>
#include <QList>
#include <QString>

namespace flow {

struct LibPin {
    QString name;
    QString direction;   // "input" | "output" | "inout"
    double capPf = 0.005;
    int width = 1;       // >1 emits multibit bus metadata
};

struct LibTimingArc {
    QString fromPin;
    QString toPin;
    double cellRiseNs = 0.05;
    double cellFallNs = 0.05;
    double transitionNs = 0.02;
};

struct BlockLibertyModel {
    QString libraryName;
    QString cellName;
    double nomVoltage = 1.2;
    double nomTempC = 25.0;
    QList<LibPin> pins;
    QList<LibTimingArc> arcs;

    bool validate(QString* error = nullptr) const;
    QString exportLiberty(QString* error = nullptr) const;
};

}  // namespace flow
