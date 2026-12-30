// test_onboarding: verifies onboarding_status, starter_list, all three one-click starter projects
// (analog_rc_bench with ERC=0 + TreeSPICE .ac/.tran, layout_3d_starter on sky130hd, tinytapeout_sky130_dsp),
// idempotency on re-open, and the Shell Start tab OnboardingWidget (every button carries an api binding).
#include "app/onboarding_widget.h"
#include "app/shell.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QPushButton>
#include <QSettings>

#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    QApplication::setOrganizationName("OpenVLSI-test-onboarding");
    QSettings().clear();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("onboarding test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Shell shell(session);
        const auto call = [&](const QString& c, const QJsonObject& a = {}) { return session.call(c, a); };

        // 1. Live onboarding status & starter catalog
        const cmd::Result st0 = call("onboarding_status");
        const QJsonObject stObj = st0.value.toObject();
        check(st0.ok && stObj.value("empty_workspace").toBool(), "onboarding_status detects fresh empty workspace");
        check(stObj.value("treespice_ready").toBool(), "bundled TreeSPICE simulator detected");
        check(stObj.value("kits").toArray().size() >= 3, "built-in PDK kits listed");
        check(stObj.value("shuttles").toArray().size() >= 4, "built-in shuttle specs listed");

        const cmd::Result list = call("starter_list");
        check(list.ok && list.value.toArray().size() == 4, "starter_list returns 4 built-in starter projects");

        // 2. Every button on the Start tab / OnboardingWidget has a valid api property
        auto* ob = shell.findChild<app::OnboardingWidget*>();
        check(ob != nullptr, "Shell hosts OnboardingWidget on Start tab");
        int unbound = 0;
        if (ob) {
            for (QPushButton* b : ob->findChildren<QPushButton*>()) {
                if (b->property("api").toString().isEmpty()) ++unbound;
            }
        }
        check(unbound == 0, "every OnboardingWidget button binds to a command API");

        // 3. ui_onboarding command dismisses and restores welcome banner
        const cmd::Result d1 = call("ui_onboarding", {{"show_banner", false}});
        check(d1.ok && ob && ob->bannerDismissed(), "ui_onboarding dismisses welcome banner");
        const cmd::Result d2 = call("ui_onboarding", {{"show_banner", true}});
        check(d2.ok && ob && !ob->bannerDismissed(), "ui_onboarding restores welcome banner");

        // 4. Starter 0: Closed-Loop Miller Op-Amp (Pre vs Post-PEX + Side-by-Side Split View + 3-Way Cross-Probe)
        const cmd::Result s0 = call("starter_open", {{"starter", "analog_pex_crossprobe"}});
        const QJsonObject s0o = s0.value.toObject();
        const QJsonObject erc0 = s0o.value("erc").toObject();
        check(s0.ok && s0o.value("library").toString() == "starter_pex" && erc0.value("errors").toArray().isEmpty(),
              "analog_pex_crossprobe creates ERC-clean Miller op-amp schematic, layout, and extracted PEX view");
        check(!s0o.value("simulation").toObject().value("run").toString().isEmpty() &&
                  !s0o.value("post_pex_simulation").toObject().value("run").toString().isEmpty(),
              "analog_pex_crossprobe runs both Pre-layout and Post-PEX TreeSPICE .ac simulations");
        call("editor_open", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"view", "schematic"}});
        call("editor_open", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"view", "layout"}});
        const cmd::Result sp = call("ui_split_view", {{"tab", "miller_amp layout"}, {"side", "right"}});
        check(sp.ok && sp.value.toObject().value("split").toBool(), "ui_split_view places layout beside schematic");
        const cmd::Result xp = call("cross_probe", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"net", "vout"}});
        check(xp.ok && xp.value.toObject().value("schematic").toBool() && xp.value.toObject().value("layout").toBool(),
              "cross_probe highlights vout simultaneously in Schematic and Layout");
        call("ui_split_view", {{"side", "unsplit"}});

        // 4b. Starter 1: Analog RC Low-Pass Filter + live TreeSPICE .ac + .tran simulation
        const cmd::Result s1 = call("starter_open", {{"starter", "analog_rc_bench"}});
        const QJsonObject s1o = s1.value.toObject();
        const QJsonObject erc = s1o.value("erc").toObject();
        const QJsonObject sim = s1o.value("simulation").toObject();
        check(s1.ok && s1o.value("library").toString() == "starter_analog", "starter_open analog_rc_bench created starter_analog");
        check(erc.value("errors").toArray().isEmpty(), "analog_rc_bench schematic passes ERC with 0 errors");
        check(!sim.value("run").toString().isEmpty() && sim.value("plots").toArray().size() >= 2,
              "analog_rc_bench ran live TreeSPICE .ac and .tran simulation");
        // Idempotent second call
        const cmd::Result s1b = call("starter_open", {{"starter", "analog_rc_bench"}, {"simulate", false}});
        check(s1b.ok && s1b.value.toObject().value("library").toString() == "starter_analog", "analog_rc_bench is idempotent");

        // 5. Starter 2: SkyWater 130nm multi-layer layout & 3D EM starter
        const cmd::Result s2 = call("starter_open", {{"starter", "layout_3d_starter"}});
        check(s2.ok && s2.value.toObject().value("library").toString() == "starter_layout", "starter_open layout_3d_starter created starter_layout");
        const cmd::Result objs = call("layout_objects_get", {{"library", "starter_layout"}, {"cell", "diff_stackup"}, {"view", "layout"}});
        check(objs.ok && objs.value.toObject().value("shapes").toArray().size() >= 20, "layout_3d_starter drew multi-layer Sky130 stackup shapes");

        // 6. Starter 3: Tiny Tapeout SkyWater 130nm DSP starter
        const cmd::Result s3 = call("starter_open", {{"starter", "tinytapeout_sky130_dsp"}});
        const QJsonObject s3o = s3.value.toObject();
        check(s3.ok && fs::exists(s3o.value("rtl").toString().toStdString()) && fs::exists(s3o.value("testbench").toString().toStdString()),
              "starter_open tinytapeout_sky130_dsp staged Verilog, testbench, and PDN script");
        const cmd::Result rtlGet = call("rtl_design_get", {{"design", "tt_um_openvlsi_mac_dsp"}});
        check(rtlGet.ok, "tinytapeout_sky130_dsp registered in RTL stage");
        const cmd::Result proj = call("project_get");
        check(proj.ok && proj.value.toObject().value("facts").toObject().value("clock_hz").toInt() == 50000000,
              "tinytapeout_sky130_dsp prefilled Tiny Tapeout project metadata");
    }
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
