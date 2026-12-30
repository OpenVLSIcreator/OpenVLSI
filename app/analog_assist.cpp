#include "app/analog_assist.h"

#include <QListWidget>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QVBoxLayout>

namespace app {

namespace {
QStringList spiceElementLines(const QString& text) {
    QStringList out;
    bool first = true;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        if (first) { first = false; continue; }  // title line
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('*')) || line.startsWith(QLatin1Char('.'))) continue;
        out.append(line);
    }
    return out;
}
}  // namespace

bool AnalogAssistPanel::runSpiceErc(const QString& spiceText) {
    QStringList warnings;
    QSet<QString> models, seenNames;
    QMap<QString, int> nodeDeg;
    bool first = true;
    const QRegularExpression ws(QStringLiteral("\\s+"));
    for (const QString& raw : spiceText.split(QLatin1Char('\n'))) {
        if (first) { first = false; continue; }
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('*'))) continue;
        const QStringList tok = line.split(ws, Qt::SkipEmptyParts);
        if (tok.isEmpty()) continue;
        if (tok[0].compare(QStringLiteral(".model"), Qt::CaseInsensitive) == 0 && tok.size() >= 2) {
            models.insert(tok[1].toUpper());
            continue;
        }
        if (tok[0].startsWith(QLatin1Char('.'))) continue;
        const QString name = tok[0].toUpper();
        if (seenNames.contains(name)) warnings.append(QStringLiteral("Duplicate element %1").arg(name));
        seenNames.insert(name);
        const QChar kind = name[0];
        if ((kind == QLatin1Char('R') || kind == QLatin1Char('C') || kind == QLatin1Char('L') ||
             kind == QLatin1Char('V') || kind == QLatin1Char('I') || kind == QLatin1Char('D')) && tok.size() >= 3) {
            const QString n1 = tok[1].toUpper(), n2 = tok[2].toUpper();
            nodeDeg[n1] += 1;
            nodeDeg[n2] += 1;
            if (kind == QLatin1Char('V') && n1 == n2) warnings.append(QStringLiteral("Shorted voltage source %1 on node %2").arg(name, n1));
            if ((kind == QLatin1Char('R') || kind == QLatin1Char('C')) && tok.size() >= 4 && tok[3] == QStringLiteral("0"))
                warnings.append(QStringLiteral("Zero-value %1").arg(name));
        } else if ((kind == QLatin1Char('Q') || kind == QLatin1Char('J') || kind == QLatin1Char('M')) && tok.size() >= 4) {
            const int nTerms = (kind == QLatin1Char('M')) ? 4 : 3;
            for (int t = 1; t <= nTerms && t < tok.size(); ++t) nodeDeg[tok[t].toUpper()] += 1;
            if (nTerms + 1 < tok.size()) {
                const QString mname = tok[nTerms + 1].toUpper();
                if (!mname.contains(QLatin1Char('=')) && !models.contains(mname))
                    warnings.append(QStringLiteral("Missing .model '%1' referenced by %2").arg(mname, name));
            }
        }
    }
    for (auto it = nodeDeg.begin(); it != nodeDeg.end(); ++it) {
        if (it.key() != QStringLiteral("0") && it.key() != QStringLiteral("GND") && it.value() < 2)
            warnings.append(QStringLiteral("Floating node '%1' (only 1 connection)").arg(it.key()));
    }
    setLiveWarnings(warnings);
    return warnings.isEmpty();
}

void AnalogAssistPanel::diffNetlists(const QString& oldSpice, const QString& newSpice) {
    const QStringList a = spiceElementLines(oldSpice);
    const QStringList b = spiceElementLines(newSpice);
    const QSet<QString> sa(a.begin(), a.end()), sb(b.begin(), b.end());
    QStringList added, removed;
    for (const QString& l : b) if (!sa.contains(l)) added.append(l);
    for (const QString& l : a) if (!sb.contains(l)) removed.append(l);
    setSchematicDiff(added, removed);
}

AnalogAssistPanel::AnalogAssistPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Custom schematic analog assist"));
    auto* root = new QVBoxLayout(this);
    list_ = new QListWidget(this);
    root->addWidget(list_, 1);
}

void AnalogAssistPanel::setLiveWarnings(const QStringList& warnings) {
    list_->clear();
    for (const QString& w : warnings) list_->addItem(QStringLiteral("[ERC] ") + w);
}

void AnalogAssistPanel::setSchematicDiff(const QStringList& added, const QStringList& removed) {
    diffCount_ = added.size() + removed.size();
    for (const QString& a : added) list_->addItem(QStringLiteral("[+SCH] ") + a);
    for (const QString& r : removed) list_->addItem(QStringLiteral("[-SCH] ") + r);
}

int AnalogAssistPanel::warningCount() const {
    int n = 0;
    for (int i = 0; i < list_->count(); ++i) if (list_->item(i)->text().startsWith(QStringLiteral("[ERC] "))) ++n;
    return n;
}

QJsonObject AnalogAssistPanel::stateJson() const {
    return QJsonObject{{"warnings", warningCount()}, {"diffCount", diffCount_}};
}

}  // namespace app
