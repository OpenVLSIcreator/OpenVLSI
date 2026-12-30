#include "flow/mpw_precheck.h"

#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    const flow::PdkLockfile lock{
        "ihp-sg13g2", "a1b2c3d4e5f6a7b8c9d0",
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "https://example.org/pdk.tar.zst"
    };
    QString err;
    check(lock.validate(&err), "valid lockfile passes");
    flow::PdkLockfile rt;
    check(flow::PdkLockfile::fromJson(lock.toJson(), &rt, &err) && rt.pdkName == "ihp-sg13g2", "lockfile JSON round-trip");

    const flow::PrecheckInputs okIn{"oasis", 0.001, 0.005, true, true, true, 0, 0, 0, 0, true};
    const auto rep = flow::runMpwPrecheck(lock, okIn);
    check(rep.allPass && rep.items.size() == 11, "clean MPW precheck passes all 11 checks");

    auto badIn = okIn;
    badIn.xorDiffShapes = 2;
    check(!flow::runMpwPrecheck(lock, badIn).allPass, "XOR diff blocks MPW precheck");

    auto badLock = lock;
    badLock.archiveSha256 = "short";
    check(!flow::runMpwPrecheck(badLock, okIn).allPass, "invalid SHA-256 lockfile blocks precheck");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
