// The method of moments in two dimensions: each bar's outline in pieces of constant charge, finer toward its corners where charge gathers, the
// ground plane as their mirror image, and the charges solved for that hold every bar at its potential.
#include "layout/field.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace layout {

namespace {

struct Piece { double x0, y0, x1, y1; size_t bar; };

constexpr double kPi = 3.14159265358979323846;
constexpr double kVacuum = 8.8541878128e-3;  // fF/um

// The integral of ln(distance) from (x, y) along a piece
double logAlong(double x, double y, double x0, double y0, double x1, double y1) {
    const double length = std::hypot(x1 - x0, y1 - y0), ux = (x1 - x0) / length, uy = (y1 - y0) / length;
    const double from = (x0 - x) * ux + (y0 - y) * uy, away = std::abs((x0 - x) * uy - (y0 - y) * ux);
    const auto f = [away](double u) {
        const double r2 = u * u + away * away;
        return (r2 > 0 ? 0.5 * u * std::log(r2) : 0) - u + (away > 0 ? away * std::atan(u / away) : 0);
    };
    return f(from + length) - f(from);
}

struct MomSolution {
    std::vector<Piece> pieces;
    std::vector<std::vector<double>> panelCharges;  // [v][panelIdx] when bar v is at 1V
    std::vector<std::vector<double>> cap;
};

MomSolution solveMom(const std::vector<Bar>& bars, double relativePermittivity) {
    constexpr int kPieces = 16;  // a side: within 1 % of 64
    MomSolution sol;
    if (bars.empty()) return sol;
    if (!(relativePermittivity > 0.0)) throw std::invalid_argument("relativePermittivity must be > 0");
    for (size_t b = 0; b < bars.size(); ++b) {
        const Bar& r = bars[b];
        if (!(r.left < r.right && r.bottom < r.top && r.bottom > 0))
            throw std::invalid_argument("a wire's cross-section is empty, or not above the ground plane");
        const double corners[5][2] = {{r.left, r.bottom}, {r.right, r.bottom}, {r.right, r.top}, {r.left, r.top}, {r.left, r.bottom}};
        for (int side = 0; side < 4; ++side)
            for (int k = 0; k < kPieces; ++k) {
                const double a = 0.5 - 0.5 * std::cos(kPi * k / kPieces), z = 0.5 - 0.5 * std::cos(kPi * (k + 1) / kPieces);
                const auto at = [&](double t, int axis) { return corners[side][axis] + t * (corners[side + 1][axis] - corners[side][axis]); };
                sol.pieces.push_back({at(a, 0), at(a, 1), at(z, 0), at(z, 1), b});
            }
    }
    const size_t n = sol.pieces.size(), m = bars.size();
    std::vector<std::vector<double>> a(n, std::vector<double>(n + m, 0));
    const double invDenom = 1.0 / (2.0 * kPi * kVacuum * relativePermittivity);
    for (size_t i = 0; i < n; ++i) {
        const double x = 0.5 * (sol.pieces[i].x0 + sol.pieces[i].x1);
        const double y = 0.5 * (sol.pieces[i].y0 + sol.pieces[i].y1);
        for (size_t j = 0; j < n; ++j) {
            const Piece& p = sol.pieces[j];
            a[i][j] = (logAlong(x, y, p.x0, -p.y0, p.x1, -p.y1) - logAlong(x, y, p.x0, p.y0, p.x1, p.y1)) * invDenom;
        }
        a[i][n + sol.pieces[i].bar] = 1.0;
    }
    for (size_t k = 0; k < n; ++k) {
        size_t best = k;
        for (size_t i = k + 1; i < n; ++i)
            if (std::abs(a[i][k]) > std::abs(a[best][k])) best = i;
        if (a[best][k] == 0) throw std::runtime_error("the wires' field has no solution: do two of them overlap?");
        std::swap(a[k], a[best]);
        for (size_t i = k + 1; i < n; ++i) {
            const double f = a[i][k] / a[k][k];
            for (size_t j = k; f != 0 && j < n + m; ++j) a[i][j] -= f * a[k][j];
        }
    }
    std::vector<std::vector<double>> held(m, std::vector<double>(m, 0));
    sol.panelCharges.resize(m);
    for (size_t v = 0; v < m; ++v) {
        std::vector<double> q(n);
        for (size_t k = n; k-- > 0;) {
            double sum = a[k][n + v];
            for (size_t j = k + 1; j < n; ++j) sum -= a[k][j] * q[j];
            q[k] = sum / a[k][k];
        }
        for (size_t k = 0; k < n; ++k)
            held[sol.pieces[k].bar][v] += q[k] * std::hypot(sol.pieces[k].x1 - sol.pieces[k].x0, sol.pieces[k].y1 - sol.pieces[k].y0);
        sol.panelCharges[v] = std::move(q);
    }
    sol.cap.assign(m, std::vector<double>(m, 0));
    for (size_t i = 0; i < m; ++i)
        for (size_t j = 0; j < m; ++j) {
            if (i != j) sol.cap[i][j] = -0.5 * (held[i][j] + held[j][i]);
            sol.cap[i][i] += held[i][j];
        }
    return sol;
}

}  // namespace

std::vector<std::vector<double>> capacitance(const std::vector<Bar>& bars, double relativePermittivity) {
    return solveMom(bars, relativePermittivity).cap;
}

CrossSectionField solveCrossSectionField(const std::vector<Bar>& bars,
                                         double relativePermittivity,
                                         int excitedBar,
                                         int nx,
                                         int nz) {
    CrossSectionField out;
    if (bars.empty()) return out;
    const MomSolution sol = solveMom(bars, relativePermittivity);
    out.capFfPerUm = sol.cap;
    out.excitedBar = std::clamp(excitedBar, 0, static_cast<int>(bars.size()) - 1);
    out.nx = std::clamp(nx, 8, 128);
    out.nz = std::clamp(nz, 8, 96);

    double x0 = bars[0].left, x1 = bars[0].right, z1 = bars[0].top;
    for (const Bar& b : bars) {
        x0 = std::min(x0, b.left);
        x1 = std::max(x1, b.right);
        z1 = std::max(z1, b.top);
    }
    const double padX = std::max(0.4, (x1 - x0) * 0.25);
    out.xMin = x0 - padX;
    out.xMax = x1 + padX;
    out.zMin = 0.0;
    out.zMax = std::max(z1 * 1.45, z1 + 0.5);

    const size_t total = static_cast<size_t>(out.nx) * static_cast<size_t>(out.nz);
    out.phi.assign(total, 0.0);
    out.ex.assign(total, 0.0);
    out.ez.assign(total, 0.0);
    out.eMag.assign(total, 0.0);

    const auto& q = sol.panelCharges[static_cast<size_t>(out.excitedBar)];
    const double invDenom = 1.0 / (2.0 * kPi * kVacuum * relativePermittivity);
    const double dx = (out.xMax - out.xMin) / std::max(1, out.nx - 1);
    const double dz = (out.zMax - out.zMin) / std::max(1, out.nz - 1);

    auto insideBar = [&](double x, double z) -> int {
        for (size_t b = 0; b < bars.size(); ++b) {
            if (x >= bars[b].left && x <= bars[b].right && z >= bars[b].bottom && z <= bars[b].top)
                return static_cast<int>(b);
        }
        return -1;
    };

    for (int iz = 0; iz < out.nz; ++iz) {
        const double z = out.zMin + iz * dz;
        for (int ix = 0; ix < out.nx; ++ix) {
            const double x = out.xMin + ix * dx;
            const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(out.nx) + static_cast<size_t>(ix);
            if (iz == 0) {
                out.phi[idx] = 0.0;
                continue;
            }
            const int b = insideBar(x, z);
            if (b >= 0) {
                out.phi[idx] = (b == out.excitedBar) ? 1.0 : 0.0;
                continue;
            }
            double v = 0.0;
            for (size_t j = 0; j < sol.pieces.size(); ++j) {
                const Piece& p = sol.pieces[j];
                v += q[j] * (logAlong(x, z, p.x0, -p.y0, p.x1, -p.y1) - logAlong(x, z, p.x0, p.y0, p.x1, p.y1)) * invDenom;
            }
            out.phi[idx] = std::clamp(v, -0.05, 1.05);
        }
    }

    for (int iz = 1; iz + 1 < out.nz; ++iz) {
        for (int ix = 1; ix + 1 < out.nx; ++ix) {
            const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(out.nx) + static_cast<size_t>(ix);
            const double x = out.xMin + ix * dx;
            const double z = out.zMin + iz * dz;
            if (insideBar(x, z) >= 0) continue;
            const double ex = -(out.phi[idx + 1] - out.phi[idx - 1]) / (2.0 * dx);
            const double ez = -(out.phi[idx + static_cast<size_t>(out.nx)] - out.phi[idx - static_cast<size_t>(out.nx)]) / (2.0 * dz);
            const double em = std::hypot(ex, ez);
            out.ex[idx] = ex;
            out.ez[idx] = ez;
            out.eMag[idx] = em;
            if (em > out.maxEMag) out.maxEMag = em;
        }
    }
    return out;
}

}  // namespace layout
