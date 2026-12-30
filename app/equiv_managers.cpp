#include "app/equiv_managers.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSplitter>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

namespace {
QMap<QString, QStringList> parseVerilogAssignFanin(const QString& text) {
    QMap<QString, QStringList> out;
    const QRegularExpression asRe(QStringLiteral("\\bassign\\s+([A-Za-z_][A-Za-z0-9_$]*)\\s*=\\s*([^;]+);"));
    const QRegularExpression idRe(QStringLiteral("\\b([A-Za-z_][A-Za-z0-9_$]*)\\b"));
    auto it = asRe.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        QStringList deps;
        auto di = idRe.globalMatch(m.captured(2));
        while (di.hasNext()) {
            const QString tok = di.next().captured(1);
            if (!deps.contains(tok)) deps.append(tok);
        }
        out.insert(m.captured(1), deps);
    }
    return out;
}
}  // namespace

bool EquivGateManagerWidget::compareVerilogFiles(const QString& goldPath, const QString& revPath, const QString& topModule) {
    QFile fg(goldPath), fr(revPath);
    if (!fg.open(QIODevice::ReadOnly | QIODevice::Text) || !fr.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const auto gMap = parseVerilogAssignFanin(QString::fromUtf8(fg.readAll()));
    const auto rMap = parseVerilogAssignFanin(QString::fromUtf8(fr.readAll()));

    bool provedEq = false;
    const QString yosys = QStandardPaths::findExecutable(QStringLiteral("yosys"));
    if (!yosys.isEmpty() && !topModule.isEmpty()) {
        const QString script = QStringLiteral(
            "read_verilog \"%1\"; prep -top %3; design -stash gold; "
            "read_verilog \"%2\"; prep -top %3; design -stash gate; "
            "design -copy-from gold -as gold %3; design -copy-from gate -as gate %3; "
            "equiv_make gold gate equiv; prep -top equiv; equiv_simple -seq 2; equiv_status -assert")
            .arg(goldPath, revPath, topModule);
        QProcess p;
        p.start(yosys, {QStringLiteral("-q"), QStringLiteral("-p"), script});
        if (p.waitForFinished(30000)) provedEq = (p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0);
    }

    QSet<QString> keys;
    for (auto it = gMap.begin(); it != gMap.end(); ++it) keys.insert(it.key());
    for (auto it = rMap.begin(); it != rMap.end(); ++it) keys.insert(it.key());
    QList<EquivGatePair> pairs;
    for (const QString& k : keys) {
        pairs.append({gMap.contains(k) ? k : QStringLiteral("<missing>"),
                      rMap.contains(k) ? k : QStringLiteral("<missing>"),
                      gMap.value(k), rMap.value(k), provedEq});
    }
    setPairs(pairs);
    return true;
}

EquivGateManagerWidget::EquivGateManagerWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Equivalence gate manager"));
    auto* root = new QVBoxLayout(this);
    auto* split = new QSplitter(Qt::Horizontal, this);
    goldenTree_ = new QTreeWidget(split);
    goldenTree_->setHeaderLabels({QStringLiteral("Golden Gate / Fanin"), QStringLiteral("Status")});
    goldenTree_->header()->setSectionResizeMode(QHeaderView::Stretch);
    revisedTree_ = new QTreeWidget(split);
    revisedTree_->setHeaderLabels({QStringLiteral("Revised Gate / Fanin"), QStringLiteral("Status")});
    revisedTree_->header()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);
}

void EquivGateManagerWidget::setPairs(const QList<EquivGatePair>& pairs) {
    pairs_ = pairs;
    goldenTree_->clear();
    revisedTree_->clear();
    const Theme& t = Theme::current();
    for (const EquivGatePair& p : pairs_) {
        const QString st = p.equivalent ? QStringLiteral("EQ") : QStringLiteral("NEQ");
        auto* g = new QTreeWidgetItem(goldenTree_, {p.goldenGate, st});
        auto* r = new QTreeWidgetItem(revisedTree_, {p.revisedGate, st});
        g->setForeground(1, p.equivalent ? t.pass : t.fail);
        r->setForeground(1, p.equivalent ? t.pass : t.fail);
        for (const QString& fi : p.goldenFanin) new QTreeWidgetItem(g, {fi, QStringLiteral("fanin")});
        for (const QString& fi : p.revisedFanin) new QTreeWidgetItem(r, {fi, QStringLiteral("fanin")});
        g->setExpanded(true);
        r->setExpanded(true);
    }
}

int EquivGateManagerWidget::nonEquivalentCount() const {
    int n = 0;
    for (const EquivGatePair& p : pairs_) if (!p.equivalent) ++n;
    return n;
}

QJsonObject EquivGateManagerWidget::stateJson() const {
    return QJsonObject{{"pairs", pairs_.size()}, {"nonEquivalent", nonEquivalentCount()}};
}

}  // namespace app
