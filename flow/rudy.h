#pragma once
// Fast pre-route congestion estimation via Rectangular Uniform wire DensitY (RUDY, Spindler & Johannes, ISPD 2007).
// Each multi-pin net spreads horizontal demand d_h = w * W / (effW * effH) and vertical demand d_v = w * H / (effW * effH)
// over its bounding box (clamped to minSpan so 1D horizontal/vertical nets stay finite and conserve demand), integrated
// by exact overlap area across every intersected tile. Lengths in um; densities in wire-um/um2 (um/um2 when wireWidth == 1).
#include "flow/run_facts.h"

#include <QJsonObject>

#include <string>
#include <vector>

namespace flow {

struct RudyPin {
    double x = 0, y = 0;  // um
};

struct RudyNet {
    std::string name;
    std::vector<RudyPin> pins;
    bool powerOrGround = false;  // explicit caller flag for POWER/GROUND nets
};

struct RudyOptions {
    int nx = 32;
    int ny = 32;
    double wireWidth = 1.0;       // wire width / weight (um; > 0, finite)
    double minSpan = 0.0;         // minimum spread span (um) for 1D nets; 0 derives from layer pitch/tracks or min(dx, dy)
    double hCapPerTile = 0.0;     // horizontal track density capacity (same unit as horizontal[]); 0 = unset
    double vCapPerTile = 0.0;     // vertical track density capacity (same unit as vertical[]); 0 = unset
    bool skipPowerGround = true;  // explicit caller flag: skip nets flagged powerOrGround
};

struct RudyResult {
    int nx = 0, ny = 0;
    double dx = 0, dy = 0;
    std::vector<double> xs, ys;          // tile edges, um (nx + 1, ny + 1)
    std::vector<double> horizontal;      // row-major from bottom, size nx * ny
    std::vector<double> vertical;        // row-major from bottom, size nx * ny
    std::vector<double> total;           // horizontal + vertical, size nx * ny
    std::vector<double> overflow;        // max(0, h - hCap) + max(0, v - vCap) per tile when capacity > 0; empty otherwise
    double hCapPerTile = 0, vCapPerTile = 0;
    double wireWidth = 1.0, minSpan = 0;
    double peak = 0, mean = 0;
    double totalHpwl = 0;                // sum of (x1 - x0) + (y1 - y0) across counted nets, um
    size_t netCount = 0;                 // nets that contributed demand
    size_t skippedNets = 0;              // nets skipped (power/ground, < 2 pins, or zero-span single-point)

    // Exact flow::HeatMap schema. channel: "total" (default), "horizontal", "vertical", "overflow", "utilization".
    // Throws std::invalid_argument on an unknown channel or when overflow/utilization is asked without positive capacity.
    HeatMap toHeatMap(const std::string& channel = "total") const;

    // Exact tile JSON schema used by flow_heat_map (cmd/inspect_commands.cpp), plus RUDY breakdown and summary fields.
    QJsonObject toJson(const std::string& run = {}, const std::string& stage = {},
                       const std::vector<std::string>& layers = {}) const;
};

// Pure in-memory RUDY estimator over a rectangular die box [die.x0, die.x1] x [die.y0, die.y1].
// Fails closed (std::invalid_argument) on non-positive/non-finite die or tile dimensions, invalid options,
// or non-finite pin coordinates.
RudyResult computeRudy(const Box& die, const std::vector<RudyNet>& nets, const RudyOptions& opts = {});
RudyResult computeRudy(double dieW, double dieH, const std::vector<RudyNet>& nets, const RudyOptions& opts = {});

// Builds RUDY inputs from an OpenROAD stage's flow::Facts. Derives layer capacities (wireWidth / pitch per routing
// layer) and minSpan (smallest positive routing layer pitch) when the caller leaves them at 0.
RudyResult computeRudyFromFacts(const Facts& f, const RudyOptions& opts = {});

// DEF-backed RUDY entry point. Reuses DEFParser for DIEAREA/UNITS/COMPONENTS, and parses PINS, TRACKS and NETS
// connections (power/ground skipped when opts.skipPowerGround is true). Fails closed on unreadable files, missing
// or non-positive DIEAREA/UNITS, missing NETS section, or nets referencing unplaced components/ports.
RudyResult computeRudyFromDef(const std::string& defPath, const RudyOptions& opts = {});

}  // namespace flow
