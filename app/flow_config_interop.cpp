#include "app/flow_config_interop.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPlainTextEdit>
#include <QVBoxLayout>

namespace app {

bool FlowConfigPanel::saveConfigJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(cfg_.toJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool FlowConfigPanel::loadConfigJson(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Cannot open %1").arg(path);
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("Invalid JSON in %1").arg(path);
        return false;
    }
    FlowConfigInterop next;
    if (!FlowConfigInterop::fromJson(doc.object(), &next, error)) return false;
    setConfig(next);
    return true;
}

bool FlowConfigPanel::exportOpenRoadVars(const QString& path) const {
    QString err;
    if (!cfg_.validate(&err)) return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QString tcl = QStringLiteral(
        "# Neutral OpenROAD/OpenSTA flow variables\n"
        "set DESIGN_NAME {%1}\nset TOP_MODULE {%2}\nset PDK_NAME {%3}\n"
        "set TECH_LEF {%4}\nset STDCELL_LEFS {%5}\nset LIB_FILES {%6}\nset CLOCK_PERIOD_NS %7\n")
        .arg(cfg_.designName, cfg_.topModule, cfg_.pdkName, cfg_.techLef,
             cfg_.stdcellLefs.join(QLatin1Char(' ')), cfg_.libertyFiles.join(QLatin1Char(' ')))
        .arg(cfg_.clockPeriodNs);
    f.write(tcl.toUtf8());
    return true;
}

bool FlowConfigInterop::validate(QString* error) const {
    if (designName.trimmed().isEmpty() || topModule.trimmed().isEmpty() || pdkName.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("designName, topModule, and pdkName are required.");
        return false;
    }
    if (clockPeriodNs <= 0.0) {
        if (error) *error = QStringLiteral("clockPeriodNs must be positive.");
        return false;
    }
    return true;
}

QJsonObject FlowConfigInterop::toJson() const {
    return QJsonObject{
        {"schemaVersion", 1},
        {"designName", designName},
        {"topModule", topModule},
        {"pdkName", pdkName},
        {"techLef", techLef},
        {"stdcellLefs", QJsonArray::fromStringList(stdcellLefs)},
        {"libertyFiles", QJsonArray::fromStringList(libertyFiles)},
        {"clockPeriodNs", clockPeriodNs},
    };
}

bool FlowConfigInterop::fromJson(const QJsonObject& obj, FlowConfigInterop* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported flow config schemaVersion.");
        return false;
    }
    FlowConfigInterop c;
    c.designName = obj.value("designName").toString();
    c.topModule = obj.value("topModule").toString();
    c.pdkName = obj.value("pdkName").toString();
    c.techLef = obj.value("techLef").toString();
    for (const auto& v : obj.value("stdcellLefs").toArray()) c.stdcellLefs.append(v.toString());
    for (const auto& v : obj.value("libertyFiles").toArray()) c.libertyFiles.append(v.toString());
    c.clockPeriodNs = obj.value("clockPeriodNs").toDouble(0.0);
    if (!c.validate(error)) return false;
    *out = std::move(c);
    return true;
}

FlowConfigPanel::FlowConfigPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Open PDK flow config interop"));
    auto* root = new QVBoxLayout(this);
    status_ = new QLabel(QStringLiteral("No flow config loaded"), this);
    root->addWidget(status_);
    jsonView_ = new QPlainTextEdit(this);
    jsonView_->setReadOnly(true);
    root->addWidget(jsonView_, 1);
}

void FlowConfigPanel::setConfig(const FlowConfigInterop& cfg) {
    cfg_ = cfg;
    QString err;
    const bool ok = cfg_.validate(&err);
    status_->setText(ok ? QStringLiteral("Valid config for %1 (%2)").arg(cfg_.designName, cfg_.pdkName) : err);
    jsonView_->setPlainText(QString::fromUtf8(QJsonDocument(cfg_.toJson()).toJson(QJsonDocument::Indented)));
}

QJsonObject FlowConfigPanel::stateJson() const { return cfg_.toJson(); }

}  // namespace app
