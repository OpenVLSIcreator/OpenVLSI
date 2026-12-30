#include "app/flylines_panel.h"

#include <QCheckBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QVBoxLayout>

namespace app {

QList<FlylineEdge> filterFlylines(const QList<FlylineEdge>& edges, const FlylineFilter& f) {
    QList<FlylineEdge> out;
    for (const FlylineEdge& e : edges) {
        bool on = false;
        switch (e.kind) {
            case FlylineKind::NetConnection: on = f.netConnections; break;
            case FlylineKind::PathAnalyzer:  on = f.pathAnalyzer; break;
            case FlylineKind::DataFlow:      on = f.dataFlow; break;
            case FlylineKind::RegisterTrace: on = f.registerTrace; break;
            case FlylineKind::ClockTrunk:    on = f.clockTrunk; break;
        }
        if (!on) continue;
        if (!f.selectedObject.isEmpty() && e.source != f.selectedObject && e.target != f.selectedObject) continue;
        out.append(e);
    }
    return out;
}

FlylinesPanel::FlylinesPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Flylines control panel"));
    auto* root = new QVBoxLayout(this);

    auto makeBox = [&](const QString& text, FlylineKind kind, bool checked) {
        auto* b = new QCheckBox(text, this);
        b->setChecked(checked);
        b->setProperty("api", "ui_flylines");
        connect(b, &QCheckBox::toggled, this, [this, kind](bool on) { setEnabled(kind, on); });
        root->addWidget(b);
        return b;
    };

    netBox_  = makeBox(QStringLiteral("Net connections"), FlylineKind::NetConnection, true);
    pathBox_ = makeBox(QStringLiteral("Path analyzer"), FlylineKind::PathAnalyzer, false);
    flowBox_ = makeBox(QStringLiteral("Data flow"), FlylineKind::DataFlow, false);
    regBox_  = makeBox(QStringLiteral("Register tracing"), FlylineKind::RegisterTrace, false);
    clkBox_  = makeBox(QStringLiteral("Clock trunk planning"), FlylineKind::ClockTrunk, false);

    summary_ = new QLabel(this);
    root->addWidget(summary_);
    root->addStretch(1);
    updateSummary();
}

void FlylinesPanel::setEdges(const QList<FlylineEdge>& edges) {
    edges_ = edges;
    updateSummary();
}

bool FlylinesPanel::saveEdgesJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& e : edges_)
        arr.append(QJsonObject{{"kind", static_cast<int>(e.kind)}, {"source", e.source}, {"target", e.target},
                               {"x0", e.fromUm.x()}, {"y0", e.fromUm.y()}, {"x1", e.toUm.x()}, {"y1", e.toUm.y()},
                               {"label", e.label}});
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool FlylinesPanel::loadEdgesJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    QList<FlylineEdge> out;
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        const int ki = o.value(QStringLiteral("kind")).toInt(0);
        if (ki < 0 || ki > static_cast<int>(FlylineKind::ClockTrunk)) continue;
        out.append({static_cast<FlylineKind>(ki), o.value(QStringLiteral("source")).toString(),
                    o.value(QStringLiteral("target")).toString(),
                    QPointF(o.value(QStringLiteral("x0")).toDouble(), o.value(QStringLiteral("y0")).toDouble()),
                    QPointF(o.value(QStringLiteral("x1")).toDouble(), o.value(QStringLiteral("y1")).toDouble()),
                    o.value(QStringLiteral("label")).toString()});
    }
    if (out.isEmpty()) return false;
    setEdges(out);
    return true;
}

void FlylinesPanel::setSelectedObject(const QString& obj) {
    filter_.selectedObject = obj.trimmed();
    updateSummary();
}

void FlylinesPanel::setEnabled(FlylineKind kind, bool on) {
    switch (kind) {
        case FlylineKind::NetConnection: filter_.netConnections = on; if (netBox_->isChecked() != on) netBox_->setChecked(on); break;
        case FlylineKind::PathAnalyzer:  filter_.pathAnalyzer = on; if (pathBox_->isChecked() != on) pathBox_->setChecked(on); break;
        case FlylineKind::DataFlow:      filter_.dataFlow = on; if (flowBox_->isChecked() != on) flowBox_->setChecked(on); break;
        case FlylineKind::RegisterTrace: filter_.registerTrace = on; if (regBox_->isChecked() != on) regBox_->setChecked(on); break;
        case FlylineKind::ClockTrunk:    filter_.clockTrunk = on; if (clkBox_->isChecked() != on) clkBox_->setChecked(on); break;
    }
    updateSummary();
}

QList<FlylineEdge> FlylinesPanel::visibleEdges() const {
    return filterFlylines(edges_, filter_);
}

void FlylinesPanel::updateSummary() {
    const auto vis = visibleEdges();
    summary_->setText(QStringLiteral("%1 of %2 flyline(s) shown%3")
                          .arg(vis.size())
                          .arg(edges_.size())
                          .arg(filter_.selectedObject.isEmpty() ? QString() : QStringLiteral(" (selected: %1)").arg(filter_.selectedObject)));
    emit visibleEdgesChanged(vis);
}

QJsonObject FlylinesPanel::stateJson() const {
    const auto vis = visibleEdges();
    return QJsonObject{
        {"total", edges_.size()},
        {"visible", vis.size()},
        {"selectedObject", filter_.selectedObject},
        {"netConnections", filter_.netConnections},
        {"pathAnalyzer", filter_.pathAnalyzer},
        {"dataFlow", filter_.dataFlow},
        {"registerTrace", filter_.registerTrace},
        {"clockTrunk", filter_.clockTrunk},
    };
}

}  // namespace app
