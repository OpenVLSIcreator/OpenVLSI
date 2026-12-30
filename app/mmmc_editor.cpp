#include "app/mmmc_editor.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool MmmcEditorWidget::saveConfigJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(cfg_.toJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool MmmcEditorWidget::loadConfigJson(const QString& path, QString* error) {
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
    MmmcConfig next;
    if (!MmmcConfig::fromJson(doc.object(), &next, error)) return false;
    return setConfig(next, error);
}

bool MmmcEditorWidget::exportTclFile(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(cfg_.exportTcl().toUtf8());
    return true;
}

bool MmmcConfig::validate(QString* error) const {
    QStringList seen;
    for (const MmmcAnalysisView& v : views) {
        if (v.name.trimmed().isEmpty() || v.constraintMode.trimmed().isEmpty() || v.delayCorner.trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("Analysis view requires name, constraintMode, and delayCorner.");
            return false;
        }
        if (seen.contains(v.name)) {
            if (error) *error = QStringLiteral("Duplicate analysis view '%1'.").arg(v.name);
            return false;
        }
        seen.append(v.name);
    }
    return true;
}

QString MmmcConfig::exportTcl() const {
    QStringList lines, setup, hold;
    lines << "# Generated MMMC analysis views";
    for (const MmmcAnalysisView& v : views) {
        lines << QStringLiteral("create_analysis_view -name %1 -constraint_mode %2 -delay_corner %3")
                     .arg(v.name, v.constraintMode, v.delayCorner);
        if (v.activeSetup) setup.append(v.name);
        if (v.activeHold) hold.append(v.name);
    }
    if (!setup.isEmpty() || !hold.isEmpty()) {
        lines << QStringLiteral("set_analysis_view -setup {%1} -hold {%2}").arg(setup.join(' '), hold.join(' '));
    }
    return lines.join('\n');
}

QJsonObject MmmcConfig::toJson() const {
    QJsonArray arr;
    for (const MmmcAnalysisView& v : views) {
        arr.append(QJsonObject{
            {"name", v.name}, {"constraintMode", v.constraintMode}, {"delayCorner", v.delayCorner},
            {"librarySet", v.librarySet}, {"rcCorner", v.rcCorner},
            {"activeSetup", v.activeSetup}, {"activeHold", v.activeHold},
        });
    }
    return QJsonObject{{"schemaVersion", 1}, {"views", arr}};
}

bool MmmcConfig::fromJson(const QJsonObject& obj, MmmcConfig* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported MMMC schemaVersion.");
        return false;
    }
    MmmcConfig c;
    for (const QJsonValue& x : obj.value("views").toArray()) {
        const QJsonObject o = x.toObject();
        c.views.append({o.value("name").toString(), o.value("constraintMode").toString(),
                        o.value("delayCorner").toString(), o.value("librarySet").toString(),
                        o.value("rcCorner").toString(), o.value("activeSetup").toBool(true),
                        o.value("activeHold").toBool(true)});
    }
    if (!c.validate(error)) return false;
    *out = std::move(c);
    return true;
}

MmmcEditorWidget::MmmcEditorWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("MMMC configuration editor"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel("0 analysis views", this);
    table_ = new QTableWidget(0, 7, this);
    table_->setHorizontalHeaderLabels({"View", "Constraint Mode", "Delay Corner", "Library Set", "RC Corner", "Setup", "Hold"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(summary_);
    root->addWidget(table_, 1);
}

bool MmmcEditorWidget::setConfig(const MmmcConfig& cfg, QString* error) {
    if (!cfg.validate(error)) return false;
    cfg_ = cfg;
    table_->setRowCount(cfg_.views.size());
    for (int i = 0; i < cfg_.views.size(); ++i) {
        const MmmcAnalysisView& v = cfg_.views[i];
        table_->setItem(i, 0, new QTableWidgetItem(v.name));
        table_->setItem(i, 1, new QTableWidgetItem(v.constraintMode));
        table_->setItem(i, 2, new QTableWidgetItem(v.delayCorner));
        table_->setItem(i, 3, new QTableWidgetItem(v.librarySet));
        table_->setItem(i, 4, new QTableWidgetItem(v.rcCorner));
        table_->setItem(i, 5, new QTableWidgetItem(v.activeSetup ? "yes" : "no"));
        table_->setItem(i, 6, new QTableWidgetItem(v.activeHold ? "yes" : "no"));
    }
    summary_->setText(QStringLiteral("%1 analysis view(s)").arg(cfg_.views.size()));
    return true;
}

QJsonObject MmmcEditorWidget::stateJson() const {
    return QJsonObject{{"config", cfg_.toJson()}, {"tcl", cfg_.exportTcl()}};
}

}  // namespace app
