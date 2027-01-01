#include "app/calculator_panel.h"
#include "app/theme.h"

#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextCursor>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>

namespace app {
namespace {

bool validMemName(const QString& name) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    return re.match(name).hasMatch();
}

QString formatWaveSummary(const sim::Wave& w) {
    if (w.scalar()) {
        const auto v = w.y.front();
        const QString unit = w.unit.empty() ? QString() : QStringLiteral(" ") + QString::fromStdString(w.unit);
        if (v.imag() == 0.0) return QString::fromStdString(sim::si(v.real())) + unit;
        return QString::fromStdString(sim::si(v.real())) +
               (v.imag() < 0 ? QStringLiteral(" - j") : QStringLiteral(" + j")) +
               QString::fromStdString(sim::si(std::abs(v.imag()))) + unit;
    }
    return QStringLiteral("Waveform (%1 pts, %2)")
        .arg(w.x.size())
        .arg(w.scale.empty() ? QStringLiteral("x") : QString::fromStdString(w.scale));
}

QStringList signalHintsFromPlots(const std::vector<sim::Plot>& plots) {
    QStringList out;
    for (const sim::Plot& p : plots) {
        const std::string& nm = p.name;
        for (size_t i = 1; i < p.vectors.size(); ++i) {
            const QString vec = QString::fromStdString(p.vectors[i]);
            QString access;
            if (nm == "Transient Analysis") access = vec.startsWith("i(") ? "IT" : "VT";
            else if (nm == "AC Analysis") access = vec.startsWith("i(") ? "IF" : "VF";
            else if (nm == "DC transfer characteristic") access = vec.startsWith("i(") ? "IDC" : "VDC";
            else if (nm == "Operating Point") access = vec.startsWith("i(") ? "IOP" : "VOP";
            else if (nm == "Stability Analysis") { out.append(QStringLiteral("STB(%1)").arg(vec)); continue; }
            else if (nm == "SP Analysis" && vec.startsWith("s_")) {
                const QStringList ps = vec.mid(2).split('_');
                if (ps.size() == 2) out.append(QStringLiteral("SP(%1, %2)").arg(ps[0], ps[1]));
                continue;
            }
            if (!access.isEmpty() && vec.size() > 3 && vec.endsWith(')')) {
                out.append(QStringLiteral("%1(%2)").arg(access, vec.mid(2, vec.size() - 3)));
            }
        }
    }
    out.removeDuplicates();
    return out;
}

bool writeBytesAtomic(const QString& path, const QByteArray& bytes, QString* error) {
    if (path.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Path is empty.");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("Could not open '%1': %2").arg(path, f.errorString());
        return false;
    }
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (error) *error = QStringLiteral("Could not save '%1': %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

}  // namespace

// ---- CalculatorStore ----

CalculatorStore::CalculatorStore(QObject* parent) : QObject(parent) {
    loadBuiltInTemplates();
}

void CalculatorStore::loadBuiltInTemplates() {
    templates_ = {
        {QStringLiteral("Gain (dB)"), QStringLiteral("AC"), QStringLiteral("dB20(VF(out) / VF(in))"), QStringLiteral("Small-signal voltage gain in dB"), true},
        {QStringLiteral("Bandwidth (-3 dB)"), QStringLiteral("AC"), QStringLiteral("bandwidth(VF(out), 3)"), QStringLiteral("-3 dB cutoff frequency"), true},
        {QStringLiteral("Phase Margin"), QStringLiteral("Stability"), QStringLiteral("phaseMargin(STB(loopgain))"), QStringLiteral("Loop stability phase margin (deg)"), true},
        {QStringLiteral("Rise Time (10-90%)"), QStringLiteral("Time"), QStringLiteral("riseTime(VT(out), 10, 90)"), QStringLiteral("10% to 90% rising transition"), true},
        {QStringLiteral("Settling Time (1%)"), QStringLiteral("Time"), QStringLiteral("settlingTime(VT(out), 1)"), QStringLiteral("Time to settle within 1%"), true},
        {QStringLiteral("Slew Rate"), QStringLiteral("Time"), QStringLiteral("slewRate(VT(out))"), QStringLiteral("Rising/falling transition slope"), true},
        {QStringLiteral("THD (%)"), QStringLiteral("Periodic"), QStringLiteral("thd(VH(out))"), QStringLiteral("Total harmonic distortion percent"), true},
        {QStringLiteral("S11 Return Loss"), QStringLiteral("RF"), QStringLiteral("dB20(SP(1, 1))"), QStringLiteral("Input reflection magnitude in dB"), true},
        {QStringLiteral("RMS Noise (Total)"), QStringLiteral("Noise"), QStringLiteral("VNTOT(out)"), QStringLiteral("Total integrated output noise"), true},
        {QStringLiteral("Signal SNR (dB)"), QStringLiteral("Signal"), QStringLiteral("snr(VT(out))"), QStringLiteral("Single-tone signal-to-noise ratio"), true},
    };
}

bool CalculatorStore::setMemory(const QString& name, const QString& expression, const QString& comment,
                                const QString& lastValueText, QString* error) {
    const QString n = name.trimmed();
    const QString e = expression.trimmed();
    if (!validMemName(n)) {
        if (error) *error = QStringLiteral("Memory name must match [A-Za-z_][A-Za-z0-9_]*.");
        return false;
    }
    if (e.isEmpty()) {
        if (error) *error = QStringLiteral("Memory expression cannot be empty.");
        return false;
    }
    // Temporarily check for cycles against existing memories.
    QList<MemoryEntry> backup = memories_;
    bool found = false;
    for (MemoryEntry& m : memories_) {
        if (m.name == n) {
            m.expression = e;
            m.comment = comment;
            m.lastValueText = lastValueText;
            found = true;
            break;
        }
    }
    if (!found) memories_.append({n, e, lastValueText, comment});
    QString expanded;
    if (!expandMemories(QStringLiteral("@") + n, &expanded, error)) {
        memories_ = std::move(backup);
        return false;
    }
    emit changed();
    return true;
}

const MemoryEntry* CalculatorStore::findMemory(const QString& name) const {
    for (const MemoryEntry& m : memories_) {
        if (m.name == name) return &m;
    }
    return nullptr;
}

bool CalculatorStore::removeMemory(const QString& name) {
    for (int i = 0; i < memories_.size(); ++i) {
        if (memories_[i].name == name) {
            memories_.removeAt(i);
            emit changed();
            return true;
        }
    }
    return false;
}

bool CalculatorStore::expandMemories(const QString& expr, QString* out, QString* error) const {
    static const QRegularExpression re(QStringLiteral("[@$]([A-Za-z_][A-Za-z0-9_]*)"));
    std::function<bool(const QString&, QSet<QString>&, int, QString*)> expand =
        [&](const QString& in, QSet<QString>& active, int depth, QString* dst) -> bool {
        if (depth > 32) {
            if (error) *error = QStringLiteral("Memory expansion exceeded maximum depth.");
            return false;
        }
        QString res;
        int last = 0;
        auto it = re.globalMatch(in);
        while (it.hasNext()) {
            const auto match = it.next();
            res += in.mid(last, match.capturedStart() - last);
            const QString nm = match.captured(1);
            const MemoryEntry* m = findMemory(nm);
            if (!m) {
                if (error) *error = QStringLiteral("Unknown calculator memory '%1'.").arg(nm);
                return false;
            }
            if (active.contains(nm)) {
                if (error) *error = QStringLiteral("Circular calculator memory reference '@%1'.").arg(nm);
                return false;
            }
            active.insert(nm);
            QString inner;
            const bool ok = expand(m->expression, active, depth + 1, &inner);
            active.remove(nm);
            if (!ok) return false;
            res += QStringLiteral("(") + inner + QStringLiteral(")");
            last = static_cast<int>(match.capturedEnd());
        }
        res += in.mid(last);
        *dst = std::move(res);
        return true;
    };

    QSet<QString> active;
    QString expanded;
    if (!expand(expr, active, 0, &expanded)) return false;
    if (out) *out = std::move(expanded);
    return true;
}

bool CalculatorStore::addTemplate(const CalcTemplate& tpl, QString* error) {
    const QString nm = tpl.name.trimmed();
    if (nm.isEmpty() || tpl.expression.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Template name and expression are required.");
        return false;
    }
    for (CalcTemplate& t : templates_) {
        if (t.name == nm) {
            t = tpl;
            t.builtIn = false;
            emit changed();
            return true;
        }
    }
    CalcTemplate copy = tpl;
    copy.name = nm;
    copy.builtIn = false;
    templates_.append(copy);
    emit changed();
    return true;
}

bool CalculatorStore::removeTemplate(const QString& name) {
    for (int i = 0; i < templates_.size(); ++i) {
        if (templates_[i].name == name && !templates_[i].builtIn) {
            templates_.removeAt(i);
            emit changed();
            return true;
        }
    }
    return false;
}

void CalculatorStore::push(const QString& expr) {
    const QString e = expr.trimmed();
    if (e.isEmpty()) return;
    stack_.append(e);
    emit changed();
}

QString CalculatorStore::pop() {
    if (stack_.isEmpty()) return {};
    const QString top = stack_.takeLast();
    emit changed();
    return top;
}

bool CalculatorStore::dup() {
    if (stack_.isEmpty()) return false;
    stack_.append(stack_.last());
    emit changed();
    return true;
}

bool CalculatorStore::swap() {
    if (stack_.size() < 2) return false;
    std::swap(stack_[stack_.size() - 1], stack_[stack_.size() - 2]);
    emit changed();
    return true;
}

bool CalculatorStore::combineBinaryOp(const QString& op, QString* error) {
    if (stack_.size() < 2) {
        if (error) *error = QStringLiteral("Stack needs at least 2 expressions for '%1'.").arg(op);
        return false;
    }
    const QString b = stack_.takeLast();
    const QString a = stack_.takeLast();
    stack_.append(QStringLiteral("(%1) %2 (%3)").arg(a, op, b));
    emit changed();
    return true;
}

bool CalculatorStore::applyUnaryFunc(const QString& funcName, QString* error) {
    if (stack_.isEmpty()) {
        if (error) *error = QStringLiteral("Stack is empty.");
        return false;
    }
    const QString top = stack_.takeLast();
    stack_.append(QStringLiteral("%1(%2)").arg(funcName.trimmed(), top));
    emit changed();
    return true;
}

void CalculatorStore::clearStack() {
    stack_.clear();
    emit changed();
}

void CalculatorStore::recordHistory(const QString& expr, const QString& resultText, bool ok) {
    history_.prepend({expr, resultText, ok});
    while (history_.size() > kMaxHistory) history_.removeLast();
    emit changed();
}

QJsonObject CalculatorStore::toJson() const {
    QJsonArray memArr;
    for (const MemoryEntry& m : memories_) {
        memArr.append(QJsonObject{
            {QStringLiteral("name"), m.name}, {QStringLiteral("expression"), m.expression},
            {QStringLiteral("lastValueText"), m.lastValueText}, {QStringLiteral("comment"), m.comment},
        });
    }
    QJsonArray tplArr;
    for (const CalcTemplate& t : templates_) {
        if (t.builtIn) continue;
        tplArr.append(QJsonObject{
            {QStringLiteral("name"), t.name}, {QStringLiteral("category"), t.category},
            {QStringLiteral("expression"), t.expression}, {QStringLiteral("description"), t.description},
        });
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), kCalculatorStoreSchemaVersion},
        {QStringLiteral("memories"), memArr},
        {QStringLiteral("templates"), tplArr},
        {QStringLiteral("stack"), QJsonArray::fromStringList(stack_)},
    };
}

bool CalculatorStore::fromJson(const QJsonObject& obj, QString* error) {
    const QJsonValue verVal = obj.value(QStringLiteral("schemaVersion"));
    if (!verVal.isDouble() || verVal.toInt(-1) != kCalculatorStoreSchemaVersion) {
        if (error) *error = QStringLiteral("Unsupported or missing calculator schemaVersion.");
        return false;
    }
    CalculatorStore tmp;
    if (obj.value(QStringLiteral("memories")).isArray()) {
        const QJsonArray arr = obj.value(QStringLiteral("memories")).toArray();
        for (const QJsonValue& v : arr) {
            if (!v.isObject()) {
                if (error) *error = QStringLiteral("Memory entry must be an object.");
                return false;
            }
            const QJsonObject o = v.toObject();
            if (!tmp.setMemory(o.value(QStringLiteral("name")).toString(),
                               o.value(QStringLiteral("expression")).toString(),
                               o.value(QStringLiteral("comment")).toString(),
                               o.value(QStringLiteral("lastValueText")).toString(), error)) {
                return false;
            }
        }
    }
    if (obj.value(QStringLiteral("templates")).isArray()) {
        const QJsonArray arr = obj.value(QStringLiteral("templates")).toArray();
        for (const QJsonValue& v : arr) {
            if (!v.isObject()) {
                if (error) *error = QStringLiteral("Template entry must be an object.");
                return false;
            }
            const QJsonObject o = v.toObject();
            CalcTemplate t;
            t.name = o.value(QStringLiteral("name")).toString();
            t.category = o.value(QStringLiteral("category")).toString(QStringLiteral("Custom"));
            t.expression = o.value(QStringLiteral("expression")).toString();
            t.description = o.value(QStringLiteral("description")).toString();
            if (!tmp.addTemplate(t, error)) return false;
        }
    }
    if (obj.value(QStringLiteral("stack")).isArray()) {
        const QJsonArray arr = obj.value(QStringLiteral("stack")).toArray();
        for (const QJsonValue& v : arr) {
            if (!v.isString()) {
                if (error) *error = QStringLiteral("Stack entry must be a string.");
                return false;
            }
            tmp.stack_.append(v.toString());
        }
    }
    memories_ = std::move(tmp.memories_);
    templates_ = std::move(tmp.templates_);
    stack_ = std::move(tmp.stack_);
    emit changed();
    return true;
}

bool CalculatorStore::saveJsonFile(const QString& path, QString* error) const {
    return writeBytesAtomic(path, QJsonDocument(toJson()).toJson(QJsonDocument::Indented), error);
}

bool CalculatorStore::loadJsonFile(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Could not open '%1': %2").arg(path, f.errorString());
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("Invalid calculator JSON: %1").arg(pe.errorString());
        return false;
    }
    return fromJson(doc.object(), error);
}

// ---- CalculatorPanel ----

CalculatorPanel::CalculatorPanel(QWidget* parent) : QWidget(parent), store_(new CalculatorStore(this)), ownsStore_(true) {
    buildUi();
}

CalculatorPanel::CalculatorPanel(CalculatorStore* store, QWidget* parent)
    : QWidget(parent), store_(store ? store : new CalculatorStore(this)), ownsStore_(store == nullptr) {
    buildUi();
}

void CalculatorPanel::buildUi() {
    setAccessibleName(QStringLiteral("Calculator panel"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // Top context DB bar
    auto* dbBar = new QHBoxLayout();
    dbLabelWidget_ = new QLabel(QStringLiteral("DB: (none)"), this);
    plotKindsLabel_ = new QLabel(QString(), this);
    signalCombo_ = new QComboBox(this);
    signalCombo_->setAccessibleName(QStringLiteral("Insert signal"));
    signalCombo_->setMinimumWidth(160);
    auto* insertSigBtn = new QPushButton(QStringLiteral("Insert Signal"), this);
    dbBar->addWidget(dbLabelWidget_);
    dbBar->addWidget(plotKindsLabel_);
    dbBar->addStretch(1);
    dbBar->addWidget(signalCombo_);
    dbBar->addWidget(insertSigBtn);
    root->addLayout(dbBar);

    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // Left: expression buffer + keypad
    auto* left = new QWidget(splitter);
    auto* leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 4, 0);
    exprEdit_ = new QPlainTextEdit(left);
    exprEdit_->setAccessibleName(QStringLiteral("Expression buffer"));
    exprEdit_->setFont(QFont(QStringLiteral("Menlo")));
    exprEdit_->setMaximumHeight(96);
    exprEdit_->setPlaceholderText(QStringLiteral("Enter expression, e.g. dB20(VF(out) / VF(in)) or @gain + 3"));
    parenLabel_ = new QLabel(QString(), left);
    leftLay->addWidget(new QLabel(QStringLiteral("Expression:"), left));
    leftLay->addWidget(exprEdit_);
    leftLay->addWidget(parenLabel_);

    auto* grid = new QGridLayout();
    grid->setSpacing(4);
    const QStringList keys = {
        "7","8","9","/","(",")",
        "4","5","6","*","^",",",
        "1","2","3","-","f","p",
        "0",".","+","n","u","m",
        "k","meg","g","@","Bksp","Clear",
        "Push","Pop","Swap","Dup","Eval",""
    };
    for (int i = 0; i < keys.size(); ++i) {
        const QString& k = keys[i];
        if (k.isEmpty()) continue;
        auto* btn = new QPushButton(k, left);
        btn->setMinimumWidth(52);
        btn->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        grid->addWidget(btn, i / 6, i % 6);
        connect(btn, &QPushButton::clicked, this, [this, k] {
            if (k == QStringLiteral("Clear")) exprEdit_->clear();
            else if (k == QStringLiteral("Bksp")) exprEdit_->textCursor().deletePreviousChar();
            else if (k == QStringLiteral("Push")) store_->push(expression());
            else if (k == QStringLiteral("Pop")) { const QString v = store_->pop(); if (!v.isEmpty()) setExpression(v); }
            else if (k == QStringLiteral("Swap")) store_->swap();
            else if (k == QStringLiteral("Dup")) store_->dup();
            else if (k == QStringLiteral("Eval")) evaluateExpression(expression());
            else insertText(k);
        });
    }
    leftLay->addLayout(grid);
    leftLay->addStretch(1);

    // Right: tabbed assistant
    tabs_ = new QTabWidget(splitter);

    // Functions tab
    auto* funcPage = new QWidget(tabs_);
    auto* fLay = new QVBoxLayout(funcPage);
    funcSearch_ = new QLineEdit(funcPage);
    funcSearch_->setAccessibleName(QStringLiteral("Search functions"));
    funcSearch_->setPlaceholderText(QStringLiteral("Search functions by name, group, or description..."));
    funcTree_ = new QTreeWidget(funcPage);
    funcTree_->setHeaderHidden(true);
    funcTree_->setAccessibleName(QStringLiteral("Function catalog"));
    funcDoc_ = new QLabel(QStringLiteral("Select a function for details; double-click to insert."), funcPage);
    funcDoc_->setWordWrap(true);
    fLay->addWidget(funcSearch_);
    fLay->addWidget(funcTree_, 1);
    fLay->addWidget(funcDoc_);
    tabs_->addTab(funcPage, QStringLiteral("Functions"));

    // Stack tab
    auto* stackPage = new QWidget(tabs_);
    auto* sLay = new QVBoxLayout(stackPage);
    stackList_ = new QListWidget(stackPage);
    stackList_->setAccessibleName(QStringLiteral("Stack"));
    sLay->addWidget(stackList_, 1);
    auto* opRow = new QHBoxLayout();
    for (const QString& op : {"+","-","*","/","^"}) {
        auto* b = new QPushButton(op, stackPage);
        opRow->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, op] {
            QString err;
            if (!store_->combineBinaryOp(op, &err)) resultLabel_->setText(err);
        });
    }
    auto* clrStack = new QPushButton(QStringLiteral("Clear"), stackPage);
    opRow->addWidget(clrStack);
    connect(clrStack, &QPushButton::clicked, store_, &CalculatorStore::clearStack);
    sLay->addLayout(opRow);
    tabs_->addTab(stackPage, QStringLiteral("Stack"));

    // Memories tab
    auto* memPage = new QWidget(tabs_);
    auto* mLay = new QVBoxLayout(memPage);
    memTable_ = new QTableWidget(0, 4, memPage);
    memTable_->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Expression"), QStringLiteral("Value"), QStringLiteral("Comment")});
    memTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    auto* mRow = new QHBoxLayout();
    memNameEdit_ = new QLineEdit(memPage);
    memNameEdit_->setPlaceholderText(QStringLiteral("name"));
    memCommentEdit_ = new QLineEdit(memPage);
    memCommentEdit_->setPlaceholderText(QStringLiteral("comment"));
    auto* storeBtn = new QPushButton(QStringLiteral("Store Current"), memPage);
    auto* delMemBtn = new QPushButton(QStringLiteral("Delete"), memPage);
    mRow->addWidget(memNameEdit_);
    mRow->addWidget(memCommentEdit_);
    mRow->addWidget(storeBtn);
    mRow->addWidget(delMemBtn);
    mLay->addWidget(memTable_, 1);
    mLay->addLayout(mRow);
    tabs_->addTab(memPage, QStringLiteral("Memories"));

    // Templates tab
    auto* tplPage = new QWidget(tabs_);
    auto* tLay = new QVBoxLayout(tplPage);
    tplFilter_ = new QLineEdit(tplPage);
    tplFilter_->setPlaceholderText(QStringLiteral("Filter templates..."));
    tplList_ = new QListWidget(tplPage);
    auto* tRow = new QHBoxLayout();
    auto* insTpl = new QPushButton(QStringLiteral("Insert"), tplPage);
    auto* addTpl = new QPushButton(QStringLiteral("Save Current…"), tplPage);
    tRow->addWidget(insTpl);
    tRow->addWidget(addTpl);
    tLay->addWidget(tplFilter_);
    tLay->addWidget(tplList_, 1);
    tLay->addLayout(tRow);
    tabs_->addTab(tplPage, QStringLiteral("Templates"));

    // Derivation tab
    derivEdit_ = new QPlainTextEdit(tabs_);
    derivEdit_->setReadOnly(true);
    derivEdit_->setFont(QFont(QStringLiteral("Menlo")));
    derivEdit_->setAccessibleName(QStringLiteral("Derivation steps"));
    tabs_->addTab(derivEdit_, QStringLiteral("Derivation"));

    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    left->setMinimumWidth(360);
    root->addWidget(splitter, 1);

    // Bottom readout + action buttons
    auto* bot = new QHBoxLayout();
    resultLabel_ = new QLabel(QStringLiteral("Ready"), this);
    resultLabel_->setAccessibleName(QStringLiteral("Result"));
    resultLabel_->setFont(QFont(QStringLiteral("Menlo")));
    copyBtn_ = new QPushButton(QStringLiteral("Copy"), this);
    outBtn_ = new QPushButton(QStringLiteral("Add to Outputs"), this);
    plotBtn_ = new QPushButton(QStringLiteral("Plot"), this);
    evalBtn_ = new QPushButton(QStringLiteral("Evaluate"), this);
    evalBtn_->setDefault(true);
    bot->addWidget(resultLabel_, 1);
    bot->addWidget(copyBtn_);
    bot->addWidget(outBtn_);
    bot->addWidget(plotBtn_);
    bot->addWidget(evalBtn_);
    root->addLayout(bot);

    // Connections
    connect(insertSigBtn, &QPushButton::clicked, this, [this] {
        if (!signalCombo_->currentText().isEmpty()) insertText(signalCombo_->currentText());
    });
    connect(exprEdit_, &QPlainTextEdit::textChanged, this, [this] { refreshParenIndicator(); });
    connect(funcSearch_, &QLineEdit::textChanged, this, [this](const QString& q) { rebuildFunctionTree(q); });
    connect(funcTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (it && it->parent()) funcDoc_->setText(it->data(0, Qt::UserRole).toString());
    });
    connect(funcTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        if (it && it->parent()) insertText(it->text(0) + QStringLiteral("("));
    });
    connect(storeBtn, &QPushButton::clicked, this, [this] {
        QString err;
        if (!store_->setMemory(memNameEdit_->text(), expression(), memCommentEdit_->text(), lastResultText_, &err)) {
            resultLabel_->setText(err);
        }
    });
    connect(delMemBtn, &QPushButton::clicked, this, [this] {
        const int r = memTable_->currentRow();
        if (r >= 0 && memTable_->item(r, 0)) store_->removeMemory(memTable_->item(r, 0)->text());
    });
    connect(tplFilter_, &QLineEdit::textChanged, this, [this] { refreshTemplates(); });
    connect(insTpl, &QPushButton::clicked, this, [this] {
        if (auto* it = tplList_->currentItem()) setExpression(it->data(Qt::UserRole).toString());
    });
    connect(tplList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        setExpression(it->data(Qt::UserRole).toString());
    });
    connect(addTpl, &QPushButton::clicked, this, [this] {
        const QString nm = QInputDialog::getText(this, QStringLiteral("Save Template"), QStringLiteral("Template name:"));
        if (nm.isEmpty()) return;
        QString err;
        store_->addTemplate({nm, QStringLiteral("Custom"), expression(), QStringLiteral("User template"), false}, &err);
    });
    connect(evalBtn_, &QPushButton::clicked, this, [this] { evaluateExpression(expression()); });
    connect(plotBtn_, &QPushButton::clicked, this, [this] {
        if (!expression().isEmpty()) emit plotRequested(expression());
    });
    connect(outBtn_, &QPushButton::clicked, this, [this] {
        if (!expression().isEmpty()) emit addOutputRequested(QStringLiteral("calc_out"), expression());
    });
    connect(copyBtn_, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(expression()); });
    connect(store_, &CalculatorStore::changed, this, [this] {
        refreshStack();
        refreshMemories();
        refreshTemplates();
    });
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { applyTheme(); });

    rebuildFunctionTree({});
    refreshStack();
    refreshMemories();
    refreshTemplates();
    applyTheme();
}

void CalculatorPanel::setPlots(const std::vector<sim::Plot>& plots, const QString& dbLabel) {
    ownedPlots_ = plots;
    lookup_ = sim::resultsLookup(ownedPlots_);
    dbLabel_ = dbLabel.isEmpty() ? QStringLiteral("loaded run") : dbLabel;
    dbLabelWidget_->setText(QStringLiteral("DB: %1").arg(dbLabel_));
    QStringList names;
    for (const sim::Plot& p : ownedPlots_) names.append(QString::fromStdString(p.name));
    plotKindsLabel_->setText(names.isEmpty() ? QString() : QStringLiteral("[%1]").arg(names.join(QStringLiteral(", "))));
    signalCombo_->clear();
    signalCombo_->addItems(signalHintsFromPlots(ownedPlots_));
}

void CalculatorPanel::setLookup(sim::Lookup lookup, const QStringList& signalHints, const QString& dbLabel) {
    ownedPlots_.clear();
    lookup_ = std::move(lookup);
    dbLabel_ = dbLabel.isEmpty() ? QStringLiteral("custom") : dbLabel;
    dbLabelWidget_->setText(QStringLiteral("DB: %1").arg(dbLabel_));
    plotKindsLabel_->clear();
    signalCombo_->clear();
    signalCombo_->addItems(signalHints);
}

void CalculatorPanel::setExpression(const QString& expr) {
    exprEdit_->setPlainText(expr);
}

QString CalculatorPanel::expression() const {
    return exprEdit_->toPlainText().trimmed();
}

void CalculatorPanel::insertText(const QString& text) {
    exprEdit_->insertPlainText(text);
    exprEdit_->setFocus();
}

QString CalculatorPanel::parenBalanceWarning() const {
    int bal = 0;
    for (QChar ch : expression()) {
        if (ch == '(') ++bal;
        else if (ch == ')') --bal;
        if (bal < 0) return QStringLiteral("Unmatched ')' in expression.");
    }
    if (bal > 0) return QStringLiteral("%1 unclosed '(' in expression.").arg(bal);
    return {};
}

void CalculatorPanel::refreshParenIndicator() {
    const QString w = parenBalanceWarning();
    parenLabel_->setText(w);
    parenLabel_->setStyleSheet(w.isEmpty() ? QString() : QStringLiteral("color: %1;").arg(Theme::current().warn.name()));
}

bool CalculatorPanel::evaluateExpression(const QString& expr, bool recordHistory,
                                         sim::Wave* outWave, QString* outText, QString* outError) {
    const QString raw = expr.trimmed();
    if (raw.isEmpty()) {
        lastOk_ = false;
        lastError_ = QStringLiteral("Expression is empty.");
        lastResultText_.clear();
        resultLabel_->setText(lastError_);
        if (outError) *outError = lastError_;
        return false;
    }
    QString expanded;
    QString memErr;
    if (!store_->expandMemories(raw, &expanded, &memErr)) {
        lastOk_ = false;
        lastError_ = memErr;
        lastResultText_.clear();
        derivEdit_->clear();
        resultLabel_->setText(lastError_);
        resultLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().fail.name()));
        if (recordHistory) store_->recordHistory(raw, lastError_, false);
        if (outError) *outError = lastError_;
        emit expressionEvaluated(raw, false, lastError_);
        return false;
    }
    sim::Lookup activeLookup = lookup_;
    if (!activeLookup) {
        activeLookup = [](const std::string& k, const std::string& n) -> sim::Wave {
            throw std::runtime_error("no simulation results loaded for " + k + "(" + n + ")");
        };
    }
    try {
        std::vector<std::string> steps;
        const sim::Wave w = sim::evaluate(expanded.toStdString(), activeLookup, &steps);
        lastOk_ = true;
        lastError_.clear();
        lastResultText_ = formatWaveSummary(w);
        QStringList sl;
        for (const std::string& s : steps) sl.append(QString::fromStdString(s));
        derivEdit_->setPlainText(sl.join('\n'));
        resultLabel_->setText(lastResultText_);
        resultLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().pass.name()));
        if (outWave) *outWave = w;
        if (outText) *outText = lastResultText_;
        if (recordHistory) store_->recordHistory(raw, lastResultText_, true);
        emit expressionEvaluated(raw, true, lastResultText_);
        return true;
    } catch (const std::exception& ex) {
        lastOk_ = false;
        lastError_ = QString::fromUtf8(ex.what());
        lastResultText_.clear();
        resultLabel_->setText(lastError_);
        resultLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().fail.name()));
        if (recordHistory) store_->recordHistory(raw, lastError_, false);
        if (outError) *outError = lastError_;
        emit expressionEvaluated(raw, false, lastError_);
        return false;
    }
}

QString CalculatorPanel::derivationText() const {
    return derivEdit_->toPlainText();
}

void CalculatorPanel::setFunctionFilter(const QString& filter) {
    funcSearch_->setText(filter);
}

void CalculatorPanel::rebuildFunctionTree(const QString& filter) {
    funcTree_->clear();
    const QString q = filter.trimmed().toLower();
    std::map<QString, QTreeWidgetItem*> groups;
    for (const sim::Function& f : sim::functions()) {
        const QString nm = QString::fromUtf8(f.name);
        const QString gr = QString::fromUtf8(f.group);
        const QString desc = QString::fromUtf8(f.sentence);
        const QString args = QString::fromUtf8(f.args);
        if (!q.isEmpty() && !nm.toLower().contains(q) && !gr.toLower().contains(q) && !desc.toLower().contains(q)) {
            continue;
        }
        QTreeWidgetItem*& grp = groups[gr];
        if (!grp) grp = new QTreeWidgetItem(funcTree_, {gr});
        auto* item = new QTreeWidgetItem(grp, {nm});
        item->setData(0, Qt::UserRole, QStringLiteral("%1(%2)\nUnit: %3\n%4").arg(nm, args, QString::fromUtf8(f.unit), desc));
    }
    funcTree_->expandAll();
}

int CalculatorPanel::visibleFunctionCount() const {
    int count = 0;
    for (int i = 0; i < funcTree_->topLevelItemCount(); ++i) {
        count += funcTree_->topLevelItem(i)->childCount();
    }
    return count;
}

void CalculatorPanel::refreshStack() {
    stackList_->clear();
    const QStringList& st = store_->stack();
    for (int i = 0; i < st.size(); ++i) {
        stackList_->addItem(QStringLiteral("[%1] %2").arg(i).arg(st[i]));
    }
}

void CalculatorPanel::refreshMemories() {
    const auto& mems = store_->memories();
    memTable_->setRowCount(mems.size());
    for (int i = 0; i < mems.size(); ++i) {
        memTable_->setItem(i, 0, new QTableWidgetItem(mems[i].name));
        memTable_->setItem(i, 1, new QTableWidgetItem(mems[i].expression));
        memTable_->setItem(i, 2, new QTableWidgetItem(mems[i].lastValueText));
        memTable_->setItem(i, 3, new QTableWidgetItem(mems[i].comment));
    }
}

void CalculatorPanel::refreshTemplates() {
    tplList_->clear();
    const QString q = tplFilter_->text().trimmed().toLower();
    for (const CalcTemplate& t : store_->templates()) {
        if (!q.isEmpty() && !t.name.toLower().contains(q) && !t.category.toLower().contains(q) && !t.description.toLower().contains(q)) continue;
        auto* it = new QListWidgetItem(QStringLiteral("[%1] %2 — %3").arg(t.category, t.name, t.expression), tplList_);
        it->setData(Qt::UserRole, t.expression);
        it->setToolTip(t.description);
    }
}

void CalculatorPanel::applyTheme() {
    refreshParenIndicator();
    if (lastOk_) resultLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().pass.name()));
    else if (!lastError_.isEmpty()) resultLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().fail.name()));
}

QJsonObject CalculatorPanel::stateJson() const {
    return QJsonObject{
        {QStringLiteral("db"), dbLabel_},
        {QStringLiteral("expression"), expression()},
        {QStringLiteral("last_ok"), lastOk_},
        {QStringLiteral("last_result"), lastResultText_},
        {QStringLiteral("last_error"), lastError_},
        {QStringLiteral("visible_functions"), visibleFunctionCount()},
        {QStringLiteral("stack_size"), store_->stack().size()},
        {QStringLiteral("memory_count"), store_->memories().size()},
    };
}

CalculatorDialog::CalculatorDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Calculator"));
    auto* lay = new QVBoxLayout(this);
    panel_ = new CalculatorPanel(this);
    resize(820, 580);  // (all its tabs in sight)
    lay->addWidget(panel_, 1);
    auto* row = new QHBoxLayout();
    row->addStretch(1);
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(closeBtn);
    lay->addLayout(row);
}

}  // namespace app
