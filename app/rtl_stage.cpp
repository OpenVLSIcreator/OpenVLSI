#include "app/rtl_stage.h"

#include "app/empty_hint.h"
#include "app/icons.h"
#include "app/theme.h"
#include "app/ui_commands.h"

#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

namespace {

class VerilogHighlighter : public QSyntaxHighlighter {
public:
    explicit VerilogHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {}

protected:
    void highlightBlock(const QString& text) override {
        const Theme& t = Theme::current();
        static const QRegularExpression keywords(
            "\\b(module|endmodule|input|output|inout|wire|reg|logic|assign|always|always_ff|always_comb|initial|begin|end|if|else|case|casez|casex|endcase|default|for|while|repeat|forever|function|endfunction|task|endtask|"
            "parameter|localparam|posedge|negedge|or|and|not|generate|endgenerate|genvar|integer|real|time|typedef|enum|struct|packed|signed|unsigned|interface|endinterface|package|endpackage|import)\\b");
        static const QRegularExpression numbers("(\\b\\d*'[sS]?[bBoOdDhH][0-9a-fA-FxXzZ_?]+\\b|\\b\\d[\\d_]*(\\.\\d+)?\\b)");
        static const QRegularExpression system("(?<![A-Za-z0-9_$])[$`][A-Za-z_][A-Za-z0-9_]*");
        static const QRegularExpression strings("\"[^\"]*\"");
        const auto paint = [&](const QRegularExpression& re, const QColor& colour, bool bold = false) {
            QTextCharFormat f;
            f.setForeground(colour);
            if (bold) f.setFontWeight(QFont::DemiBold);
            auto it = re.globalMatch(text);
            while (it.hasNext()) {
                const auto m = it.next();
                setFormat((int)m.capturedStart(), (int)m.capturedLength(), f);
            }
        };
        paint(keywords, t.via, true);
        paint(numbers, t.warn);
        paint(system, t.pass);
        paint(strings, t.warn);
        // Comments last: they cover what is inside them. A block comment runs across lines, by the block's state.
        QTextCharFormat comment;
        comment.setForeground(t.muted);
        setCurrentBlockState(0);
        int start = previousBlockState() == 1 ? 0 : -1;
        int from = 0;
        while (true) {
            if (start < 0) {
                const int line = (int)text.indexOf("//", from), block = (int)text.indexOf("/*", from);
                if (line >= 0 && (block < 0 || line < block)) {
                    setFormat(line, (int)text.size() - line, comment);
                    return;
                }
                if (block < 0) return;
                start = block;
                from = block + 2;
            }
            const int end = (int)text.indexOf("*/", start == 0 && previousBlockState() == 1 ? 0 : from);
            if (end < 0) {
                setFormat(start, (int)text.size() - start, comment);
                setCurrentBlockState(1);
                return;
            }
            setFormat(start, end + 2 - start, comment);
            from = end + 2;
            start = -1;
        }
    }
};

}  // namespace

void highlightVerilog(QTextDocument* document) { new VerilogHighlighter(document); }

RtlEditor::RtlEditor(Session& session, const QString& file, const QString& design, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), file_(file), design_(design) {
    setWindowTitle(file);
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* top = new QHBoxLayout();
    top->setContentsMargins(10, 6, 10, 6);
    status_ = new QLabel(central);
    status_->setAccessibleName("Status");
    auto* lintButton = new QPushButton("Check", central);
    auto* simulate = new QPushButton("Simulate…", central);
    auto* prove = new QPushButton("Prove", central);
    prove->setToolTip("Proves the design's assert statements for every input, or shows a waveform that breaks them");
    auto* board = new QPushButton("Try on a Board", central);
    board->setToolTip("Its own gates run here, with its inputs as switches and its outputs as lights");
    auto* implement = new QPushButton("Implement", central);
    top->addWidget(status_, 1);
    top->addWidget(lintButton);
    top->addWidget(simulate);
    top->addWidget(prove);
    top->addWidget(board);
    top->addWidget(implement);
    simulate->setEnabled(!design.isEmpty());
    implement->setEnabled(!design.isEmpty());
    prove->setEnabled(!design.isEmpty());
    board->setEnabled(!design.isEmpty());
    layout->addLayout(top);
    auto* split = new QSplitter(Qt::Vertical, central);
    editor_ = new QPlainTextEdit(split);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(12);
    editor_->setFont(mono);
    editor_->setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(' ') * 4);
    editor_->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor_->setAccessibleName("Verilog source");
    highlightVerilog(editor_->document());
    problems_ = new QListWidget(split);
    problems_->setAccessibleName("Problems");
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);
    setCentralWidget(central);
    setFocusProxy(editor_);

    QMenu* source = menuBar()->addMenu("&Source");
    source->addAction("Save", QKeySequence::Save, this, [this] { save(); });
    source->addAction("Check Syntax", QKeySequence("Ctrl+Shift+L"), this, [this] { lint(); });
    source->addAction("Insert Memory…", this, [this] { insertMemory(); });
    bindActions(this, {{"Save", "rtl_write"}, {"Check Syntax", "rtl_lint"}, {"Insert Memory…", "rtl_memories"}, {"Check", "rtl_lint"}, {"Simulate…", "test_run"}, {"Prove", "formal_prove"}, {"Implement", "flow_run"}, {"Try on a Board", "ui_fpga_workbench"}});
    connect(board, &QPushButton::clicked, this, [this] {
        save();
        status_->setText("Yosys is making gates of it…");
        status_->repaint();
        const cmd::Result r = session_.call("ui_fpga_workbench", {{"design", design_}, {"tab", 0}});
        status_->setText(r.ok ? QString() : r.error);
    });

    connect(lintButton, &QPushButton::clicked, this, [this] { lint(); });
    connect(implement, &QPushButton::clicked, this, [this] { if (save()) emit implementRequested(design_); });
    connect(prove, &QPushButton::clicked, this, [this] { if (save()) emit proveRequested(design_); });
    connect(simulate, &QPushButton::clicked, this, [this] { if (save()) emit simulateRequested(design_); });
    connect(problems_, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { goToLine(i->data(Qt::UserRole).toInt()); });
    connect(problems_, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) { goToLine(i->data(Qt::UserRole).toInt()); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { editor_->document()->markContentsDirty(0, editor_->document()->characterCount()); });
    const cmd::Result r = session_.call("rtl_read", {{"file", file}});
    if (r.ok) {
        editor_->setPlainText(r.value.toString());
        editor_->document()->setModified(false);
        status_->setText(QFileInfo(file).fileName() + (design.isEmpty() ? QString() : ", in " + design));
    } else {
        status_->setText(r.error);
    }
    // written by a script or a lesson: shown as it now is, unless something typed here is not saved
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject& args, const cmd::Result& done, bool) {
        if (name != "rtl_write" || !done.ok || modified() || args["file"].toString() != file_ || args["text"].toString() == text()) return;
        editor_->setPlainText(args["text"].toString());
        editor_->document()->setModified(false);
    });
}

// Verilog that places one of the processes' memories, at the cursor's line
void RtlEditor::insertMemory() {
    QStringList names, texts;
    for (const auto& p : session_.call("flow_platforms", {}).value.toArray()) {
        const QString platform = p.toObject()["name"].toString();
        for (const auto& v : session_.call("rtl_memories", {{"platform", platform}}).value.toArray()) {
            const QJsonObject m = v.toObject();
            const QString holds = m["words"].toInt() ? QString("%1 words of %2 bits").arg(m["words"].toInt()).arg(m["bits"].toInt()) : m["cell"].toString();
            names << QString("%1, %2 by %3 µm (%4, %5)").arg(holds).arg(m["width_um"].toDouble(), 0, 'f', 0).arg(m["height_um"].toDouble(), 0, 'f', 0).arg(m["cell"].toString(), platform);
            texts << m["instance"].toString();
        }
    }
    if (names.isEmpty()) return say("No process here comes with memories (its flow has to be installed too)");
    bool ok = false;
    const QString chosen = QInputDialog::getItem(this, "Insert Memory", "The memory (Implement places it, and Simulate brings its model):", names, 0, false, &ok);
    if (!ok) return;
    QTextCursor at = editor_->textCursor();
    at.movePosition(QTextCursor::StartOfBlock);
    at.insertText(texts[names.indexOf(chosen)]);
    say("Join its wires to your design; its data sheet says which pins to hold");
}

QString RtlEditor::text() const { return editor_->toPlainText(); }
void RtlEditor::setText(const QString& text) { editor_->setPlainText(text); editor_->document()->setModified(true); }
bool RtlEditor::modified() const { return editor_->document()->isModified(); }
QString RtlEditor::status() const { return status_->text(); }
void RtlEditor::say(const QString& text) { status_->setText(text); }
int RtlEditor::diagnosticCount() const { return problems_->count(); }
int RtlEditor::currentLine() const { return editor_->textCursor().blockNumber() + 1; }

void RtlEditor::goToLine(int line) {
    const QTextBlock block = editor_->document()->findBlockByNumber(line - 1);
    if (!block.isValid()) return;
    QTextCursor c(block);
    editor_->setTextCursor(c);
    editor_->centerCursor();
    editor_->setFocus();
}

bool RtlEditor::save() {
    if (!modified()) return true;
    const cmd::Result r = session_.call("rtl_write", {{"file", file_}, {"text", text()}});
    if (!r.ok) {
        status_->setText(r.error);
        return false;
    }
    editor_->document()->setModified(false);
    status_->setText("Saved");
    return true;
}

QJsonObject RtlEditor::lint() {
    if (!save()) return {};
    const QJsonObject args = design_.isEmpty() ? QJsonObject{{"verilog", QJsonArray{file_}}} : QJsonObject{{"design", design_}};
    const cmd::Result r = session_.call("rtl_lint", args);
    problems_->clear();
    const Theme& t = Theme::current();
    if (!r.ok) {
        status_->setText(r.error);
        status_->setStyleSheet(QString("color: %1;").arg(t.fail.name()));
        return {};
    }
    const QJsonObject o = r.value.toObject();
    for (const auto& v : o["diagnostics"].toArray()) {
        const QJsonObject d = v.toObject();
        auto* item = new QListWidgetItem(QString("%1:%2  %3").arg(QFileInfo(d["file"].toString()).fileName()).arg(d["line"].toInt()).arg(d["message"].toString()), problems_);
        item->setData(Qt::UserRole, d["line"].toInt());
        item->setForeground(d["severity"] == "error" ? t.fail : t.warn);
    }
    const int errors = o["errors"].toInt(), warnings = o["warnings"].toInt();
    status_->setText(o["clean"].toBool() ? (warnings ? QString("No errors, %1 warnings").arg(warnings) : QString("No errors")) : QString("%1 errors, %2 warnings").arg(errors).arg(warnings));
    status_->setStyleSheet(QString("color: %1;").arg((o["clean"].toBool() ? t.pass : t.fail).name()));
    return o;
}

RtlPanel::RtlPanel(Session& session, Actions actions, QWidget* parent) : QWidget(parent), session_(session), actions_(std::move(actions)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* fresh = new QPushButton("New design…", this);
    fresh->setIcon(icons::get("add"));
    fresh->setToolTip("A small working design and its test, to change into yours");
    fresh->setProperty("api", "rtl_design_new");
    connect(fresh, &QPushButton::clicked, this, [this] {
        const QString name = QInputDialog::getText(this, "New design", "Its name, which is its module's too:").trimmed();
        if (name.isEmpty()) return;
        const cmd::Result r = session_.call("rtl_design_new", {{"design", name}});
        if (!r.ok) return void(QMessageBox::warning(this, "New design", r.error));
        if (actions_.open) actions_.open(r.value.toObject()["verilog"].toArray()[0].toString(), name);
    });
    layout->addWidget(fresh);
    auto* example = new QPushButton("New from an example…", this);
    example->setIcon(icons::get("add"));
    example->setToolTip("A whole design that works, such as a RISC-V computer, to run, build and change");
    example->setProperty("api", "rtl_examples");
    connect(example, &QPushButton::clicked, this, [this] {
        const QJsonArray all = session_.call("rtl_examples").value.toArray();
        QStringList titles, taken;
        for (const auto& e : all) titles << e.toObject()["title"].toString() + ": " + e.toObject()["summary"].toString();
        bool ok = false;
        const QString chosen = QInputDialog::getItem(this, "New from an example", "Start from:", titles, 0, false, &ok);
        if (!ok || chosen.isEmpty()) return;
        const QString id = all[titles.indexOf(chosen)].toObject()["example"].toString();
        for (const auto& d : session_.call("rtl_design_list").value.toArray()) taken << d.toObject()["design"].toString();
        QString name = id;
        for (int k = 2; taken.contains(name); ++k) name = id + "_" + QString::number(k);
        const cmd::Result r = session_.call("rtl_design_new", {{"design", name}, {"example", id}});
        if (!r.ok) return void(QMessageBox::warning(this, "New from an example", r.error));
        if (actions_.open) actions_.open(r.value.toObject()["verilog"].toArray()[0].toString(), name);
    });
    layout->addWidget(example);
    auto* add = new QPushButton("Add existing Verilog…", this);
    add->setProperty("api", "rtl_design_set");
    connect(add, &QPushButton::clicked, this, [this] { if (actions_.addDesign) actions_.addDesign(); });
    layout->addWidget(add);
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    new EmptyHint(tree_, "No digital designs yet. New design… starts one from a small working example.");
    tree_->setAccessibleName("Digital designs");
    layout->addWidget(tree_, 1);
    const auto open = [this](QTreeWidgetItem* i) {
        if (const QString bare = i->data(0, Qt::UserRole + 2).toString(); !bare.isEmpty()) {
            const cmd::Result r = session_.call("rtl_testbench_new", {{"design", bare}});
            if (!r.ok) return void(QMessageBox::warning(this, "Write a first testbench", r.error));
            if (actions_.open) actions_.open(r.value.toObject()["testbenches"].toArray()[0].toString(), bare);
            return;
        }
        const QString file = i->data(0, Qt::UserRole).toString();
        if (!file.isEmpty() && actions_.open) actions_.open(file, i->data(0, Qt::UserRole + 1).toString());
    };
    connect(tree_, &QTreeWidget::itemActivated, this, open);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, open);
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject&, const cmd::Result&, bool) { if (name == "rtl_design_set" || name == "rtl_design_new" || name == "rtl_testbench_new" || name == "rtl_design_remove") refresh(); });
    refresh();
}

void RtlPanel::refresh() {
    const cmd::Result r = session_.call("rtl_design_list");
    if (!r.ok) return;
    tree_->clear();
    for (const auto& v : r.value.toArray()) {
        const QJsonObject d = v.toObject();
        auto* top = new QTreeWidgetItem(tree_, {d["design"].toString() == d["top"].toString() ? d["design"].toString() : d["design"].toString() + "  top " + d["top"].toString()});
        top->setExpanded(true);
        const auto files = [&](const char* key, const QString& suffix) {
            for (const auto& f : d[key].toArray()) {
                auto* item = new QTreeWidgetItem(top, {QFileInfo(f.toString()).fileName() + suffix});
                item->setToolTip(0, f.toString());
                item->setData(0, Qt::UserRole, f.toString());
                item->setData(0, Qt::UserRole + 1, d["design"].toString());
            }
        };
        files("verilog", QString());
        files("testbenches", "  testbench");
        if (d["testbenches"].toArray().isEmpty()) {
            auto* item = new QTreeWidgetItem(top, {"Write a first testbench…"});
            item->setToolTip(0, "From its ports: the clock runs, the reset is let go, the inputs change at random, and no output may be unknown");
            item->setData(0, Qt::UserRole + 2, d["design"].toString());
        }
    }
}

}  // namespace app
