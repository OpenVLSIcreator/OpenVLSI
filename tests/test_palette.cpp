// test_palette: offscreen tests for CommandPalette (fuzzy ranking, category prefix filtering, inline badge/detail data,
// keyboard navigation, footer slot on CommandForm) and CommandJournal (recording, JSONL round-trip, fail-closed parsing
// with line numbers, read-only filtering, replay summary & stopOnError, and journal_* commands).
#include "app/command_journal.h"
#include "app/palette.h"
#include "app/theme.h"

#include <QScreen>
#include <QApplication>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>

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
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("palette test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    {
        std::printf("CommandPalette: ranking, prefixes, delegate, keyboard\n");
        QString ran;
        std::vector<app::CommandPalette::Entry> entries = {
            {"cell_create", "Creates a new cell in a library.", "console", [&] { ran = "cell_create"; }},
            {"cell_list", "Lists all cells in a library.", "console", [&] { ran = "cell_list"; }, app::CommandPalette::Category::Command},
            {"amp schematic", "analog/amp/schematic (schematic)", "schematic", [&] { ran = "amp schematic"; }},
            app::CommandPalette::Entry::object("analog/inv", "Inverter cell object in analog", [&] { ran = "analog/inv"; }),
            app::CommandPalette::Entry::doc("User Guide: DRC", "How to run design rule checks", [&] { ran = "User Guide: DRC"; }),
            app::CommandPalette::Entry::setting("Theme mode", "Switch between dark, light, and auto", [&] { ran = "Theme mode"; }),
            {"cell", "Exact short title test", "console", [&] { ran = "cell"; }, app::CommandPalette::Category::Command},
        };
        app::CommandPalette palette(entries);
        palette.show();
        qapp.processEvents();

        const auto allStats = palette.filterStats();
        check(allStats.total == 7 && allStats.matched == 7 && allStats.prefix.isEmpty(), "plain empty query shows all entries");
        check(allStats.commands == 3 && allStats.views == 1 && allStats.objects == 1 && allStats.docs == 1 && allStats.settings == 1,
              "Auto resolves legacy icons (console->command, schematic->view) and explicit categories are counted");
        check(palette.rowCount() == 7 && palette.itemAt(0)->title == "cell_create" && palette.itemAt(-1) == nullptr && palette.itemAt(7) == nullptr,
              "rowCount and itemAt bounds check cleanly");

        // Ranking: exact > prefix > substring > fuzzy > detail
        palette.setQuery("cell");
        const QStringList cellHits = palette.shown();
        check(cellHits.size() == 4 && cellHits[0] == "cell", "exact title match ranks first");
        check(cellHits.indexOf("cell_list") >= 1 && cellHits.indexOf("cell_create") >= 1 && cellHits[3] == "analog/inv",
              "prefix title matches beat detail-only match (analog/inv)");
        palette.setQuery("celcre");
        check(palette.shown().value(0) == "cell_create", "fuzzy subsequence matches cell_create");
        palette.setQuery("zzzz_no_match");
        check(palette.shown().isEmpty() && palette.filterStats().matched == 0, "non-matching query yields empty list");

        // Category prefixes
        palette.setQuery(">");
        check(palette.filterStats().prefix == ">" && palette.filterStats().matched == 3 && palette.shown().contains("cell_create") && !palette.shown().contains("amp schematic"),
              "> filters to commands only");
        palette.setQuery(">list");
        check(palette.shown() == QStringList{"cell_list"}, ">list narrows commands");
        palette.setQuery("@");
        check(palette.filterStats().prefix == "@" && palette.filterStats().views == 1 && palette.filterStats().objects == 1 && palette.shown().size() == 2,
              "@ filters to views and objects");
        palette.setQuery("@inv");
        check(palette.shown() == QStringList{"analog/inv"}, "@inv finds matching object");
        palette.setQuery("?");
        check(palette.filterStats().prefix == "?" && palette.shown() == QStringList{"User Guide: DRC"}, "? filters to docs");
        palette.setQuery("  # theme");
        check(palette.filterStats().prefix == "#" && palette.shown() == QStringList{"Theme mode"}, "# filters to settings (handles whitespace)");

        // Inline badge & detail data + real delegate paint (both themes)
        palette.setQuery("");
        auto* list = palette.findChild<QListWidget*>();
        check(list && list->count() == 7, "QListWidget holds all filtered rows");
        check(list->item(0)->data(Qt::UserRole + 1).toString() == "Command" && list->item(0)->data(Qt::UserRole + 2).toString().contains("Creates"),
              "row stores inline badge label and short description");
        check(list->item(2)->data(Qt::UserRole + 1).toString() == "Command" && list->item(3)->data(Qt::UserRole + 1).toString() == "View" &&
                  list->item(4)->data(Qt::UserRole + 1).toString() == "Object" && list->item(5)->data(Qt::UserRole + 1).toString() == "Doc" &&
                  list->item(6)->data(Qt::UserRole + 1).toString() == "Setting",
              "all five category badges are populated, the commands before the rest");
        QImage darkImg(640, 320, QImage::Format_ARGB32_Premultiplied);
        darkImg.fill(Qt::transparent);
        list->render(&darkImg);
        app::Theme::apply(qapp, app::Theme::Mode::Light);
        QImage lightImg(640, 320, QImage::Format_ARGB32_Premultiplied);
        lightImg.fill(Qt::transparent);
        list->render(&lightImg);
        check(darkImg != lightImg, "delegate renders differently under dark and light themes");
        app::Theme::apply(qapp, app::Theme::Mode::Dark);

        // Keyboard Up/Down/Return/Esc
        auto* edit = palette.findChild<QLineEdit*>();
        check(edit != nullptr, "query QLineEdit exists");
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
        QApplication::sendEvent(edit, &down);
        check(list->currentRow() == 1, "Down advances selection");
        QKeyEvent up(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
        QApplication::sendEvent(edit, &up);
        check(list->currentRow() == 0, "Up moves selection back");
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(edit, &enter);
        check(ran == "cell_create" && palette.result() == QDialog::Accepted, "Return activates current entry and accepts dialog");

        app::CommandPalette paletteEsc(entries);
        paletteEsc.show();
        qapp.processEvents();
        auto* editEsc = paletteEsc.findChild<QLineEdit*>();
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(editEsc, &esc);
        check(paletteEsc.result() == QDialog::Rejected, "Esc rejects palette dialog");

        // A form of more fields than fit scrolls them, each at its full height; its text is what a person needs
        {
            QJsonObject many;
            for (int k = 0; k < 40; ++k) many[QString("field_%1").arg(k)] = QJsonObject{{"type", k % 2 ? "string" : "boolean"}, {"description", "what this one is for, in a few words that say so"}};
            many["pdk_root"] = QJsonObject{{"type", "string"}};
            cmd::Command c;
            c.name = "gds_check";
            c.description = "Checks a file. Returns {much: to a script}.";
            c.params = QJsonObject{{"type", "object"}, {"properties", many}};
            app::CommandForm form(c, {});
            form.show();
            QApplication::processEvents();
            bool whole = true;
            for (int k = 0; k < 40; ++k) whole = whole && form.field(QString("field_%1").arg(k))->height() >= form.field(QString("field_%1").arg(k))->sizeHint().height();
            QStringList said;
            for (const auto* l : form.findChildren<QLabel*>()) said << l->text();
            check(whole && form.height() <= form.screen()->availableGeometry().height(), "a long form's fields keep their height and scroll");
            check(form.windowTitle() == "GDS check" && said.contains("Checks a file.") && said.contains("PDK root"), "a form is titled and labelled in plain words");
        }

        // CommandForm footer slot hook
        cmd::Command dummy{"dummy", "Dummy command", cmd::object({{"name", cmd::param("string", "a name")}}),
                           [](cmd::Context&, const QJsonObject&) { return QJsonValue(true); }};
        app::CommandForm form(dummy, {});
        auto* footer = new QLabel("echo bar");
        form.setFooterWidget(footer);
        check(form.footerWidget() == footer, "CommandForm accepts optional footer widget");
        form.setFooterWidget(nullptr);
        check(form.footerWidget() == nullptr, "CommandForm clears footer widget cleanly");
    }

    {
        std::printf("CommandJournal: record, signals, JSONL round-trip, fail-closed, replay\n");
        app::CommandJournal journal;
        int recordedCount = 0, clearedCount = 0, loadedCount = -1;
        QObject::connect(&journal, &app::CommandJournal::recorded, [&](const app::JournalEntry&) { ++recordedCount; });
        QObject::connect(&journal, &app::CommandJournal::cleared, [&] { ++clearedCount; });
        QObject::connect(&journal, &app::CommandJournal::loaded, [&](int n) { loadedCount = n; });

        const auto e1 = journal.record("cell_create", {{"library", "a"}, {"cell", "inv"}}, true, {}, false, 1000);
        const auto e2 = journal.record("cell_list", {{"library", "a"}}, true, {}, true, 2000);
        const auto e3 = journal.record("view_create", {{"library", "a"}, {"cell", "inv"}, {"view", "schematic"}}, false, "missing type", false, 3000);
        check(e1.seq == 1 && e2.seq == 2 && e3.seq == 3 && recordedCount == 3, "monotonic seq and recorded signals");
        check(journal.entries(true).size() == 3 && journal.entries(false).size() == 2, "includeReadOnly filters correctly");
        check(journal.entries(false)[0].command == "cell_create" && journal.entries(false)[1].command == "view_create", "non-readOnly order preserved");

        const QString jsonlAll = journal.toJsonl(true);
        const QString jsonlWrite = journal.toJsonl(false);
        check(jsonlAll.split('\n', Qt::SkipEmptyParts).size() == 3 && jsonlWrite.split('\n', Qt::SkipEmptyParts).size() == 2, "JSONL line counts match");

        // Round-trip
        app::CommandJournal loaded;
        QString err;
        check(loaded.fromJsonl(jsonlAll, &err) && err.isEmpty(), "valid JSONL parses cleanly");
        const auto got = loaded.entries(true);
        check(got.size() == 3 && got[0].seq == 1 && got[0].timestampMs == 1000 && got[0].command == "cell_create" &&
                  got[0].args.value("cell").toString() == "inv" && got[1].readOnly && !got[2].ok && got[2].error == "missing type",
              "JSONL round-trip preserves all fields");
        const auto next = loaded.record("ping", {}, true, {}, true, 4000);
        check(next.seq == 4, "seq stays monotonic after loading JSONL");

        // Fail-closed malformed JSONL (with exact line numbers, leaving existing entries intact)
        const auto snap = journal.entries(true);
        check(!journal.fromJsonl("{\"command\":\"ok\"}\n{bad json\n", &err) && err.contains("line 2") && journal.entries(true).size() == snap.size(),
              "malformed JSON refused with line 2 and journal preserved (" + err.toStdString() + ")");
        check(!journal.fromJsonl("{\"command\":\"ok\"}\n\n[1,2,3]\n", &err) && err.contains("line 3") && journal.entries(true).size() == snap.size(),
              "non-object JSON line refused with line 3 (" + err.toStdString() + ")");
        check(!journal.fromJsonl("{\"args\":{}}\n", &err) && err.contains("line 1") && err.contains("command"),
              "missing command refused with line 1 (" + err.toStdString() + ")");
        check(!journal.fromJsonl("{\"command\":\"cell_list\",\"args\":\"oops\"}\n", &err) && err.contains("line 1") && err.contains("args"),
              "non-object args refused with line 1 (" + err.toStdString() + ")");
        check(!journal.fromJsonl("{\"command\":\"cell_list\",\"args\":[\"a\"]}\n", &err) && err.contains("line 1") && err.contains("args"),
              "array args refused with line 1 (" + err.toStdString() + ")");
        check(!journal.fromJsonl("{\"command\":\"cell_list\",\"seq\":-1}\n", &err) && err.contains("line 1") && err.contains("seq"),
              "negative seq refused with line 1 (" + err.toStdString() + ")");
        check(journal.fromJsonl(jsonlAll, &err) && loadedCount == 3, "loaded signal fires on valid fromJsonl");

        // Replay: includeReadOnly = false skips readOnly; stopOnError stops on first failure
        QStringList seen;
        auto sumSkip = journal.replay([&](const QString& cmd, const QJsonObject&, QString*) {
            seen << cmd;
            return QJsonObject{{"ran", cmd}};
        }, false, true);
        check(sumSkip.replayed == 2 && sumSkip.skipped == 1 && sumSkip.failed == 0 && sumSkip.failedLine == 0 &&
                  seen == QStringList({"cell_create", "view_create"}),
              "replay skips readOnly when includeReadOnly=false");

        seen.clear();
        auto sumAll = journal.replay([&](const QString& cmd, const QJsonObject&, QString*) {
            seen << cmd;
            return QJsonObject{{"ran", cmd}};
        }, true, true);
        check(sumAll.replayed == 3 && sumAll.skipped == 0 && sumAll.failed == 0 && seen.size() == 3,
              "replay includes readOnly when includeReadOnly=true");

        seen.clear();
        journal.record("after_fail", {}, true, {}, false, 5000);
        auto sumStop = journal.replay([&](const QString& cmd, const QJsonObject&, QString* rerr) {
            seen << cmd;
            if (cmd == "view_create") { *rerr = "boom"; return QJsonObject{}; }
            return QJsonObject{};
        }, false, true);
        check(sumStop.replayed == 1 && sumStop.skipped == 1 && sumStop.failed == 1 && sumStop.failedLine == 3 &&
                  sumStop.error == "boom" && seen == QStringList({"cell_create", "view_create"}),
              "replay stopOnError=true halts at line 3 with error summary");

        seen.clear();
        auto sumCont = journal.replay([&](const QString& cmd, const QJsonObject&, QString* rerr) {
            seen << cmd;
            if (cmd == "view_create") { *rerr = "boom"; return QJsonObject{}; }
            return QJsonObject{};
        }, false, false);
        check(sumCont.replayed == 2 && sumCont.skipped == 1 && sumCont.failed == 1 && sumCont.failedLine == 3 &&
                  seen == QStringList({"cell_create", "view_create", "after_fail"}),
              "replay stopOnError=false continues past failure");

        auto sumNull = journal.replay({}, false, true);
        check(sumNull.failed == 1 && !sumNull.error.isEmpty(), "null replay handler fails closed");

        journal.clear();
        check(journal.size(true) == 0 && clearedCount == 1, "clear empties journal and emits signal");
    }

    {
        std::printf("CommandJournal commands: dump, save, load, replay, clear\n");
        const QString ws = QString::fromStdString((dir / "openvlsi.libs").string());
        app::Session session(ws);
        app::CommandJournal journal;
        journal.attachSession(&session);
        app::addJournalCommands(session, &journal);

        const auto* dumpCmd = session.registry().find("journal_dump");
        check(dumpCmd && dumpCmd->readOnly, "journal_dump is registered as readOnly");
        for (const char* name : {"journal_replay", "journal_clear", "journal_save", "journal_load"}) {
            const auto* c = session.registry().find(name);
            check(c && !c->readOnly, std::string(name) + " is registered as writable");
        }

        const QString libPath = QString::fromStdString((dir / "ana.oalib").string());
        check(session.call("library_create", {{"library", "ana"}, {"path", libPath}}).ok, "library_create");
        check(session.call("cell_create", {{"library", "ana"}, {"cell", "buf"}}).ok, "cell_create");
        check(session.call("cell_list", {{"library", "ana"}}).ok, "cell_list (readOnly)");

        const auto dump = session.call("journal_dump", {{"include_read_only", false}});
        check(dump.ok && dump.value.toObject().value("count").toInt() == 2, "journal_dump excludes readOnly when asked");
        const QString saved = QString::fromStdString((dir / "saved.jsonl").string());
        check(session.call("journal_save", {{"path", saved}, {"include_read_only", true}}).ok, "journal_save writes JSONL file");
        check(!session.call("journal_save", {{"path", QString::fromStdString((dir / "missing_dir" / "out.jsonl").string())}}).ok,
              "journal_save fails closed on missing parent directory");
        check(!session.call("journal_load", {{"path", QString::fromStdString((dir / "nope.jsonl").string())}}).ok,
              "journal_load fails closed on missing file");

        const QString badPath = QString::fromStdString((dir / "bad.jsonl").string());
        {
            QFile f(badPath);
            f.open(QIODevice::WriteOnly | QIODevice::Text);
            f.write("{\"command\":\"cell_list\"}\n{\"args\":123}\n");
        }
        const auto badLoad = session.call("journal_load", {{"path", badPath}});
        check(!badLoad.ok && badLoad.error.contains("line 2"), "journal_load refuses malformed JSONL with line number");

        const auto goodLoad = session.call("journal_load", {{"path", saved}});
        check(goodLoad.ok && goodLoad.value.toObject().value("count").toInt() >= 3, "journal_load restores saved journal");

        // Replay inline JSONL onto a fresh cell
        const QString inlineJsonl =
            "{\"command\":\"cell_create\",\"args\":{\"library\":\"ana\",\"cell\":\"r1\"},\"readOnly\":false}\n"
            "{\"command\":\"cell_list\",\"args\":{\"library\":\"ana\"},\"readOnly\":true}\n"
            "{\"command\":\"cell_create\",\"args\":{\"library\":\"ana\",\"cell\":\"r2\"},\"readOnly\":false}\n";
        const auto rep = session.call("journal_replay", {{"jsonl", inlineJsonl}});
        const QJsonObject repObj = rep.value.toObject();
        check(rep.ok && repObj.value("replayed").toInt() == 2 && repObj.value("skipped").toInt() == 1 && repObj.value("failed").toInt() == 0,
              "journal_replay runs inline JSONL and skips readOnly");
        const auto cells = session.call("cell_list", {{"library", "ana"}}).value.toArray();
        check(cells.contains("r1") && cells.contains("r2"), "journal_replay actually mutated workspace");
        check(!session.call("journal_replay", {{"path", saved}, {"jsonl", inlineJsonl}}).ok, "journal_replay refuses both path and jsonl");
        const auto selfRep = session.call("journal_replay", {{"jsonl", "{\"command\":\"journal_replay\",\"args\":{}}\n"}});
        check(selfRep.ok && selfRep.value.toObject().value("failed").toInt() == 1 &&
                  selfRep.value.toObject().value("error").toString().contains("itself"),
              "journal_replay refuses recursive journal_replay entry");

        const auto clr = session.call("journal_clear");
        check(clr.ok && clr.value.toObject().value("cleared").toBool(), "journal_clear succeeds");
        check(journal.size(true) == 1 && journal.entries(true)[0].command == "journal_clear",
              "journal_clear emptied prior entries (only the emitted journal_clear event remains)");
    }

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
