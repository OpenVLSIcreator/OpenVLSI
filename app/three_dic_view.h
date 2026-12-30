#pragma once
// 3D-IC stacking and keep-out manager (P2 gap L9):
// master-slice die-edge layers, front/back passivation keep-outs, OBS keep-outs, and cross-die TSV links.
#include <QJsonObject>
#include <QList>
#include <QRectF>
#include <QString>
#include <QWidget>

class QTableWidget;

namespace app {

struct DieKeepout {
    QString dieName;
    QString kind;    // "passivation_front" | "passivation_back" | "obs" | "die_edge"
    QRectF rectUm;
};

struct CrossDieLink {
    QString netName;
    QString fromDie;
    QString toDie;
    double xUm = 0.0;
    double yUm = 0.0;
};

class ThreeDicWidget : public QWidget {
    Q_OBJECT
public:
    explicit ThreeDicWidget(QWidget* parent = nullptr);
    void setData(const QList<DieKeepout>& keepouts, const QList<CrossDieLink>& links);
    // Loads JSON object {"keepouts":[...],"links":[...]} into the 3D-IC manager.
    bool loadStackJson(const QString& path);
    bool saveStackJson(const QString& path) const;
    // Returns cross-die TSV links that violate a keep-out region on either endpoint die.
    QStringList keepoutViolations() const;
    bool hitsKeepout(const QString& dieName, double xUm, double yUm) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {720, 380}; }

private:
    QList<DieKeepout> keepouts_;
    QList<CrossDieLink> links_;
    QTableWidget* keepoutTable_ = nullptr;
    QTableWidget* linkTable_ = nullptr;
};

}  // namespace app
