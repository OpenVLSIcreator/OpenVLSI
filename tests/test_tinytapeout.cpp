// test_tinytapeout: offline verification of Tiny Tapeout-compatible info.yaml parsing,
// command generation (native + Docker), precheck output parsing, free gds.yaml workflow export, and dry-run pipeline.
#include "flow/tinytapeout.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cstdio>
#include <string>

namespace {
int fails = 0;
void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++fails;
}
}  // namespace

int main() {
    // 1. Valid info.yaml parsing
    const QString goodYaml = R"(
project:
  title: "OpenVLSI MAC DSP"
  author: "OpenVLSIcreator"
  tiles: "1x1"
  top_module: "tt_um_openvlsi_mac_dsp"
  clock_hz: 50000000
  source_files:
    - "project.v"
    - "fir_filter.v" # inline comment
)";
    const auto info = flow::parseTtInfoYaml(goodYaml);
    check(info.valid && info.topModule == "tt_um_openvlsi_mac_dsp" && info.tiles == "1x1" &&
              info.clockHz == "50000000" && info.sourceFiles == QStringList({"project.v", "fir_filter.v"}),
          "parseTtInfoYaml extracts valid TT project metadata and strips inline comments");

    // 2. Invalid info.yaml rejection (wrong prefix, bad tiles, path traversal)
    const QString badYaml = R"(
project:
  tiles: "0x1"
  top_module: "my_chip"
  source_files:
    - "../escape.v"
)";
    const auto bad = flow::parseTtInfoYaml(badYaml);
    check(!bad.valid && bad.errors.size() >= 3,
          "parseTtInfoYaml rejects bad top_module prefix, invalid tiles, and path traversal");

    // 3. Command generation (native vs Docker)
    QTemporaryDir tmp;
    const auto nativeCmds = flow::buildTtCommands(tmp.path(), "sky130A", tmp.filePath("tt"), true, true, false);
    check(nativeCmds.size() == 5 && nativeCmds[0].step == "clone_tools" &&
              nativeCmds[1].args.contains("--create-user-config") &&
              nativeCmds[2].args.contains("--harden") &&
              nativeCmds[3].args.contains("--create-png") &&
              nativeCmds[4].step == "precheck" &&
              nativeCmds[4].args.contains("--gds") &&
              nativeCmds[4].args.contains("--tech"),
          "buildTtCommands generates clone/config/harden/png/precheck native sequence");

    const auto dockerCmds = flow::buildTtCommands(tmp.path(), "ihp-sg13g2", tmp.filePath("tt"), true, false, true);
    check(dockerCmds.size() == 4 && dockerCmds[1].program == "docker" &&
              dockerCmds[1].args.contains("ihp-sg13g2") && dockerCmds[3].step == "precheck",
          "buildTtCommands generates Docker LibreLane sequence");

    // 4. Precheck output parser (text + JSON fallback)
    const auto parsed = flow::parseTtPrecheckOutput(
        "PASS info_yaml: valid\n"
        "[PASS] tile_boundary: 161.0x111.52 um\n"
        "FAIL drc_magic: 2 violations\n");
    check(parsed.size() == 3 && parsed[0].pass && parsed[1].pass && !parsed[2].pass,
          "parseTtPrecheckOutput parses PASS/FAIL lines");
    const auto parsedJson = flow::parseTtPrecheckOutput(R"({"boundary": true, "drc": false})");
    check(parsedJson.size() == 2 && parsedJson[0].pass && !parsedJson[1].pass,
          "parseTtPrecheckOutput parses JSON fallback");

    // 5. Free GitHub Actions gds.yaml export with Apache-2.0 non-endorsement header
    QString wfPath, wfErr;
    const bool wrote = flow::writeTtGdsWorkflow(tmp.path(), "ttsky27a", "sky130A", &wfPath, &wfErr);
    QFile wf(wfPath);
    wf.open(QIODevice::ReadOnly);
    const QString wfText = QString::fromUtf8(wf.readAll());
    check(wrote && wfText.contains("TinyTapeout/tt-gds-action@ttsky27a") &&
              wfText.contains("Apache-2.0") && wfText.contains("Not affiliated"),
          "writeTtGdsWorkflow exports free gds.yaml with Apache-2.0 attribution");

    // 6. Dry-run pipeline against a real info.yaml
    {
        QFile f(tmp.filePath("info.yaml"));
        f.open(QIODevice::WriteOnly);
        f.write(goodYaml.toUtf8());
    }
    const auto dry = flow::runTtPipeline(tmp.path(), "sky130A", {}, false, false, true);
    check(dry.ok && dry.dryRun && dry.mode == "dry_run" && dry.commands.size() >= 2,
          "runTtPipeline dry-run validates info.yaml and builds execution plan");

    // 7. Environment detection returns structured JSON without crashing
    const auto env = flow::detectTtEnvironment(tmp.path(), {}, false);
    check(env.toJson()["license"].toString() == "Apache-2.0",
          "detectTtEnvironment reports Apache-2.0 license metadata");

    std::printf("%s (%d failure%s)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails, fails == 1 ? "" : "s");
    return fails == 0 ? 0 : 1;
}
