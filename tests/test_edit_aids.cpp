#include "layout/edit_aids.h"

#include <cmath>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    layout::EditAids aids;
    aids.addRuler({0.0, 0.0}, {3.0, 4.0}, "pitch");
    check(std::fabs(aids.rulers().first().manhattan() - 7.0) < 1e-9, "ruler Manhattan == 7");
    check(std::fabs(aids.rulers().first().euclidean() - 5.0) < 1e-9, "ruler Euclidean == 5");
    check(aids.removeRuler(0) && aids.rulers().isEmpty(), "removeRuler works");

    // Mark Net: M1 -> Via12 -> M2 connected, isolated M1 shape disconnected
    const QList<layout::NetShape> shapes = {
        {1, 1, QRectF(0, 0, 10, 1), false, -1},
        {2, 1, QRectF(9, 0, 1, 1), true, 2},
        {3, 2, QRectF(9, 0, 1, 10), false, -1},
        {4, 1, QRectF(50, 50, 2, 2), false, -1},
    };
    const QSet<int> net = layout::EditAids::markNet(shapes, 1);
    check(net.contains(1) && net.contains(2) && net.contains(3) && !net.contains(4), "Mark Net follows via to M2 and excludes island");
    check(layout::EditAids::isValidPinAccessDir("N") && !layout::EditAids::isValidPinAccessDir("UP"), "pin access dir validation");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
