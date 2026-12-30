#include "app/python_hooks.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::PythonHooksPanel w;
    w.setHooks({{"summarize", "import sys,json; d=json.load(sys.stdin); print(d['gain']*2)", "post_sim"}});
    check(!w.snippetFor("summarize").isEmpty(), "snippet lookup works");
    check(w.snippetFor("missing").isEmpty(), "unknown hook returns empty");
    QTemporaryFile jf("hooks_XXXXXX.json");
    if (jf.open()) {
        check(w.saveHooksJson(jf.fileName()), "saves hooks JSON");
        app::PythonHooksPanel w2;
        check(w2.loadHooksJson(jf.fileName()) && !w2.snippetFor("summarize").isEmpty(), "loads hooks JSON");
    } else {
        check(false, "failed to create temp JSON");
    }
    const auto res = w.executeHook("summarize", QJsonObject{{"gain", 21}});
    check(res.value("ok").toBool() && res.value("stdout").toString() == "42", "executes live python3 hook with JSON stdin");
    check(!w.executeHook("missing", QJsonObject{}).value("ok").toBool(), "missing hook fails closed");
    if (fails == 0) std::puts("PASS: test_python_hooks");
    return fails ? 1 : 0;
}
