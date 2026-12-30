#pragma once
// PG pattern viewer and UPF intent diagram panel (P2 gap L11):
// displays power/ground rail stripes and domain connectivity alongside a shared selection model (U1-U3).
#include "app/power_intent.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct PgStripeSpec {
    QString netName;
    QString layer;
    double widthUm = 0.0;
    double pitchUm = 0.0;
    bool isPower = true;
};

class PgPatternDiagramWidget : public QWidget {
    Q_OBJECT
public:
    explicit PgPatternDiagramWidget(QWidget* parent = nullptr);

    void setData(const QList<PgStripeSpec>& stripes, const PowerIntentModel& intent);
    bool loadConfigJson(const QString& path);
    bool exportOpenRoadPdngenTcl(const QString& path) const;
    void selectDomain(const QString& domainName);
    QString selectedDomain() const { return selectedDomain_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 420}; }

signals:
    void domainSelected(const QString& domainName);

private:
    QList<PgStripeSpec> stripes_;
    PowerIntentModel intent_;
    QString selectedDomain_;
    QLabel* summary_ = nullptr;
    QTableWidget* stripeTable_ = nullptr;
    QTableWidget* intentTable_ = nullptr;
};

}  // namespace app
