#include "flow/liberty_export.h"

#include <QStringList>
#include <cmath>

namespace flow {

bool BlockLibertyModel::validate(QString* error) const {
    if (libraryName.trimmed().isEmpty() || cellName.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Liberty libraryName and cellName are required.");
        return false;
    }
    if (!std::isfinite(nomVoltage) || nomVoltage <= 0.0 || !std::isfinite(nomTempC)) {
        if (error) *error = QStringLiteral("Nominal voltage must be positive and temperature finite.");
        return false;
    }
    for (const LibPin& p : pins) {
        if (p.name.trimmed().isEmpty() || p.width < 1 || !std::isfinite(p.capPf) || p.capPf < 0.0) {
            if (error) *error = QStringLiteral("Invalid pin definition '%1'.").arg(p.name);
            return false;
        }
    }
    return true;
}

QString BlockLibertyModel::exportLiberty(QString* error) const {
    if (!validate(error)) return {};
    QStringList lines;
    lines << QStringLiteral("library (%1) {").arg(libraryName);
    lines << QStringLiteral("  time_unit : \"1ns\";");
    lines << QStringLiteral("  capacitive_load_unit (1, pf);");
    lines << QStringLiteral("  nom_voltage : %1;").arg(nomVoltage, 0, 'g', 6);
    lines << QStringLiteral("  nom_temperature : %1;").arg(nomTempC, 0, 'g', 6);
    lines << QStringLiteral("  cell (%1) {").arg(cellName);
    for (const LibPin& p : pins) {
        lines << QStringLiteral("    pin (%1) {").arg(p.name);
        lines << QStringLiteral("      direction : %1;").arg(p.direction);
        lines << QStringLiteral("      capacitance : %1;").arg(p.capPf, 0, 'g', 6);
        if (p.width > 1) lines << QStringLiteral("      multibit_width : %1;").arg(p.width);
        for (const LibTimingArc& a : arcs) {
            if (a.toPin != p.name) continue;
            lines << QStringLiteral("      timing () {");
            lines << QStringLiteral("        related_pin : \"%1\";").arg(a.fromPin);
            lines << QStringLiteral("        cell_rise (scalar) { values (\"%1\"); }").arg(a.cellRiseNs, 0, 'f', 4);
            lines << QStringLiteral("        cell_fall (scalar) { values (\"%1\"); }").arg(a.cellFallNs, 0, 'f', 4);
            lines << QStringLiteral("        rise_transition (scalar) { values (\"%1\"); }").arg(a.transitionNs, 0, 'f', 4);
            lines << QStringLiteral("        fall_transition (scalar) { values (\"%1\"); }").arg(a.transitionNs, 0, 'f', 4);
            lines << QStringLiteral("      }");
        }
        lines << QStringLiteral("    }");
    }
    lines << QStringLiteral("  }");
    lines << QStringLiteral("}");
    return lines.join('\n');
}

}  // namespace flow
