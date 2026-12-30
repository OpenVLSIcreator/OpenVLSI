#include "app/issue_browser.h"
#include "app/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

QJsonObject IssueEntry::toJson() const {
    return QJsonObject{
        {"id", id}, {"source", source}, {"rule", rule}, {"severity", severity},
        {"message", message}, {"location", location},
        {"waived", waived}, {"waiverReason", waiverReason}, {"waiverExpiry", waiverExpiry},
    };
}

bool IssueEntry::fromJson(const QJsonObject& obj, IssueEntry* out, QString* error) {
    if (!out) return false;
    const QString id = obj.value("id").toString().trimmed();
    if (id.isEmpty()) {
        if (error) *error = QStringLiteral("Issue entry id is required.");
        return false;
    }
    IssueEntry e;
    e.id = id;
    e.source = obj.value("source").toString();
    e.rule = obj.value("rule").toString();
    e.severity = obj.value("severity").toString("error");
    e.message = obj.value("message").toString();
    e.location = obj.value("location").toString();
    e.waived = obj.value("waived").toBool(false);
    e.waiverReason = obj.value("waiverReason").toString();
    e.waiverExpiry = obj.value("waiverExpiry").toString();
    *out = std::move(e);
    return true;
}

int applyWaivers(QList<IssueEntry>& issues, const QList<WaiverRule>& waivers, const QDate& today) {
    int count = 0;
    for (IssueEntry& iss : issues) {
        for (const WaiverRule& w : waivers) {
            if (w.reason.trimmed().isEmpty()) continue;
            if (!w.source.isEmpty() && w.source != iss.source) continue;
            if (!w.rule.isEmpty() && w.rule != iss.rule) continue;
            if (!w.expiryDate.isEmpty()) {
                const QDate exp = QDate::fromString(w.expiryDate, Qt::ISODate);
                if (!exp.isValid() || exp < today) continue;
            }
            if (!w.locationGlob.isEmpty()) {
                const QRegularExpression rx(QRegularExpression::wildcardToRegularExpression(w.locationGlob));
                if (!rx.match(iss.location).hasMatch()) continue;
            }
            iss.waived = true;
            iss.waiverReason = w.reason.trimmed();
            iss.waiverExpiry = w.expiryDate;
            ++count;
            break;
        }
    }
    return count;
}

QList<IssueEntry> mergeIssueLists(const QList<IssueEntry>& a, const QList<IssueEntry>& b) {
    QList<IssueEntry> out = a;
    QSet<QString> seen;
    for (const IssueEntry& e : a) seen.insert(e.id);
    for (const IssueEntry& e : b) {
        if (!seen.contains(e.id)) { out.append(e); seen.insert(e.id); }
    }
    return out;
}

IssueBrowserWidget::IssueBrowserWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Issue browser"));
    auto* root = new QVBoxLayout(this);
    auto* top = new QHBoxLayout();
    srcCombo_ = new QComboBox(this); srcCombo_->addItems({"all", "drc", "lvs", "erc", "sta", "cdc", "flow"});
    sevCombo_ = new QComboBox(this); sevCombo_->addItems({"all", "error", "warning", "info"});
    auto* hideW = new QCheckBox("Hide waived", this);
    search_ = new QLineEdit(this); search_->setPlaceholderText("Filter message/rule/location...");
    summary_ = new QLabel("0 issues", this);
    top->addWidget(srcCombo_); top->addWidget(sevCombo_); top->addWidget(hideW);
    top->addWidget(search_, 1); top->addWidget(summary_);
    root->addLayout(top);

    table_ = new QTableWidget(0, 6, this);
    table_->setHorizontalHeaderLabels({"Source", "Severity", "Rule", "Location", "Message", "Waiver"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);

    connect(srcCombo_, &QComboBox::currentTextChanged, this, [this](const QString& s) { srcFilter_ = (s == "all" ? "" : s); refill(); });
    connect(sevCombo_, &QComboBox::currentTextChanged, this, [this](const QString& s) { sevFilter_ = (s == "all" ? "" : s); refill(); });
    connect(hideW, &QCheckBox::toggled, this, [this](bool on) { hideWaived_ = on; refill(); });
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& t) { textFilter_ = t.trimmed().toLower(); refill(); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int r, int) {
        if (auto* it = table_->item(r, 3)) if (!it->text().isEmpty()) emit locationActivated(it->text());
    });
}

void IssueBrowserWidget::setIssues(const QList<IssueEntry>& issues) { issues_ = issues; refill(); }

void IssueBrowserWidget::setFilters(const QString& source, const QString& severity, bool hideWaived, const QString& text) {
    srcFilter_ = source; sevFilter_ = severity; hideWaived_ = hideWaived; textFilter_ = text.trimmed().toLower();
    refill();
}

int IssueBrowserWidget::visibleCount() const { return table_->rowCount(); }

int IssueBrowserWidget::unwaivedErrorCount() const {
    int n = 0;
    for (const IssueEntry& e : issues_) if (!e.waived && e.severity == "error") ++n;
    return n;
}

void IssueBrowserWidget::refill() {
    QList<IssueEntry> vis;
    for (const IssueEntry& e : issues_) {
        if (!srcFilter_.isEmpty() && e.source != srcFilter_) continue;
        if (!sevFilter_.isEmpty() && e.severity != sevFilter_) continue;
        if (hideWaived_ && e.waived) continue;
        if (!textFilter_.isEmpty() && !(e.rule + " " + e.message + " " + e.location).toLower().contains(textFilter_)) continue;
        vis.append(e);
    }
    const Theme& t = Theme::current();
    table_->setRowCount(vis.size());
    for (int i = 0; i < vis.size(); ++i) {
        const IssueEntry& e = vis[i];
        table_->setItem(i, 0, new QTableWidgetItem(e.source));
        auto* si = new QTableWidgetItem(e.severity);
        si->setForeground(e.waived ? t.muted : e.severity == "error" ? t.fail : e.severity == "warning" ? t.warn : t.ink);
        table_->setItem(i, 1, si);
        table_->setItem(i, 2, new QTableWidgetItem(e.rule));
        table_->setItem(i, 3, new QTableWidgetItem(e.location));
        table_->setItem(i, 4, new QTableWidgetItem(e.message));
        table_->setItem(i, 5, new QTableWidgetItem(e.waived ? e.waiverReason : QString()));
    }
    summary_->setText(QStringLiteral("%1 shown | %2 unwaived error(s)").arg(vis.size()).arg(unwaivedErrorCount()));
}

QJsonObject IssueBrowserWidget::stateJson() const {
    QJsonArray arr;
    for (const IssueEntry& e : issues_) arr.append(e.toJson());
    return QJsonObject{{"total", issues_.size()}, {"visible", visibleCount()}, {"unwaivedErrors", unwaivedErrorCount()}, {"issues", arr}};
}

}  // namespace app
