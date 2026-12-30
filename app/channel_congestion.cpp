#include "app/channel_congestion.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMap>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace app {

QJsonObject CongestionSummary::toJson() const {
    return QJsonObject{
        {"hpwlUm", hpwlUm},
        {"maxChannelUtil", maxChannelUtil},
        {"congestedChannels", congestedChannels},
    };
}

CongestionSummary estimateChannelCongestion(const QList<FloorplanBlock>& blocks, const QList<BlockNet>& nets,
                                            double channelCapacity) {
    CongestionSummary out;
    const double cap = std::max(1e-6, channelCapacity);
    QMap<QString, QPointF> centers;
    QList<double> xs, ys;
    for (const FloorplanBlock& b : blocks) {
        centers.insert(b.name, b.rect.center());
        xs.append(b.rect.center().x());
        ys.append(b.rect.center().y());
    }
    const double midX = xs.isEmpty() ? 0.0 : (*std::min_element(xs.begin(), xs.end()) + *std::max_element(xs.begin(), xs.end())) * 0.5;
    const double midY = ys.isEmpty() ? 0.0 : (*std::min_element(ys.begin(), ys.end()) + *std::max_element(ys.begin(), ys.end())) * 0.5;

    double hCross = 0.0, vCross = 0.0;
    for (const BlockNet& n : nets) {
        double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
        int hits = 0;
        for (const QString& bn : n.blocks) {
            if (!centers.contains(bn)) continue;
            const QPointF p = centers.value(bn);
            minX = std::min(minX, p.x());
            maxX = std::max(maxX, p.x());
            minY = std::min(minY, p.y());
            maxY = std::max(maxY, p.y());
            ++hits;
        }
        if (hits < 2) continue;
        out.hpwlUm += (maxX - minX) + (maxY - minY);
        if (minX <= midX && maxX >= midX) vCross += 1.0;
        if (minY <= midY && maxY >= midY) hCross += 1.0;
    }

    const double uV = vCross / cap;
    const double uH = hCross / cap;
    out.maxChannelUtil = std::max(uV, uH);
    out.congestedChannels = (uV > 1.0 ? 1 : 0) + (uH > 1.0 ? 1 : 0);
    return out;
}

ChannelCongestionWidget::ChannelCongestionWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("What-if channel congestion explorer"));
    auto* root = new QVBoxLayout(this);

    auto* bar = new QHBoxLayout();
    scopeLabel_ = new QLabel(QStringLiteral("Scope: top"), this);
    auto* popBtn = new QPushButton(QStringLiteral("Pop"), this);
    popBtn->setProperty("api", "ui_channel_congestion");
    bar->addWidget(scopeLabel_, 1);
    bar->addWidget(popBtn);
    root->addLayout(bar);

    metricLabel_ = new QLabel(this);
    root->addWidget(metricLabel_);

    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Block"), QStringLiteral("X"), QStringLiteral("Y"),
                                       QStringLiteral("W"), QStringLiteral("H")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);

    connect(popBtn, &QPushButton::clicked, this, [this] { popHierarchy(); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (auto* item = table_->item(row, 0)) pushHierarchy(item->text());
    });
    refresh();
}

void ChannelCongestionWidget::setScene(const QList<FloorplanBlock>& blocks, const QList<BlockNet>& nets,
                                       double channelCapacity) {
    blocks_ = blocks;
    nets_ = nets;
    capacity_ = std::max(1e-6, channelCapacity);
    refresh();
}

bool ChannelCongestionWidget::saveSceneJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray bs, ns;
    for (const auto& b : blocks_)
        bs.append(QJsonObject{{"name", b.name}, {"x", b.rect.x()}, {"y", b.rect.y()}, {"w", b.rect.width()}, {"h", b.rect.height()}});
    for (const auto& n : nets_)
        ns.append(QJsonObject{{"name", n.name}, {"blocks", QJsonArray::fromStringList(n.blocks)}});
    f.write(QJsonDocument(QJsonObject{{"capacity", capacity_}, {"blocks", bs}, {"nets", ns}}).toJson(QJsonDocument::Indented));
    return true;
}

bool ChannelCongestionWidget::loadSceneJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto root = doc.object();
    QList<FloorplanBlock> bs;
    for (const auto& v : root.value(QStringLiteral("blocks")).toArray()) {
        const auto o = v.toObject();
        bs.append({o.value(QStringLiteral("name")).toString(),
                   QRectF(o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble(),
                          o.value(QStringLiteral("w")).toDouble(), o.value(QStringLiteral("h")).toDouble())});
    }
    QList<BlockNet> ns;
    for (const auto& v : root.value(QStringLiteral("nets")).toArray()) {
        const auto o = v.toObject();
        QStringList bl;
        for (const auto& bv : o.value(QStringLiteral("blocks")).toArray()) bl.append(bv.toString());
        ns.append({o.value(QStringLiteral("name")).toString(), bl});
    }
    if (bs.isEmpty()) return false;
    setScene(bs, ns, root.value(QStringLiteral("capacity")).toDouble(2.0));
    return true;
}

bool ChannelCongestionWidget::moveBlock(const QString& name, double dx, double dy) {
    for (FloorplanBlock& b : blocks_) {
        if (b.name == name) {
            b.rect.translate(dx, dy);
            refresh();
            return true;
        }
    }
    return false;
}

void ChannelCongestionWidget::pushHierarchy(const QString& blockName) {
    if (blockName.trimmed().isEmpty()) return;
    hierStack_.append(blockName.trimmed());
    scopeLabel_->setText(QStringLiteral("Scope: %1").arg(currentScope()));
}

bool ChannelCongestionWidget::popHierarchy() {
    if (hierStack_.size() <= 1) return false;
    hierStack_.removeLast();
    scopeLabel_->setText(QStringLiteral("Scope: %1").arg(currentScope()));
    return true;
}

QString ChannelCongestionWidget::currentScope() const {
    return hierStack_.join(QStringLiteral("/"));
}

void ChannelCongestionWidget::refresh() {
    summary_ = estimateChannelCongestion(blocks_, nets_, capacity_);
    const Theme& t = Theme::current();
    metricLabel_->setText(QStringLiteral("HPWL: %1 um   Max channel util: %2x   Congested channels: %3")
                              .arg(summary_.hpwlUm, 0, 'f', 1)
                              .arg(summary_.maxChannelUtil, 0, 'f', 2)
                              .arg(summary_.congestedChannels));
    metricLabel_->setStyleSheet(summary_.congestedChannels > 0
                                    ? QStringLiteral("color: %1;").arg(t.fail.name())
                                    : QStringLiteral("color: %1;").arg(t.pass.name()));
    table_->setRowCount(blocks_.size());
    for (int i = 0; i < blocks_.size(); ++i) {
        const FloorplanBlock& b = blocks_[i];
        table_->setItem(i, 0, new QTableWidgetItem(b.name));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(b.rect.x(), 'f', 1)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(b.rect.y(), 'f', 1)));
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(b.rect.width(), 'f', 1)));
        table_->setItem(i, 4, new QTableWidgetItem(QString::number(b.rect.height(), 'f', 1)));
    }
}

QJsonObject ChannelCongestionWidget::stateJson() const {
    QJsonArray arr;
    for (const FloorplanBlock& b : blocks_) {
        arr.append(QJsonObject{{"name", b.name}, {"x", b.rect.x()}, {"y", b.rect.y()},
                               {"w", b.rect.width()}, {"h", b.rect.height()}});
    }
    return QJsonObject{{"scope", currentScope()}, {"summary", summary_.toJson()}, {"blocks", arr}};
}

}  // namespace app
