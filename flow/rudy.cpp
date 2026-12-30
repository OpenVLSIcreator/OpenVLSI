#include "flow/rudy.h"

#include "flow/def_parser.h"

#include <QJsonArray>
#include <QString>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace flow {

namespace {

constexpr int kMaxTilesPerSide = 2000;

bool finite(double v) { return std::isfinite(v); }

std::string densityUnit(double wireWidth) {
    return wireWidth == 1.0 ? "um/um2" : "w*um/um2";
}

// Clamps a 1D interval of length effSpan around center inside [lo, hi] (when effSpan <= hi - lo).
void fitSpan(double lo, double hi, double center, double effSpan, double& out0, double& out1) {
    const double full = hi - lo;
    if (effSpan >= full) {
        out0 = lo;
        out1 = hi;
        return;
    }
    out0 = center - 0.5 * effSpan;
    out1 = center + 0.5 * effSpan;
    if (out0 < lo) {
        out0 = lo;
        out1 = lo + effSpan;
    } else if (out1 > hi) {
        out1 = hi;
        out0 = hi - effSpan;
    }
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string stripComment(const std::string& line) {
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])))) {
            return line.substr(0, i);
        }
    }
    return line;
}

std::vector<std::string> splitTokens(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) out.push_back(tok);
    return out;
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool parseLong(const std::string& s, long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (*end != '\0') return false;
    out = v;
    return true;
}

bool parseDouble(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (*end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

}  // namespace

HeatMap RudyResult::toHeatMap(const std::string& channel) const {
    HeatMap m;
    m.xs = xs;
    m.ys = ys;
    if (channel == "total") {
        m.unit = densityUnit(wireWidth);
        m.values = total;
    } else if (channel == "horizontal") {
        m.unit = densityUnit(wireWidth);
        m.values = horizontal;
    } else if (channel == "vertical") {
        m.unit = densityUnit(wireWidth);
        m.values = vertical;
    } else if (channel == "overflow") {
        if (overflow.empty()) {
            throw std::invalid_argument("RUDY overflow needs positive hCapPerTile or vCapPerTile");
        }
        m.unit = densityUnit(wireWidth);
        m.values = overflow;
    } else if (channel == "utilization") {
        if (!(hCapPerTile > 0.0 || vCapPerTile > 0.0)) {
            throw std::invalid_argument("RUDY utilization needs positive hCapPerTile or vCapPerTile");
        }
        m.unit = "% of tracks used";
        m.values.resize(total.size(), 0.0);
        if (hCapPerTile > 0.0 && vCapPerTile > 0.0) {
            const double invCap = 100.0 / (hCapPerTile + vCapPerTile);
            for (size_t k = 0; k < total.size(); ++k) m.values[k] = total[k] * invCap;
        } else if (hCapPerTile > 0.0) {
            const double invCap = 100.0 / hCapPerTile;
            for (size_t k = 0; k < horizontal.size(); ++k) m.values[k] = horizontal[k] * invCap;
        } else {
            const double invCap = 100.0 / vCapPerTile;
            for (size_t k = 0; k < vertical.size(); ++k) m.values[k] = vertical[k] * invCap;
        }
    } else {
        throw std::invalid_argument(
            "a RUDY heat map channel is total, horizontal, vertical, overflow or utilization, not '" + channel + "'");
    }
    return m;
}

QJsonObject RudyResult::toJson(const std::string& run, const std::string& stage,
                               const std::vector<std::string>& layers) const {
    const auto toArray = [](const std::vector<double>& v) {
        QJsonArray a;
        for (double x : v) a.append(x);
        return a;
    };
    QJsonArray layerArr;
    for (const std::string& l : layers) layerArr.append(QString::fromStdString(l));
    double lo = 0.0, hi = 0.0;
    if (!total.empty()) {
        const auto [mn, mx] = std::minmax_element(total.begin(), total.end());
        lo = *mn;
        hi = *mx;
    }
    QJsonObject o{
        {"kind", "rudy"},
        {"unit", QString::fromStdString(densityUnit(wireWidth))},
        {"x_um", toArray(xs)},
        {"y_um", toArray(ys)},
        {"values", toArray(total)},
        {"min", lo},
        {"max", hi},
        {"layers", layerArr},
        {"nx", nx},
        {"ny", ny},
        {"dx_um", dx},
        {"dy_um", dy},
        {"horizontal", toArray(horizontal)},
        {"vertical", toArray(vertical)},
        {"h_cap", hCapPerTile},
        {"v_cap", vCapPerTile},
        {"wire_width_um", wireWidth},
        {"min_span_um", minSpan},
        {"peak", peak},
        {"mean", mean},
        {"net_count", static_cast<qint64>(netCount)},
        {"skipped_nets", static_cast<qint64>(skippedNets)},
        {"total_hpwl_um", totalHpwl},
    };
    if (!run.empty()) o.insert("run", QString::fromStdString(run));
    if (!stage.empty()) o.insert("stage", QString::fromStdString(stage));
    if (!overflow.empty()) o.insert("overflow", toArray(overflow));
    return o;
}

RudyResult computeRudy(double dieW, double dieH, const std::vector<RudyNet>& nets, const RudyOptions& opts) {
    return computeRudy(Box{0.0, 0.0, dieW, dieH}, nets, opts);
}

RudyResult computeRudy(const Box& die, const std::vector<RudyNet>& nets, const RudyOptions& opts) {
    if (!finite(die.x0) || !finite(die.y0) || !finite(die.x1) || !finite(die.y1)) {
        throw std::invalid_argument("RUDY die bounds must be finite numbers");
    }
    const double dieW = die.x1 - die.x0;
    const double dieH = die.y1 - die.y0;
    if (!(dieW > 0.0 && dieH > 0.0)) {
        throw std::invalid_argument("RUDY die width and height must both be positive");
    }
    if (opts.nx <= 0 || opts.ny <= 0) {
        throw std::invalid_argument("RUDY tile counts nx and ny must both be positive");
    }
    if (opts.nx > kMaxTilesPerSide || opts.ny > kMaxTilesPerSide) {
        throw std::invalid_argument("RUDY tile counts cannot exceed " + std::to_string(kMaxTilesPerSide) + " per side");
    }
    if (!finite(opts.wireWidth) || !(opts.wireWidth > 0.0)) {
        throw std::invalid_argument("RUDY wireWidth must be a finite positive number");
    }
    if (!finite(opts.minSpan) || opts.minSpan < 0.0) {
        throw std::invalid_argument("RUDY minSpan must be finite and non-negative");
    }
    if (!finite(opts.hCapPerTile) || opts.hCapPerTile < 0.0 || !finite(opts.vCapPerTile) || opts.vCapPerTile < 0.0) {
        throw std::invalid_argument("RUDY track capacities hCapPerTile and vCapPerTile must be finite and non-negative");
    }

    RudyResult r;
    r.nx = opts.nx;
    r.ny = opts.ny;
    r.dx = dieW / static_cast<double>(opts.nx);
    r.dy = dieH / static_cast<double>(opts.ny);
    if (!(r.dx > 0.0 && r.dy > 0.0) || !finite(r.dx) || !finite(r.dy)) {
        throw std::invalid_argument("RUDY tile dimensions must be finite and positive");
    }
    r.wireWidth = opts.wireWidth;
    r.minSpan = opts.minSpan > 0.0 ? opts.minSpan : std::min(r.dx, r.dy);
    r.hCapPerTile = opts.hCapPerTile;
    r.vCapPerTile = opts.vCapPerTile;

    r.xs.resize(static_cast<size_t>(r.nx) + 1);
    r.ys.resize(static_cast<size_t>(r.ny) + 1);
    for (int i = 0; i < r.nx; ++i) r.xs[static_cast<size_t>(i)] = die.x0 + i * r.dx;
    r.xs[static_cast<size_t>(r.nx)] = die.x1;
    for (int j = 0; j < r.ny; ++j) r.ys[static_cast<size_t>(j)] = die.y0 + j * r.dy;
    r.ys[static_cast<size_t>(r.ny)] = die.y1;

    const size_t nTiles = static_cast<size_t>(r.nx) * static_cast<size_t>(r.ny);
    r.horizontal.assign(nTiles, 0.0);
    r.vertical.assign(nTiles, 0.0);
    r.total.assign(nTiles, 0.0);

    const double invDx = 1.0 / r.dx;
    const double invDy = 1.0 / r.dy;
    const double minEffW = std::min(r.minSpan, dieW);
    const double minEffH = std::min(r.minSpan, dieH);
    const int lastI = r.nx - 1;
    const int lastJ = r.ny - 1;

    for (const RudyNet& net : nets) {
        if (opts.skipPowerGround && net.powerOrGround) {
            ++r.skippedNets;
            continue;
        }
        for (const RudyPin& p : net.pins) {
            if (!finite(p.x) || !finite(p.y)) {
                throw std::invalid_argument("RUDY net '" + net.name + "' has a non-finite pin coordinate");
            }
        }
        if (net.pins.size() < 2) {
            ++r.skippedNets;
            continue;
        }

        double x0 = net.pins[0].x, x1 = x0;
        double y0 = net.pins[0].y, y1 = y0;
        for (size_t p = 1; p < net.pins.size(); ++p) {
            const double px = net.pins[p].x;
            const double py = net.pins[p].y;
            if (px < x0) x0 = px;
            if (px > x1) x1 = px;
            if (py < y0) y0 = py;
            if (py > y1) y1 = py;
        }
        const double w = x1 - x0;
        const double h = y1 - y0;
        if (w == 0.0 && h == 0.0) {
            ++r.skippedNets;
            continue;
        }

        // Expand degenerate/skinny spans to minSpan (clamped inside die so boundary 1D nets conserve demand).
        double bx0 = x0, bx1 = x1;
        double by0 = y0, by1 = y1;
        if (w < minEffW) fitSpan(die.x0, die.x1, 0.5 * (x0 + x1), minEffW, bx0, bx1);
        if (h < minEffH) fitSpan(die.y0, die.y1, 0.5 * (y0 + y1), minEffH, by0, by1);
        const double effW = bx1 - bx0;
        const double effH = by1 - by0;
        if (!(effW > 0.0 && effH > 0.0)) {
            ++r.skippedNets;
            continue;
        }

        // Unified exact-conservation RUDY densities:
        // for 2D nets (w >= minSpan, h >= minSpan), dh = wireWidth / h and dv = wireWidth / w.
        const double invEffArea = 1.0 / (effW * effH);
        const double dh = r.wireWidth * w * invEffArea;
        const double dv = r.wireWidth * h * invEffArea;

        // Clip integration region to die bounds and iterate only intersected tiles.
        const double cx0 = std::max(bx0, die.x0);
        const double cx1 = std::min(bx1, die.x1);
        const double cy0 = std::max(by0, die.y0);
        const double cy1 = std::min(by1, die.y1);
        if (cx1 > cx0 && cy1 > cy0) {
            const int i0 = std::clamp(static_cast<int>(std::floor((cx0 - die.x0) * invDx)), 0, lastI);
            const int i1 = std::clamp(static_cast<int>(std::floor((cx1 - die.x0) * invDx)), 0, lastI);
            const int j0 = std::clamp(static_cast<int>(std::floor((cy0 - die.y0) * invDy)), 0, lastJ);
            const int j1 = std::clamp(static_cast<int>(std::floor((cy1 - die.y0) * invDy)), 0, lastJ);

            for (int j = j0; j <= j1; ++j) {
                const double oy = std::min(cy1, r.ys[static_cast<size_t>(j) + 1]) -
                                  std::max(cy0, r.ys[static_cast<size_t>(j)]);
                if (!(oy > 0.0)) continue;
                const size_t row = static_cast<size_t>(j) * static_cast<size_t>(r.nx);
                for (int i = i0; i <= i1; ++i) {
                    const double ox = std::min(cx1, r.xs[static_cast<size_t>(i) + 1]) -
                                      std::max(cx0, r.xs[static_cast<size_t>(i)]);
                    if (!(ox > 0.0)) continue;
                    const double area = ox * oy;
                    const size_t idx = row + static_cast<size_t>(i);
                    r.horizontal[idx] += dh * area;
                    r.vertical[idx] += dv * area;
                }
            }
        }

        r.totalHpwl += w + h;
        ++r.netCount;
    }

    const double tileArea = r.dx * r.dy;
    const double invTileArea = 1.0 / tileArea;
    double sum = 0.0;
    double peak = 0.0;
    for (size_t k = 0; k < nTiles; ++k) {
        r.horizontal[k] *= invTileArea;
        r.vertical[k] *= invTileArea;
        const double t = r.horizontal[k] + r.vertical[k];
        r.total[k] = t;
        sum += t;
        if (t > peak) peak = t;
    }
    r.peak = peak;
    r.mean = nTiles > 0 ? sum / static_cast<double>(nTiles) : 0.0;

    if (r.hCapPerTile > 0.0 || r.vCapPerTile > 0.0) {
        r.overflow.assign(nTiles, 0.0);
        for (size_t k = 0; k < nTiles; ++k) {
            double ov = 0.0;
            if (r.hCapPerTile > 0.0 && r.horizontal[k] > r.hCapPerTile) ov += r.horizontal[k] - r.hCapPerTile;
            if (r.vCapPerTile > 0.0 && r.vertical[k] > r.vCapPerTile) ov += r.vertical[k] - r.vCapPerTile;
            r.overflow[k] = ov;
        }
    }
    return r;
}

RudyResult computeRudyFromFacts(const Facts& f, const RudyOptions& opts) {
    RudyOptions eff = opts;
    if (!finite(eff.wireWidth) || !(eff.wireWidth > 0.0)) {
        throw std::invalid_argument("RUDY wireWidth must be a finite positive number");
    }
    double hCap = 0.0, vCap = 0.0, minPitch = 0.0;
    for (const FactLayer& l : f.layers) {
        if (!(l.pitch > 0.0) || !finite(l.pitch)) continue;
        if (minPitch == 0.0 || l.pitch < minPitch) minPitch = l.pitch;
        const std::string dir = toUpper(l.direction);
        if (dir == "HORIZONTAL") hCap += eff.wireWidth / l.pitch;
        else if (dir == "VERTICAL") vCap += eff.wireWidth / l.pitch;
    }
    if (eff.minSpan == 0.0 && minPitch > 0.0) eff.minSpan = minPitch;
    if (eff.hCapPerTile == 0.0 && eff.vCapPerTile == 0.0) {
        eff.hCapPerTile = hCap;
        eff.vCapPerTile = vCap;
    }

    std::vector<RudyNet> nets;
    nets.reserve(f.nets.size());
    for (const FactNet& fn : f.nets) {
        RudyNet rn;
        rn.name = fn.name;
        const std::string t = toUpper(fn.type);
        rn.powerOrGround = (t == "POWER" || t == "GROUND");
        rn.pins.reserve(fn.pins.size());
        for (int pIdx : fn.pins) {
            if (pIdx < 0 || pIdx >= static_cast<int>(f.pins.size())) {
                throw std::invalid_argument("RUDY facts net '" + fn.name + "' references an invalid pin index");
            }
            const FactPin& fp = f.pins[static_cast<size_t>(pIdx)];
            rn.pins.push_back({fp.x, fp.y});
        }
        nets.push_back(std::move(rn));
    }
    return computeRudy(f.die, nets, eff);
}

RudyResult computeRudyFromDef(const std::string& defPath, const RudyOptions& opts) {
    if (!finite(opts.wireWidth) || !(opts.wireWidth > 0.0)) {
        throw std::invalid_argument("RUDY wireWidth must be a finite positive number");
    }
    std::ifstream in(defPath);
    if (!in) throw std::runtime_error("cannot read DEF file: " + defPath);
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    // Reuse DEFParser for DESIGN, UNITS, DIEAREA, and COMPONENTS placements.
    const auto design = acutesim::compute::orchestration::DEFParser::parse(content);

    // Explicitly validate UNITS DISTANCE MICRONS (DEFParser's regex skips non-positive values).
    bool sawUnits = false, sawDieArea = false, sawNetsSection = false;
    bool inPins = false, inNets = false;
    std::string stmt;
    std::unordered_map<std::string, RudyPin> pins;
    std::vector<std::string> netStatements;
    double hCap = 0.0, vCap = 0.0, minStepUm = 0.0;
    double unitsUm = static_cast<double>(design.unitsPerMicron);

    auto flushPinStmt = [&](const std::string& s) {
        const auto toks = splitTokens(s);
        if (toks.size() < 2 || toks[0] != "-") return;
        const std::string& pinName = toks[1];
        for (size_t k = 2; k + 3 < toks.size(); ++k) {
            const std::string u = toUpper(toks[k]);
            if (u == "PLACED" || u == "FIXED" || u == "COVER") {
                if (toks[k + 1] == "(" && k + 4 < toks.size()) {
                    double x = 0.0, y = 0.0;
                    if (parseDouble(toks[k + 2], x) && parseDouble(toks[k + 3], y)) {
                        pins[pinName] = {x / unitsUm, y / unitsUm};
                    }
                    break;
                }
            }
        }
    };

    std::istringstream stream(content);
    std::string rawLine;
    while (std::getline(stream, rawLine)) {
        const std::string line = trim(stripComment(rawLine));
        if (line.empty()) continue;
        const auto toks = splitTokens(line);
        if (toks.empty()) continue;
        const std::string kw = toUpper(toks[0]);

        if (!inPins && !inNets) {
            if (kw == "UNITS" && toks.size() >= 4 && toUpper(toks[1]) == "DISTANCE" && toUpper(toks[2]) == "MICRONS") {
                long u = 0;
                if (!parseLong(toks[3], u) || u <= 0) {
                    throw std::invalid_argument("DEF UNITS DISTANCE MICRONS must be a positive integer");
                }
                unitsUm = static_cast<double>(u);
                sawUnits = true;
                continue;
            }
            if (kw == "DIEAREA") {
                sawDieArea = true;
                continue;
            }
            if (kw == "TRACKS" && toks.size() >= 7 && unitsUm > 0.0) {
                const std::string axis = toUpper(toks[1]);
                double stepDbu = 0.0;
                if ((axis == "X" || axis == "Y") && toUpper(toks[3]) == "DO" && toUpper(toks[5]) == "STEP" &&
                    parseDouble(toks[6], stepDbu) && stepDbu > 0.0) {
                    const double stepUm = stepDbu / unitsUm;
                    if (minStepUm == 0.0 || stepUm < minStepUm) minStepUm = stepUm;
                    int layerCount = 0;
                    for (size_t k = 7; k < toks.size(); ++k) {
                        if (toUpper(toks[k]) == "LAYER") {
                            for (size_t m = k + 1; m < toks.size() && toks[m] != ";"; ++m) {
                                if (toUpper(toks[m]) == "MASK") {
                                    ++m;
                                    continue;
                                }
                                ++layerCount;
                            }
                            break;
                        }
                    }
                    if (layerCount == 0) layerCount = 1;
                    const double capAdd = static_cast<double>(layerCount) * (opts.wireWidth / stepUm);
                    // X tracks run vertically (step along x); Y tracks run horizontally (step along y).
                    if (axis == "X") vCap += capAdd;
                    else hCap += capAdd;
                }
                continue;
            }
            if (kw == "PINS") {
                inPins = true;
                stmt.clear();
                continue;
            }
            if (kw == "NETS") {
                inNets = true;
                sawNetsSection = true;
                stmt.clear();
                continue;
            }
            continue;
        }

        if (inPins) {
            if (kw == "END" && toks.size() >= 2 && toUpper(toks[1]) == "PINS") {
                if (!stmt.empty()) flushPinStmt(stmt);
                stmt.clear();
                inPins = false;
                continue;
            }
            stmt += " " + line;
            if (stmt.find(';') != std::string::npos) {
                flushPinStmt(stmt);
                stmt.clear();
            }
            continue;
        }

        if (inNets) {
            if (kw == "END" && toks.size() >= 2 && toUpper(toks[1]) == "NETS") {
                if (!stmt.empty()) netStatements.push_back(stmt);
                stmt.clear();
                inNets = false;
                continue;
            }
            stmt += " " + line;
            if (stmt.find(';') != std::string::npos) {
                netStatements.push_back(stmt);
                stmt.clear();
            }
        }
    }

    if (sawUnits && !(unitsUm > 0.0)) {
        throw std::invalid_argument("DEF UNITS DISTANCE MICRONS must be positive");
    }
    if (!sawDieArea || !(design.dieArea.width > 0.0 && design.dieArea.height > 0.0)) {
        throw std::invalid_argument("DEF file has a missing or non-positive DIEAREA");
    }
    if (!sawNetsSection) {
        throw std::invalid_argument("DEF file has no NETS section");
    }

    const Box die{
        design.dieArea.x / unitsUm,
        design.dieArea.y / unitsUm,
        (design.dieArea.x + design.dieArea.width) / unitsUm,
        (design.dieArea.y + design.dieArea.height) / unitsUm,
    };

    std::unordered_map<std::string, RudyPin> placed;
    placed.reserve(design.placements.size());
    for (const auto& c : design.placements) {
        placed[c.instanceName] = {c.defPosition.x / unitsUm, c.defPosition.y / unitsUm};
    }

    std::vector<RudyNet> nets;
    nets.reserve(netStatements.size());
    for (const std::string& ns : netStatements) {
        // Normalize parentheses so "(inst pin)" and "( inst pin )" tokenize identically.
        std::string spaced;
        spaced.reserve(ns.size() + 16);
        for (char c : ns) {
            if (c == '(' || c == ')' || c == ';') {
                spaced.push_back(' ');
                spaced.push_back(c);
                spaced.push_back(' ');
            } else {
                spaced.push_back(c);
            }
        }
        const auto toks = splitTokens(spaced);
        if (toks.size() < 2 || toks[0] != "-") continue;

        RudyNet net;
        net.name = toks[1];
        std::vector<std::pair<std::string, std::string>> refs;
        size_t k = 2;
        while (k < toks.size() && toks[k] != "+" && toks[k] != ";") {
            if (toks[k] == "(" && k + 3 < toks.size() && toks[k + 3] == ")") {
                refs.emplace_back(toks[k + 1], toks[k + 2]);
                k += 4;
            } else {
                ++k;
            }
        }
        while (k < toks.size() && toks[k] != ";") {
            if (toks[k] == "+" && k + 2 < toks.size() && toUpper(toks[k + 1]) == "USE") {
                const std::string use = toUpper(toks[k + 2]);
                if (use == "POWER" || use == "GROUND") net.powerOrGround = true;
                k += 3;
            } else {
                ++k;
            }
        }
        if (opts.skipPowerGround && net.powerOrGround) {
            nets.push_back(std::move(net));
            continue;
        }
        net.pins.reserve(refs.size());
        for (const auto& [comp, pin] : refs) {
            if (comp == "PIN") {
                const auto it = pins.find(pin);
                if (it == pins.end()) {
                    throw std::invalid_argument("DEF net '" + net.name + "' references unplaced or missing port '" + pin + "'");
                }
                net.pins.push_back(it->second);
            } else {
                const auto it = placed.find(comp);
                if (it == placed.end()) {
                    throw std::invalid_argument("DEF net '" + net.name + "' references unplaced or missing component '" + comp + "'");
                }
                net.pins.push_back(it->second);
            }
        }
        nets.push_back(std::move(net));
    }

    RudyOptions eff = opts;
    if (eff.minSpan == 0.0 && minStepUm > 0.0) eff.minSpan = minStepUm;
    if (eff.hCapPerTile == 0.0 && eff.vCapPerTile == 0.0) {
        eff.hCapPerTile = hCap;
        eff.vCapPerTile = vCap;
    }
    return computeRudy(die, nets, eff);
}

}  // namespace flow
