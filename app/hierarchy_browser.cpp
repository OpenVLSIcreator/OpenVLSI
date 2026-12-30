#include "app/hierarchy_browser.h"

#include <QFile>
#include <QHeaderView>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

HierarchyBrowserWidget::HierarchyBrowserWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Hierarchy browser"));
    auto* root = new QVBoxLayout(this);
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(QStringLiteral("Filter hierarchy by name..."));
    filter_->setProperty("api", "ui_hierarchy_browser");
    root->addWidget(filter_);

    auto* split = new QSplitter(Qt::Horizontal, this);
    tree_ = new QTreeWidget(split);
    tree_->setHeaderLabels({QStringLiteral("Instance Path"), QStringLiteral("Module"), QStringLiteral("Cells")});
    tree_->header()->setSectionResizeMode(QHeaderView::Stretch);

    pinTable_ = new QTableWidget(0, 4, split);
    pinTable_->setHorizontalHeaderLabels({QStringLiteral("Pin"), QStringLiteral("Side"), QStringLiteral("Layer"), QStringLiteral("Order")});
    pinTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);

    connect(filter_, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) emit objectSelected(item->text(0));
    });
}

void HierarchyBrowserWidget::setData(const QList<HierNode>& nodes, const QList<PinConstraintRow>& pins) {
    nodes_ = nodes;
    pins_ = pins;
    pinTable_->setRowCount(pins_.size());
    for (int i = 0; i < pins_.size(); ++i) {
        const PinConstraintRow& p = pins_[i];
        pinTable_->setItem(i, 0, new QTableWidgetItem(p.pinName));
        pinTable_->setItem(i, 1, new QTableWidgetItem(p.side));
        pinTable_->setItem(i, 2, new QTableWidgetItem(p.layer));
        pinTable_->setItem(i, 3, new QTableWidgetItem(QString::number(p.order)));
    }
    refill();
}

bool HierarchyBrowserWidget::loadVerilogFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const QRegularExpression modRe(QStringLiteral("^\\s*module\\s+([A-Za-z_][A-Za-z0-9_$]*)"), QRegularExpression::MultilineOption);
    const QRegularExpression instRe(QStringLiteral("^\\s*([A-Za-z_][A-Za-z0-9_$]*)\\s+([A-Za-z_][A-Za-z0-9_$]*)\\s*\\("), QRegularExpression::MultilineOption);
    const QRegularExpression pinRe(QStringLiteral("\\b(?:input|output|inout)\\s+(?:wire\\s+|reg\\s+|logic\\s+)?(?:\\[[^\\]]+\\]\\s*)?([A-Za-z_][A-Za-z0-9_$]*)"));
    QList<HierNode> ns;
    QList<PinConstraintRow> ps;
    static const QStringList kKw = {QStringLiteral("module"), QStringLiteral("endmodule"), QStringLiteral("if"),
                                    QStringLiteral("else"), QStringLiteral("for"), QStringLiteral("while"),
                                    QStringLiteral("case"), QStringLiteral("assign"), QStringLiteral("always")};
    QString curMod;
    int cellCount = 0;
    int pinOrder = 0;
    for (const QString& ln : text.split(QLatin1Char('\n'))) {
        if (auto mm = modRe.match(ln); mm.hasMatch()) {
            curMod = mm.captured(1);
            cellCount = 0;
            ns.append({curMod, curMod, 0});
        } else if (ln.trimmed().startsWith(QStringLiteral("endmodule")) && !curMod.isEmpty()) {
            for (auto& n : ns) if (n.moduleName == curMod && n.path == curMod) n.cellCount = cellCount;
            curMod.clear();
        } else if (!curMod.isEmpty()) {
            if (auto im = instRe.match(ln); im.hasMatch() && !kKw.contains(im.captured(1))) {
                ++cellCount;
                ns.append({curMod + QLatin1Char('/') + im.captured(2), im.captured(1), 1});
            }
            auto pi = pinRe.globalMatch(ln);
            while (pi.hasNext()) ps.append({pi.next().captured(1), QStringLiteral("west"), QString(), pinOrder++});
        }
    }
    if (ns.isEmpty()) return false;
    setData(ns, ps);
    return true;
}

bool HierarchyBrowserWidget::exportPinsCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("pin,side,layer,order\n");
    for (const auto& p : pins_)
        f.write(QStringLiteral("%1,%2,%3,%4\n").arg(p.pinName, p.side, p.layer).arg(p.order).toUtf8());
    return true;
}

void HierarchyBrowserWidget::setNameFilter(const QString& text) { filter_->setText(text); }
int HierarchyBrowserWidget::visibleNodeCount() const { return tree_->topLevelItemCount(); }

void HierarchyBrowserWidget::refill() {
    const QString q = filter_->text().trimmed();
    tree_->clear();
    for (const HierNode& n : nodes_) {
        if (!q.isEmpty() && !n.path.contains(q, Qt::CaseInsensitive) && !n.moduleName.contains(q, Qt::CaseInsensitive)) continue;
        new QTreeWidgetItem(tree_, {n.path, n.moduleName, QString::number(n.cellCount)});
    }
}

QJsonObject HierarchyBrowserWidget::stateJson() const {
    return QJsonObject{{"totalNodes", nodes_.size()}, {"visibleNodes", visibleNodeCount()}, {"pinConstraints", pins_.size()}, {"filter", filter_->text()}};
}

}  // namespace app
