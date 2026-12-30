#include "app/upf_violations.h"
#include "app/theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QMap>
#include <QPushButton>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

QJsonObject UpfDiagnostic::toJson() const {
    return QJsonObject{
        {"rule", rule},
        {"category", category},
        {"severity", severity},
        {"description", description},
        {"commandHint", commandHint},
    };
}

QList<UpfDiagnostic> checkPowerIntentRules(const PowerIntentModel& model) {
    QList<UpfDiagnostic> out;
    QSet<QString> seenDomains;
    QSet<QString> declaredSupplies;

    for (const PowerDomain& d : model.domains) {
        if (d.name.trimmed().isEmpty()) {
            out.append({QStringLiteral("UPF-001"), QStringLiteral("Domains"), QStringLiteral("error"),
                        QStringLiteral("Power domain has an empty name."), QStringLiteral("create_power_domain")});
        } else if (seenDomains.contains(d.name)) {
            out.append({QStringLiteral("UPF-002"), QStringLiteral("Domains"), QStringLiteral("error"),
                        QStringLiteral("Duplicate power domain '%1'.").arg(d.name), QStringLiteral("create_power_domain")});
        } else {
            seenDomains.insert(d.name);
        }

        if (d.supplyNet.trimmed().isEmpty()) {
            out.append({QStringLiteral("MV-001"), QStringLiteral("Supply Nets"), QStringLiteral("error"),
                        QStringLiteral("Domain '%1' is missing a primary supply net.").arg(d.name),
                        QStringLiteral("set_domain_supply_net")});
        } else {
            declaredSupplies.insert(d.supplyNet.trimmed());
        }

        if (d.groundNet.trimmed().isEmpty()) {
            out.append({QStringLiteral("MV-002"), QStringLiteral("Supply Nets"), QStringLiteral("warning"),
                        QStringLiteral("Domain '%1' omits an explicit ground net (defaults to VSS).").arg(d.name),
                        QStringLiteral("set_domain_supply_net")});
        }

        if (d.elements.isEmpty()) {
            out.append({QStringLiteral("UPF-003"), QStringLiteral("Domains"), QStringLiteral("warning"),
                        QStringLiteral("Domain '%1' has no assigned elements.").arg(d.name),
                        QStringLiteral("create_power_domain")});
        }

        if (d.hasIsolation && d.clampValue.trimmed().isEmpty()) {
            out.append({QStringLiteral("MV-003"), QStringLiteral("Isolation"), QStringLiteral("error"),
                        QStringLiteral("Domain '%1' enables isolation without a clamp value or control signal.").arg(d.name),
                        QStringLiteral("set_isolation")});
        }
    }

    for (const PstRow& r : model.pst) {
        if (!r.legal) {
            out.append({QStringLiteral("PST-001"), QStringLiteral("Power States"), QStringLiteral("error"),
                        QStringLiteral("Illegal power state '%1' present in PST.").arg(r.stateName),
                        QStringLiteral("add_pst_state")});
        }
        for (auto it = r.supplyStates.constBegin(); it != r.supplyStates.constEnd(); ++it) {
            if (!declaredSupplies.contains(it.key())) {
                out.append({QStringLiteral("PST-002"), QStringLiteral("Power States"), QStringLiteral("error"),
                            QStringLiteral("PST state '%1' references undeclared supply net '%2'.").arg(r.stateName, it.key()),
                            QStringLiteral("create_supply_net")});
            }
            if (it.value().trimmed().isEmpty()) {
                out.append({QStringLiteral("PST-003"), QStringLiteral("Power States"), QStringLiteral("error"),
                            QStringLiteral("PST state '%1' leaves supply '%2' with an undefined on/off state.").arg(r.stateName, it.key()),
                            QStringLiteral("add_supply_state")});
            }
        }
    }
    return out;
}

bool appendSupplementalUpf(const QString& goldenPath, const QString& supplementalPath,
                           const QStringList& deltaLines, QString* combinedOut, QString* error) {
    if (QFileInfo(goldenPath).canonicalFilePath() == QFileInfo(supplementalPath).canonicalFilePath() &&
        !QFileInfo(goldenPath).canonicalFilePath().isEmpty()) {
        if (error) *error = QStringLiteral("Supplemental UPF path must differ from golden UPF path.");
        return false;
    }
    QFile gf(goldenPath);
    if (!gf.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Cannot read golden UPF '%1': %2").arg(goldenPath, gf.errorString());
        return false;
    }
    const QString goldenText = QString::fromUtf8(gf.readAll());
    gf.close();

    QString existingSupp;
    QFile sfRead(supplementalPath);
    if (sfRead.exists() && sfRead.open(QIODevice::ReadOnly | QIODevice::Text)) {
        existingSupp = QString::fromUtf8(sfRead.readAll());
        sfRead.close();
    }

    const QFileInfo sfi(supplementalPath);
    if (!sfi.dir().exists() && !QDir().mkpath(sfi.absolutePath())) {
        if (error) *error = QStringLiteral("Cannot create directory '%1'.").arg(sfi.absolutePath());
        return false;
    }
    QFile sf(supplementalPath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Cannot write supplemental UPF '%1': %2").arg(supplementalPath, sf.errorString());
        return false;
    }
    QString block;
    if (!existingSupp.isEmpty() && !existingSupp.endsWith('\n')) block += '\n';
    for (const QString& line : deltaLines) block += line + '\n';
    const QByteArray bytes = block.toUtf8();
    if (sf.write(bytes) != bytes.size()) {
        if (error) *error = QStringLiteral("Short write to '%1'.").arg(supplementalPath);
        return false;
    }
    sf.close();

    if (combinedOut) {
        *combinedOut = goldenText + (goldenText.endsWith('\n') ? QString() : QStringLiteral("\n")) + existingSupp + block;
    }
    return true;
}

UpfViolationsWidget::UpfViolationsWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Low-power violation browser"));
    auto* root = new QVBoxLayout(this);

    auto* top = new QHBoxLayout();
    regenBtn_ = new QPushButton(QStringLiteral("Regenerate"), this);
    regenBtn_->setProperty("api", "ui_upf_violations");
    top->addStretch(1);
    top->addWidget(regenBtn_);
    root->addLayout(top);

    auto* split = new QSplitter(Qt::Horizontal, this);
    tree_ = new QTreeWidget(split);
    tree_->setHeaderLabels({QStringLiteral("Title"), QStringLiteral("Count"), QStringLiteral("Description")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setStretchLastSection(true);

    report_ = new QTextBrowser(split);
    report_->setOpenLinks(false);
    split->setSizes({420, 460});
    root->addWidget(split, 1);

    connect(regenBtn_, &QPushButton::clicked, this, [this] { regenerate(); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        updateReportForCategory(item ? item->data(0, Qt::UserRole).toString() : QString());
    });
    connect(report_, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        if (url.scheme() == QStringLiteral("cmd")) emit commandClicked(url.path());
    });
}

void UpfViolationsWidget::setModel(const PowerIntentModel& model) {
    model_ = model;
    regenerate();
}

void UpfViolationsWidget::regenerate() {
    diags_ = checkPowerIntentRules(model_);
    tree_->clear();
    QMap<QString, QList<UpfDiagnostic>> grouped;
    for (const UpfDiagnostic& d : diags_) grouped[d.category].append(d);

    for (auto it = grouped.constBegin(); it != grouped.constEnd(); ++it) {
        auto* cat = new QTreeWidgetItem(tree_, {it.key(), QString::number(it.value().size()), QStringLiteral("%1 finding(s)").arg(it.value().size())});
        cat->setData(0, Qt::UserRole, it.key());
        for (const UpfDiagnostic& d : it.value()) {
            auto* child = new QTreeWidgetItem(cat, {d.rule, d.severity, d.description});
            child->setData(0, Qt::UserRole, d.category);
            child->setForeground(1, d.severity == QStringLiteral("error") ? Theme::current().fail : Theme::current().warn);
        }
        cat->setExpanded(true);
    }
    updateReportForCategory({});
}

void UpfViolationsWidget::updateReportForCategory(const QString& category) {
    QString html = QStringLiteral("<h3>Low-Power Rule Report");
    if (!category.isEmpty()) html += QStringLiteral(" — %1").arg(category.toHtmlEscaped());
    html += QStringLiteral("</h3>");
    int shown = 0;
    for (const UpfDiagnostic& d : diags_) {
        if (!category.isEmpty() && d.category != category) continue;
        html += QStringLiteral("<p><b>%1</b> (%2): %3 — <a href=\"cmd:%4\">%4</a></p>")
                    .arg(d.rule.toHtmlEscaped(), d.severity.toHtmlEscaped(), d.description.toHtmlEscaped(), d.commandHint.toHtmlEscaped());
        ++shown;
    }
    if (shown == 0) html += QStringLiteral("<p>No low-power violations found.</p>");
    report_->setHtml(html);
}

QJsonObject UpfViolationsWidget::stateJson() const {
    QJsonArray arr;
    for (const UpfDiagnostic& d : diags_) arr.append(d.toJson());
    return QJsonObject{{"count", diags_.size()}, {"categories", tree_->topLevelItemCount()}, {"diagnostics", arr}};
}

UpfDiagnosticsWidget::UpfDiagnosticsWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("UPF error and warning view"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 2, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Type"), QStringLiteral("Description")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    root->addWidget(table_, 1);
}

void UpfDiagnosticsWidget::setDiagnostics(const QList<UpfDiagnostic>& diags) {
    diags_ = diags;
    const Theme& t = Theme::current();
    table_->setRowCount(diags_.size());
    for (int i = 0; i < diags_.size(); ++i) {
        const UpfDiagnostic& d = diags_[i];
        auto* typeItem = new QTableWidgetItem(d.severity.toUpper());
        typeItem->setForeground(d.severity == QStringLiteral("error") ? t.fail : t.warn);
        table_->setItem(i, 0, typeItem);
        table_->setItem(i, 1, new QTableWidgetItem(QStringLiteral("[%1] %2").arg(d.rule, d.description)));
    }
}

QJsonObject UpfDiagnosticsWidget::stateJson() const {
    QJsonArray arr;
    for (const UpfDiagnostic& d : diags_) arr.append(d.toJson());
    return QJsonObject{{"count", diags_.size()}, {"diagnostics", arr}};
}

UpfCheckerWindow::UpfCheckerWindow(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    violations_ = new UpfViolationsWidget(tabs_);
    diagnostics_ = new UpfDiagnosticsWidget(tabs_);
    tabs_->addTab(violations_, QStringLiteral("Rule Browser"));
    tabs_->addTab(diagnostics_, QStringLiteral("Errors / Warnings (0)"));
    tabs_->setTabEnabled(1, false);
    root->addWidget(tabs_, 1);
}

void UpfCheckerWindow::setModel(const PowerIntentModel& model) {
    violations_->setModel(model);
    const QList<UpfDiagnostic> diags = checkPowerIntentRules(model);
    diagnostics_->setDiagnostics(diags);
    tabs_->setTabText(1, QStringLiteral("Errors / Warnings (%1)").arg(diags.size()));
    tabs_->setTabEnabled(1, !diags.isEmpty());
}

QJsonObject UpfCheckerWindow::stateJson() const {
    return QJsonObject{
        {"violations", violations_->stateJson()},
        {"diagnostics", diagnostics_->stateJson()},
        {"diagnosticsTabEnabled", tabs_->isTabEnabled(1)},
    };
}

}  // namespace app
