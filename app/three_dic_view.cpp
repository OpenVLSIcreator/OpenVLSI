#include "app/three_dic_view.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

ThreeDicWidget::ThreeDicWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("3D-IC stacking and keep-outs"));
    auto* root = new QVBoxLayout(this);
    auto* split = new QSplitter(Qt::Vertical, this);
    keepoutTable_ = new QTableWidget(0, 3, split);
    keepoutTable_->setHorizontalHeaderLabels({QStringLiteral("Die"), QStringLiteral("Kind"), QStringLiteral("Rect (um)")});
    keepoutTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    linkTable_ = new QTableWidget(0, 4, split);
    linkTable_->setHorizontalHeaderLabels({QStringLiteral("Net"), QStringLiteral("From Die"), QStringLiteral("To Die"), QStringLiteral("XY (um)")});
    linkTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);
}

void ThreeDicWidget::setData(const QList<DieKeepout>& keepouts, const QList<CrossDieLink>& links) {
    keepouts_ = keepouts;
    links_ = links;
    keepoutTable_->setRowCount(keepouts_.size());
    for (int i = 0; i < keepouts_.size(); ++i) {
        const auto& k = keepouts_[i];
        keepoutTable_->setItem(i, 0, new QTableWidgetItem(k.dieName));
        keepoutTable_->setItem(i, 1, new QTableWidgetItem(k.kind));
        keepoutTable_->setItem(i, 2, new QTableWidgetItem(QStringLiteral("(%1,%2)-(%3,%4)").arg(k.rectUm.left()).arg(k.rectUm.top()).arg(k.rectUm.right()).arg(k.rectUm.bottom())));
    }
    linkTable_->setRowCount(links_.size());
    for (int i = 0; i < links_.size(); ++i) {
        const auto& l = links_[i];
        linkTable_->setItem(i, 0, new QTableWidgetItem(l.netName));
        linkTable_->setItem(i, 1, new QTableWidgetItem(l.fromDie));
        linkTable_->setItem(i, 2, new QTableWidgetItem(l.toDie));
        linkTable_->setItem(i, 3, new QTableWidgetItem(QStringLiteral("%1, %2").arg(l.xUm).arg(l.yUm)));
    }
}

bool ThreeDicWidget::loadStackJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto root = doc.object();
    QList<DieKeepout> ks;
    for (const auto& v : root.value(QStringLiteral("keepouts")).toArray()) {
        const auto o = v.toObject();
        const double x0 = o.value(QStringLiteral("x0")).toDouble();
        const double y0 = o.value(QStringLiteral("y0")).toDouble();
        const double x1 = o.value(QStringLiteral("x1")).toDouble();
        const double y1 = o.value(QStringLiteral("y1")).toDouble();
        ks.append({o.value(QStringLiteral("die")).toString(), o.value(QStringLiteral("kind")).toString(),
                   QRectF(QPointF(x0, y0), QPointF(x1, y1)).normalized()});
    }
    QList<CrossDieLink> ls;
    for (const auto& v : root.value(QStringLiteral("links")).toArray()) {
        const auto o = v.toObject();
        ls.append({o.value(QStringLiteral("net")).toString(), o.value(QStringLiteral("fromDie")).toString(),
                   o.value(QStringLiteral("toDie")).toString(), o.value(QStringLiteral("x")).toDouble(),
                   o.value(QStringLiteral("y")).toDouble()});
    }
    setData(ks, ls);
    return true;
}

bool ThreeDicWidget::saveStackJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray ks, ls;
    for (const auto& k : keepouts_)
        ks.append(QJsonObject{{"die", k.dieName}, {"kind", k.kind}, {"x0", k.rectUm.left()},
                              {"y0", k.rectUm.top()}, {"x1", k.rectUm.right()}, {"y1", k.rectUm.bottom()}});
    for (const auto& l : links_)
        ls.append(QJsonObject{{"net", l.netName}, {"fromDie", l.fromDie}, {"toDie", l.toDie}, {"x", l.xUm}, {"y", l.yUm}});
    f.write(QJsonDocument(QJsonObject{{"keepouts", ks}, {"links", ls}}).toJson(QJsonDocument::Indented));
    return true;
}

QStringList ThreeDicWidget::keepoutViolations() const {
    QStringList bad;
    for (const auto& l : links_) {
        if (hitsKeepout(l.fromDie, l.xUm, l.yUm) || hitsKeepout(l.toDie, l.xUm, l.yUm))
            bad.append(l.netName);
    }
    return bad;
}

bool ThreeDicWidget::hitsKeepout(const QString& dieName, double xUm, double yUm) const {
    for (const DieKeepout& k : keepouts_) {
        if (k.dieName == dieName && k.rectUm.contains(QPointF(xUm, yUm))) return true;
    }
    return false;
}

QJsonObject ThreeDicWidget::stateJson() const {
    return QJsonObject{{"keepouts", keepouts_.size()}, {"crossDieLinks", links_.size()}};
}

}  // namespace app
