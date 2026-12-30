#include "sim/meas_engine.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

namespace sim {
namespace {

QString expandParamsAndAliases(const QString& raw,
                               const QMap<QString, QString>& aliases,
                               const QMap<QString, QString>& macros,
                               const QMap<QString, QStringList>& macroArgs,
                               QString* error, int depth = 0) {
    if (depth > 24) {
        if (error) *error = QStringLiteral("Macro/alias expansion exceeded max depth.");
        return {};
    }
    QString cur = raw;
    // Expand simple macro calls FIRST so @alias arguments like gval(out, @f) do not introduce nested parens before matching.
    for (auto it = macros.constBegin(); it != macros.constEnd(); ++it) {
        const QString mname = it.key();
        const QRegularExpression callRe(QStringLiteral("\\b%1\\s*\\(([^()]*)\\)").arg(QRegularExpression::escape(mname)));
        while (true) {
            auto cm = callRe.match(cur);
            if (!cm.hasMatch()) break;
            const QStringList params = macroArgs.value(mname);
            const QString argBlob = cm.captured(1).trimmed();
            const QStringList vals = argBlob.isEmpty() ? QStringList{} : argBlob.split(',');
            if (vals.size() != params.size()) {
                if (error) *error = QStringLiteral("Macro '%1' expects %2 arg(s), got %3.").arg(mname).arg(params.size()).arg(vals.size());
                return {};
            }
            QString body = it.value();
            for (int i = 0; i < params.size(); ++i) {
                const QRegularExpression pRe(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(params[i].trimmed())));
                body.replace(pRe, vals[i].trimmed());
            }
            cur.replace(cm.capturedStart(), cm.capturedLength(), QStringLiteral("(") + body + QStringLiteral(")"));
        }
    }
    // Expand @alias references.
    static const QRegularExpression aliasRe(QStringLiteral("@([A-Za-z_][A-Za-z0-9_]*)"));
    for (int pass = 0; pass < 16; ++pass) {
        auto m = aliasRe.match(cur);
        if (!m.hasMatch()) break;
        const QString nm = m.captured(1);
        if (!aliases.contains(nm)) {
            if (error) *error = QStringLiteral("Unknown measurement alias '@%1'.").arg(nm);
            return {};
        }
        cur.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("(") + aliases.value(nm) + QStringLiteral(")"));
    }
    return cur;
}

bool parseOptNum(const QString& token, const QString& key, std::optional<double>* dst, QString* error) {
    if (!token.startsWith(key + "=")) return false;
    try {
        *dst = siNumber(token.mid(key.size() + 1).trimmed().toStdString());
        return true;
    } catch (const std::exception& ex) {
        if (error) *error = QString::fromUtf8(ex.what());
        return false;
    }
}

}  // namespace

QJsonObject MeasResult::toJson() const {
    return QJsonObject{
        {"name", name}, {"expression", expression}, {"ok", ok}, {"isScalar", isScalar},
        {"value", isScalar && std::isfinite(value) ? QJsonValue(value) : QJsonValue::Null},
        {"text", text}, {"error", error}, {"hasSpec", hasSpec}, {"specPass", specPass},
        {"steps", QJsonArray::fromStringList(steps)},
    };
}

QJsonObject McAggregate::toJson() const {
    return QJsonObject{
        {"name", name}, {"n", n}, {"passed", passed},
        {"mean", mean}, {"stddev", stddev}, {"min", minVal}, {"max", maxVal}, {"yieldPct", yieldPct},
    };
}

QJsonObject MeasProgramResult::toJson() const {
    QJsonArray arr;
    for (const MeasResult& r : results) arr.append(r.toJson());
    return QJsonObject{
        {"ok", ok}, {"autostopped", autostopped}, {"results", arr},
        {"errors", QJsonArray::fromStringList(errors)},
    };
}

MeasResult evaluateMeasSpec(const MeasSpec& spec, const Lookup& lookup,
                            const QMap<QString, QString>& aliases) {
    MeasResult r;
    r.name = spec.name.trimmed();
    r.expression = spec.expression.trimmed();
    if (r.name.isEmpty() || r.expression.isEmpty()) {
        r.error = QStringLiteral("Measurement name and expression are required.");
        return r;
    }
    QString expErr;
    const QString expanded = expandParamsAndAliases(r.expression, aliases, {}, {}, &expErr);
    if (!expErr.isEmpty()) {
        r.error = expErr;
        return r;
    }
    try {
        std::vector<std::string> steps;
        const Wave w = evaluate(expanded.toStdString(), lookup, &steps);
        for (const std::string& s : steps) r.steps.append(QString::fromStdString(s));
        r.ok = true;
        if (w.scalar()) {
            r.isScalar = true;
            r.value = w.y.front().real();
            r.text = QString::fromStdString(si(r.value));
            if (spec.minSpec.has_value() || spec.maxSpec.has_value()) {
                r.hasSpec = true;
                r.specPass = std::isfinite(r.value)
                    && (!spec.minSpec || r.value >= *spec.minSpec)
                    && (!spec.maxSpec || r.value <= *spec.maxSpec);
            }
        } else {
            r.text = QStringLiteral("Waveform (%1 pts)").arg(w.x.size());
        }
    } catch (const std::exception& ex) {
        r.error = QString::fromUtf8(ex.what());
    }
    return r;
}

MeasProgramResult runMeasScript(const QString& script, const Lookup& lookup,
                                const QMap<QString, double>& initialParams) {
    MeasProgramResult prog;
    QMap<QString, QString> aliases;
    QMap<QString, QString> macros;
    QMap<QString, QStringList> macroArgs;
    for (auto it = initialParams.constBegin(); it != initialParams.constEnd(); ++it) {
        aliases.insert(it.key(), QString::number(it.value(), 'g', 12));
    }

    auto execLine = [&](const QString& rawLine, const QMap<QString, QString>& localAliases) -> bool {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith("//")) return true;
        QMap<QString, QString> env = aliases;
        for (auto it = localAliases.constBegin(); it != localAliases.constEnd(); ++it) env.insert(it.key(), it.value());

        if (line.startsWith("macro ")) {
            static const QRegularExpression re(QStringLiteral("^macro\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*\\(([^)]*)\\)\\s*=\\s*(.+)$"));
            auto m = re.match(line);
            if (!m.hasMatch()) { prog.ok = false; prog.errors.append("Invalid macro: " + line); return false; }
            macros.insert(m.captured(1), m.captured(3).trimmed());
            const QString ab = m.captured(2).trimmed();
            macroArgs.insert(m.captured(1), ab.isEmpty() ? QStringList{} : ab.split(','));
            return true;
        }
        if (line.startsWith("param ")) {
            const int eq = line.indexOf('=');
            if (eq < 0) { prog.ok = false; prog.errors.append("Invalid param: " + line); return false; }
            const QString nm = line.mid(6, eq - 6).trimmed();
            const QString rhs = line.mid(eq + 1).trimmed();
            QString err;
            const QString exp = expandParamsAndAliases(rhs, env, macros, macroArgs, &err);
            if (!err.isEmpty()) { prog.ok = false; prog.errors.append(err); return false; }
            try {
                const Wave w = evaluate(exp.toStdString(), lookup);
                if (!w.scalar()) { prog.ok = false; prog.errors.append("param must be scalar: " + nm); return false; }
                aliases.insert(nm, QString::number(w.y.front().real(), 'g', 12));
            } catch (const std::exception& ex) {
                prog.ok = false;
                prog.errors.append(QString::fromUtf8(ex.what()));
                return false;
            }
            return true;
        }
        if (line.startsWith("meas ")) {
            const int eq = line.indexOf('=');
            if (eq < 0) { prog.ok = false; prog.errors.append("Invalid meas: " + line); return false; }
            MeasSpec spec;
            spec.name = line.mid(5, eq - 5).trimmed();
            QString rhs = line.mid(eq + 1).trimmed();
            // Pull trailing min= / max= / autostop tokens.
            const QStringList toks = rhs.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
            QStringList exprToks;
            for (const QString& t : toks) {
                QString optErr;
                if (t == "autostop") spec.autostop = true;
                else if (parseOptNum(t, "min", &spec.minSpec, &optErr)) {}
                else if (parseOptNum(t, "max", &spec.maxSpec, &optErr)) {}
                else if (!optErr.isEmpty()) { prog.ok = false; prog.errors.append(optErr); return false; }
                else exprToks.append(t);
            }
            QString expErr;
            spec.expression = expandParamsAndAliases(exprToks.join(' '), env, macros, macroArgs, &expErr);
            if (!expErr.isEmpty()) { prog.ok = false; prog.errors.append(expErr); return false; }
            MeasResult r = evaluateMeasSpec(spec, lookup, {});
            if (!r.ok) { prog.ok = false; prog.errors.append(spec.name + ": " + r.error); }
            else if (r.isScalar) aliases.insert(spec.name, QString::number(r.value, 'g', 12));
            prog.results.append(r);
            if (spec.autostop && r.ok && r.hasSpec && !r.specPass) {
                prog.autostopped = true;
                return false;
            }
            return true;
        }
        prog.ok = false;
        prog.errors.append("Unknown directive: " + line);
        return false;
    };

    const QStringList lines = script.split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.startsWith("foreach ") && line.endsWith('{')) {
            static const QRegularExpression re(QStringLiteral("^foreach\\s+([A-Za-z_][A-Za-z0-9_]*)\\s+in\\s+([^\\{]+)\\{$"));
            auto m = re.match(line);
            if (!m.hasMatch()) { prog.ok = false; prog.errors.append("Invalid foreach: " + line); break; }
            const QString var = m.captured(1);
            const QStringList vals = m.captured(2).split(',', Qt::SkipEmptyParts);
            QStringList body;
            while (++i < lines.size() && lines[i].trimmed() != "}") body.append(lines[i]);
            for (const QString& rawV : vals) {
                QMap<QString, QString> local{{var, rawV.trimmed()}};
                for (const QString& bl : body) {
                    if (!execLine(bl, local) && prog.autostopped) return prog;
                }
            }
        } else if (line.startsWith("if ") && line.endsWith('{')) {
            const int lp = line.indexOf('('), rp = line.lastIndexOf(')');
            QStringList body;
            while (++i < lines.size() && lines[i].trimmed() != "}") body.append(lines[i]);
            if (lp < 0 || rp <= lp) { prog.ok = false; prog.errors.append("Invalid if: " + line); continue; }
            QString err;
            const QString cond = expandParamsAndAliases(line.mid(lp + 1, rp - lp - 1), aliases, macros, macroArgs, &err);
            if (!err.isEmpty()) { prog.ok = false; prog.errors.append(err); continue; }
            try {
                const Wave w = evaluate(cond.toStdString(), lookup);
                if (w.scalar() && w.y.front().real() != 0.0) {
                    for (const QString& bl : body) {
                        if (!execLine(bl, {}) && prog.autostopped) return prog;
                    }
                }
            } catch (const std::exception& ex) { prog.ok = false; prog.errors.append(QString::fromUtf8(ex.what())); }
        } else {
            if (!execLine(line, {}) && prog.autostopped) return prog;
        }
    }
    return prog;
}

McAggregate aggregateMonteCarlo(const QString& name, const std::vector<double>& samples,
                                std::optional<double> minSpec, std::optional<double> maxSpec) {
    McAggregate agg;
    agg.name = name;
    if (samples.empty()) return agg;
    agg.n = static_cast<int>(samples.size());
    agg.minVal = samples.front();
    agg.maxVal = samples.front();
    double sum = 0.0;
    for (double v : samples) {
        sum += v;
        agg.minVal = std::min(agg.minVal, v);
        agg.maxVal = std::max(agg.maxVal, v);
        const bool ok = std::isfinite(v) && (!minSpec || v >= *minSpec) && (!maxSpec || v <= *maxSpec);
        if (ok) ++agg.passed;
    }
    agg.mean = sum / agg.n;
    double var = 0.0;
    for (double v : samples) { const double d = v - agg.mean; var += d * d; }
    agg.stddev = agg.n > 1 ? std::sqrt(var / (agg.n - 1)) : 0.0;
    agg.yieldPct = 100.0 * static_cast<double>(agg.passed) / agg.n;
    return agg;
}

}  // namespace sim
