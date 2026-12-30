#pragma once
// Shift-left local DRC engine & panel (P2 gap C2):
// checks edited regions/layers only and detects early same-layer different-net shorts.
#include <QJsonObject>
#include <QList>
#include <QRectF>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct LocalShape {
    QString id;
    QString layer;
    QString net;
    QRectF rectUm;
};

struct LocalDrcHit {
    QString rule;
    QString layer;
    QString shapeA;
    QString shapeB;
    QString message;
};

QList<LocalDrcHit> runLocalDrc(const QList<LocalShape>& shapes, const QRectF& dirtyRegion,
                               const QStringList& layers, double minSpacingUm = 0.0);

class LocalDrcPanel : public QWidget {
    Q_OBJECT
public:
    explicit LocalDrcPanel(QWidget* parent = nullptr);
    void run(const QList<LocalShape>& shapes, const QRectF& dirtyRegion,
             const QStringList& layers, double minSpacingUm = 0.0);
    // Runs batch KLayout DRC clipped to dirtyRegion (discovers klayout on PATH or ~/eda/bin/klayout).
    bool runKLayoutLocalDrc(const QString& gdsPath, const QString& deckPath, const QRectF& dirtyUm, QString* reportOut = nullptr);
    int hitCount() const { return hits_.size(); }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {680, 320}; }

private:
    QList<LocalDrcHit> hits_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
