#pragma once
// Unified Error / Message / Waiver Browser (P2-prereq gap L7):
// aggregates DRC, LVS, ERC, STA, CDC, and flow messages with severity filtering, waiver rules (reason + expiry),
// multi-run merge, jump-to-location signal, and strict JSON round-trip.
#include <QDate>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace app {

struct IssueEntry {
    QString id;
    QString source;      // "drc" | "lvs" | "erc" | "sta" | "cdc" | "flow"
    QString rule;
    QString severity;    // "error" | "warning" | "info"
    QString message;
    QString location;    // "file:line" or "cell (x, y)"
    bool waived = false;
    QString waiverReason;
    QString waiverExpiry;  // ISO YYYY-MM-DD, empty = no expiry

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, IssueEntry* out, QString* error = nullptr);
};

struct WaiverRule {
    QString source;
    QString rule;
    QString locationGlob;  // empty matches all
    QString reason;
    QString expiryDate;    // ISO YYYY-MM-DD, optional
};

int applyWaivers(QList<IssueEntry>& issues, const QList<WaiverRule>& waivers,
                 const QDate& today = QDate::currentDate());
QList<IssueEntry> mergeIssueLists(const QList<IssueEntry>& a, const QList<IssueEntry>& b);

class IssueBrowserWidget : public QWidget {
    Q_OBJECT
public:
    explicit IssueBrowserWidget(QWidget* parent = nullptr);

    void setIssues(const QList<IssueEntry>& issues);
    void setFilters(const QString& source, const QString& severity, bool hideWaived = false, const QString& text = {});
    int visibleCount() const;
    int unwaivedErrorCount() const;
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {920, 520}; }

signals:
    void locationActivated(const QString& location);

private:
    void refill();

    QList<IssueEntry> issues_;
    QString srcFilter_, sevFilter_, textFilter_;
    bool hideWaived_ = false;
    QComboBox* srcCombo_ = nullptr;
    QComboBox* sevCombo_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
