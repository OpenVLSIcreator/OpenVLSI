#include "flow/sta_pba.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace flow {
namespace {

double lerp(double a, double b, double t) { return a + (b - a) * t; }

int findBracket(const std::vector<double>& grid, double x, double& t) {
    if (grid.size() <= 1) { t = 0.0; return 0; }
    if (x <= grid.front()) { t = 0.0; return 0; }
    if (x >= grid.back()) { t = 1.0; return static_cast<int>(grid.size()) - 2; }
    for (size_t i = 0; i + 1 < grid.size(); ++i) {
        if (x >= grid[i] && x <= grid[i + 1]) {
            const double span = grid[i + 1] - grid[i];
            t = span > 0.0 ? (x - grid[i]) / span : 0.0;
            return static_cast<int>(i);
        }
    }
    t = 1.0;
    return static_cast<int>(grid.size()) - 2;
}

bool windowsOverlap(double a0, double a1, double b0, double b1) {
    return !(a1 < b0 || b1 < a0);
}

std::vector<std::string> topoOrder(const std::vector<StaArc>& arcs) {
    std::set<std::string> nodes;
    std::map<std::string, int> indeg;
    std::map<std::string, std::vector<std::string>> adj;
    for (const auto& a : arcs) {
        nodes.insert(a.fromNode);
        nodes.insert(a.toNode);
        adj[a.fromNode].push_back(a.toNode);
        ++indeg[a.toNode];
    }
    std::vector<std::string> q, order;
    for (const auto& n : nodes) if (indeg[n] == 0) q.push_back(n);
    while (!q.empty()) {
        std::string u = q.front();
        q.erase(q.begin());
        order.push_back(u);
        for (const auto& v : adj[u]) {
            if (--indeg[v] == 0) q.push_back(v);
        }
    }
    return order;
}

}  // namespace

double TimingLut2D::eval(double slewNs, double capPf) const {
    if (indexSlewNs.empty() || indexCapPf.empty() || valuesNs.empty()) return 0.0;
    double ts = 0.0, tc = 0.0;
    const int is = findBracket(indexSlewNs, slewNs, ts);
    const int ic = findBracket(indexCapPf, capPf, tc);
    const int is1 = std::min(is + 1, static_cast<int>(valuesNs.size()) - 1);
    const int ic1 = std::min(ic + 1, static_cast<int>(valuesNs[is].size()) - 1);
    const double v00 = valuesNs[is][ic];
    const double v01 = valuesNs[is][ic1];
    const double v10 = valuesNs[is1][ic];
    const double v11 = valuesNs[is1][ic1];
    return lerp(lerp(v00, v01, tc), lerp(v10, v11, tc), ts);
}

double computeEffectiveCapPf(const PiLoad& load, double transitionNs, double* outRatio) {
    const double cTot = load.totalPf();
    if (cTot <= 0.0 || load.rWireOhm <= 0.0 || load.cFarPf <= 0.0 || transitionNs <= 0.0) {
        if (outRatio) *outRatio = 1.0;
        return std::max(0.0, cTot);
    }
    // tau = R_wire * C_far [ns] = ohm * pF * 1e-3
    const double tauNs = load.rWireOhm * load.cFarPf * 1e-3;
    const double td = std::max(1e-6, transitionNs);
    const double x = td / tauNs;
    const double shield = (x < 1e-4) ? (0.5 * x) : (1.0 - (1.0 - std::exp(-x)) / x);
    const double cEff = load.cNearPf + load.cFarPf * std::clamp(shield, 0.0, 1.0);
    if (outRatio) *outRatio = cEff / cTot;
    return cEff;
}

StaPathReport runStaPbaSi(const std::map<std::string, CellTimingModel>& lib,
                          const std::vector<StaArc>& arcs,
                          const std::vector<CouplingEdge>& couplings,
                          const std::string& startNode,
                          const std::string& endNode,
                          const StaConfig& cfg) {
    StaPathReport rep;
    const std::vector<std::string> order = topoOrder(arcs);
    if (order.empty()) return rep;

    std::map<std::string, std::vector<const StaArc*>> incoming;
    for (const auto& a : arcs) incoming[a.toNode].push_back(&a);

    auto evalArc = [&](const StaArc& a, double inSlew, double extraCapPf, double& outDelay, double& outSlew, double& outCeff) {
        const auto it = lib.find(a.cellType);
        if (it == lib.end()) {
            outDelay = a.wireDelayNs;
            outSlew = std::hypot(inSlew, a.wireSlewNs);
            outCeff = a.load.totalPf() + extraCapPf;
            return;
        }
        const CellTimingModel& cm = it->second;
        PiLoad effLoad = a.load;
        effLoad.cNearPf += extraCapPf;
        double cEff = effLoad.totalPf();
        double slewEst = cm.slew.eval(inSlew, cEff);
        if (cfg.enableCeff && effLoad.rWireOhm > 0.0 && effLoad.cFarPf > 0.0) {
            for (int iter = 0; iter < 8; ++iter) {
                const double nextCeff = computeEffectiveCapPf(effLoad, std::max(1e-4, slewEst));
                const double nextSlew = cm.slew.eval(inSlew, nextCeff);
                const bool done = std::abs(nextCeff - cEff) < 1e-6;
                cEff = nextCeff;
                slewEst = nextSlew;
                if (done) break;
            }
        }
        outCeff = cEff;
        outDelay = cm.delay.eval(inSlew, cEff) + a.wireDelayNs;
        outSlew = std::max(1e-4, std::hypot(slewEst, a.wireSlewNs));
    };

    // Map net -> switching window [minArr, maxArr] and SI extra cap per arc net.
    std::map<std::string, double> netExtraCap;
    std::map<std::string, std::pair<double, double>> netWin;
    std::map<std::string, double> gbaArrMin, gbaArrMax, gbaSlewMax;
    std::map<std::string, const StaArc*> gbaCritArc;

    auto propagateGba = [&](bool withSi) {
        gbaArrMin.clear(); gbaArrMax.clear(); gbaSlewMax.clear(); gbaCritArc.clear();
        for (const auto& u : order) {
            if (u == startNode || !incoming.count(u)) {
                gbaArrMin[u] = cfg.inputArrivalNs;
                gbaArrMax[u] = cfg.inputArrivalNs;
                gbaSlewMax[u] = cfg.inputSlewNs;
                continue;
            }
            double bestMin = 1e30, bestMax = -1e30, worstSlew = 0.0;
            const StaArc* crit = nullptr;
            for (const StaArc* a : incoming[u]) {
                if (!gbaArrMax.count(a->fromNode)) continue;
                const double xCap = withSi ? netExtraCap[a->netName] : 0.0;
                double d = 0.0, sl = 0.0, ce = 0.0;
                evalArc(*a, gbaSlewMax[a->fromNode], xCap, d, sl, ce);
                const double aMin = gbaArrMin[a->fromNode] + d;
                const double aMax = gbaArrMax[a->fromNode] + d;
                if (aMin < bestMin) bestMin = aMin;
                if (aMax > bestMax) { bestMax = aMax; crit = a; }
                // GBA pessimism: downstream slew merges worst incoming slew!
                if (sl > worstSlew) worstSlew = sl;
                netWin[a->netName] = {gbaArrMin[a->fromNode], aMax};
            }
            gbaArrMin[u] = bestMin < 1e29 ? bestMin : cfg.inputArrivalNs;
            gbaArrMax[u] = bestMax > -1e29 ? bestMax : cfg.inputArrivalNs;
            gbaSlewMax[u] = worstSlew > 0.0 ? worstSlew : cfg.inputSlewNs;
            if (crit) gbaCritArc[u] = crit;
        }
    };

    // Baseline GBA without SI
    propagateGba(false);
    const double baseGbaArr = gbaArrMax.count(endNode) ? gbaArrMax[endNode] : 0.0;

    // Reconstruct critical path from endNode -> startNode using baseline GBA critical arcs
    std::vector<const StaArc*> pathArcs;
    std::string cur = endNode;
    while (cur != startNode && gbaCritArc.count(cur)) {
        const StaArc* a = gbaCritArc[cur];
        pathArcs.push_back(a);
        cur = a->fromNode;
    }
    std::reverse(pathArcs.begin(), pathArcs.end());

    // Iterative SI switching-window overlap fixed-point loop
    std::map<std::string, double> baseExtra;
    if (cfg.enableSi && !couplings.empty()) {
        for (int it = 1; it <= cfg.maxSiIters; ++it) {
            rep.siIterations = it;
            const auto prevArr = gbaArrMax;
            std::map<std::string, double> nextCap;
            for (const auto& ce : couplings) {
                if (!netWin.count(ce.victimNet) || !netWin.count(ce.aggressorNet)) continue;
                const auto vw = netWin[ce.victimNet];
                const auto aw = netWin[ce.aggressorNet];
                if (windowsOverlap(vw.first, vw.second, aw.first, aw.second)) {
                    // Worst-case opposite-switching Miller factor adds aggMillerMax * Cc
                    nextCap[ce.victimNet] += ce.aggMillerMax * ce.capPf;
                }
            }
            netExtraCap = std::move(nextCap);
            propagateGba(true);
            double maxDelta = 0.0;
            for (const auto& [k, v] : gbaArrMax) {
                const auto pit = prevArr.find(k);
                const double dv = (pit == prevArr.end()) ? std::abs(v) : std::abs(v - pit->second);
                maxDelta = std::max(maxDelta, dv);
            }
            if (maxDelta < cfg.siTolNs) break;
        }
    }

    // Populate path comparison: GBA (with worst merged slew) vs PBA (exact path-specific slew!)
    rep.nodes.push_back(startNode);
    double pbaArr = cfg.inputArrivalNs;
    double pbaSlew = cfg.inputSlewNs;
    double siPenalty = 0.0;
    for (const StaArc* a : pathArcs) {
        double gD = 0.0, gSl = 0.0, gCe = 0.0;
        double gDsi = 0.0, gSlsi = 0.0, gCesi = 0.0;
        evalArc(*a, gbaSlewMax[a->fromNode], 0.0, gD, gSl, gCe);
        evalArc(*a, gbaSlewMax[a->fromNode], netExtraCap[a->netName], gDsi, gSlsi, gCesi);

        double pD = 0.0, pSl = 0.0, pCe = 0.0;
        evalArc(*a, pbaSlew, netExtraCap[a->netName], pD, pSl, pCe);

        StaPathStage st;
        st.arcId = a->id;
        st.pin = a->toNode;
        st.gbaDelayNs = gDsi;
        st.pbaDelayNs = pD;
        st.siDeltaNs = gDsi - gD;
        st.cEffPf = pCe;
        siPenalty += st.siDeltaNs;
        rep.stages.push_back(std::move(st));
        rep.nodes.push_back(a->toNode);

        pbaArr += pD;
        pbaSlew = pSl;
    }
    rep.gbaArrivalNs = gbaArrMax.count(endNode) ? gbaArrMax[endNode] : baseGbaArr;
    rep.pbaArrivalNs = pbaArr;
    rep.gbaSlackNs = cfg.requiredTimeNs - rep.gbaArrivalNs;
    rep.pbaSlackNs = cfg.requiredTimeNs - rep.pbaArrivalNs;
    rep.siPenaltyNs = siPenalty;
    return rep;
}

std::string formatPathCompareCsv(const StaPathReport& rep) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6) << "pin,normalDelayNs,recalcDelayNs,deltaNs\n";
    for (const auto& s : rep.stages) {
        oss << s.pin << "," << s.gbaDelayNs << "," << s.pbaDelayNs << "," << (s.pbaDelayNs - s.gbaDelayNs) << "\n";
    }
    return oss.str();
}

}  // namespace flow
