// test_tinytapeout: offline verification of Tiny Tapeout-compatible info.yaml parsing,
// command generation (native + Docker), precheck output parsing, free gds.yaml workflow export, and dry-run pipeline.
#include "flow/tinytapeout.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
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

// Stand-ins for the shuttle's tools: a Python that has all packages, a KLayout and a Magic that are there, a process folder, and a precheck.py that writes
// its verdicts as theirs does. What it does is in the file `mode` beside it
void write(const QString& path, const QByteArray& text, bool runs = false) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(text);
    f.close();
    if (runs) f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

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

#ifdef _WIN32  // (Magic, which it runs, is not Windows', and the stand-ins for the programs here are shell scripts)
    std::printf("  SKIP: Tiny Tapeout's own check\n");
    if (false)
#endif
    // 6b. The real check: what it needs, and its verdicts from the file it writes
    {
        const QString t = tmp.filePath("tt"), top = "tt_um_openvlsi_mac_dsp";
        const auto lacks = [](const QList<flow::TtCheckItem>& items) { int n = 0; for (const auto& i : items) n += !i.pass; return n; };
        const auto none = flow::planTtPrecheck(tmp.path(), "sky130A", {tmp.filePath("nowhere"), {}, tmp.filePath("nowhere"), {}});
        check(!none.ready() && lacks(none.computer) >= 2 && lacks(none.project) == 3 && none.computer[0].detail.contains("git clone"), "the check says what it lacks, and how to get it");
        write(t + "/precheck/precheck.py", R"(import os, sys
here = os.path.dirname(os.path.abspath(__file__)); mode = open(here + "/mode").read().strip()
print("INFO: Running klayout feol on", sys.argv[2], os.environ["PDK_ROOT"])
if mode == "crash": sys.exit("a module is missing")
os.makedirs(here + "/reports", exist_ok=True)
bad = '<testcase name="Pin check" time="0.5"><error message="pin ui_in[0] is not where the frame has it">trace</error></testcase>' if mode == "fail" else '<testcase name="Pin check" time="0.5" />'
open(here + "/reports/results.xml", "w").write('<testsuites><testsuite name="x"><testcase name="Magic DRC" time="1.98" />' + bad + '</testsuite></testsuites>')
sys.exit(mode == "fail")
)");
        write(tmp.filePath("bin/python3"), "#!/bin/sh\n[ \"$1\" = -c ] && exit 0\nexec " + QStandardPaths::findExecutable("python3").toUtf8() + " \"$@\"\n", true);  // (by its path: this one is first on the PATH)
        for (const char* p : {"klayout", "magic"}) write(tmp.filePath(QString("bin/") + p), "#!/bin/sh\n", true);
        write(tmp.filePath("pdk/sky130A/libs.tech/x"), "");
        write(t + "/tt_tool.py", "");
        for (const char* e : {".gds", ".lef", ".v"}) write(tmp.filePath("tt_submission/" + top + e), "x");
        const flow::TtPlaces there{t, tmp.filePath("bin/python3"), tmp.filePath("pdk"), tmp.filePath("bin")};
        check(flow::planTtPrecheck(tmp.path(), "sky130A", there).ready(), "and with all of it there it is ready");
        const auto run = [&](const char* mode) { write(t + "/precheck/mode", mode); return flow::runTtPipeline(tmp.path(), "sky130A", {}, false, false, false, {}, 60000, there); };
        const auto passed = run("pass"), failed = run("fail"), crashed = run("crash");
        check(passed.ok && passed.checks.size() == 2 && passed.checks[0].name == "Magic DRC" && passed.checks[0].seconds == 1.98, "its verdicts are read, each with its time: " + passed.summary.toStdString());
        check(!failed.ok && failed.checks.size() == 2 && !failed.checks[1].pass && failed.checks[1].detail.contains("ui_in[0]"), "a failed one with what it said");
        QFile::setPermissions(t + "/precheck/reports/results.xml", QFile::ReadOwner | QFile::WriteOwner);
        { QFile old(t + "/precheck/reports/results.xml"); old.open(QIODevice::ReadWrite); old.setFileTime(QDateTime::currentDateTime().addDays(-1), QFileDevice::FileModificationTime); }
        const auto stale = run("crash");
        check(!crashed.ok && !stale.ok && stale.checks.isEmpty(), "one that ends early has passed nothing, whatever an earlier run left: " + stale.summary.toStdString());
        check(!flow::runTtPipeline(tmp.path(), "sky130A", tmp.filePath("nowhere"), false, false, false).ok && !QFileInfo::exists(tmp.filePath("nowhere")), "and nothing is downloaded on the way");
    }

    // 7. Environment detection returns structured JSON without crashing
    const auto env = flow::detectTtEnvironment(tmp.path(), {}, false);
    check(env.toJson()["license"].toString() == "Apache-2.0",
          "detectTtEnvironment reports Apache-2.0 license metadata");

    std::printf("%s (%d failure%s)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails, fails == 1 ? "" : "s");
    return fails == 0 ? 0 : 1;
}
