#include "app/rtl_debug_cockpit.h"
#include "flow/vcd.h"

#include <QComboBox>
#include <QFile>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QSplitter>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <exception>

namespace app {

bool RtlDebugCockpitWidget::loadVerilogFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString code = QString::fromUtf8(f.readAll());
    setSource(code);
    QStringList insts;
    const QRegularExpression modRe(QStringLiteral("^\\s*module\\s+([A-Za-z_][A-Za-z0-9_$]*)"));
    const QRegularExpression instRe(QStringLiteral("^\\s*([A-Za-z_][A-Za-z0-9_$]*)\\s+([A-Za-z_][A-Za-z0-9_$]*)\\s*\\("));
    for (const QString& raw : code.split(QLatin1Char('\n'))) {
        if (auto m = modRe.match(raw); m.hasMatch()) insts.append(QStringLiteral("module ") + m.captured(1));
        else if (auto mi = instRe.match(raw); mi.hasMatch()) {
            const QString t = mi.captured(1);
            if (t != QStringLiteral("if") && t != QStringLiteral("case") && t != QStringLiteral("assign") &&
                t != QStringLiteral("always") && t != QStringLiteral("for") && t != QStringLiteral("module"))
                insts.append(t + QStringLiteral(" ") + mi.captured(2));
        }
    }
    setHierarchy(insts);
    messages_->clear();
    const QString verilator = QStandardPaths::findExecutable(QStringLiteral("verilator"));
    const QString iverilog = QStandardPaths::findExecutable(QStringLiteral("iverilog"));
    if (!verilator.isEmpty()) {
        QProcess p;
        p.start(verilator, {QStringLiteral("--lint-only"), QStringLiteral("-Wall"), path});
        if (p.waitForFinished(15000)) {
            const QString log = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
            if (log.isEmpty()) addMessage(QStringLiteral("verilator lint: clean"));
            else for (const QString& l : log.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) addMessage(l);
        }
    } else if (!iverilog.isEmpty()) {
        QProcess p;
        p.start(iverilog, {QStringLiteral("-g2012"), QStringLiteral("-tnull"), QStringLiteral("-Wall"), path});
        if (p.waitForFinished(15000)) {
            const QString log = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
            if (log.isEmpty()) addMessage(QStringLiteral("iverilog lint: clean"));
            else for (const QString& l : log.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) addMessage(l);
        }
    }
    return true;
}

bool RtlDebugCockpitWidget::loadVcdFile(const QString& vcdPath) {
    try {
        const flow::Vcd v = flow::readVcd(vcdPath.toStdString(), true);
        QStringList sigs;
        for (const auto& s : v.vars) sigs.append(QString::fromStdString(s.name));
        setHierarchy(sigs);
        addMessage(QStringLiteral("Loaded VCD: %1 signal(s)").arg(sigs.size()));
        return true;
    } catch (const std::exception& e) {
        addMessage(QStringLiteral("VCD error: %1").arg(QString::fromUtf8(e.what())));
        return false;
    }
}

RtlDebugCockpitWidget::RtlDebugCockpitWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("RTL debug cockpit"));
    auto* root = new QVBoxLayout(this);
    modeCombo_ = new QComboBox(this);
    modeCombo_->addItems({QStringLiteral("Full-Hierarchical"), QStringLiteral("Browser")});
    modeCombo_->setProperty("api", "ui_rtl_debug_cockpit");
    root->addWidget(modeCombo_);

    auto* top = new QSplitter(Qt::Horizontal, this);
    hier_ = new QTreeWidget(top);
    hier_->setHeaderLabels({QStringLiteral("Hierarchy")});
    source_ = new QPlainTextEdit(top);
    source_->setReadOnly(true);

    auto* outer = new QSplitter(Qt::Vertical, this);
    outer->addWidget(top);
    messages_ = new QListWidget(outer);
    root->addWidget(outer, 1);
}

void RtlDebugCockpitWidget::setHierarchy(const QStringList& instances) {
    hier_->clear();
    for (const QString& inst : instances) new QTreeWidgetItem(hier_, {inst});
}

void RtlDebugCockpitWidget::setSource(const QString& code) { source_->setPlainText(code); }
void RtlDebugCockpitWidget::addMessage(const QString& msg) { messages_->addItem(msg); }

void RtlDebugCockpitWidget::setSchemaMode(const QString& mode) {
    const int idx = modeCombo_->findText(mode);
    if (idx >= 0) modeCombo_->setCurrentIndex(idx);
}

QString RtlDebugCockpitWidget::schemaMode() const { return modeCombo_->currentText(); }

QJsonObject RtlDebugCockpitWidget::stateJson() const {
    return QJsonObject{{"mode", schemaMode()}, {"instances", hier_->topLevelItemCount()}, {"messages", messages_->count()}};
}

}  // namespace app
