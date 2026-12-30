#pragma once
// Functional safety / technology library verification tracker (P3 gap V4).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QTableWidget;

namespace app {

struct SafetyCheckItem {
    QString id;
    QString category;  // "fmeda" | "fault_campaign" | "lib_validation"
    double metricPct = 0.0;
    double targetPct = 90.0;
};

struct FmedaMetrics {
    double spfmPct = 0.0;  // Single-Point Fault Metric
    double lfmPct = 0.0;   // Latent Fault Metric
    double pmhfFit = 0.0;  // Probabilistic Metric for random Hardware Failures [FIT]
};

class FuncSafetyPanel : public QWidget {
    Q_OBJECT
public:
    explicit FuncSafetyPanel(QWidget* parent = nullptr);
    void setItems(const QList<SafetyCheckItem>& items);
    // Loads CSV (id,category,metricPct,targetPct) or JSON array of SafetyCheckItem.
    bool loadFile(const QString& path);
    bool exportCsv(const QString& path) const;
    // Computes ISO 26262 SPFM/LFM/PMHF from base FIT rates (safe, single-point, residual, latent).
    static FmedaMetrics computeFmeda(double totalFit, double spfFit, double residualFit, double latentFit);
    int failingCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {660, 300}; }

private:
    QList<SafetyCheckItem> items_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
