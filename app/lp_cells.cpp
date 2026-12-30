#include "app/lp_cells.h"

#include <QComboBox>
#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

LowPowerCellsWidget::LowPowerCellsWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Low-power cell kit"));
    auto* root = new QVBoxLayout(this);
    roleCombo_ = new QComboBox(this);
    roleCombo_->addItems({QStringLiteral("all"), QStringLiteral("level_shifter"), QStringLiteral("isolation"),
                          QStringLiteral("retention"), QStringLiteral("always_on"), QStringLiteral("power_switch")});
    roleCombo_->setProperty("api", "ui_lp_cells");
    root->addWidget(roleCombo_);

    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Cell"), QStringLiteral("Role"), QStringLiteral("Domain"), QStringLiteral("Pins")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);

    connect(roleCombo_, &QComboBox::currentTextChanged, this, [this](const QString& r) { setRoleFilter(r == "all" ? QString() : r); });
}

void LowPowerCellsWidget::setCells(const QList<LowPowerCellEntry>& cells) { cells_ = cells; refill(); }

bool LowPowerCellsWidget::loadLibertyFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const QRegularExpression cellRe(QStringLiteral("\\bcell\\s*\\(\\s*\"?([A-Za-z0-9_]+)\"?\\s*\\)\\s*\\{"));
    const QRegularExpression pinRe(QStringLiteral("\\bpin\\s*\\(\\s*\"?([A-Za-z0-9_]+)\"?\\s*\\)"));
    QList<LowPowerCellEntry> out;
    auto it = cellRe.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const int start = m.capturedEnd();
        int depth = 1, pos = start;
        while (pos < text.size() && depth > 0) {
            if (text[pos] == QLatin1Char('{')) ++depth;
            else if (text[pos] == QLatin1Char('}')) --depth;
            ++pos;
        }
        const QString body = text.mid(start, pos - start);
        QString role;
        if (body.contains(QStringLiteral("is_level_shifter : true")) || body.contains(QStringLiteral("is_level_shifter: true")))
            role = QStringLiteral("level_shifter");
        else if (body.contains(QStringLiteral("is_isolation_cell : true")) || body.contains(QStringLiteral("is_isolation_cell: true")))
            role = QStringLiteral("isolation");
        else if (body.contains(QStringLiteral("retention_cell")))
            role = QStringLiteral("retention");
        else if (body.contains(QStringLiteral("always_on : true")) || body.contains(QStringLiteral("always_on: true")))
            role = QStringLiteral("always_on");
        else if (body.contains(QStringLiteral("switch_cell_type")))
            role = QStringLiteral("power_switch");
        if (role.isEmpty()) continue;
        QStringList pins;
        auto pi = pinRe.globalMatch(body);
        while (pi.hasNext()) pins.append(pi.next().captured(1));
        out.append({m.captured(1), role, QStringLiteral("lib"), pins.join(QLatin1Char(','))});
    }
    if (out.isEmpty()) return false;
    setCells(out);
    return true;
}

bool LowPowerCellsWidget::saveCatalogJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& c : cells_)
        arr.append(QJsonObject{{"name", c.name}, {"role", c.role}, {"domain", c.domain}, {"pinList", c.pinList}});
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

void LowPowerCellsWidget::setRoleFilter(const QString& role) {
    roleFilter_ = role;
    const int idx = role.isEmpty() ? 0 : roleCombo_->findText(role);
    if (idx >= 0 && roleCombo_->currentIndex() != idx) {
        roleCombo_->blockSignals(true);
        roleCombo_->setCurrentIndex(idx);
        roleCombo_->blockSignals(false);
    }
    refill();
}

int LowPowerCellsWidget::visibleCount() const { return table_->rowCount(); }

void LowPowerCellsWidget::refill() {
    QList<LowPowerCellEntry> shown;
    for (const LowPowerCellEntry& c : cells_) {
        if (!roleFilter_.isEmpty() && c.role != roleFilter_) continue;
        shown.append(c);
    }
    table_->setRowCount(shown.size());
    for (int i = 0; i < shown.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(shown[i].name));
        table_->setItem(i, 1, new QTableWidgetItem(shown[i].role));
        table_->setItem(i, 2, new QTableWidgetItem(shown[i].domain));
        table_->setItem(i, 3, new QTableWidgetItem(shown[i].pinList));
    }
}

QJsonObject LowPowerCellsWidget::stateJson() const {
    return QJsonObject{{"total", cells_.size()}, {"visible", visibleCount()}, {"roleFilter", roleFilter_}};
}

}  // namespace app
