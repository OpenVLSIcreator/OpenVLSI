#include "app/map_overlay.h"

#include "app/theme.h"
#include "flow/rudy.h"

#include <QBrush>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <map>
#include <set>
#include <stdexcept>

namespace app {

namespace {

constexpr int kConfigVersion = 1;
constexpr int kMaxTilesPerSide = 2000;
constexpr int kMinLabelTileWidthPx = 26;
constexpr int kMinLabelTileHeightPx = 16;

void setErr(QString* out, const QString& msg) {
    if (out) *out = msg;
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool validBox(const flow::Box& b) {
    return std::isfinite(b.x0) && std::isfinite(b.y0) && std::isfinite(b.x1) && std::isfinite(b.y1) && b.x1 > b.x0 && b.y1 > b.y0;
}

flow::Box intersectBox(const flow::Box& a, const flow::Box& b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

double boxArea(const flow::Box& b) {
    return (b.x1 > b.x0 && b.y1 > b.y0) ? (b.x1 - b.x0) * (b.y1 - b.y0) : 0.0;
}

// Exact union area of boxes clipped inside `clip` via x-coordinate strip sweep.
double clippedUnionArea(const flow::Box& clip, const std::vector<flow::Box>& boxes) {
    std::vector<flow::Box> clipped;
    std::vector<double> xCoords;
    clipped.reserve(boxes.size());
    for (const flow::Box& raw : boxes) {
        const flow::Box c = intersectBox(clip, raw);
        if (c.x1 > c.x0 && c.y1 > c.y0) {
            clipped.push_back(c);
            xCoords.push_back(c.x0);
            xCoords.push_back(c.x1);
        }
    }
    if (clipped.empty()) return 0.0;
    std::sort(xCoords.begin(), xCoords.end());
    xCoords.erase(std::unique(xCoords.begin(), xCoords.end()), xCoords.end());
    double total = 0.0;
    std::vector<std::pair<double, double>> ys;
    for (size_t k = 0; k + 1 < xCoords.size(); ++k) {
        const double x0 = xCoords[k], x1 = xCoords[k + 1];
        if (!(x1 > x0)) continue;
        ys.clear();
        for (const flow::Box& c : clipped) {
            if (c.x0 <= x0 && c.x1 >= x1) ys.emplace_back(c.y0, c.y1);
        }
        if (ys.empty()) continue;
        std::sort(ys.begin(), ys.end());
        double covered = 0.0;
        double cur0 = ys[0].first, cur1 = ys[0].second;
        for (size_t m = 1; m < ys.size(); ++m) {
            if (ys[m].first <= cur1) cur1 = std::max(cur1, ys[m].second);
            else {
                covered += cur1 - cur0;
                cur0 = ys[m].first;
                cur1 = ys[m].second;
            }
        }
        covered += cur1 - cur0;
        total += (x1 - x0) * covered;
    }
    return total;
}

void buildUniformEdges(const flow::Box& die, double tileUm, std::vector<double>& xs, std::vector<double>& ys) {
    if (!validBox(die)) throw std::invalid_argument("this stage has no valid die box yet");
    if (!std::isfinite(tileUm) || tileUm < 0.0) throw std::invalid_argument("tile size must be a finite number >= 0 um");
    const double w = die.x1 - die.x0;
    const double h = die.y1 - die.y0;
    if (tileUm == 0.0) tileUm = std::max(w, h) / 32.0;
    if (!(tileUm > 0.0) || w / tileUm > kMaxTilesPerSide || h / tileUm > kMaxTilesPerSide) {
        throw std::invalid_argument("tiles that small make over 2000 a side");
    }
    xs.clear();
    ys.clear();
    for (double x = die.x0; x < die.x1 - 1e-9; x += tileUm) xs.push_back(x);
    for (double y = die.y0; y < die.y1 - 1e-9; y += tileUm) ys.push_back(y);
    xs.push_back(die.x1);
    ys.push_back(die.y1);
}

void spreadOverlap(const std::vector<double>& xs, const std::vector<double>& ys, flow::Box b,
                   const std::function<void(size_t, double)>& put) {
    const bool wire = (b.x0 == b.x1 || b.y0 == b.y1);
    if (b.x0 > b.x1) std::swap(b.x0, b.x1);
    if (b.y0 > b.y1) std::swap(b.y0, b.y1);
    const auto first = [](const std::vector<double>& e, double v) {
        return static_cast<size_t>(std::max<long>(0, std::upper_bound(e.begin(), e.end(), v) - e.begin() - 1));
    };
    const size_t nx = xs.size() - 1;
    for (size_t j = first(ys, b.y0); j + 1 < ys.size() && ys[j] <= b.y1; ++j) {
        for (size_t i = first(xs, b.x0); i + 1 < xs.size() && xs[i] <= b.x1; ++i) {
            const double w = std::min(b.x1, xs[i + 1]) - std::max(b.x0, xs[i]);
            const double h = std::min(b.y1, ys[j + 1]) - std::max(b.y0, ys[j]);
            double share = 0.0;
            if (wire) {
                share = (b.x1 - b.x0 > 0.0)
                            ? ((b.y0 < ys[j + 1] || j + 2 == ys.size()) ? std::max(0.0, w) : 0.0)
                            : ((b.x0 < xs[i + 1] || i + 2 == xs.size()) ? std::max(0.0, h) : 0.0);
            } else {
                share = std::max(0.0, w) * std::max(0.0, h);
            }
            if (share > 0.0) put(j * nx + i, share);
        }
    }
}

size_t locateEdgeIndex(const std::vector<double>& edges, double v) {
    return static_cast<size_t>(std::clamp<long>(
        std::upper_bound(edges.begin(), edges.end(), v) - edges.begin() - 1,
        0, static_cast<long>(edges.size()) - 2));
}

bool selectLayers(const flow::Facts& f, const std::string& layer, const std::string& direction, std::vector<bool>* chosen) {
    if (!layer.empty() && !direction.empty()) {
        throw std::invalid_argument("choose a layer or a direction, not both");
    }
    if (!direction.empty() && direction != "horizontal" && direction != "vertical") {
        throw std::invalid_argument("direction must be horizontal or vertical");
    }
    chosen->clear();
    bool any = false;
    for (const auto& l : f.layers) {
        const std::string dirUpper = toUpper(l.direction);
        const bool matchLayer = layer.empty() || l.name == layer;
        const bool matchDir = direction.empty() || ((direction == "horizontal") == (dirUpper == "HORIZONTAL"));
        const bool it = matchLayer && matchDir;
        chosen->push_back(it);
        any = any || it;
    }
    if (!any) {
        std::string names;
        for (const auto& l : f.layers) names += (names.empty() ? "" : ", ") + l.name;
        throw std::invalid_argument("no matching routing layer for '" + layer + direction + "' (available: " + names + ")");
    }
    return true;
}

bool strictBool(const QJsonObject& obj, const char* key, bool* dst, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) {
        setErr(error, QString("Map config field '%1' must be a boolean.").arg(key));
        return false;
    }
    *dst = v.toBool();
    return true;
}

bool strictFiniteDouble(const QJsonObject& obj, const char* key, double* dst, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble() || !std::isfinite(v.toDouble())) {
        setErr(error, QString("Map config field '%1' must be a finite number.").arg(key));
        return false;
    }
    *dst = v.toDouble();
    return true;
}

bool strictInt(const QJsonObject& obj, const char* key, int* dst, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble() || !std::isfinite(v.toDouble())) {
        setErr(error, QString("Map config field '%1' must be an integer.").arg(key));
        return false;
    }
    const double d = v.toDouble();
    if (std::floor(d) != d || d < -1e9 || d > 1e9) {
        setErr(error, QString("Map config field '%1' must be a whole integer.").arg(key));
        return false;
    }
    *dst = static_cast<int>(d);
    return true;
}

QString fmtCompact(double v) {
    if (std::fabs(v) >= 100.0 || v == 0.0) return QString::number(v, 'f', std::fabs(v - std::round(v)) < 1e-6 ? 0 : 1);
    return QString::number(v, 'g', 3);
}

bool tileIntersectsObject(const flow::Box& tile, int i, int j, int nx, int ny, const flow::Box& raw) {
    double x0 = raw.x0, x1 = raw.x1, y0 = raw.y0, y1 = raw.y1;
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    const bool isPoint = (x0 == x1 && y0 == y1);
    const bool isWire = !isPoint && (x0 == x1 || y0 == y1);
    const bool rightEdge = (i + 1 == nx);
    const bool topEdge = (j + 1 == ny);
    if (isPoint) {
        const bool inX = x0 >= tile.x0 && (rightEdge ? x0 <= tile.x1 : x0 < tile.x1);
        const bool inY = y0 >= tile.y0 && (topEdge ? y0 <= tile.y1 : y0 < tile.y1);
        return inX && inY;
    }
    if (isWire) {
        if (x1 > x0) {  // horizontal segment
            const bool overlapX = x1 > tile.x0 && x0 < tile.x1;
            const bool onY = y0 >= tile.y0 && (topEdge ? y0 <= tile.y1 : y0 < tile.y1);
            return overlapX && onY;
        }
        // vertical segment
        const bool overlapY = y1 > tile.y0 && y0 < tile.y1;
        const bool onX = x0 >= tile.x0 && (rightEdge ? x0 <= tile.x1 : x0 < tile.x1);
        return overlapY && onX;
    }
    // Positive-area box: requires strictly positive overlap area (edge-touching boxes do not count).
    return x0 < tile.x1 && x1 > tile.x0 && y0 < tile.y1 && y1 > tile.y0;
}

MapObject makeInstObject(const flow::Facts& f, int idx) {
    const flow::FactInst& inst = f.instances[static_cast<size_t>(idx)];
    const bool macro = inst.is("macro");
    QJsonObject meta{{"cell", QString::fromStdString(inst.cell)}, {"orient", QString::fromStdString(inst.orient)}};
    if (!inst.role.empty()) meta.insert("role", QString::fromStdString(inst.role));
    if (inst.power >= 0.0) meta.insert("power_w", inst.power);
    return {macro ? QString("macro") : QString("instance"), QString::fromStdString(inst.name),
            QString::fromStdString(inst.name), inst.box, meta};
}

MapObject makePinObject(const flow::Facts& f, int idx) {
    const flow::FactPin& pin = f.pins[static_cast<size_t>(idx)];
    const bool port = pin.inst < 0;
    const QString fullName = QString::fromStdString(f.pinName(idx));
    QJsonObject meta{{"direction", QString::fromStdString(pin.direction)}};
    if (pin.net >= 0 && pin.net < static_cast<int>(f.nets.size())) {
        meta.insert("net", QString::fromStdString(f.nets[static_cast<size_t>(pin.net)].name));
    }
    if (!port && pin.inst < static_cast<int>(f.instances.size())) {
        meta.insert("instance", QString::fromStdString(f.instances[static_cast<size_t>(pin.inst)].name));
    }
    return {port ? QString("port") : QString("pin"), fullName, fullName, {pin.x, pin.y, pin.x, pin.y}, meta};
}

MapObject makeWireObject(const flow::Facts& f, int idx) {
    const flow::FactWire& w = f.wires[static_cast<size_t>(idx)];
    const QString netName = (w.net >= 0 && w.net < static_cast<int>(f.nets.size()))
                                ? QString::fromStdString(f.nets[static_cast<size_t>(w.net)].name)
                                : QString("net");
    const QString layerName = QString::fromStdString(w.layer);
    const QString id = QString("%1:%2:%3").arg(netName, layerName).arg(idx);
    const QJsonObject meta{{"net", netName}, {"layer", layerName}};
    return {"wire", id, netName + " (" + layerName + ")", {w.x0, w.y0, w.x1, w.y1}, meta};
}

}  // namespace

// ---- Mode names

QString mapModeName(MapMode mode) {
    switch (mode) {
        case MapMode::Density: return "density";
        case MapMode::Congestion: return "congestion";
        case MapMode::Rudy: return "rudy";
        case MapMode::ChannelCongestion: return "channel_congestion";
        case MapMode::BlockPinDensity: return "block_pin_density";
        case MapMode::EffectiveSite: return "effective_site";
        case MapMode::Wires: return "wires";
        case MapMode::Power: return "power";
        case MapMode::Pins: return "pins";
        case MapMode::Drop: return "drop";
    }
    return "density";
}

QString mapModeTitle(MapMode mode) {
    switch (mode) {
        case MapMode::Density: return "Placement density";
        case MapMode::Congestion: return "Routing congestion (global route)";
        case MapMode::Rudy: return "RUDY wire congestion";
        case MapMode::ChannelCongestion: return "Channel congestion";
        case MapMode::BlockPinDensity: return "Block pin density";
        case MapMode::EffectiveSite: return "Effective site utilization";
        case MapMode::Wires: return "Routed wires";
        case MapMode::Power: return "Power density";
        case MapMode::Pins: return "Pin density";
        case MapMode::Drop: return "Voltage drop";
    }
    return "Placement density";
}

bool parseMapMode(const QString& name, MapMode* out) {
    for (MapMode m : allMapModes()) {
        if (mapModeName(m) == name) {
            if (out) *out = m;
            return true;
        }
    }
    return false;
}

const std::vector<MapMode>& allMapModes() {
    static const std::vector<MapMode> kModes = {
        MapMode::Density,
        MapMode::Congestion,
        MapMode::Rudy,
        MapMode::ChannelCongestion,
        MapMode::BlockPinDensity,
        MapMode::EffectiveSite,
        MapMode::Wires,
        MapMode::Power,
        MapMode::Pins,
        MapMode::Drop,
    };
    return kModes;
}

// ---- MapOverlayConfig

bool MapOverlayConfig::validate(QString* error) const {
    setErr(error, {});
    if (binCount < kMapMinBinCount || binCount > kMapMaxBinCount) {
        setErr(error, QString("Bin count must be between %1 and %2 (got %3).").arg(kMapMinBinCount).arg(kMapMaxBinCount).arg(binCount));
        return false;
    }
    if (!std::isfinite(dimOpacity) || dimOpacity < 0.0 || dimOpacity > kMapMaxDimOpacity) {
        setErr(error, QString("Layout dim opacity must be between 0.0 and %1 (got %2).").arg(kMapMaxDimOpacity, 0, 'f', 2).arg(dimOpacity));
        return false;
    }
    if (!autoMin && (!std::isfinite(minValue) || minValue < 0.0)) {
        setErr(error, "Minimum clamp value must be a finite non-negative number.");
        return false;
    }
    if (!autoMax && (!std::isfinite(maxValue) || maxValue < 0.0)) {
        setErr(error, "Maximum clamp value must be a finite non-negative number.");
        return false;
    }
    if (!autoMin && !autoMax && !(maxValue > minValue)) {
        setErr(error, "Maximum clamp value must be greater than minimum clamp value.");
        return false;
    }
    if (hasWarningThreshold && (!std::isfinite(warningThreshold) || warningThreshold < 0.0)) {
        setErr(error, "Warning threshold must be a finite non-negative number.");
        return false;
    }
    if (hasAlertThreshold && (!std::isfinite(alertThreshold) || alertThreshold < 0.0)) {
        setErr(error, "Alert threshold must be a finite non-negative number.");
        return false;
    }
    if (hasWarningThreshold && hasAlertThreshold && alertThreshold < warningThreshold) {
        setErr(error, "Alert threshold must be at least as large as the warning threshold.");
        return false;
    }
    // Check enum validity explicitly in case a caller cast an out-of-range integer.
    bool knownMode = false;
    for (MapMode m : allMapModes()) {
        if (m == mode) knownMode = true;
    }
    if (!knownMode) {
        setErr(error, "Unknown map mode.");
        return false;
    }
    return true;
}

QJsonObject MapOverlayConfig::toJson() const {
    return QJsonObject{
        {"version", kConfigVersion},
        {"mode", mapModeName(mode)},
        {"autoMin", autoMin},
        {"minValue", minValue},
        {"autoMax", autoMax},
        {"maxValue", maxValue},
        {"discrete", discrete},
        {"binCount", binCount},
        {"hasWarningThreshold", hasWarningThreshold},
        {"warningThreshold", warningThreshold},
        {"hasAlertThreshold", hasAlertThreshold},
        {"alertThreshold", alertThreshold},
        {"dimOpacity", dimOpacity},
        {"showCounts", showCounts},
        {"showZeroTiles", showZeroTiles},
    };
}

bool MapOverlayConfig::fromJson(const QJsonObject& obj, MapOverlayConfig* out, QString* error) {
    setErr(error, {});
    static const std::set<QString> kAllowed = {
        "version", "mode", "autoMin", "minValue", "autoMax", "maxValue",
        "discrete", "binCount", "hasWarningThreshold", "warningThreshold",
        "hasAlertThreshold", "alertThreshold", "dimOpacity", "showCounts", "showZeroTiles",
    };
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (!kAllowed.count(it.key())) {
            setErr(error, "Unknown field '" + it.key() + "' in map overlay config.");
            return false;
        }
    }
    if (obj.contains("version")) {
        int ver = 0;
        if (!strictInt(obj, "version", &ver, error)) return false;
        if (ver != kConfigVersion) {
            setErr(error, QString("Unsupported map config version %1 (expected %2).").arg(ver).arg(kConfigVersion));
            return false;
        }
    }
    MapOverlayConfig cfg;
    if (obj.contains("mode")) {
        const QJsonValue mv = obj.value("mode");
        if (!mv.isString() || !parseMapMode(mv.toString(), &cfg.mode)) {
            setErr(error, "Map config field 'mode' must be one of: density, congestion, rudy, channel_congestion, block_pin_density, effective_site, wires, power, pins, drop.");
            return false;
        }
    }
    if (obj.contains("autoMin") && !strictBool(obj, "autoMin", &cfg.autoMin, error)) return false;
    if (obj.contains("minValue") && !strictFiniteDouble(obj, "minValue", &cfg.minValue, error)) return false;
    if (!cfg.autoMin && !obj.contains("minValue")) {
        setErr(error, "Map config must specify 'minValue' when 'autoMin' is false.");
        return false;
    }
    if (obj.contains("autoMax") && !strictBool(obj, "autoMax", &cfg.autoMax, error)) return false;
    if (obj.contains("maxValue") && !strictFiniteDouble(obj, "maxValue", &cfg.maxValue, error)) return false;
    if (!cfg.autoMax && !obj.contains("maxValue")) {
        setErr(error, "Map config must specify 'maxValue' when 'autoMax' is false.");
        return false;
    }
    if (obj.contains("discrete") && !strictBool(obj, "discrete", &cfg.discrete, error)) return false;
    if (obj.contains("binCount") && !strictInt(obj, "binCount", &cfg.binCount, error)) return false;
    if (obj.contains("hasWarningThreshold") && !strictBool(obj, "hasWarningThreshold", &cfg.hasWarningThreshold, error)) return false;
    if (obj.contains("warningThreshold") && !strictFiniteDouble(obj, "warningThreshold", &cfg.warningThreshold, error)) return false;
    if (cfg.hasWarningThreshold && !obj.contains("warningThreshold")) {
        setErr(error, "Map config must specify 'warningThreshold' when 'hasWarningThreshold' is true.");
        return false;
    }
    if (obj.contains("hasAlertThreshold") && !strictBool(obj, "hasAlertThreshold", &cfg.hasAlertThreshold, error)) return false;
    if (obj.contains("alertThreshold") && !strictFiniteDouble(obj, "alertThreshold", &cfg.alertThreshold, error)) return false;
    if (cfg.hasAlertThreshold && !obj.contains("alertThreshold")) {
        setErr(error, "Map config must specify 'alertThreshold' when 'hasAlertThreshold' is true.");
        return false;
    }
    if (obj.contains("dimOpacity") && !strictFiniteDouble(obj, "dimOpacity", &cfg.dimOpacity, error)) return false;
    if (obj.contains("showCounts") && !strictBool(obj, "showCounts", &cfg.showCounts, error)) return false;
    if (obj.contains("showZeroTiles") && !strictBool(obj, "showZeroTiles", &cfg.showZeroTiles, error)) return false;
    if (!cfg.validate(error)) return false;
    if (out) *out = cfg;
    return true;
}

// ---- Pure map compute helpers

flow::HeatMap computeChannelCongestion(const flow::Facts& f, const std::string& layer, const std::string& direction, double tileUm) {
    if (!validBox(f.die)) throw std::invalid_argument("this stage has no valid die box yet");
    std::vector<bool> chosen;
    selectLayers(f, layer, direction, &chosen);

    flow::HeatMap m;
    const bool hasUsage = !f.usage.empty() && f.gridX.size() >= 2 && f.gridY.size() >= 2;
    if (hasUsage && tileUm == 0.0) {
        m.xs = f.gridX;
        m.ys = f.gridY;
        m.xs.push_back(f.die.x1);
        m.ys.push_back(f.die.y1);
    } else {
        buildUniformEdges(f.die, tileUm, m.xs, m.ys);
    }
    const size_t nx = m.xs.size() - 1;
    const size_t ny = m.ys.size() - 1;
    const size_t nTiles = nx * ny;

    // Collect macro boxes to compute unobstructed fraction (openFrac = 1 - macroFrac) per tile.
    std::vector<flow::Box> macroBoxes;
    for (const auto& inst : f.instances) {
        if (inst.is("macro") && validBox(inst.box)) macroBoxes.push_back(inst.box);
    }
    std::vector<double> openFrac(nTiles, 1.0);
    if (!macroBoxes.empty()) {
        for (size_t j = 0; j < ny; ++j) {
            for (size_t i = 0; i < nx; ++i) {
                const flow::Box tile{m.xs[i], m.ys[j], m.xs[i + 1], m.ys[j + 1]};
                const double tArea = boxArea(tile);
                if (tArea <= 0.0) continue;
                const double blocked = clippedUnionArea(tile, macroBoxes);
                openFrac[j * nx + i] = std::clamp(1.0 - blocked / tArea, 0.0, 1.0);
            }
        }
    }

    m.values.assign(nTiles, 0.0);
    m.unit = "% of channel tracks used";

    if (hasUsage) {
        std::vector<double> cap(nTiles, 0.0), use(nTiles, 0.0);
        std::vector<double> gxs = f.gridX, gys = f.gridY;
        gxs.push_back(f.die.x1);
        gys.push_back(f.die.y1);
        const size_t gnx = gxs.size() - 1, gny = gys.size() - 1;
        for (const auto& u : f.usage) {
            if (u.layer < 0 || u.layer >= static_cast<int>(chosen.size()) || !chosen[static_cast<size_t>(u.layer)]) continue;
            if (u.i < 0 || u.j < 0 || u.i >= static_cast<int>(gnx) || u.j >= static_cast<int>(gny)) continue;
            if (tileUm == 0.0) {
                const size_t k = static_cast<size_t>(u.j) * nx + static_cast<size_t>(u.i);
                cap[k] += u.capacity;
                use[k] += u.usage;
            } else {
                const flow::Box cellBox{gxs[static_cast<size_t>(u.i)], gys[static_cast<size_t>(u.j)],
                                        gxs[static_cast<size_t>(u.i) + 1], gys[static_cast<size_t>(u.j) + 1]};
                const double cellArea = boxArea(cellBox);
                if (cellArea <= 0.0) continue;
                spreadOverlap(m.xs, m.ys, cellBox, [&](size_t k, double part) {
                    const double frac = part / cellArea;
                    cap[k] += u.capacity * frac;
                    use[k] += u.usage * frac;
                });
            }
        }
        for (size_t k = 0; k < nTiles; ++k) {
            const double effCap = cap[k] * openFrac[k];
            if (effCap > 1e-12) m.values[k] = 100.0 * use[k] / effCap;
            else m.values[k] = (use[k] > 0.0) ? 100.0 : 0.0;
        }
        return m;
    }

    if (!f.wires.empty()) {
        std::map<std::string, size_t> layerIdx;
        double tracks = 0.0;
        for (size_t l = 0; l < f.layers.size(); ++l) {
            layerIdx[f.layers[l].name] = l;
            if (chosen[l] && f.layers[l].pitch > 0.0) tracks += 1.0 / f.layers[l].pitch;
        }
        if (!(tracks > 0.0)) throw std::invalid_argument("chosen routing layers have no positive pitch for channel congestion");
        std::vector<double> wireLen(nTiles, 0.0);
        for (const auto& s : f.wires) {
            const auto at = layerIdx.find(s.layer);
            if (at == layerIdx.end() || !chosen[at->second]) continue;
            if (s.x0 != s.x1 || s.y0 != s.y1) {
                spreadOverlap(m.xs, m.ys, {s.x0, s.y0, s.x1, s.y1}, [&](size_t k, double part) { wireLen[k] += part; });
            }
        }
        for (size_t k = 0; k < nTiles; ++k) {
            const double tArea = (m.xs[k % nx + 1] - m.xs[k % nx]) * (m.ys[k / nx + 1] - m.ys[k / nx]);
            const double effTracks = tracks * tArea * openFrac[k];
            if (effTracks > 1e-12) m.values[k] = 100.0 * wireLen[k] / effTracks;
            else m.values[k] = (wireLen[k] > 0.0) ? 100.0 : 0.0;
        }
        return m;
    }

    // Fallback to RUDY utilization when neither global-route usage nor detailed wires exist.
    flow::RudyOptions ropts;
    ropts.nx = static_cast<int>(nx);
    ropts.ny = static_cast<int>(ny);
    const flow::RudyResult rr = flow::computeRudyFromFacts(f, ropts);
    if (rr.netCount == 0) {
        throw std::invalid_argument("this stage has no global routing, wires, or multi-pin nets for channel congestion");
    }
    if (!(rr.hCapPerTile > 0.0 || rr.vCapPerTile > 0.0)) {
        throw std::invalid_argument("routing layers have no positive pitch to estimate channel congestion capacity");
    }
    double hCapSel = 0.0, vCapSel = 0.0;
    for (size_t l = 0; l < f.layers.size(); ++l) {
        if (!chosen[l] || !(f.layers[l].pitch > 0.0)) continue;
        const std::string dirUpper = toUpper(f.layers[l].direction);
        if (dirUpper == "HORIZONTAL") hCapSel += ropts.wireWidth / f.layers[l].pitch;
        else if (dirUpper == "VERTICAL") vCapSel += ropts.wireWidth / f.layers[l].pitch;
    }
    if ((direction == "horizontal" && !(hCapSel > 0.0)) ||
        (direction == "vertical" && !(vCapSel > 0.0)) ||
        !(hCapSel > 0.0 || vCapSel > 0.0)) {
        throw std::invalid_argument("chosen routing layers have no positive pitch to estimate channel congestion capacity");
    }
    for (size_t k = 0; k < nTiles; ++k) {
        double pct = 0.0;
        if (direction == "horizontal") pct = 100.0 * rr.horizontal[k] / hCapSel;
        else if (direction == "vertical") pct = 100.0 * rr.vertical[k] / vCapSel;
        else {
            const double hu = hCapSel > 0.0 ? rr.horizontal[k] / hCapSel : 0.0;
            const double vu = vCapSel > 0.0 ? rr.vertical[k] / vCapSel : 0.0;
            pct = 100.0 * std::max(hu, vu);
        }
        if (openFrac[k] > 1e-12) m.values[k] = pct / openFrac[k];
        else m.values[k] = (pct > 0.0) ? 100.0 : 0.0;
    }
    return m;
}

flow::HeatMap computeBlockPinDensity(const flow::Facts& f, double tileUm, bool includePorts) {
    flow::HeatMap m;
    buildUniformEdges(f.die, tileUm, m.xs, m.ys);
    const size_t nx = m.xs.size() - 1;
    const size_t ny = m.ys.size() - 1;
    m.values.assign(nx * ny, 0.0);
    for (const auto& p : f.pins) {
        const bool isPort = p.inst < 0;
        const bool isMacroPin = !isPort && p.inst < static_cast<int>(f.instances.size()) &&
                                f.instances[static_cast<size_t>(p.inst)].is("macro");
        if (!((includePorts && isPort) || isMacroPin)) continue;
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) continue;
        const size_t i = locateEdgeIndex(m.xs, p.x);
        const size_t j = locateEdgeIndex(m.ys, p.y);
        m.values[j * nx + i] += 1.0;
    }
    for (size_t k = 0; k < m.values.size(); ++k) {
        const double area = (m.xs[k % nx + 1] - m.xs[k % nx]) * (m.ys[k / nx + 1] - m.ys[k / nx]);
        m.values[k] /= area;
    }
    m.unit = "block pins/um2";
    return m;
}

flow::HeatMap computeEffectiveSiteDensity(const flow::Facts& f, const std::vector<flow::Box>& voltageAreas, double tileUm) {
    for (const auto& va : voltageAreas) {
        if (!validBox(va)) throw std::invalid_argument("voltage area box must have finite coordinates with x1 > x0 and y1 > y0");
    }
    flow::HeatMap m;
    buildUniformEdges(f.die, tileUm, m.xs, m.ys);
    const size_t nx = m.xs.size() - 1;
    const size_t ny = m.ys.size() - 1;
    m.values.assign(nx * ny, 0.0);

    const flow::Box siteBounds = validBox(f.core) ? f.core : f.die;
    std::vector<flow::Box> macroBoxes;
    std::vector<flow::Box> logicBoxes;
    for (const auto& inst : f.instances) {
        if (!validBox(inst.box)) continue;
        if (inst.is("macro")) macroBoxes.push_back(inst.box);
        else if (inst.signalPins > 0) logicBoxes.push_back(inst.box);
    }

    for (size_t j = 0; j < ny; ++j) {
        for (size_t i = 0; i < nx; ++i) {
            const flow::Box tile{m.xs[i], m.ys[j], m.xs[i + 1], m.ys[j + 1]};
            const flow::Box base = intersectBox(tile, siteBounds);
            if (!(base.x1 > base.x0 && base.y1 > base.y0)) continue;

            std::vector<flow::Box> regions;
            if (voltageAreas.empty()) {
                regions.push_back(base);
            } else {
                for (const auto& va : voltageAreas) {
                    const flow::Box inter = intersectBox(base, va);
                    if (inter.x1 > inter.x0 && inter.y1 > inter.y0) regions.push_back(inter);
                }
            }
            if (regions.empty()) continue;

            const double regionArea = clippedUnionArea(base, regions);
            std::vector<flow::Box> macrosInRegion;
            std::vector<flow::Box> logicInRegion;
            for (const auto& reg : regions) {
                for (const auto& mb : macroBoxes) {
                    const flow::Box c = intersectBox(reg, mb);
                    if (c.x1 > c.x0 && c.y1 > c.y0) macrosInRegion.push_back(c);
                }
                for (const auto& lb : logicBoxes) {
                    const flow::Box c = intersectBox(reg, lb);
                    if (c.x1 > c.x0 && c.y1 > c.y0) logicInRegion.push_back(c);
                }
            }
            const double macroArea = clippedUnionArea(base, macrosInRegion);
            const double usableArea = std::max(0.0, regionArea - macroArea);
            if (usableArea <= 1e-12) continue;
            // Logic cells placed inside overlapping voltage areas are counted once by clipped union.
            const double logicArea = clippedUnionArea(base, logicInRegion);
            m.values[j * nx + i] = 100.0 * logicArea / usableArea;
        }
    }
    m.unit = "% of effective site area used";
    return m;
}

flow::HeatMap computeVoltageDropMap(const flow::Box& die, const std::vector<std::array<double, 3>>& nodes, double tileUm) {
    flow::HeatMap m;
    buildUniformEdges(die, tileUm, m.xs, m.ys);
    const size_t nx = m.xs.size() - 1;
    const size_t ny = m.ys.size() - 1;
    m.values.assign(nx * ny, 0.0);
    if (nodes.empty()) throw std::invalid_argument("no voltage drop samples were provided");
    for (const auto& n : nodes) {
        if (!std::isfinite(n[0]) || !std::isfinite(n[1]) || !std::isfinite(n[2]) || n[2] < 0.0) {
            throw std::invalid_argument("voltage drop samples must have finite coordinates and non-negative drop in mV");
        }
        const size_t i = locateEdgeIndex(m.xs, n[0]);
        const size_t j = locateEdgeIndex(m.ys, n[1]);
        const size_t idx = j * nx + i;
        if (n[2] > m.values[idx]) m.values[idx] = n[2];
    }
    m.unit = "mV";
    return m;
}

flow::HeatMap computeMap(const flow::Facts& f, MapMode mode, const MapComputeOptions& opts) {
    switch (mode) {
        case MapMode::Density: return flow::heatMap(f, "density", opts.layer, opts.direction, opts.tileUm);
        case MapMode::Pins: return flow::heatMap(f, "pins", opts.layer, opts.direction, opts.tileUm);
        case MapMode::Power: return flow::heatMap(f, "power", opts.layer, opts.direction, opts.tileUm);
        case MapMode::Congestion: return flow::heatMap(f, "congestion", opts.layer, opts.direction, opts.tileUm);
        case MapMode::Wires: return flow::heatMap(f, "wires", opts.layer, opts.direction, opts.tileUm);
        case MapMode::Rudy: {
            if (!validBox(f.die)) throw std::invalid_argument("this stage has no valid die box yet");
            if (!std::isfinite(opts.tileUm) || opts.tileUm < 0.0) throw std::invalid_argument("tile size must be a finite number >= 0 um");
            flow::RudyOptions ropts;
            ropts.wireWidth = opts.rudyWireWidth;
            if (opts.tileUm > 0.0) {
                const double w = f.die.x1 - f.die.x0;
                const double h = f.die.y1 - f.die.y0;
                const int nx = static_cast<int>(std::ceil(w / opts.tileUm));
                const int ny = static_cast<int>(std::ceil(h / opts.tileUm));
                if (nx > kMaxTilesPerSide || ny > kMaxTilesPerSide) {
                    throw std::invalid_argument("tiles that small make over 2000 a side");
                }
                ropts.nx = std::max(1, nx);
                ropts.ny = std::max(1, ny);
            } else {
                ropts.nx = opts.rudyNx;
                ropts.ny = opts.rudyNy;
            }
            std::string channel = opts.rudyChannel;
            if (channel.empty()) {
                if (opts.direction == "horizontal" || opts.direction == "vertical") channel = opts.direction;
                else channel = "total";
            }
            return flow::computeRudyFromFacts(f, ropts).toHeatMap(channel);
        }
        case MapMode::ChannelCongestion: return computeChannelCongestion(f, opts.layer, opts.direction, opts.tileUm);
        case MapMode::BlockPinDensity: return computeBlockPinDensity(f, opts.tileUm, opts.blockIncludePorts);
        case MapMode::EffectiveSite: return computeEffectiveSiteDensity(f, opts.voltageAreas, opts.tileUm);
        case MapMode::Drop: return computeVoltageDropMap(f.die, opts.dropNodes, opts.tileUm);
    }
    throw std::invalid_argument("unknown map mode");
}

// ---- Exact bin-to-object overlap index

std::vector<MapBinObjects> computeBinObjects(const std::vector<MapObject>& objects, const std::vector<double>& xs, const std::vector<double>& ys) {
    if (xs.size() < 2 || ys.size() < 2) return {};
    const int nx = static_cast<int>(xs.size()) - 1;
    const int ny = static_cast<int>(ys.size()) - 1;
    std::vector<MapBinObjects> bins(static_cast<size_t>(nx) * static_cast<size_t>(ny));
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            auto& b = bins[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)];
            b.i = i;
            b.j = j;
        }
    }
    for (const MapObject& obj : objects) {
        double x0 = obj.box.x0, x1 = obj.box.x1, y0 = obj.box.y0, y1 = obj.box.y1;
        if (!std::isfinite(x0) || !std::isfinite(x1) || !std::isfinite(y0) || !std::isfinite(y1)) continue;
        if (x0 > x1) std::swap(x0, x1);
        if (y0 > y1) std::swap(y0, y1);
        const int i0 = static_cast<int>(locateEdgeIndex(xs, x0));
        const int i1 = static_cast<int>(locateEdgeIndex(xs, x1));
        const int j0 = static_cast<int>(locateEdgeIndex(ys, y0));
        const int j1 = static_cast<int>(locateEdgeIndex(ys, y1));
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const flow::Box tile{xs[static_cast<size_t>(i)], ys[static_cast<size_t>(j)],
                                     xs[static_cast<size_t>(i) + 1], ys[static_cast<size_t>(j) + 1]};
                if (tileIntersectsObject(tile, i, j, nx, ny, obj.box)) {
                    auto& bin = bins[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)];
                    bin.objects.push_back(obj);
                    ++bin.count;
                }
            }
        }
    }
    return bins;
}

std::vector<MapBinObjects> computeBinObjects(const flow::Facts& f, const std::vector<double>& xs, const std::vector<double>& ys, MapMode mode, const MapComputeOptions& opts) {
    std::vector<MapObject> objects;
    switch (mode) {
        case MapMode::Density:
        case MapMode::Power:
        case MapMode::EffectiveSite:
            for (int k = 0; k < static_cast<int>(f.instances.size()); ++k) {
                const auto& inst = f.instances[static_cast<size_t>(k)];
                if (mode == MapMode::Power) {
                    if (inst.power < 0.0) continue;
                } else {
                    if (inst.signalPins <= 0) continue;
                    if (mode == MapMode::EffectiveSite && inst.is("macro")) continue;
                }
                objects.push_back(makeInstObject(f, k));
            }
            break;
        case MapMode::Pins:
            for (int k = 0; k < static_cast<int>(f.pins.size()); ++k) {
                if (f.pins[static_cast<size_t>(k)].inst < 0) continue;
                objects.push_back(makePinObject(f, k));
            }
            break;
        case MapMode::BlockPinDensity:
            for (int k = 0; k < static_cast<int>(f.pins.size()); ++k) {
                const auto& p = f.pins[static_cast<size_t>(k)];
                const bool isPort = p.inst < 0;
                const bool isMacroPin = !isPort && p.inst < static_cast<int>(f.instances.size()) &&
                                        f.instances[static_cast<size_t>(p.inst)].is("macro");
                if ((opts.blockIncludePorts && isPort) || isMacroPin) objects.push_back(makePinObject(f, k));
            }
            break;
        case MapMode::Wires: {
            std::vector<bool> chosen;
            const bool filterLayers = !opts.layer.empty() || !opts.direction.empty();
            std::map<std::string, size_t> layerIdx;
            if (filterLayers) {
                selectLayers(f, opts.layer, opts.direction, &chosen);
                for (size_t l = 0; l < f.layers.size(); ++l) layerIdx[f.layers[l].name] = l;
            }
            for (int k = 0; k < static_cast<int>(f.wires.size()); ++k) {
                if (filterLayers) {
                    const auto at = layerIdx.find(f.wires[static_cast<size_t>(k)].layer);
                    if (at == layerIdx.end() || !chosen[at->second]) continue;
                }
                objects.push_back(makeWireObject(f, k));
            }
            break;
        }
        case MapMode::Congestion:
        case MapMode::ChannelCongestion:
        case MapMode::Rudy:
        case MapMode::Drop:
            for (int k = 0; k < static_cast<int>(f.instances.size()); ++k) {
                const auto& inst = f.instances[static_cast<size_t>(k)];
                if (inst.signalPins > 0 || inst.is("macro")) objects.push_back(makeInstObject(f, k));
            }
            break;
    }
    return computeBinObjects(objects, xs, ys);
}

// ---- MapOverlayModel

MapOverlayModel::MapOverlayModel(QObject* parent) : QObject(parent) {}

bool MapOverlayModel::setConfig(const MapOverlayConfig& config, QString* error) {
    if (!config.validate(error)) return false;
    config_ = config;
    emit changed();
    return true;
}

bool MapOverlayModel::setConfigJson(const QJsonObject& obj, QString* error) {
    MapOverlayConfig parsed;
    if (!MapOverlayConfig::fromJson(obj, &parsed, error)) return false;
    config_ = parsed;
    emit changed();
    return true;
}

void MapOverlayModel::setViewKey(const QString& viewKey) {
    if (viewKey.trimmed().isEmpty()) return;
    viewKey_ = viewKey;
}

void MapOverlayModel::setTitle(const QString& title) {
    if (title_ == title) return;
    title_ = title;
    emit changed();
}

QString MapOverlayModel::title() const {
    return title_.isEmpty() ? mapModeTitle(config_.mode) : title_;
}

void MapOverlayModel::setSelectionBus(SelectionBus* bus) { selectionBus_ = bus; }

bool MapOverlayModel::setHeatMap(MapMode mode, const flow::HeatMap& map, std::vector<MapBinObjects> binObjects, QString* error) {
    setErr(error, {});
    if (map.xs.size() < 2 || map.ys.size() < 2) {
        setErr(error, "Map grid must have at least 2 edges along both X and Y axes.");
        return false;
    }
    for (size_t i = 0; i < map.xs.size(); ++i) {
        if (!std::isfinite(map.xs[i]) || (i > 0 && !(map.xs[i] > map.xs[i - 1]))) {
            setErr(error, "Map X tile edges must be finite and strictly increasing.");
            return false;
        }
    }
    for (size_t j = 0; j < map.ys.size(); ++j) {
        if (!std::isfinite(map.ys[j]) || (j > 0 && !(map.ys[j] > map.ys[j - 1]))) {
            setErr(error, "Map Y tile edges must be finite and strictly increasing.");
            return false;
        }
    }
    const size_t expected = (map.xs.size() - 1) * (map.ys.size() - 1);
    if (map.values.size() != expected) {
        setErr(error, QString("Map value count (%1) does not match grid tile count (%2).").arg(map.values.size()).arg(expected));
        return false;
    }
    for (double v : map.values) {
        if (!std::isfinite(v)) {
            setErr(error, "Map contains a non-finite value (NaN or infinity).");
            return false;
        }
    }
    if (!binObjects.empty() && binObjects.size() != expected) {
        setErr(error, QString("Bin-object index size (%1) does not match grid tile count (%2).").arg(binObjects.size()).arg(expected));
        return false;
    }

    const auto [loIt, hiIt] = std::minmax_element(map.values.begin(), map.values.end());
    config_.mode = mode;
    xs_ = map.xs;
    ys_ = map.ys;
    values_ = map.values;
    unit_ = QString::fromStdString(map.unit);
    nx_ = static_cast<int>(xs_.size()) - 1;
    ny_ = static_cast<int>(ys_.size()) - 1;
    dataMin_ = *loIt;
    dataMax_ = *hiIt;
    if (binObjects.empty()) {
        binObjects_.resize(expected);
        for (int j = 0; j < ny_; ++j) {
            for (int i = 0; i < nx_; ++i) {
                auto& b = binObjects_[static_cast<size_t>(j) * static_cast<size_t>(nx_) + static_cast<size_t>(i)];
                b.i = i;
                b.j = j;
                b.count = 0;
            }
        }
    } else {
        binObjects_ = std::move(binObjects);
    }
    emit changed();
    return true;
}

bool MapOverlayModel::populateFromFacts(const flow::Facts& f, MapMode mode, const MapComputeOptions& opts, QString* error) {
    setErr(error, {});
    try {
        flow::HeatMap map = computeMap(f, mode, opts);
        std::vector<MapBinObjects> bins = computeBinObjects(f, map.xs, map.ys, mode, opts);
        return setHeatMap(mode, map, std::move(bins), error);
    } catch (const std::exception& e) {
        setErr(error, QString::fromUtf8(e.what()));
        return false;
    }
}

void MapOverlayModel::clear() {
    if (isEmpty()) return;
    xs_.clear();
    ys_.clear();
    values_.clear();
    binObjects_.clear();
    unit_.clear();
    nx_ = 0;
    ny_ = 0;
    dataMin_ = 0.0;
    dataMax_ = 0.0;
    emit changed();
}

double MapOverlayModel::effectiveMin() const {
    const double lo = config_.autoMin ? dataMin_ : config_.minValue;
    if (!config_.autoMax && !(config_.maxValue > lo)) return config_.maxValue - 1.0;
    return lo;
}

double MapOverlayModel::effectiveMax() const {
    const double lo = effectiveMin();
    double hi = config_.autoMax ? dataMax_ : config_.maxValue;
    if (!(hi > lo)) hi = lo + (lo == 0.0 ? 1.0 : std::fabs(lo) * 0.1);
    return hi;
}

std::vector<double> MapOverlayModel::binEdges() const {
    const double lo = effectiveMin();
    const double hi = effectiveMax();
    if (!config_.discrete) return {lo, hi};
    const int n = std::clamp(config_.binCount, kMapMinBinCount, kMapMaxBinCount);
    std::vector<double> edges;
    edges.reserve(static_cast<size_t>(n) + 1);
    for (int k = 0; k <= n; ++k) edges.push_back(lo + (hi - lo) * (static_cast<double>(k) / static_cast<double>(n)));
    return edges;
}

QRectF MapOverlayModel::tileRectUm(int i, int j) const {
    if (!validTile(i, j)) return {};
    const double x0 = xs_[static_cast<size_t>(i)], x1 = xs_[static_cast<size_t>(i) + 1];
    const double y0 = ys_[static_cast<size_t>(j)], y1 = ys_[static_cast<size_t>(j) + 1];
    return QRectF(x0, y0, x1 - x0, y1 - y0);
}

double MapOverlayModel::valueAt(int i, int j) const {
    if (!validTile(i, j)) return 0.0;
    return values_[static_cast<size_t>(j) * static_cast<size_t>(nx_) + static_cast<size_t>(i)];
}

double MapOverlayModel::normalizedValue(double value) const {
    const double lo = effectiveMin();
    const double hi = effectiveMax();
    return std::clamp((value - lo) / (hi - lo), 0.0, 1.0);
}

int MapOverlayModel::binIndexOf(double value) const {
    if (!config_.discrete) return 0;
    const int n = std::clamp(config_.binCount, kMapMinBinCount, kMapMaxBinCount);
    const double t = normalizedValue(value);
    return std::clamp(static_cast<int>(std::floor(t * n)), 0, n - 1);
}

ThresholdLevel MapOverlayModel::thresholdLevelOf(double value) const {
    if (config_.hasAlertThreshold && value >= config_.alertThreshold) return ThresholdLevel::Alert;
    if (config_.hasWarningThreshold && value >= config_.warningThreshold) return ThresholdLevel::Warning;
    return ThresholdLevel::None;
}

ThresholdLevel MapOverlayModel::thresholdLevelAt(int i, int j) const {
    if (!validTile(i, j)) return ThresholdLevel::None;
    return thresholdLevelOf(valueAt(i, j));
}

QColor MapOverlayModel::colorForValue(double value) const {
    const double t = normalizedValue(value);
    if (!config_.discrete) return MapOverlayPainter::rampColor(t);
    const int n = std::clamp(config_.binCount, kMapMinBinCount, kMapMaxBinCount);
    const int b = binIndexOf(value);
    return MapOverlayPainter::rampColor(n > 1 ? static_cast<double>(b) / static_cast<double>(n - 1) : 0.0);
}

int MapOverlayModel::countOverWarning() const {
    if (!config_.hasWarningThreshold) return 0;
    int c = 0;
    for (double v : values_) {
        if (v >= config_.warningThreshold) ++c;
    }
    return c;
}

int MapOverlayModel::countOverAlert() const {
    if (!config_.hasAlertThreshold) return 0;
    int c = 0;
    for (double v : values_) {
        if (v >= config_.alertThreshold) ++c;
    }
    return c;
}

const MapBinObjects* MapOverlayModel::binObjectsAt(int i, int j) const {
    if (!validTile(i, j)) return nullptr;
    const size_t idx = static_cast<size_t>(j) * static_cast<size_t>(nx_) + static_cast<size_t>(i);
    if (idx >= binObjects_.size()) return nullptr;
    return &binObjects_[idx];
}

int MapOverlayModel::objectCountAt(int i, int j) const {
    const MapBinObjects* b = binObjectsAt(i, j);
    return b ? b->count : 0;
}

bool MapOverlayModel::binAtPoint(double xUm, double yUm, int* outI, int* outJ) const {
    if (isEmpty() || !std::isfinite(xUm) || !std::isfinite(yUm)) return false;
    if (xUm < xs_.front() || xUm > xs_.back() || yUm < ys_.front() || yUm > ys_.back()) return false;
    const int i = static_cast<int>(locateEdgeIndex(xs_, xUm));
    const int j = static_cast<int>(locateEdgeIndex(ys_, yUm));
    if (outI) *outI = i;
    if (outJ) *outJ = j;
    return true;
}

QString MapOverlayModel::tileTooltip(int i, int j) const {
    if (!validTile(i, j)) return {};
    const QRectF r = tileRectUm(i, j);
    const double v = valueAt(i, j);
    const QString u = unit_.isEmpty() ? QString() : (" " + unit_);
    QStringList lines;
    lines << QString("%1 — tile (%2, %3)").arg(title()).arg(i).arg(j);
    lines << QString("Bounds: [%1, %2] x [%3, %4] um").arg(fmtCompact(r.left()), fmtCompact(r.right()), fmtCompact(r.top()), fmtCompact(r.bottom()));
    lines << QString("Value: %1%2").arg(fmtCompact(v), u);
    if (config_.discrete) {
        const std::vector<double> edges = binEdges();
        const int b = binIndexOf(v);
        if (b + 1 < static_cast<int>(edges.size())) {
            lines << QString("Bin %1 of %2: [%3, %4]%5")
                         .arg(b + 1)
                         .arg(config_.binCount)
                         .arg(fmtCompact(edges[static_cast<size_t>(b)]), fmtCompact(edges[static_cast<size_t>(b) + 1]), u);
        }
    }
    const ThresholdLevel level = thresholdLevelOf(v);
    if (level == ThresholdLevel::Alert) {
        lines << QString("Alert: at or above threshold %1%2").arg(fmtCompact(config_.alertThreshold), u);
    } else if (level == ThresholdLevel::Warning) {
        lines << QString("Warning: at or above threshold %1%2").arg(fmtCompact(config_.warningThreshold), u);
    }
    const MapBinObjects* b = binObjectsAt(i, j);
    const int count = b ? b->count : 0;
    lines << QString("Objects: %1").arg(count);
    if (b && !b->objects.empty()) {
        QStringList sample;
        const int limit = std::min(5, static_cast<int>(b->objects.size()));
        for (int k = 0; k < limit; ++k) sample << b->objects[static_cast<size_t>(k)].label;
        if (static_cast<int>(b->objects.size()) > limit) sample << QString("+%1 more").arg(b->objects.size() - static_cast<size_t>(limit));
        lines << "Contains: " + sample.join(", ");
    }
    return lines.join('\n');
}

QList<WorkItem> MapOverlayModel::workItemsAt(int i, int j) const {
    QList<WorkItem> out;
    const MapBinObjects* b = binObjectsAt(i, j);
    if (!b) return out;
    const double val = valueAt(i, j);
    const QString modeStr = mapModeName(config_.mode);
    for (const MapObject& obj : b->objects) {
        QJsonObject meta = obj.meta;
        meta.insert("map_mode", modeStr);
        meta.insert("bin_i", i);
        meta.insert("bin_j", j);
        meta.insert("tile_value", val);
        out.append(WorkItem{viewKey_, obj.kind, obj.id, obj.label.isEmpty() ? obj.id : obj.label, meta});
    }
    return out;
}

bool MapOverlayModel::clickBin(int i, int j, bool extend) {
    if (!validTile(i, j)) return false;
    const QList<WorkItem> items = workItemsAt(i, j);
    if (selectionBus_) {
        if (extend) {
            if (!items.isEmpty()) selectionBus_->addMany(items);
        } else {
            QList<WorkItem> next;
            for (const WorkItem& existing : selectionBus_->items()) {
                if (existing.viewKey != viewKey_) next.append(existing);
            }
            for (const WorkItem& item : items) next.append(item);
            selectionBus_->replaceAll(next);
        }
        selectionBus_->requestReselect(viewKey_, items);
    }
    emit binClicked(i, j, items);
    return true;
}

bool MapOverlayModel::clickAt(double xUm, double yUm, bool extend) {
    int i = 0, j = 0;
    if (!binAtPoint(xUm, yUm, &i, &j)) return false;
    return clickBin(i, j, extend);
}

// ---- MapOverlayPainter

QColor MapOverlayPainter::rampColor(double t) {
    static const QColor kStops[] = {
        QColor(68, 1, 84),     // 0.00 deep indigo
        QColor(59, 82, 139),   // 0.25 slate blue
        QColor(33, 145, 140),  // 0.50 teal
        QColor(94, 201, 98),   // 0.75 green
        QColor(253, 231, 37),  // 1.00 yellow
    };
    const double u = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, 1.0) * 4.0;
    const int k = std::min(3, static_cast<int>(std::floor(u)));
    const double f = u - static_cast<double>(k);
    const QColor& a = kStops[k];
    const QColor& b = kStops[k + 1];
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * f,
        a.greenF() + (b.greenF() - a.greenF()) * f,
        a.blueF() + (b.blueF() - a.blueF()) * f);
}

QColor MapOverlayPainter::contrastInk(const QColor& fill) {
    const double lum = 0.2126 * fill.redF() + 0.7152 * fill.greenF() + 0.0722 * fill.blueF();
    return lum > 0.55 ? QColor(20, 24, 30) : QColor(244, 246, 248);
}

void MapOverlayPainter::paintDimOverlay(QPainter& p, const QRectF& viewport, double dimOpacity) {
    const double alpha = std::clamp(std::isfinite(dimOpacity) ? dimOpacity : 0.0, 0.0, kMapMaxDimOpacity);
    if (alpha <= 0.0) return;
    QColor scrim = Theme::current().window;
    scrim.setAlphaF(alpha);
    p.fillRect(viewport, scrim);
}

void MapOverlayPainter::paintTiles(QPainter& p, const MapOverlayModel& model, const QRectF& viewport,
                                   const std::function<QPointF(QPointF)>& worldUmToScreen, bool includeDimOverlay) {
    if (model.isEmpty() || !worldUmToScreen) return;
    const Theme& theme = Theme::current();
    const MapOverlayConfig& cfg = model.config();

    p.save();
    if (includeDimOverlay) paintDimOverlay(p, viewport, cfg.dimOpacity);

    QFont countFont = p.font();
    countFont.setPixelSize(10);
    countFont.setBold(true);
    p.setFont(countFont);

    const int nx = model.nx();
    const int ny = model.ny();
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const QRectF world = model.tileRectUm(i, j);
            const QRectF box = QRectF(worldUmToScreen(world.topLeft()), worldUmToScreen(world.bottomRight())).normalized();
            if (!box.intersects(viewport)) continue;

            const double val = model.valueAt(i, j);
            const ThresholdLevel level = model.thresholdLevelOf(val);
            const bool skipZero = (!cfg.showZeroTiles && val == 0.0 && level == ThresholdLevel::None);
            if (skipZero) continue;

            QColor fill = model.colorForValue(val);
            fill.setAlphaF(0.68);
            p.fillRect(box, fill);

            if (level == ThresholdLevel::Warning || level == ThresholdLevel::Alert) {
                const QColor accent = (level == ThresholdLevel::Alert) ? theme.fail : theme.warn;
                QColor hatchColor = accent;
                hatchColor.setAlphaF(0.55);
                p.save();
                p.setPen(Qt::NoPen);
                p.setBrush(QBrush(hatchColor, level == ThresholdLevel::Alert ? Qt::DiagCrossPattern : Qt::BDiagPattern));
                p.drawRect(box);
                p.restore();

                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(accent, level == ThresholdLevel::Alert ? 2.2 : 1.5));
                p.drawRect(box.adjusted(0.75, 0.75, -0.75, -0.75));
            } else {
                p.setBrush(Qt::NoBrush);
                QColor grid = theme.line;
                grid.setAlphaF(0.35);
                p.setPen(QPen(grid, 0.5));
                p.drawRect(box);
            }

            if (cfg.showCounts && box.width() >= kMinLabelTileWidthPx && box.height() >= kMinLabelTileHeightPx) {
                const int cnt = model.objectCountAt(i, j);
                if (cnt > 0 || cfg.showZeroTiles) {
                    p.setPen(contrastInk(fill));
                    p.drawText(box, Qt::AlignCenter, QString::number(cnt));
                }
            }
        }
    }
    p.restore();
}

void MapOverlayPainter::paintLegend(QPainter& p, const MapOverlayModel& model, const QRectF& rect) {
    if (rect.width() < 60.0 || rect.height() < 40.0) return;
    const Theme& theme = Theme::current();
    const MapOverlayConfig& cfg = model.config();

    p.save();
    p.setBrush(theme.panel);
    p.setPen(QPen(theme.line, 1.0));
    p.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);

    const double pad = 10.0;
    const double innerW = rect.width() - 2.0 * pad;
    const double x = rect.left() + pad;
    double y = rect.top() + 7.0;

    QFont titleFont = p.font();
    titleFont.setPixelSize(11);
    titleFont.setBold(true);
    p.setFont(titleFont);
    p.setPen(theme.ink);
    const QString header = model.unit().isEmpty() ? model.title() : QString("%1 (%2)").arg(model.title(), model.unit());
    p.drawText(QRectF(x, y, innerW, 15.0), Qt::AlignLeft | Qt::AlignVCenter,
               p.fontMetrics().elidedText(header, Qt::ElideRight, static_cast<int>(innerW)));
    y += 17.0;
    const bool hasMarkers = cfg.hasWarningThreshold || cfg.hasAlertThreshold;
    if (hasMarkers) y += 13.0;  // keep threshold marker labels clear of the header line

    const double barH = 14.0;
    const QRectF bar(x, y, innerW, barH);
    const double lo = model.effectiveMin();
    const double hi = model.effectiveMax();

    if (cfg.discrete) {
        const int n = std::clamp(cfg.binCount, kMapMinBinCount, kMapMaxBinCount);
        const double segW = bar.width() / static_cast<double>(n);
        for (int k = 0; k < n; ++k) {
            const double q = (n > 1) ? static_cast<double>(k) / static_cast<double>(n - 1) : 0.0;
            const QRectF seg(bar.left() + k * segW, bar.top(), segW, bar.height());
            p.fillRect(seg, rampColor(q));
            if (k > 0) {
                p.setPen(QPen(theme.window, 1.0));
                p.drawLine(seg.topLeft(), seg.bottomLeft());
            }
        }
    } else {
        QLinearGradient grad(bar.left(), bar.top(), bar.right(), bar.top());
        for (int k = 0; k <= 4; ++k) grad.setColorAt(static_cast<double>(k) / 4.0, rampColor(static_cast<double>(k) / 4.0));
        p.fillRect(bar, grad);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(theme.line, 1.0));
    p.drawRect(bar);

    const auto drawMarker = [&](double thr, const QColor& col, const QString& tag) {
        const double rawT = (hi > lo) ? (thr - lo) / (hi - lo) : 0.0;
        const double clampedT = std::clamp(rawT, 0.0, 1.0);
        const double mx = bar.left() + clampedT * bar.width();
        p.setPen(QPen(col, 2.0));
        p.drawLine(QPointF(mx, bar.top() - 3.0), QPointF(mx, bar.bottom() + 3.0));
        QFont mf = p.font();
        mf.setPixelSize(9);
        mf.setBold(true);
        p.setFont(mf);
        const QString prefix = rawT < 0.0 ? "<" : (rawT > 1.0 ? ">" : "");
        const QString label = QString("%1%2 %3").arg(prefix, tag, fmtCompact(thr));
        const double tw = p.fontMetrics().horizontalAdvance(label) + 4.0;
        const double lx = std::clamp(mx - tw * 0.5, x, x + innerW - tw);
        p.setPen(col);
        p.drawText(QRectF(lx, bar.top() - 13.0, tw, 11.0), Qt::AlignCenter, label);
    };
    if (cfg.hasWarningThreshold) drawMarker(cfg.warningThreshold, theme.warn, "W");
    if (cfg.hasAlertThreshold) drawMarker(cfg.alertThreshold, theme.fail, "A");

    y = bar.bottom() + 3.0;
    QFont tickFont = p.font();
    tickFont.setPixelSize(10);
    tickFont.setBold(false);
    p.setFont(tickFont);
    p.setPen(theme.ink);

    if (cfg.discrete) {
        const std::vector<double> edges = model.binEdges();
        const int maxTicks = std::max(2, static_cast<int>(innerW / 38.0));
        const int step = std::max(1, static_cast<int>(std::ceil(static_cast<double>(edges.size() - 1) / maxTicks)));
        for (size_t k = 0; k < edges.size(); ++k) {
            if (k != 0 && k + 1 != edges.size() && (static_cast<int>(k) % step != 0)) continue;
            const double tx = bar.left() + (static_cast<double>(k) / static_cast<double>(edges.size() - 1)) * bar.width();
            const QString txt = fmtCompact(edges[k]);
            const double tw = p.fontMetrics().horizontalAdvance(txt) + 2.0;
            const double lx = (k == 0) ? tx : (k + 1 == edges.size() ? tx - tw : std::clamp(tx - tw * 0.5, x, x + innerW - tw));
            p.drawText(QRectF(lx, y, tw, 13.0), Qt::AlignCenter, txt);
        }
    } else {
        p.drawText(QRectF(x, y, innerW * 0.35, 13.0), Qt::AlignLeft | Qt::AlignVCenter, fmtCompact(lo));
        p.drawText(QRectF(x + innerW * 0.325, y, innerW * 0.35, 13.0), Qt::AlignCenter, fmtCompact(0.5 * (lo + hi)));
        p.drawText(QRectF(x + innerW * 0.65, y, innerW * 0.35, 13.0), Qt::AlignRight | Qt::AlignVCenter, fmtCompact(hi));
    }

    y += 16.0;
    if (y + 13.0 <= rect.bottom() - 2.0) {
        p.setPen(theme.muted);
        QStringList meta;
        if (model.isEmpty()) {
            meta << "No map loaded";
        } else {
            meta << QString("%1 x %2 tiles").arg(model.nx()).arg(model.ny());
            meta << QString("min %1 / max %2").arg(fmtCompact(model.dataMin()), fmtCompact(model.dataMax()));
            if (cfg.hasWarningThreshold) meta << QString("warn %1").arg(model.countOverWarning());
            if (cfg.hasAlertThreshold) meta << QString("alert %1").arg(model.countOverAlert());
        }
        p.drawText(QRectF(x, y, innerW, 13.0), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(meta.join("  ·  "), Qt::ElideRight, static_cast<int>(innerW)));
    }
    p.restore();
}

// ---- MapLegendWidget

MapLegendWidget::MapLegendWidget(MapOverlayModel* model, QWidget* parent) : QWidget(parent) {
    setObjectName("mapLegend");
    setAccessibleName("Map legend");
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setModel(model);
}

void MapLegendWidget::setModel(MapOverlayModel* model) {
    if (model_ == model) return;
    if (model_) disconnect(model_, &MapOverlayModel::changed, this, nullptr);
    model_ = model;
    if (model_) connect(model_, &MapOverlayModel::changed, this, qOverload<>(&QWidget::update));
    update();
}

void MapLegendWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (model_) {
        MapOverlayPainter::paintLegend(p, *model_, legendRect());
    } else {
        const Theme& theme = Theme::current();
        p.fillRect(rect(), theme.panel);
        p.setPen(theme.muted);
        p.drawText(rect(), Qt::AlignCenter, "No map model attached");
    }
}

}  // namespace app
