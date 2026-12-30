// test_action_echo: escaping/round-trip formatting for JSON, Tcl, and Python; ActionEchoBar live preview,
// format switching, and clipboard copy; exportJournalScript checked by python3 -m py_compile and tclsh;
// and Ciw format selector, Record UI actions toggle, journal attachment, and backward compatibility without a journal.
#include "app/action_echo.h"
#include "app/ciw.h"
#include "app/command_journal.h"
#include "app/session.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstdio>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static QJsonObject buildNastyArgs() {
    QJsonObject nested{
        {"quote", "say \"hi\" and 'bye'"},
        {"dollar_var", "$env(HOME) ${foo}"},
        {"brackets", "[exit 1] and [expr 1+2]"},
        {"braces", "unbalanced { and } and {}"},
        {"empty", ""},
        {"null_val", QJsonValue::Null},
        {"flag_true", true},
        {"flag_false", false},
        {"int_val", 42},
        {"neg_int", -7},
        {"double_val", 3.25},
        {"unicode", QString::fromUtf8("μm Ω 中文 😀")},
    };
    QJsonArray arr{
        "plain",
        "two  spaces",
        "line1\nline2\r\n\ttab",
        "slash\\end",
        "unbalanced {open",
        "close} only",
        "-looks-like-flag",
        QJsonArray{1, 2.5, false, QJsonValue::Null},
        QJsonObject{{"k with space", "$x [y] {z}"}},
    };
    return QJsonObject{
        {"plain", "analog"},
        {"spaces", "hello  world"},
        {"quotes", "a\"b'c\"\"\""},
        {"backslash", "c:\\dir\\file\\"},
        {"dollar", "$x ${y} $"},
        {"brackets", "[puts BOOM] [a]"},
        {"braces", "{a} {unclosed }unopened"},
        {"newlines", "row1\nrow2\r\n\tindented\b\f\v\a"},
        {"unicode", QString::fromUtf8("café μm Ω 設計 😀")},
        {"empty", ""},
        {"flag_true", true},
        {"flag_false", false},
        {"int_val", 123},
        {"double_val", 0.125},
        {"null_val", QJsonValue::Null},
        {"list", arr},
        {"nested", nested},
    };
}

static bool runProcess(const QString& program, const QStringList& args, QByteArray* stdoutOut = nullptr, QByteArray* stderrOut = nullptr) {
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForStarted(5000) || !proc.waitForFinished(10000)) return false;
    if (stdoutOut) *stdoutOut = proc.readAllStandardOutput();
    if (stderrOut) *stderrOut = proc.readAllStandardError();
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);

    // 1. Format parsing and naming (fails closed on unknown strings)
    {
        app::EchoFormat fmt = app::EchoFormat::Json;
        check(app::ActionEcho::parseFormat("JSON", &fmt) && fmt == app::EchoFormat::Json, "parseFormat JSON");
        check(app::ActionEcho::parseFormat("jsonl", &fmt) && fmt == app::EchoFormat::Json, "parseFormat jsonl");
        check(app::ActionEcho::parseFormat("Tcl", &fmt) && fmt == app::EchoFormat::Tcl, "parseFormat Tcl");
        check(app::ActionEcho::parseFormat("py", &fmt) && fmt == app::EchoFormat::Python, "parseFormat py");
        check(app::ActionEcho::parseFormat("Python", &fmt) && fmt == app::EchoFormat::Python, "parseFormat Python");
        check(!app::ActionEcho::parseFormat("bash", &fmt), "parseFormat refuses unknown format");
        check(!app::ActionEcho::parseFormat("", &fmt), "parseFormat refuses empty string");
        check(app::ActionEcho::formatName(app::EchoFormat::Json) == "json", "formatName json");
        check(app::ActionEcho::formatLabel(app::EchoFormat::Tcl) == "Tcl", "formatLabel Tcl");
        check(app::ActionEcho::formatPython("cell_create", {}).startsWith("ov.cell_create()"), "empty args Python");
        check(app::ActionEcho::formatTcl("cell_list", {}) == "cell_list", "empty args Tcl");
        check(app::ActionEcho::formatJson("cell_list", {}) == "cell_list", "empty args JSON");
        check(app::ActionEcho::formatJson("", {{"a", 1}}).isEmpty(), "empty command produces empty JSON");
        check(app::ActionEcho::formatTcl("", {{"a", 1}}).isEmpty(), "empty command produces empty Tcl");
        check(app::ActionEcho::formatPython("", {{"a", 1}}).isEmpty(), "empty command produces empty Python");
    }

    const QJsonObject nasty = buildNastyArgs();

    // 2. JSON CLI round-trip
    {
        const QString line = app::ActionEcho::formatJson("custom_cmd", nasty);
        const int brace = line.indexOf('{');
        check(brace > 0 && line.left(brace).trimmed() == "custom_cmd", "JSON line starts with command name");
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(line.mid(brace).toUtf8(), &err);
        check(err.error == QJsonParseError::NoError && doc.isObject() && doc.object() == nasty,
              "JSON CLI round-trips every nasty value identically");
    }

    // 3. Python formatting round-trip via real python3 (including keywords, non-identifier keys/names, control chars)
    const QString python3 = QStandardPaths::findExecutable("python3");
    check(!python3.isEmpty(), "python3 executable found for verification");
    if (!python3.isEmpty()) {
        const QString pyLine = app::ActionEcho::formatPython("custom_cmd", nasty);
        QTemporaryDir tmp;
        const QString checkScript = tmp.filePath("check_py.py");
        QFile f(checkScript);
        f.open(QIODevice::WriteOnly | QIODevice::Text);
        const QString src =
            "import json\n"
            "class FakeOv:\n"
            "    def __getattr__(self, name):\n"
            "        def fn(**kw): return (name, kw)\n"
            "        return fn\n"
            "    def call(self, name, **kw): return (name, kw)\n"
            "ov = FakeOv()\n"
            "cmd, got = " + pyLine + "\n"
            "assert cmd == 'custom_cmd', cmd\n"
            "print(json.dumps(got, ensure_ascii=False, sort_keys=True))\n";
        f.write(src.toUtf8());
        f.close();
        QByteArray out, err;
        const bool ok = runProcess(python3, {checkScript}, &out, &err);
        const QJsonObject got = QJsonDocument::fromJson(out.trimmed()).object();
        check(ok && got == nasty, "Python format executes in python3 and round-trips every nasty value (" + err.toStdString() + ")");

        // Keyword and non-identifier keys / command names
        const QJsonObject oddKeys{{"class", "inv"}, {"from", "a"}, {"x-um", 1.5}, {"normal", true}};
        const QString oddLine = app::ActionEcho::formatPython("bad-cmd", oddKeys);
        const QString oddCmdLine = app::ActionEcho::formatPython("call", {{"k", "v"}});
        check(oddLine.startsWith("ov.call(\"bad-cmd\", **{"), "Python falls back to ov.call and **dict for odd names/keys");
        check(oddCmdLine.startsWith("ov.call(\"call\","), "Python avoids colliding with Client.call method");
        const QString oddScript = tmp.filePath("check_odd.py");
        QFile f2(oddScript);
        f2.open(QIODevice::WriteOnly | QIODevice::Text);
        const QString src2 =
            "import json\n"
            "class FakeOv:\n"
            "    def call(self, name, **kw): return (name, kw)\n"
            "ov = FakeOv()\n"
            "c1, k1 = " + oddLine + "\n"
            "c2, k2 = " + oddCmdLine + "\n"
            "assert c1 == 'bad-cmd' and c2 == 'call'\n"
            "print(json.dumps({'k1': k1, 'k2': k2}, sort_keys=True))\n";
        f2.write(src2.toUtf8());
        f2.close();
        QByteArray out2, err2;
        const bool ok2 = runProcess(python3, {oddScript}, &out2, &err2);
        const QJsonObject r2 = QJsonDocument::fromJson(out2.trimmed()).object();
        check(ok2 && r2.value("k1").toObject() == oddKeys && r2.value("k2").toObject() == QJsonObject{{"k", "v"}},
              "Python odd command/key syntax executes and round-trips cleanly");

        // Control chars including NUL and U+2028/U+2029
        QString ctrl;
        ctrl += QChar(0x01);
        ctrl += QChar(0x1f);
        ctrl += QChar(0x7f);
        ctrl += QChar(0x2028);
        ctrl += QChar(0x2029);
        const QString ctrlLine = app::ActionEcho::formatPython("c", {{"s", ctrl}});
        QByteArray out3;
        const bool ok3 = runProcess(python3, {"-c",
            "class O:\n def c(self, **kw): return kw['s']\n"
            "ov=O()\n"
            "s=" + ctrlLine + "\n"
            "assert [ord(x) for x in s] == [0x01, 0x1f, 0x7f, 0x2028, 0x2029], repr(s)\n"
            "print('OK')\n"}, &out3);
        check(ok3 && out3.trimmed() == "OK", "Python escapes ASCII control chars and Unicode line separators");
    }

    // 4. Tcl formatting round-trip via real tclsh
    QString tclsh = QStandardPaths::findExecutable("tclsh", {"/opt/homebrew/opt/tcl-tk/bin", "/opt/homebrew/bin"});
    if (tclsh.isEmpty()) tclsh = QStandardPaths::findExecutable("tclsh");
    check(!tclsh.isEmpty(), "tclsh executable found for verification");
    if (!tclsh.isEmpty()) {
        const QString tclLine = app::ActionEcho::formatTcl("custom_cmd", nasty);
        check(!tclLine.contains('\n'), "Tcl output is single-line safe for QLineEdit");
        QTemporaryDir tmp;
        const QString script = tmp.filePath("check_tcl.tcl");
        QFile f(script);
        f.open(QIODevice::WriteOnly | QIODevice::Text);
        // Verify exact decoded values for every key without any variable/command substitution occurring
        const QString src =
            "proc custom_cmd {args} {\n"
            "    array set kv $args\n"
            "    if {$kv(-plain) ne \"analog\"} { error \"plain mismatch\" }\n"
            "    if {$kv(-spaces) ne \"hello  world\"} { error \"spaces mismatch\" }\n"
            "    if {$kv(-quotes) ne \"a\\\"b'c\\\"\\\"\\\"\"} { error \"quotes mismatch\" }\n"
            "    if {$kv(-backslash) ne \"c:\\\\dir\\\\file\\\\\"} { error \"backslash mismatch\" }\n"
            "    if {$kv(-dollar) ne \"\\$x \\${y} \\$\"} { error \"dollar mismatch\" }\n"
            "    if {$kv(-brackets) ne \"\\[puts BOOM\\] \\[a\\]\"} { error \"brackets mismatch\" }\n"
            "    if {$kv(-braces) ne \"\\{a\\} \\{unclosed \\}unopened\"} { error \"braces mismatch\" }\n"
            "    if {$kv(-newlines) ne \"row1\\nrow2\\r\\n\\tindented\\b\\f\\v\\a\"} { error \"newlines mismatch\" }\n"
            "    if {$kv(-unicode) ne \"" + QString::fromUtf8("café μm Ω 設計 😀") + "\"} { error \"unicode mismatch\" }\n"
            "    if {$kv(-empty) ne \"\"} { error \"empty mismatch\" }\n"
            "    if {$kv(-null_val) ne \"\"} { error \"null mismatch\" }\n"
            "    if {!$kv(-flag_true) || $kv(-flag_false)} { error \"bool mismatch\" }\n"
            "    if {$kv(-int_val) != 123 || $kv(-double_val) != 0.125} { error \"number mismatch\" }\n"
            "    if {[llength $kv(-list)] != 9} { error \"list length mismatch\" }\n"
            "    if {[lindex $kv(-list) 1] ne \"two  spaces\"} { error \"list spaces mismatch\" }\n"
            "    if {[lindex $kv(-list) 4] ne \"unbalanced \\{open\"} { error \"list brace mismatch\" }\n"
            "    if {[lindex $kv(-list) 6] ne \"-looks-like-flag\"} { error \"list flag mismatch\" }\n"
            "    if {[llength [lindex $kv(-list) 7]] != 4} { error \"nested list length mismatch\" }\n"
            "    if {[dict get [lindex $kv(-list) 8] \"k with space\"] ne \"\\$x \\[y\\] \\{z\\}\"} { error \"list dict mismatch\" }\n"
            "    if {[dict get $kv(-nested) \"quote\"] ne \"say \\\"hi\\\" and 'bye'\"} { error \"nested quote mismatch\" }\n"
            "    if {[dict get $kv(-nested) \"dollar_var\"] ne \"\\$env(HOME) \\${foo}\"} { error \"nested dollar mismatch\" }\n"
            "    if {[dict get $kv(-nested) \"brackets\"] ne \"\\[exit 1\\] and \\[expr 1+2\\]\"} { error \"nested brackets mismatch\" }\n"
            "    if {[dict get $kv(-nested) \"braces\"] ne \"unbalanced \\{ and \\} and \\{\\}\"} { error \"nested braces mismatch\" }\n"
            "    if {[dict get $kv(-nested) \"unicode\"] ne \"" + QString::fromUtf8("μm Ω 中文 😀") + "\"} { error \"nested unicode mismatch\" }\n"
            "    puts OK\n"
            "}\n"
            + tclLine + "\n";
        f.write(src.toUtf8());
        f.close();
        QByteArray out, err;
        const bool ok = runProcess(tclsh, {script}, &out, &err);
        check(ok && out.trimmed() == "OK", "Tcl format evaluates safely in tclsh and round-trips every nasty value (" + err.toStdString() + ")");

        // Also confirm empty array / object render cleanly and odd command/flag names quote safely
        const QString emptyContainers = app::ActionEcho::formatTcl("bad cmd", {{"empty_arr", QJsonArray{}}, {"empty_obj", QJsonObject{}}, {"odd key", "v"}});
        const QString src2 =
            "proc {bad cmd} {args} {\n"
            "    if {[dict get $args -empty_arr] ne {}} { error \"empty arr\" }\n"
            "    if {[dict size [dict get $args -empty_obj]] != 0} { error \"empty obj\" }\n"
            "    if {[dict get $args \"-odd key\"] ne \"v\"} { error \"odd key\" }\n"
            "    puts OK\n"
            "}\n"
            + emptyContainers + "\n";
        const QString script2 = tmp.filePath("check_tcl2.tcl");
        QFile f2(script2);
        f2.open(QIODevice::WriteOnly | QIODevice::Text);
        f2.write(src2.toUtf8());
        f2.close();
        QByteArray out2, err2;
        const bool ok2 = runProcess(tclsh, {script2}, &out2, &err2);
        check(ok2 && out2.trimmed() == "OK", "Tcl quotes odd command/flag names and handles empty containers (" + err2.toStdString() + ")");
    }

    // 5. ActionEchoBar live updates, format switching, read-only preview, and clipboard copy
    {
        app::ActionEchoBar bar;
        check(bar.format() == app::EchoFormat::Tcl && bar.previewField()->isReadOnly(), "ActionEchoBar defaults to Tcl and preview is read-only");
        check(!bar.copyButton()->isEnabled() && !bar.copy(), "ActionEchoBar disables copy when empty");

        int formatChanges = 0, copySignals = 0;
        QString lastCopied;
        QObject::connect(&bar, &app::ActionEchoBar::formatChanged, [&](app::EchoFormat) { ++formatChanges; });
        QObject::connect(&bar, &app::ActionEchoBar::copied, [&](const QString& t) { ++copySignals; lastCopied = t; });

        bar.setCommand("cell_create", {{"library", "analog"}, {"cell", "amp $1"}});
        check(bar.commandText() == app::ActionEcho::formatTcl("cell_create", {{"library", "analog"}, {"cell", "amp $1"}}), "ActionEchoBar shows live Tcl");
        check(bar.copyButton()->isEnabled(), "ActionEchoBar enables Copy when non-empty");

        bar.formatSelector()->setCurrentIndex(bar.formatSelector()->findData(static_cast<int>(app::EchoFormat::Python)));
        check(bar.format() == app::EchoFormat::Python && formatChanges == 1, "switching selector to Python updates format");
        check(bar.commandText() == "ov.cell_create(cell=\"amp $1\", library=\"analog\")", "ActionEchoBar switches live preview to Python");

        bar.setFormat(app::EchoFormat::Json);
        check(bar.format() == app::EchoFormat::Json && formatChanges == 2, "setFormat to JSON updates selector");
        check(bar.commandText() == R"(cell_create {"cell":"amp $1","library":"analog"})", "ActionEchoBar switches live preview to JSON");

        bar.copyButton()->click();
        check(copySignals == 1 && lastCopied == bar.commandText() && QGuiApplication::clipboard()->text() == bar.commandText(),
              "Copy button copies preview text to clipboard");

        bar.clear();
        check(bar.commandText().isEmpty() && !bar.copyButton()->isEnabled() && !bar.copy(), "clear() empties preview and disables Copy");
    }

    // 6. exportJournalScript validated with python3 -m py_compile and tclsh syntax + fail-closed check
    {
        app::JournalEntry e1{1, 1000, "cell_create", {{"library", "analog"}, {"cell", "amp"}}, true, "", false};
        app::JournalEntry e2{2, 2000, "cell_list", {{"library", "analog"}}, true, "", true};
        app::JournalEntry e3{3, 3000, "bad_cmd", nasty, false, "failed line 1\nline 2", false};
        const QList<app::JournalEntry> entries{e1, e2, e3};

        QString err;
        const QString pyNoRo = app::exportJournalScript(entries, app::EchoFormat::Python, false, &err);
        check(err.isEmpty() && pyNoRo.contains("ov.cell_create(") && !pyNoRo.contains("ov.cell_list(") && pyNoRo.contains("# [failed:"),
              "Python export skips read-only and comments failed entries");
        const QString pyWithRo = app::exportJournalScript(entries, app::EchoFormat::Python, true, &err);
        check(err.isEmpty() && pyWithRo.contains("ov.cell_list("), "Python export includes read-only when requested");

        QTemporaryDir tmp;
        const QString pyPath = tmp.filePath("exported.py");
        QFile pf(pyPath);
        pf.open(QIODevice::WriteOnly | QIODevice::Text);
        pf.write(pyWithRo.toUtf8());
        pf.close();
        QByteArray pyErr;
        check(runProcess(python3, {"-m", "py_compile", pyPath}, nullptr, &pyErr),
              "python3 -m py_compile accepts exported Python script (" + pyErr.toStdString() + ")");

        // Empty Python script still compiles (emits pass)
        const QString pyEmpty = app::exportJournalScript({}, app::EchoFormat::Python, false, &err);
        const QString pyEmptyPath = tmp.filePath("empty.py");
        QFile pef(pyEmptyPath);
        pef.open(QIODevice::WriteOnly | QIODevice::Text);
        pef.write(pyEmpty.toUtf8());
        pef.close();
        check(err.isEmpty() && runProcess(python3, {"-m", "py_compile", pyEmptyPath}), "empty exported Python script compiles");

        const QString tclScript = app::exportJournalScript(entries, app::EchoFormat::Tcl, false, &err);
        check(err.isEmpty() && tclScript.contains("cell_create -cell \"amp\" -library \"analog\"") &&
                  !tclScript.contains("cell_list") && tclScript.contains("# [failed:"),
              "Tcl export skips read-only and comments failed entries");
        if (!tclsh.isEmpty()) {
            const QString tclPath = tmp.filePath("exported.tcl");
            QFile tf(tclPath);
            tf.open(QIODevice::WriteOnly | QIODevice::Text);
            tf.write(("info complete {" + tclScript + "}\n").toUtf8());
            // Run with a stub cell_create so real execution succeeds!
            QFile tfRun(tmp.filePath("run.tcl"));
            tfRun.open(QIODevice::WriteOnly | QIODevice::Text);
            tfRun.write(("proc cell_create {args} { puts OK }\n" + tclScript).toUtf8());
            tfRun.close();
            tf.close();
            QByteArray tout, terr;
            check(runProcess(tclsh, {tmp.filePath("run.tcl")}, &tout, &terr) && tout.trimmed() == "OK",
                  "exported Tcl script executes cleanly in tclsh (" + terr.toStdString() + ")");
        }

        const QString jsonl = app::exportJournalScript(entries, app::EchoFormat::Json, true, &err);
        std::vector<app::JournalEntry> reparsed;
        QString parseErr;
        check(err.isEmpty() && app::CommandJournal::parseJsonl(jsonl, &reparsed, &parseErr) && reparsed.size() == 3,
              "JSONL export parses back through CommandJournal::parseJsonl");

        // Fail closed on empty command name, and verify *error clears on a subsequent successful export
        QList<app::JournalEntry> bad{app::JournalEntry{1, 0, "   ", {}, true, "", false}};
        QString badErr;
        const QString badOut = app::exportJournalScript(bad, app::EchoFormat::Tcl, true, &badErr);
        check(badOut.isEmpty() && badErr.contains("entry 1"), "exportJournalScript fails closed on empty command name");
        const QString clearedOk = app::exportJournalScript({e1}, app::EchoFormat::Tcl, false, &badErr);
        check(badErr.isEmpty() && clearedOk.contains("cell_create"), "exportJournalScript clears stale error on success");
    }

    // 7. Ciw format switcher, Record UI actions toggle, copy/save, journal attachment, and backward compatibility without journal
    {
        QTemporaryDir tmp;
        const QString ws = tmp.filePath("openvlsi.libs");
        const QString libPath = tmp.filePath("analog.oalib");
        app::Session session(ws);
        app::Ciw ciw(session);  // no journal attached: backward-compatible mode

        check(ciw.echoFormat() == app::EchoFormat::Json, "Ciw defaults to JSON format");
        check(!ciw.recordUiActions(), "Ciw defaults to Record UI actions off");
        check(ciw.journal() == nullptr, "Ciw works without a journal");

        // Every QPushButton in Ciw has a registered api command (test_api requirement)
        bool allButtonsMapped = true;
        for (QPushButton* b : ciw.findChildren<QPushButton*>()) {
            const QString api = b->property("api").toString();
            if (api.isEmpty() || !session.registry().find(api)) allButtonsMapped = false;
        }
        check(allButtonsMapped, "every Ciw button maps to a registered command");

        check(session.call("library_create", {{"library", "analog"}, {"path", libPath}}).ok, "library_create");
        check(session.call("cell_list", {{"library", "analog"}}).ok, "browsing cell_list");
        check(ciw.logText().contains("library_create") && !ciw.logText().contains("cell_list"),
              "Ciw echoes mutating command and skips read-only browsing by default");

        // Switch format to Tcl and toggle Record UI actions on
        ciw.setEchoFormat(app::EchoFormat::Tcl);
        ciw.setRecordUiActions(true);
        check(ciw.echoFormat() == app::EchoFormat::Tcl && ciw.recordUiActions(), "Ciw setters update format and Record UI actions");
        check(session.call("cell_create", {{"library", "analog"}, {"cell", "inv"}}).ok, "cell_create in Tcl mode");
        check(session.call("cell_list", {{"library", "analog"}}).ok, "cell_list with Record UI actions on");
        check(ciw.logText().contains("cell_create -cell \"inv\" -library \"analog\""), "Ciw echoes mutating command in Tcl");
        check(ciw.logText().contains("cell_list -library \"analog\""), "Ciw echoes read-only command when Record UI actions is on");

        // Switch format to Python and verify echo + export (including double spaces preserved in logText)
        ciw.setEchoFormat(app::EchoFormat::Python);
        check(session.call("cell_create", {{"library", "analog"}, {"cell", "nand2"}}).ok, "cell_create in Python mode");
        check(ciw.logText().contains("ov.cell_create(cell=\"nand2\", library=\"analog\")"), "Ciw echoes mutating command in Python");
        session.call("cell_create", {{"library", "analog"}, {"cell", "a  b"}});
        check(ciw.logText().contains("ov.cell_create(cell=\"a  b\", library=\"analog\")"), "Ciw preserves consecutive spaces in echoed log");

        QString err;
        check(ciw.copyScript(app::EchoFormat::Python, true, &err) && QGuiApplication::clipboard()->text().contains("ov.cell_list("),
              "Ciw copyScript exports Python with read-only commands");
        const QString savedPy = tmp.filePath("ciw_script.py");
        check(ciw.saveScript(savedPy, app::EchoFormat::Python, false, &err) && runProcess(python3, {"-m", "py_compile", savedPy}),
              "Ciw saveScript writes compilable Python script without journal");
        check(!ciw.saveScript(tmp.filePath("no_such_dir/x.py"), app::EchoFormat::Python, false, &err) && !err.isEmpty(),
              "Ciw saveScript fails closed on missing parent directory");

        // Commands registered by Ciw work via Session::call
        check(session.call("ciw_set_format", {{"format", "tcl"}}).ok && ciw.echoFormat() == app::EchoFormat::Tcl, "ciw_set_format command");
        check(session.call("ciw_record_ui", {{"enabled", false}}).ok && !ciw.recordUiActions(), "ciw_record_ui command");
        check(!session.call("ciw_set_format", {{"format", "perl"}}).ok, "ciw_set_format rejects invalid format");
        const cmd::Result copiedCmd = session.call("ciw_copy_log", {{"format", "python"}, {"include_read_only", true}});
        check(copiedCmd.ok && copiedCmd.value.toObject().value("text").toString() == QGuiApplication::clipboard()->text() &&
                  copiedCmd.value.toObject().value("text").toString().contains("ov.cell_list("),
              "ciw_copy_log copies and returns matching Python script");
        const QString cmdSavedPy = tmp.filePath("ciw_cmd_script.py");
        check(session.call("ciw_save_script", {{"path", cmdSavedPy}, {"format", "python"}}).ok &&
                  runProcess(python3, {"-m", "py_compile", cmdSavedPy}),
              "ciw_save_script writes compilable Python script");

        // UI controls drive format / recordUiActions and emit signals once per change
        int ciwFmtSignals = 0, ciwRoSignals = 0;
        QObject::connect(&ciw, &app::Ciw::echoFormatChanged, [&](app::EchoFormat) { ++ciwFmtSignals; });
        QObject::connect(&ciw, &app::Ciw::recordUiActionsChanged, [&](bool) { ++ciwRoSignals; });
        auto* fmtBox = ciw.findChild<QComboBox*>();
        auto* roBox = ciw.findChild<QCheckBox*>();
        check(fmtBox && roBox, "Ciw exposes format selector and Record UI actions checkbox");
        if (fmtBox && roBox) {
            fmtBox->setCurrentIndex(fmtBox->findData(static_cast<int>(app::EchoFormat::Python)));
            roBox->setChecked(true);
            check(ciw.echoFormat() == app::EchoFormat::Python && ciwFmtSignals == 1 &&
                      ciw.recordUiActions() && ciwRoSignals == 1,
                  "Ciw toolbar controls update state and emit signals once");
        }

        // Empty CIW refuses empty JSONL copy via ciw_copy_log
        {
            QTemporaryDir emptyTmp;
            app::Session emptySession(emptyTmp.filePath("empty.libs"));
            app::Ciw emptyCiw(emptySession);
            const cmd::Result emptyCopy = emptySession.call("ciw_copy_log", {{"format", "json"}});
            check(!emptyCopy.ok && emptyCopy.error.contains("no commands"), "ciw_copy_log refuses empty JSONL log");
        }

        // Attach a CommandJournal and confirm Ciw exports from it
        app::CommandJournal journal;
        journal.attachSession(&session);
        ciw.setJournal(&journal);
        check(ciw.journal() == &journal, "Ciw attaches journal");
        check(session.call("cell_create", {{"library", "analog"}, {"cell", "nor2"}}).ok, "cell_create recorded in journal");
        QString journalErr;
        const QString fromJournal = ciw.exportScript(app::EchoFormat::Tcl, false, &journalErr);
        check(journalErr.isEmpty() && fromJournal.contains("cell_create -cell \"nor2\" -library \"analog\"") && !fromJournal.contains("\"inv\""),
              "Ciw exports directly from attached CommandJournal without duplicating local entries");
        // Verify journal destruction clears QPointer safely
        {
            app::CommandJournal tempJournal;
            ciw.setJournal(&tempJournal);
        }
        check(ciw.journal() == nullptr, "Ciw safely nulls journal pointer if journal is destroyed");
    }

    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
