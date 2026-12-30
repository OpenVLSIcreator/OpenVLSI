#include "app/testbench_summary.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace app {
namespace {

QTableWidgetItem* checkItem(bool checked) {
    auto* it = new QTableWidgetItem();
    it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    it->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    return it;
}

}  // namespace

bool TestbenchConfig::validate(QString* error) const {
    if (!std::isfinite(temperatureC) || temperatureC < -273.15 || temperatureC > 500.0) {
        if (error) *error = QStringLiteral("Temperature must be between -273.15 C and 500 C.");
        return false;
    }
    if (plotMode != QStringLiteral("replace") && plotMode != QStringLiteral("append")) {
        if (error) *error = QStringLiteral("Plot mode must be 'replace' or 'append'.");
        return false;
    }
    for (const TbVariableRow& v : variables) {
        if (v.name.trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("Design variable name cannot be empty.");
            return false;
        }
    }
    for (const TbOutputRow& o : outputs) {
        if (o.name.trimmed().isEmpty() || o.expression.trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("Output name and expression are required.");
            return false;
        }
    }
    return true;
}

QString TestbenchConfig::toSpiceDeckFragment(QString* error) const {
    if (!validate(error)) return {};
    QStringList lines;
    lines << QStringLiteral(".temp %1").arg(QString::number(temperatureC, 'g', 8));
    for (const TbVariableRow& v : variables) {
        lines << QStringLiteral(".param %1=%2").arg(v.name.trimmed(), v.value.trimmed());
    }
    for (const TbAnalysisRow& a : analyses) {
        if (!a.enabled || a.type.trimmed().isEmpty()) continue;
        lines << QStringLiteral(".%1 %2").arg(a.type.trimmed().toLower(), a.arguments.trimmed()).trimmed();
    }
    for (const TbOutputRow& o : outputs) {
        if (o.save) lines << QStringLiteral("* output %1 = %2 (plot=%3 march=%4)")
                                 .arg(o.name.trimmed(), o.expression.trimmed(),
                                      o.plot ? "1" : "0", o.march ? "1" : "0");
    }
    return lines.join('\n');
}

QJsonObject TestbenchConfig::toJson() const {
    QJsonArray an, va, ou;
    for (const TbAnalysisRow& a : analyses) {
        an.append(QJsonObject{{"type", a.type}, {"arguments", a.arguments}, {"enabled", a.enabled}});
    }
    for (const TbVariableRow& v : variables) {
        va.append(QJsonObject{{"name", v.name}, {"value", v.value}});
    }
    for (const TbOutputRow& o : outputs) {
        ou.append(QJsonObject{{"name", o.name}, {"expression", o.expression}, {"value", o.lastValue},
                              {"plot", o.plot}, {"save", o.save}, {"march", o.march}});
    }
    return QJsonObject{
        {"schemaVersion", 1}, {"library", library}, {"cell", cell}, {"view", view},
        {"simulator", simulator}, {"temperatureC", temperatureC}, {"plotMode", plotMode},
        {"analyses", an}, {"variables", va}, {"outputs", ou},
    };
}

bool TestbenchConfig::fromJson(const QJsonObject& obj, TestbenchConfig* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported testbench schemaVersion.");
        return false;
    }
    TestbenchConfig c;
    c.library = obj.value("library").toString();
    c.cell = obj.value("cell").toString();
    c.view = obj.value("view").toString();
    c.simulator = obj.value("simulator").toString("treespice");
    c.temperatureC = obj.value("temperatureC").toDouble(27.0);
    c.plotMode = obj.value("plotMode").toString("replace");
    const QJsonArray an = obj.value("analyses").toArray();
    for (const QJsonValue& v : an) {
        const QJsonObject o = v.toObject();
        c.analyses.append({o.value("type").toString(), o.value("arguments").toString(), o.value("enabled").toBool(true)});
    }
    const QJsonArray va = obj.value("variables").toArray();
    for (const QJsonValue& v : va) {
        const QJsonObject o = v.toObject();
        c.variables.append({o.value("name").toString(), o.value("value").toString()});
    }
    const QJsonArray ou = obj.value("outputs").toArray();
    for (const QJsonValue& v : ou) {
        const QJsonObject o = v.toObject();
        c.outputs.append({o.value("name").toString(), o.value("expression").toString(), o.value("value").toString(),
                          o.value("plot").toBool(true), o.value("save").toBool(true), o.value("march").toBool(false)});
    }
    if (!c.validate(error)) return false;
    *out = c;
    return true;
}

TestbenchSummaryWidget::TestbenchSummaryWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Testbench summary"));
    auto* outer = new QHBoxLayout(this);
    auto* mainCol = new QVBoxLayout();

    // Design header
    auto* designRow = new QHBoxLayout();
    libEdit_ = new QLineEdit(this); libEdit_->setPlaceholderText("library");
    cellEdit_ = new QLineEdit(this); cellEdit_->setPlaceholderText("cell");
    viewEdit_ = new QLineEdit(this); viewEdit_->setPlaceholderText("view");
    designRow->addWidget(new QLabel("Design:", this));
    designRow->addWidget(libEdit_); designRow->addWidget(cellEdit_); designRow->addWidget(viewEdit_);
    mainCol->addLayout(designRow);

    auto* split = new QSplitter(Qt::Vertical, this);
    analysesTable_ = new QTableWidget(0, 4, split);
    analysesTable_->setHorizontalHeaderLabels({"#", "Type", "Arguments", "Enable"});
    analysesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    varsTable_ = new QTableWidget(0, 3, split);
    varsTable_->setHorizontalHeaderLabels({"#", "Name", "Value"});
    varsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    outputsTable_ = new QTableWidget(0, 7, split);
    outputsTable_->setHorizontalHeaderLabels({"#", "Name", "Expr", "Value", "Plot", "Save", "March"});
    outputsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    mainCol->addWidget(split, 1);

    // Status bar
    auto* st = new QHBoxLayout();
    tempEdit_ = new QLineEdit("27", this); tempEdit_->setMaximumWidth(70);
    simCombo_ = new QComboBox(this); simCombo_->addItems({"treespice", "ngspice", "xyce"});
    plotModeCombo_ = new QComboBox(this); plotModeCombo_->addItems({"replace", "append"});
    statusLabel_ = new QLabel("Ready", this);
    st->addWidget(new QLabel("Temp (C):", this)); st->addWidget(tempEdit_);
    st->addWidget(new QLabel("Sim:", this)); st->addWidget(simCombo_);
    st->addWidget(new QLabel("Plot:", this)); st->addWidget(plotModeCombo_);
    st->addWidget(statusLabel_, 1);
    mainCol->addLayout(st);
    outer->addLayout(mainCol, 1);

    // Right-hand launcher strip
    auto* rail = new QVBoxLayout();
    auto* runBtn = new QPushButton("Run", this);
    auto* addABtn = new QPushButton("+ Analysis", this);
    auto* addVBtn = new QPushButton("+ Variable", this);
    auto* addOBtn = new QPushButton("+ Output", this);
    auto* calcBtn = new QPushButton("Calculator", this);
    auto* dpBtn = new QPushButton("Direct Plot", this);
    for (QPushButton* b : {runBtn, addABtn, addVBtn, addOBtn, calcBtn, dpBtn}) rail->addWidget(b);
    rail->addStretch(1);
    outer->addLayout(rail);

    connect(runBtn, &QPushButton::clicked, this, [this] { collectFromUi(); emit runRequested(cfg_); });
    connect(addABtn, &QPushButton::clicked, this, [this] { addAnalysisRow({"tran", "1n 1u", true}); collectFromUi(); });
    connect(addVBtn, &QPushButton::clicked, this, [this] { addVariableRow({"vdd", "1.2"}); collectFromUi(); });
    connect(addOBtn, &QPushButton::clicked, this, [this] { addOutputRow({"out_max", "ymax(VT(out))", "", true, true, false}); collectFromUi(); });
    connect(calcBtn, &QPushButton::clicked, this, [this] { emit launchRequested("calculator"); });
    connect(dpBtn, &QPushButton::clicked, this, [this] { emit launchRequested("direct_plot"); });
    for (QLineEdit* e : {libEdit_, cellEdit_, viewEdit_, tempEdit_}) connect(e, &QLineEdit::textChanged, this, [this] { if (!quiet_) collectFromUi(); });
    connect(simCombo_, &QComboBox::currentTextChanged, this, [this] { if (!quiet_) collectFromUi(); });
    connect(plotModeCombo_, &QComboBox::currentTextChanged, this, [this] { if (!quiet_) collectFromUi(); });
    for (QTableWidget* tw : {analysesTable_, varsTable_, outputsTable_}) connect(tw, &QTableWidget::itemChanged, this, [this] { if (!quiet_) collectFromUi(); });
}

void TestbenchSummaryWidget::addAnalysisRow(const TbAnalysisRow& r) {
    quiet_ = true;
    const int i = analysesTable_->rowCount();
    analysesTable_->insertRow(i);
    analysesTable_->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
    analysesTable_->setItem(i, 1, new QTableWidgetItem(r.type));
    analysesTable_->setItem(i, 2, new QTableWidgetItem(r.arguments));
    analysesTable_->setItem(i, 3, checkItem(r.enabled));
    quiet_ = false;
}

void TestbenchSummaryWidget::addVariableRow(const TbVariableRow& r) {
    quiet_ = true;
    const int i = varsTable_->rowCount();
    varsTable_->insertRow(i);
    varsTable_->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
    varsTable_->setItem(i, 1, new QTableWidgetItem(r.name));
    varsTable_->setItem(i, 2, new QTableWidgetItem(r.value));
    quiet_ = false;
}

void TestbenchSummaryWidget::addOutputRow(const TbOutputRow& r) {
    quiet_ = true;
    const int i = outputsTable_->rowCount();
    outputsTable_->insertRow(i);
    outputsTable_->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
    outputsTable_->setItem(i, 1, new QTableWidgetItem(r.name));
    outputsTable_->setItem(i, 2, new QTableWidgetItem(r.expression));
    outputsTable_->setItem(i, 3, new QTableWidgetItem(r.lastValue));
    outputsTable_->setItem(i, 4, checkItem(r.plot));
    outputsTable_->setItem(i, 5, checkItem(r.save));
    outputsTable_->setItem(i, 6, checkItem(r.march));
    quiet_ = false;
}

bool TestbenchSummaryWidget::setConfig(const TestbenchConfig& cfg, QString* error) {
    if (!cfg.validate(error)) return false;
    cfg_ = cfg;
    syncUi(cfg_);
    return true;
}

void TestbenchSummaryWidget::syncUi(const TestbenchConfig& cfg) {
    quiet_ = true;
    libEdit_->setText(cfg.library);
    cellEdit_->setText(cfg.cell);
    viewEdit_->setText(cfg.view);
    tempEdit_->setText(QString::number(cfg.temperatureC, 'g', 8));
    simCombo_->setCurrentText(cfg.simulator);
    plotModeCombo_->setCurrentText(cfg.plotMode);
    analysesTable_->setRowCount(0);
    varsTable_->setRowCount(0);
    outputsTable_->setRowCount(0);
    quiet_ = false;
    for (const TbAnalysisRow& a : cfg.analyses) addAnalysisRow(a);
    for (const TbVariableRow& v : cfg.variables) addVariableRow(v);
    for (const TbOutputRow& o : cfg.outputs) addOutputRow(o);
    statusLabel_->setText(QStringLiteral("%1 analyses, %2 vars, %3 outputs")
                              .arg(cfg.analyses.size()).arg(cfg.variables.size()).arg(cfg.outputs.size()));
}

void TestbenchSummaryWidget::collectFromUi() {
    TestbenchConfig c;
    c.library = libEdit_->text().trimmed();
    c.cell = cellEdit_->text().trimmed();
    c.view = viewEdit_->text().trimmed();
    c.simulator = simCombo_->currentText();
    bool ok = false;
    const double t = tempEdit_->text().trimmed().toDouble(&ok);
    c.temperatureC = ok ? t : cfg_.temperatureC;
    c.plotMode = plotModeCombo_->currentText();
    for (int i = 0; i < analysesTable_->rowCount(); ++i) {
        c.analyses.append({analysesTable_->item(i, 1) ? analysesTable_->item(i, 1)->text() : QString(),
                           analysesTable_->item(i, 2) ? analysesTable_->item(i, 2)->text() : QString(),
                           analysesTable_->item(i, 3) && analysesTable_->item(i, 3)->checkState() == Qt::Checked});
    }
    for (int i = 0; i < varsTable_->rowCount(); ++i) {
        c.variables.append({varsTable_->item(i, 1) ? varsTable_->item(i, 1)->text() : QString(),
                            varsTable_->item(i, 2) ? varsTable_->item(i, 2)->text() : QString()});
    }
    for (int i = 0; i < outputsTable_->rowCount(); ++i) {
        c.outputs.append({outputsTable_->item(i, 1) ? outputsTable_->item(i, 1)->text() : QString(),
                          outputsTable_->item(i, 2) ? outputsTable_->item(i, 2)->text() : QString(),
                          outputsTable_->item(i, 3) ? outputsTable_->item(i, 3)->text() : QString(),
                          outputsTable_->item(i, 4) && outputsTable_->item(i, 4)->checkState() == Qt::Checked,
                          outputsTable_->item(i, 5) && outputsTable_->item(i, 5)->checkState() == Qt::Checked,
                          outputsTable_->item(i, 6) && outputsTable_->item(i, 6)->checkState() == Qt::Checked});
    }
    cfg_ = std::move(c);
    statusLabel_->setText(QStringLiteral("%1 analyses, %2 vars, %3 outputs")
                              .arg(cfg_.analyses.size()).arg(cfg_.variables.size()).arg(cfg_.outputs.size()));
    emit configChanged(cfg_);
}

TestbenchConfig TestbenchSummaryWidget::config() const { return cfg_; }

QJsonObject TestbenchSummaryWidget::stateJson() const {
    return QJsonObject{
        {"config", cfg_.toJson()},
        {"spice_fragment", cfg_.toSpiceDeckFragment()},
    };
}

}  // namespace app
