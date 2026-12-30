#include "app/equiv_debug.h"

#include "app/empty_hint.h"

#include <QAbstractItemView>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QMap>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>

namespace app {

namespace {

bool fail(QString* error, const QString& message) {
    if (error) *error = message;
    return false;
}

bool validNodeKind(const QString& kind) {
    return kind == "input" || kind == "output" || kind == "register" ||
           kind == "gate" || kind == "cut" || kind == "blackbox";
}

bool isValidStatusValue(EquivStatus status) {
    switch (status) {
        case EquivStatus::Equivalent:
        case EquivStatus::NonEquivalent:
        case EquivStatus::Aborted:
        case EquivStatus::Unmapped:
        case EquivStatus::Error:
            return true;
    }
    return false;
}

bool checkAllowedKeys(const QJsonObject& obj, const QSet<QString>& allowed, const QString& context, QString* error) {
    for (const QString& key : obj.keys()) {
        if (!allowed.contains(key)) {
            return fail(error, QString("Unknown key '%1' in %2.").arg(key, context));
        }
    }
    return true;
}

bool readString(const QJsonObject& obj, const QString& key, bool required, const QString& context,
                QString* out, QString* error) {
    if (!obj.contains(key)) {
        if (required) return fail(error, QString("Missing required string '%1' in %2.").arg(key, context));
        *out = QString();
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isString()) return fail(error, QString("Field '%1' in %2 must be a string.").arg(key, context));
    *out = v.toString();
    return true;
}

bool readBool(const QJsonObject& obj, const QString& key, bool required, bool fallback, const QString& context,
              bool* out, QString* error) {
    if (!obj.contains(key)) {
        if (required) return fail(error, QString("Missing required boolean '%1' in %2.").arg(key, context));
        *out = fallback;
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) return fail(error, QString("Field '%1' in %2 must be a boolean.").arg(key, context));
    *out = v.toBool();
    return true;
}

bool readInt(const QJsonObject& obj, const QString& key, bool required, int fallback, const QString& context,
             int* out, QString* error) {
    if (!obj.contains(key)) {
        if (required) return fail(error, QString("Missing required integer '%1' in %2.").arg(key, context));
        *out = fallback;
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) return fail(error, QString("Field '%1' in %2 must be an integer.").arg(key, context));
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d ||
        d < static_cast<double>(std::numeric_limits<int>::min()) ||
        d > static_cast<double>(std::numeric_limits<int>::max())) {
        return fail(error, QString("Field '%1' in %2 must be a finite 32-bit integer.").arg(key, context));
    }
    *out = static_cast<int>(d);
    return true;
}

bool readFiniteDouble(const QJsonObject& obj, const QString& key, bool required, double fallback,
                      const QString& context, double* out, QString* error) {
    if (!obj.contains(key)) {
        if (required) return fail(error, QString("Missing required number '%1' in %2.").arg(key, context));
        *out = fallback;
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) return fail(error, QString("Field '%1' in %2 must be a number.").arg(key, context));
    const double d = v.toDouble();
    if (!std::isfinite(d)) return fail(error, QString("Field '%1' in %2 must be a finite number.").arg(key, context));
    *out = d;
    return true;
}

bool readStringList(const QJsonObject& obj, const QString& key, bool required, const QString& context,
                    QStringList* out, QString* error) {
    out->clear();
    if (!obj.contains(key)) {
        if (required) return fail(error, QString("Missing required string array '%1' in %2.").arg(key, context));
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isArray()) return fail(error, QString("Field '%1' in %2 must be an array of strings.").arg(key, context));
    const QJsonArray arr = v.toArray();
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isString()) {
            return fail(error, QString("Element %1 of '%2' in %3 must be a string.").arg(i).arg(key, context));
        }
        out->append(arr.at(i).toString());
    }
    return true;
}

QJsonArray toStringArray(const QStringList& list) {
    QJsonArray arr;
    for (const QString& s : list) arr.append(s);
    return arr;
}

bool isBitValue(int v) { return v == 0 || v == 1; }

bool isVerilogKeyword(const QString& word) {
    // Verilog-2001/2005 and common SystemVerilog keywords that must be escaped if used as identifiers.
    static const QSet<QString> keywords = {
        "accept_on", "alias", "always", "always_comb", "always_ff", "always_latch", "and", "assert",
        "assign", "assume", "automatic", "before", "begin", "bind", "bins", "binsof", "bit", "break",
        "buf", "bufif0", "bufif1", "byte", "case", "casex", "casez", "cell", "chandle", "checker",
        "class", "clocking", "cmos", "config", "const", "constraint", "context", "continue", "cover",
        "covergroup", "coverpoint", "cross", "deassign", "default", "defparam", "design", "disable",
        "dist", "do", "edge", "else", "end", "endcase", "endchecker", "endclass", "endclocking",
        "endconfig", "endfunction", "endgenerate", "endgroup", "endinterface", "endmodule", "endpackage",
        "endprimitive", "endprogram", "endproperty", "endspecify", "endsequence", "endtable", "endtask",
        "enum", "event", "eventually", "expect", "export", "extends", "extern", "final", "first_match",
        "for", "force", "foreach", "forever", "fork", "forkjoin", "function", "generate", "genvar",
        "global", "highz0", "highz1", "if", "iff", "ifnone", "ignore_bins", "illegal_bins", "implements",
        "implies", "import", "incdir", "include", "initial", "inout", "input", "inside", "instance",
        "int", "integer", "interconnect", "interface", "intersect", "join", "join_any", "join_none",
        "large", "let", "liblist", "library", "local", "localparam", "logic", "longint", "macromodule",
        "matches", "medium", "modport", "module", "nand", "negedge", "nettype", "new", "nexttime",
        "nmos", "nor", "noshowcancelled", "not", "notif0", "notif1", "null", "or", "output", "package",
        "packed", "parameter", "pmos", "posedge", "primitive", "priority", "program", "property",
        "protected", "pull0", "pull1", "pulldown", "pullup", "pulsestyle_ondetect", "pulsestyle_onevent",
        "pure", "rand", "randc", "randcase", "randsequence", "rcmos", "real", "realtime", "ref", "reg",
        "reject_on", "release", "repeat", "restrict", "return", "rnmos", "rpmos", "rtran", "rtranif0",
        "rtranif1", "s_always", "s_eventually", "s_nexttime", "s_until", "s_until_with", "scalared",
        "sequence", "shortint", "shortreal", "showcancelled", "signed", "small", "soft", "solve",
        "specify", "specparam", "static", "string", "strong", "strong0", "strong1", "struct", "super",
        "supply0", "supply1", "sync_accept_on", "sync_reject_on", "table", "tagged", "task", "this",
        "throughout", "time", "timeprecision", "timeunit", "tran", "tranif0", "tranif1", "tri", "tri0",
        "tri1", "triand", "trior", "trireg", "type", "typedef", "union", "unique", "unique0", "unsigned",
        "until", "until_with", "untyped", "use", "uwire", "var", "vectored", "virtual", "void", "wait",
        "wait_order", "wand", "weak", "weak0", "weak1", "while", "wildcard", "wire", "with", "within",
        "wor", "xnor", "xor"
    };
    return keywords.contains(word);
}

bool escapeVerilogStringLiteral(const QString& text, bool escapePercent, QString* out, QString* error) {
    QString escaped;
    escaped.reserve(text.size());
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        if (code < 0x20 || code == 0x7F) {
            return fail(error, QString("Text '%1' contains a control character that cannot be written to a Verilog string.").arg(text));
        }
        if (ch == '\\') escaped += "\\\\";
        else if (ch == '"') escaped += "\\\"";
        else if (escapePercent && ch == '%') escaped += "%%";
        else escaped += ch;
    }
    *out = escaped;
    return true;
}

QString sanitizeComment(const QString& text) {
    QString clean = text;
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    return clean;
}

QString sanitizeModuleSuffix(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        const ushort c = ch.unicode();
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (ok) out += ch;
        else if (out.isEmpty() || out.back() != '_') out += '_';
    }
    while (out.endsWith('_')) out.chop(1);
    if (out.isEmpty()) out = "point";
    return out;
}

QColor tintColor(const QColor& base, int alpha) {
    QColor c = base;
    c.setAlpha(alpha);
    return c;
}

QColor pickThemeColor(const QColor& token, Qt::GlobalColor fallback) {
    return token.isValid() ? token : QColor(fallback);
}

QString formatSourceText(const QString& file, int line) {
    if (file.isEmpty() || line <= 0) return QString();
    return QString("%1:%2").arg(QFileInfo(file).fileName()).arg(line);
}

QString pluralize(int count, const QString& singular, const QString& plural) {
    return count == 1 ? singular : plural;
}

QString buildCandidateReason(int tp, int fn, int fp, int totalPatterns, double score) {
    const int failing = tp + fn;
    if (tp == 0 && fp == 0) {
        return QString("Never mismatched across %1 %2.").arg(totalPatterns).arg(pluralize(totalPatterns, "pattern", "patterns"));
    }
    if (tp == 0 && fp > 0) {
        return QString("Mismatched on %1 passing %2, but explained 0 of %3 failing %4.")
            .arg(fp)
            .arg(pluralize(fp, "pattern", "patterns"))
            .arg(failing)
            .arg(pluralize(failing, "pattern", "patterns"));
    }
    if (fn == 0 && fp == 0) {
        return QString("Explains all %1 failing %2 with no false alarms.")
            .arg(failing)
            .arg(pluralize(failing, "pattern", "patterns"));
    }
    return QString("Explains %1 of %2 failing %3 with %4 false %5 (score %6).")
        .arg(tp)
        .arg(failing)
        .arg(pluralize(failing, "pattern", "patterns"))
        .arg(fp)
        .arg(pluralize(fp, "alarm", "alarms"))
        .arg(QString::number(score, 'f', 3));
}

QString nodeTagSummary(const LogicNode& node, bool hasPair) {
    QStringList tags;
    if (node.isSupportPoint) tags << "Support";
    if (node.isCutPoint) tags << "Cut";
    if (hasPair) tags << "Paired";
    return tags.join(", ");
}

QString buildSideTree(QTreeWidget* tree,
                      const QList<LogicNode>& nodes,
                      const EquivCone& cone,
                      bool goldenSide,
                      QMap<QString, QTreeWidgetItem*>* outItems) {
    tree->clear();
    outItems->clear();
    if (nodes.isEmpty()) return QString();

    QMap<QString, const LogicNode*> byId;
    QStringList order;
    for (const LogicNode& n : nodes) {
        byId.insert(n.id, &n);
        order.append(n.id);
    }

    // Roots first: outputs, then nodes with no fanouts, then registers, then any remaining (cycles).
    QStringList roots;
    for (const QString& id : order) {
        if (byId.value(id)->kind == "output") roots.append(id);
    }
    for (const QString& id : order) {
        const LogicNode* n = byId.value(id);
        if (n->kind != "output" && n->fanoutIds.isEmpty()) roots.append(id);
    }
    for (const QString& id : order) {
        if (byId.value(id)->kind == "register" && !roots.contains(id)) roots.append(id);
    }
    for (const QString& id : order) {
        if (!roots.contains(id)) roots.append(id);
    }

    QSet<QString> placed;
    std::function<void(const QString&, QTreeWidgetItem*)> addSubtree = [&](const QString& id, QTreeWidgetItem* parent) {
        if (placed.contains(id) || !byId.contains(id)) return;
        placed.insert(id);
        const LogicNode* node = byId.value(id);
        const QString pair = pairedNodeId(cone, goldenSide, id);
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
        item->setText(0, node->name);
        item->setText(1, node->kind);
        item->setText(2, node->cellType);
        item->setText(3, nodeTagSummary(*node, !pair.isEmpty()));
        item->setData(0, Qt::UserRole, id);
        item->setData(0, Qt::UserRole + 1, pair);
        item->setToolTip(0, pair.isEmpty() ? QString("%1 (unpaired)").arg(id)
                                           : QString("%1 <-> %2").arg(id, pair));
        if (!node->sourceFile.isEmpty() && node->sourceLine > 0) {
            item->setToolTip(1, formatSourceText(node->sourceFile, node->sourceLine));
        }
        outItems->insert(id, item);

        for (const QString& fanin : node->faninIds) {
            if (!placed.contains(fanin)) addSubtree(fanin, item);
        }
        item->setExpanded(true);
    };

    for (const QString& root : roots) {
        if (!placed.contains(root)) addSubtree(root, nullptr);
    }
    return order.first();
}

}  // namespace

QString equivStatusName(EquivStatus status) {
    switch (status) {
        case EquivStatus::Equivalent: return "equivalent";
        case EquivStatus::NonEquivalent: return "non_equivalent";
        case EquivStatus::Aborted: return "aborted";
        case EquivStatus::Unmapped: return "unmapped";
        case EquivStatus::Error: return "error";
    }
    return "error";
}

QString equivStatusLabel(EquivStatus status) {
    switch (status) {
        case EquivStatus::Equivalent: return "Equivalent";
        case EquivStatus::NonEquivalent: return "Non-Equivalent";
        case EquivStatus::Aborted: return "Aborted";
        case EquivStatus::Unmapped: return "Unmapped";
        case EquivStatus::Error: return "Error";
    }
    return "Error";
}

bool parseEquivStatus(const QString& text, EquivStatus* out, QString* error) {
    if (text == "equivalent") {
        if (out) *out = EquivStatus::Equivalent;
        return true;
    }
    if (text == "non_equivalent") {
        if (out) *out = EquivStatus::NonEquivalent;
        return true;
    }
    if (text == "aborted") {
        if (out) *out = EquivStatus::Aborted;
        return true;
    }
    if (text == "unmapped") {
        if (out) *out = EquivStatus::Unmapped;
        return true;
    }
    if (text == "error") {
        if (out) *out = EquivStatus::Error;
        return true;
    }
    return fail(error, QString("Invalid equivalence status '%1': expected one of equivalent, non_equivalent, aborted, unmapped, error.").arg(text));
}

QColor equivStatusColor(EquivStatus status, const Theme& theme) {
    switch (status) {
        case EquivStatus::Equivalent: return pickThemeColor(theme.pass, Qt::darkGreen);
        case EquivStatus::NonEquivalent: return pickThemeColor(theme.fail, Qt::red);
        case EquivStatus::Aborted: return pickThemeColor(theme.warn, Qt::darkYellow);
        case EquivStatus::Unmapped: return pickThemeColor(theme.muted, Qt::darkGray);
        case EquivStatus::Error: return pickThemeColor(theme.fail, Qt::red);
    }
    return pickThemeColor(theme.fail, Qt::red);
}

bool LogicNode::validate(QString* error) const {
    if (id.trimmed().isEmpty()) return fail(error, "Logic node id must not be empty.");
    if (name.trimmed().isEmpty()) return fail(error, QString("Logic node '%1' must have a non-empty name.").arg(id));
    if (!validNodeKind(kind)) {
        return fail(error, QString("Logic node '%1' has invalid kind '%2': expected one of input, output, register, gate, cut, blackbox.").arg(id, kind));
    }
    if (sourceLine < 0) {
        return fail(error, QString("Logic node '%1' has negative source line %2: expected 0 (unspecified) or >= 1.").arg(id).arg(sourceLine));
    }
    for (const QString& fi : faninIds) {
        if (fi.trimmed().isEmpty()) return fail(error, QString("Logic node '%1' has an empty fanin id.").arg(id));
    }
    for (const QString& fo : fanoutIds) {
        if (fo.trimmed().isEmpty()) return fail(error, QString("Logic node '%1' has an empty fanout id.").arg(id));
    }
    return true;
}

QJsonObject LogicNode::toJson() const {
    QJsonObject obj;
    obj.insert("id", id);
    obj.insert("name", name);
    obj.insert("kind", kind);
    obj.insert("cell_type", cellType);
    obj.insert("paired_id", pairedId);
    obj.insert("is_support_point", isSupportPoint);
    obj.insert("is_cut_point", isCutPoint);
    obj.insert("fanin_ids", toStringArray(faninIds));
    obj.insert("fanout_ids", toStringArray(fanoutIds));
    obj.insert("source_file", sourceFile);
    obj.insert("source_line", sourceLine);
    obj.insert("cell_ref", cellRef);
    return obj;
}

bool LogicNode::fromJson(const QJsonObject& obj, LogicNode* out, QString* error) {
    static const QSet<QString> allowed = {
        "id", "name", "kind", "cell_type", "paired_id", "is_support_point", "is_cut_point",
        "fanin_ids", "fanout_ids", "source_file", "source_line", "cell_ref"
    };
    if (!checkAllowedKeys(obj, allowed, "LogicNode", error)) return false;

    LogicNode tmp;
    if (!readString(obj, "id", true, "LogicNode", &tmp.id, error)) return false;
    if (!readString(obj, "name", true, "LogicNode", &tmp.name, error)) return false;
    if (!readString(obj, "kind", true, "LogicNode", &tmp.kind, error)) return false;
    if (!readString(obj, "cell_type", false, "LogicNode", &tmp.cellType, error)) return false;
    if (!readString(obj, "paired_id", false, "LogicNode", &tmp.pairedId, error)) return false;
    if (!readBool(obj, "is_support_point", false, false, "LogicNode", &tmp.isSupportPoint, error)) return false;
    if (!readBool(obj, "is_cut_point", false, false, "LogicNode", &tmp.isCutPoint, error)) return false;
    if (!readStringList(obj, "fanin_ids", false, "LogicNode", &tmp.faninIds, error)) return false;
    if (!readStringList(obj, "fanout_ids", false, "LogicNode", &tmp.fanoutIds, error)) return false;
    if (!readString(obj, "source_file", false, "LogicNode", &tmp.sourceFile, error)) return false;
    if (!readInt(obj, "source_line", false, 0, "LogicNode", &tmp.sourceLine, error)) return false;
    if (!readString(obj, "cell_ref", false, "LogicNode", &tmp.cellRef, error)) return false;
    if (!tmp.validate(error)) return false;
    if (out) *out = std::move(tmp);
    return true;
}

bool CounterExample::validate(QString* error) const {
    if (id.trimmed().isEmpty()) return fail(error, "Counterexample id must not be empty.");
    if (supportNames.size() != inputBits.size()) {
        return fail(error, QString("Counterexample '%1' has %2 support names but %3 input bits: counts must match.")
                               .arg(id)
                               .arg(supportNames.size())
                               .arg(inputBits.size()));
    }
    QSet<QString> seen;
    for (int i = 0; i < supportNames.size(); ++i) {
        const QString& s = supportNames.at(i);
        if (s.trimmed().isEmpty()) {
            return fail(error, QString("Counterexample '%1' has an empty support name at index %2.").arg(id).arg(i));
        }
        if (seen.contains(s)) {
            return fail(error, QString("Counterexample '%1' lists duplicate support name '%2'.").arg(id, s));
        }
        seen.insert(s);
        if (!isBitValue(inputBits.at(i))) {
            return fail(error, QString("Counterexample '%1' input bit for '%2' is %3: expected 0 or 1.")
                                   .arg(id, s)
                                   .arg(inputBits.at(i)));
        }
    }
    if (!isBitValue(goldenBit)) {
        return fail(error, QString("Counterexample '%1' golden bit is %2: expected 0 or 1.").arg(id).arg(goldenBit));
    }
    if (!isBitValue(revisedBit)) {
        return fail(error, QString("Counterexample '%1' revised bit is %2: expected 0 or 1.").arg(id).arg(revisedBit));
    }
    if (cycle < 0) {
        return fail(error, QString("Counterexample '%1' cycle is %2: expected >= 0.").arg(id).arg(cycle));
    }
    return true;
}

QJsonObject CounterExample::toJson() const {
    QJsonObject obj;
    obj.insert("id", id);
    obj.insert("support_names", toStringArray(supportNames));
    QJsonArray bits;
    for (int b : inputBits) bits.append(b);
    obj.insert("input_bits", bits);
    obj.insert("golden_bit", goldenBit);
    obj.insert("revised_bit", revisedBit);
    obj.insert("cycle", cycle);
    return obj;
}

bool CounterExample::fromJson(const QJsonObject& obj, CounterExample* out, QString* error) {
    static const QSet<QString> allowed = {
        "id", "support_names", "input_bits", "golden_bit", "revised_bit", "cycle"
    };
    if (!checkAllowedKeys(obj, allowed, "CounterExample", error)) return false;

    CounterExample tmp;
    if (!readString(obj, "id", true, "CounterExample", &tmp.id, error)) return false;
    if (!readStringList(obj, "support_names", true, "CounterExample", &tmp.supportNames, error)) return false;
    if (!obj.contains("input_bits") || !obj.value("input_bits").isArray()) {
        return fail(error, "Field 'input_bits' in CounterExample must be an array of integers (0 or 1).");
    }
    const QJsonArray arr = obj.value("input_bits").toArray();
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isDouble()) {
            return fail(error, QString("Element %1 of 'input_bits' in CounterExample must be 0 or 1.").arg(i));
        }
        const double d = arr.at(i).toDouble();
        if (!std::isfinite(d) || std::floor(d) != d || (d != 0.0 && d != 1.0)) {
            return fail(error, QString("Element %1 of 'input_bits' in CounterExample must be 0 or 1.").arg(i));
        }
        tmp.inputBits.append(static_cast<int>(d));
    }
    if (!readInt(obj, "golden_bit", true, 0, "CounterExample", &tmp.goldenBit, error)) return false;
    if (!readInt(obj, "revised_bit", true, 0, "CounterExample", &tmp.revisedBit, error)) return false;
    if (!readInt(obj, "cycle", false, 0, "CounterExample", &tmp.cycle, error)) return false;
    if (!tmp.validate(error)) return false;
    if (out) *out = std::move(tmp);
    return true;
}

bool SuspectNode::validate(QString* error) const {
    if (nodeId.trimmed().isEmpty()) return fail(error, "Suspect node id must not be empty.");
    if (signalName.trimmed().isEmpty()) {
        return fail(error, QString("Suspect node '%1' must have a non-empty signal name.").arg(nodeId));
    }
    if (sourceLine < 0) {
        return fail(error, QString("Suspect node '%1' has negative source line %2: expected 0 (unspecified) or >= 1.")
                               .arg(nodeId)
                               .arg(sourceLine));
    }
    return true;
}

bool ErrorCandidate::validate(QString* error) const {
    if (nodeId.trimmed().isEmpty()) return fail(error, "Error candidate node id must not be empty.");
    if (signalName.trimmed().isEmpty()) {
        return fail(error, QString("Error candidate '%1' must have a non-empty signal name.").arg(nodeId));
    }
    if (!std::isfinite(score) || score < 0.0 || score > 1.0) {
        return fail(error, QString("Error candidate '%1' score must be a finite number in [0, 1].").arg(nodeId));
    }
    if (hitCount < 0) return fail(error, QString("Error candidate '%1' hit count must be >= 0.").arg(nodeId));
    if (missCount < 0) return fail(error, QString("Error candidate '%1' miss count must be >= 0.").arg(nodeId));
    if (falseAlarmCount < 0) {
        return fail(error, QString("Error candidate '%1' false alarm count must be >= 0.").arg(nodeId));
    }
    if (sourceLine < 0) {
        return fail(error, QString("Error candidate '%1' has negative source line %2: expected 0 (unspecified) or >= 1.")
                               .arg(nodeId)
                               .arg(sourceLine));
    }
    return true;
}

QJsonObject ErrorCandidate::toJson() const {
    QJsonObject obj;
    obj.insert("node_id", nodeId);
    obj.insert("signal_name", signalName);
    obj.insert("score", score);
    obj.insert("hit_count", hitCount);
    obj.insert("miss_count", missCount);
    obj.insert("false_alarm_count", falseAlarmCount);
    obj.insert("reason", reason);
    obj.insert("source_file", sourceFile);
    obj.insert("source_line", sourceLine);
    obj.insert("cell_ref", cellRef);
    return obj;
}

bool ErrorCandidate::fromJson(const QJsonObject& obj, ErrorCandidate* out, QString* error) {
    static const QSet<QString> allowed = {
        "node_id", "signal_name", "score", "hit_count", "miss_count", "false_alarm_count",
        "reason", "source_file", "source_line", "cell_ref"
    };
    if (!checkAllowedKeys(obj, allowed, "ErrorCandidate", error)) return false;

    ErrorCandidate tmp;
    if (!readString(obj, "node_id", true, "ErrorCandidate", &tmp.nodeId, error)) return false;
    if (!readString(obj, "signal_name", true, "ErrorCandidate", &tmp.signalName, error)) return false;
    if (!readFiniteDouble(obj, "score", true, 0.0, "ErrorCandidate", &tmp.score, error)) return false;
    if (!readInt(obj, "hit_count", true, 0, "ErrorCandidate", &tmp.hitCount, error)) return false;
    if (!readInt(obj, "miss_count", true, 0, "ErrorCandidate", &tmp.missCount, error)) return false;
    if (!readInt(obj, "false_alarm_count", false, 0, "ErrorCandidate", &tmp.falseAlarmCount, error)) return false;
    if (!readString(obj, "reason", false, "ErrorCandidate", &tmp.reason, error)) return false;
    if (!readString(obj, "source_file", false, "ErrorCandidate", &tmp.sourceFile, error)) return false;
    if (!readInt(obj, "source_line", false, 0, "ErrorCandidate", &tmp.sourceLine, error)) return false;
    if (!readString(obj, "cell_ref", false, "ErrorCandidate", &tmp.cellRef, error)) return false;
    if (!tmp.validate(error)) return false;
    if (out) *out = std::move(tmp);
    return true;
}

bool EquivSummary::validate(QString* errorOut) const {
    if (equivalent < 0) return fail(errorOut, "Summary equivalent count must be >= 0.");
    if (nonEquivalent < 0) return fail(errorOut, "Summary non_equivalent count must be >= 0.");
    if (aborted < 0) return fail(errorOut, "Summary aborted count must be >= 0.");
    if (unmapped < 0) return fail(errorOut, "Summary unmapped count must be >= 0.");
    if (error < 0) return fail(errorOut, "Summary error count must be >= 0.");
    return true;
}

QJsonObject EquivSummary::toJson() const {
    QJsonObject obj;
    obj.insert("equivalent", equivalent);
    obj.insert("non_equivalent", nonEquivalent);
    obj.insert("aborted", aborted);
    obj.insert("unmapped", unmapped);
    obj.insert("error", error);
    return obj;
}

bool EquivSummary::fromJson(const QJsonObject& obj, EquivSummary* out, QString* error) {
    static const QSet<QString> allowed = {"equivalent", "non_equivalent", "aborted", "unmapped", "error"};
    if (!checkAllowedKeys(obj, allowed, "EquivSummary", error)) return false;

    EquivSummary tmp;
    if (!readInt(obj, "equivalent", true, 0, "EquivSummary", &tmp.equivalent, error)) return false;
    if (!readInt(obj, "non_equivalent", true, 0, "EquivSummary", &tmp.nonEquivalent, error)) return false;
    if (!readInt(obj, "aborted", true, 0, "EquivSummary", &tmp.aborted, error)) return false;
    if (!readInt(obj, "unmapped", true, 0, "EquivSummary", &tmp.unmapped, error)) return false;
    if (!readInt(obj, "error", false, 0, "EquivSummary", &tmp.error, error)) return false;
    if (!tmp.validate(error)) return false;
    if (out) *out = std::move(tmp);
    return true;
}

bool EquivCone::validate(QString* error) const {
    if (schemaVersion != kEquivDebugSchemaVersion) {
        return fail(error, QString("Unsupported equivalence debug schema version %1: expected %2.")
                               .arg(schemaVersion)
                               .arg(kEquivDebugSchemaVersion));
    }
    if (comparePoint.trimmed().isEmpty()) return fail(error, "Compare point name must not be empty.");
    if (goldenName.trimmed().isEmpty()) return fail(error, "Golden design name must not be empty.");
    if (revisedName.trimmed().isEmpty()) return fail(error, "Revised design name must not be empty.");
    if (!isValidStatusValue(status)) return fail(error, "Equivalence cone has an invalid status value.");
    if (!summary.validate(error)) return false;

    QMap<QString, const LogicNode*> goldenById;
    QMap<QString, const LogicNode*> revisedById;
    const auto indexSide = [&](const QList<LogicNode>& nodes, const QString& side, QMap<QString, const LogicNode*>* out) {
        for (const LogicNode& n : nodes) {
            if (!n.validate(error)) return false;
            if (out->contains(n.id)) {
                return fail(error, QString("Duplicate %1 cone node id '%2'.").arg(side, n.id));
            }
            out->insert(n.id, &n);
        }
        for (const LogicNode& n : nodes) {
            for (const QString& fi : n.faninIds) {
                if (!out->contains(fi)) {
                    return fail(error, QString("%1 cone node '%2' references missing fanin id '%3'.").arg(side, n.id, fi));
                }
            }
            for (const QString& fo : n.fanoutIds) {
                if (!out->contains(fo)) {
                    return fail(error, QString("%1 cone node '%2' references missing fanout id '%3'.").arg(side, n.id, fo));
                }
            }
        }
        return true;
    };
    if (!indexSide(goldenNodes, "golden", &goldenById)) return false;
    if (!indexSide(revisedNodes, "revised", &revisedById)) return false;

    const auto checkPairs = [&](const QList<LogicNode>& nodes, const QString& side, const QString& otherSide,
                                const QMap<QString, const LogicNode*>& otherById) {
        for (const LogicNode& n : nodes) {
            if (n.pairedId.isEmpty()) continue;
            const LogicNode* counterpart = otherById.value(n.pairedId, nullptr);
            if (!counterpart) {
                return fail(error, QString("%1 node '%2' pairs with missing %3 node '%4'.")
                                       .arg(side, n.id, otherSide, n.pairedId));
            }
            if (!counterpart->pairedId.isEmpty() && counterpart->pairedId != n.id) {
                return fail(error, QString("Conflicting pairing: %1 node '%2' pairs with %3 node '%4', which pairs with '%5'.")
                                       .arg(side, n.id, otherSide, counterpart->id, counterpart->pairedId));
            }
        }
        return true;
    };
    if (!checkPairs(goldenNodes, "golden", "revised", revisedById)) return false;
    if (!checkPairs(revisedNodes, "revised", "golden", goldenById)) return false;

    const auto checkNodeRefList = [&](const QStringList& refs, const QString& label) {
        QSet<QString> seen;
        for (const QString& id : refs) {
            if (id.trimmed().isEmpty()) return fail(error, QString("%1 entry must not be empty.").arg(label));
            if (seen.contains(id)) return fail(error, QString("Duplicate %1 entry '%2'.").arg(label, id));
            seen.insert(id);
            if (!goldenById.contains(id) && !revisedById.contains(id)) {
                return fail(error, QString("%1 entry '%2' does not match any node id in the golden or revised cone.").arg(label, id));
            }
        }
        return true;
    };
    if (!checkNodeRefList(supportPoints, "Support point")) return false;
    if (!checkNodeRefList(cutPoints, "Cut point")) return false;

    QSet<QString> cexIds;
    for (const CounterExample& cex : counterExamples) {
        if (!cex.validate(error)) return false;
        if (cexIds.contains(cex.id)) return fail(error, QString("Duplicate counterexample id '%1'.").arg(cex.id));
        cexIds.insert(cex.id);
    }

    QSet<QString> candIds;
    for (const ErrorCandidate& cand : candidates) {
        if (!cand.validate(error)) return false;
        if (candIds.contains(cand.nodeId)) {
            return fail(error, QString("Duplicate error candidate node id '%1'.").arg(cand.nodeId));
        }
        candIds.insert(cand.nodeId);
    }
    return true;
}

QJsonObject EquivCone::toJson() const {
    QJsonObject obj;
    obj.insert("schema_version", schemaVersion);
    obj.insert("compare_point", comparePoint);
    obj.insert("golden_name", goldenName);
    obj.insert("revised_name", revisedName);
    obj.insert("status", equivStatusName(status));
    obj.insert("message", message);
    obj.insert("summary", summary.toJson());
    QJsonArray goldenArr;
    for (const LogicNode& n : goldenNodes) goldenArr.append(n.toJson());
    obj.insert("golden_nodes", goldenArr);
    QJsonArray revisedArr;
    for (const LogicNode& n : revisedNodes) revisedArr.append(n.toJson());
    obj.insert("revised_nodes", revisedArr);
    obj.insert("support_points", toStringArray(supportPoints));
    obj.insert("cut_points", toStringArray(cutPoints));
    QJsonArray cexArr;
    for (const CounterExample& cex : counterExamples) cexArr.append(cex.toJson());
    obj.insert("counter_examples", cexArr);
    QJsonArray candArr;
    for (const ErrorCandidate& c : candidates) candArr.append(c.toJson());
    obj.insert("candidates", candArr);
    return obj;
}

bool EquivCone::fromJson(const QJsonObject& obj, EquivCone* out, QString* error) {
    static const QSet<QString> allowed = {
        "schema_version", "compare_point", "golden_name", "revised_name", "status", "message",
        "summary", "golden_nodes", "revised_nodes", "support_points", "cut_points",
        "counter_examples", "candidates"
    };
    if (!checkAllowedKeys(obj, allowed, "EquivCone", error)) return false;

    EquivCone tmp;
    if (!readInt(obj, "schema_version", true, 0, "EquivCone", &tmp.schemaVersion, error)) return false;
    if (tmp.schemaVersion != kEquivDebugSchemaVersion) {
        return fail(error, QString("Unsupported equivalence debug schema version %1: expected %2.")
                               .arg(tmp.schemaVersion)
                               .arg(kEquivDebugSchemaVersion));
    }
    if (!readString(obj, "compare_point", true, "EquivCone", &tmp.comparePoint, error)) return false;
    if (!readString(obj, "golden_name", true, "EquivCone", &tmp.goldenName, error)) return false;
    if (!readString(obj, "revised_name", true, "EquivCone", &tmp.revisedName, error)) return false;
    QString statusStr;
    if (!readString(obj, "status", true, "EquivCone", &statusStr, error)) return false;
    if (!parseEquivStatus(statusStr, &tmp.status, error)) return false;
    if (!readString(obj, "message", false, "EquivCone", &tmp.message, error)) return false;

    if (obj.contains("summary")) {
        if (!obj.value("summary").isObject()) {
            return fail(error, "Field 'summary' in EquivCone must be an object.");
        }
        if (!EquivSummary::fromJson(obj.value("summary").toObject(), &tmp.summary, error)) return false;
    }

    const auto readNodes = [&](const QString& key, QList<LogicNode>* dst) {
        if (!obj.contains(key)) return true;
        if (!obj.value(key).isArray()) {
            return fail(error, QString("Field '%1' in EquivCone must be an array of LogicNode objects.").arg(key));
        }
        const QJsonArray arr = obj.value(key).toArray();
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr.at(i).isObject()) {
                return fail(error, QString("Element %1 of '%2' in EquivCone must be an object.").arg(i).arg(key));
            }
            LogicNode node;
            if (!LogicNode::fromJson(arr.at(i).toObject(), &node, error)) return false;
            dst->append(std::move(node));
        }
        return true;
    };
    if (!readNodes("golden_nodes", &tmp.goldenNodes)) return false;
    if (!readNodes("revised_nodes", &tmp.revisedNodes)) return false;
    if (!readStringList(obj, "support_points", false, "EquivCone", &tmp.supportPoints, error)) return false;
    if (!readStringList(obj, "cut_points", false, "EquivCone", &tmp.cutPoints, error)) return false;

    if (obj.contains("counter_examples")) {
        if (!obj.value("counter_examples").isArray()) {
            return fail(error, "Field 'counter_examples' in EquivCone must be an array of CounterExample objects.");
        }
        const QJsonArray arr = obj.value("counter_examples").toArray();
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr.at(i).isObject()) {
                return fail(error, QString("Element %1 of 'counter_examples' in EquivCone must be an object.").arg(i));
            }
            CounterExample cex;
            if (!CounterExample::fromJson(arr.at(i).toObject(), &cex, error)) return false;
            tmp.counterExamples.append(std::move(cex));
        }
    }

    if (obj.contains("candidates")) {
        if (!obj.value("candidates").isArray()) {
            return fail(error, "Field 'candidates' in EquivCone must be an array of ErrorCandidate objects.");
        }
        const QJsonArray arr = obj.value("candidates").toArray();
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr.at(i).isObject()) {
                return fail(error, QString("Element %1 of 'candidates' in EquivCone must be an object.").arg(i));
            }
            ErrorCandidate cand;
            if (!ErrorCandidate::fromJson(arr.at(i).toObject(), &cand, error)) return false;
            tmp.candidates.append(std::move(cand));
        }
    }

    if (!tmp.validate(error)) return false;
    if (out) *out = std::move(tmp);
    return true;
}

QString pairedNodeId(const EquivCone& cone, bool fromGolden, const QString& nodeId) {
    if (nodeId.isEmpty()) return QString();
    const QList<LogicNode>& own = fromGolden ? cone.goldenNodes : cone.revisedNodes;
    const QList<LogicNode>& other = fromGolden ? cone.revisedNodes : cone.goldenNodes;
    for (const LogicNode& n : own) {
        if (n.id == nodeId && !n.pairedId.isEmpty()) return n.pairedId;
    }
    for (const LogicNode& n : other) {
        if (n.pairedId == nodeId) return n.id;
    }
    return QString();
}

bool scoreErrorCandidates(const QList<CounterExample>& patterns,
                          const QList<SuspectNode>& suspects,
                          QList<ErrorCandidate>* out,
                          QString* error) {
    if (patterns.isEmpty()) {
        return fail(error, "At least one counterexample pattern is required to score error candidates.");
    }
    for (const CounterExample& p : patterns) {
        if (!p.validate(error)) return false;
    }
    QSet<QString> seenIds;
    struct ScoredItem {
        ErrorCandidate cand;
        std::uint64_t num = 0;
        std::uint64_t den = 1;
    };
    QList<ScoredItem> scored;
    scored.reserve(suspects.size());

    for (const SuspectNode& s : suspects) {
        if (!s.validate(error)) return false;
        if (seenIds.contains(s.nodeId)) {
            return fail(error, QString("Duplicate suspect node id '%1'.").arg(s.nodeId));
        }
        seenIds.insert(s.nodeId);
        if (s.observedMismatches.size() != patterns.size()) {
            return fail(error, QString("Suspect node '%1' has %2 mismatch flags, expected %3 (one per pattern).")
                                   .arg(s.nodeId)
                                   .arg(s.observedMismatches.size())
                                   .arg(patterns.size()));
        }
        int tp = 0;
        int fn = 0;
        int fp = 0;
        for (int i = 0; i < patterns.size(); ++i) {
            const bool failing = patterns.at(i).isMismatch();
            const bool mismatch = s.observedMismatches.at(i);
            if (failing && mismatch) ++tp;
            else if (failing && !mismatch) ++fn;
            else if (!failing && mismatch) ++fp;
        }
        const std::int64_t denom = static_cast<std::int64_t>(tp) + fn + fp;
        const double score = denom > 0 ? static_cast<double>(tp) / static_cast<double>(denom) : 0.0;

        ErrorCandidate cand;
        cand.nodeId = s.nodeId;
        cand.signalName = s.signalName;
        cand.score = score;
        cand.hitCount = tp;
        cand.missCount = fn;
        cand.falseAlarmCount = fp;
        cand.reason = buildCandidateReason(tp, fn, fp, patterns.size(), score);
        cand.sourceFile = s.sourceFile;
        cand.sourceLine = s.sourceLine;
        cand.cellRef = s.cellRef;
        scored.append({std::move(cand),
                       denom > 0 ? static_cast<std::uint64_t>(tp) : 0ULL,
                       denom > 0 ? static_cast<std::uint64_t>(denom) : 1ULL});
    }

    std::sort(scored.begin(), scored.end(), [](const ScoredItem& a, const ScoredItem& b) {
        const std::uint64_t lhs = a.num * b.den;
        const std::uint64_t rhs = b.num * a.den;
        if (lhs != rhs) return lhs > rhs;
        if (a.cand.signalName != b.cand.signalName) return a.cand.signalName < b.cand.signalName;
        return a.cand.nodeId < b.cand.nodeId;
    });

    if (out) {
        out->clear();
        out->reserve(scored.size());
        for (ScoredItem& item : scored) out->append(std::move(item.cand));
    }
    return true;
}

bool formatVerilogIdentifier(const QString& name, QString* out, QString* error) {
    if (name.isEmpty()) return fail(error, "Verilog identifier must not be empty.");
    for (const QChar ch : name) {
        const ushort code = ch.unicode();
        if (code < 0x21 || code > 0x7E) {
            return fail(error, QString("Identifier '%1' contains whitespace or non-printable characters that cannot be represented in Verilog.").arg(name));
        }
    }
    static const QRegularExpression plain("^[A-Za-z_][A-Za-z0-9_$]*$");
    if (plain.match(name).hasMatch() && !isVerilogKeyword(name)) {
        if (out) *out = name;
        return true;
    }
    if (out) *out = "\\" + name + " ";
    return true;
}

bool formatEquivTestbench(const EquivCone& cone,
                          const CounterExample& cex,
                          QString* verilogOut,
                          QString* error) {
    if (cone.comparePoint.trimmed().isEmpty()) return fail(error, "Compare point name must not be empty for testbench export.");
    if (cone.goldenName.trimmed().isEmpty()) return fail(error, "Golden design name must not be empty for testbench export.");
    if (cone.revisedName.trimmed().isEmpty()) return fail(error, "Revised design name must not be empty for testbench export.");
    if (!cex.validate(error)) return false;

    const QString modName = "equiv_tb_" + sanitizeModuleSuffix(cone.comparePoint);
    const QString goldenVar = "openvlsi_golden_val";
    const QString revisedVar = "openvlsi_revised_val";

    QStringList escIds;
    QSet<QString> seenEsc;
    for (const QString& sig : cex.supportNames) {
        QString esc;
        if (!formatVerilogIdentifier(sig, &esc, error)) return false;
        if (sig == modName || sig == goldenVar || sig == revisedVar) {
            return fail(error, QString("Support signal '%1' collides with internal testbench identifier.").arg(sig));
        }
        if (seenEsc.contains(esc)) {
            return fail(error, QString("Support signal '%1' collides with another escaped identifier.").arg(sig));
        }
        seenEsc.insert(esc);
        escIds.append(esc);
    }

    QString labelText;
    if (!escapeVerilogStringLiteral(QString("%1 (%2)").arg(cone.comparePoint, cex.id), true, &labelText, error)) return false;

    QString out;
    out += "// Generated by OpenVLSI equivalence debug (deterministic testbench)\n";
    out += "// Compare point: " + sanitizeComment(cone.comparePoint) + "\n";
    out += "// Golden: " + sanitizeComment(cone.goldenName) + "  Revised: " + sanitizeComment(cone.revisedName) + "\n";
    out += "// Counterexample: " + sanitizeComment(cex.id) + " (cycle " + QString::number(cex.cycle) + ")\n";
    out += "// ponytail: standalone stimulus/response reproduction; wire up golden and revised modules to re-simulate changes.\n";
    out += "`timescale 1ns/1ps\n\n";
    out += "module " + modName + ";\n";
    for (const QString& esc : escIds) {
        out += "    reg " + esc + ";\n";
    }
    out += "    reg " + goldenVar + ";\n";
    out += "    reg " + revisedVar + ";\n\n";
    out += "    initial begin\n";
    for (int i = 0; i < escIds.size(); ++i) {
        out += "        " + escIds.at(i) + " = 1'b" + QString::number(cex.inputBits.at(i)) + ";\n";
    }
    out += "        " + goldenVar + " = 1'b" + QString::number(cex.goldenBit) + ";\n";
    out += "        " + revisedVar + " = 1'b" + QString::number(cex.revisedBit) + ";\n";
    out += "        #1;\n";
    if (!escIds.isEmpty()) {
        QString fmt;
        QString args;
        for (int i = 0; i < cex.supportNames.size(); ++i) {
            QString sigLiteral;
            if (!escapeVerilogStringLiteral(cex.supportNames.at(i), true, &sigLiteral, error)) return false;
            if (i > 0) fmt += " ";
            fmt += sigLiteral + "=%b";
            args += ", " + escIds.at(i);
        }
        out += "        $display(\"INPUTS: " + fmt + "\"" + args + ");\n";
    }
    out += "        if (" + goldenVar + " !== " + revisedVar + ") begin\n";
    out += "            $display(\"FAIL: " + labelText + " cycle=%0d golden=%b revised=%b\", "
           + QString::number(cex.cycle) + ", " + goldenVar + ", " + revisedVar + ");\n";
    out += "        end else begin\n";
    out += "            $display(\"PASS: " + labelText + " cycle=%0d value=%b\", "
           + QString::number(cex.cycle) + ", " + goldenVar + ");\n";
    out += "        end\n";
    out += "        $finish;\n";
    out += "    end\n";
    out += "endmodule\n";

    if (verilogOut) *verilogOut = out;
    return true;
}

bool exportEquivTestbench(const EquivCone& cone,
                          const CounterExample& cex,
                          const QString& filePath,
                          QString* error) {
    if (filePath.trimmed().isEmpty()) return fail(error, "Output testbench file path must not be empty.");
    QString verilog;
    if (!formatEquivTestbench(cone, cex, &verilog, error)) return false;

    const QFileInfo info(filePath);
    if (!info.dir().exists()) {
        return fail(error, QString("Output directory '%1' does not exist.").arg(info.dir().path()));
    }
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return fail(error, QString("Could not open '%1' for writing: %2.").arg(filePath, file.errorString()));
    }
    const QByteArray bytes = verilog.toUtf8();
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return fail(error, QString("Failed while writing testbench to '%1': %2.").arg(filePath, file.errorString()));
    }
    if (!file.commit()) {
        return fail(error, QString("Could not finalize testbench file '%1': %2.").arg(filePath, file.errorString()));
    }
    return true;
}

// ── EquivDebugPanel ────────────────────────────────────────────────────────────────────────────────────────────────

EquivDebugPanel::EquivDebugPanel(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    // Paired Golden vs Revised summary bar
    auto* summaryBar = new QHBoxLayout();
    summaryBar->setSpacing(10);
    headerLabel_ = new QLabel("No equivalence cone loaded", this);
    headerLabel_->setAccessibleName("Equivalence compare point");
    QFont headerFont = headerLabel_->font();
    headerFont.setWeight(QFont::DemiBold);
    headerLabel_->setFont(headerFont);

    statusBadge_ = new QLabel(this);
    statusBadge_->setAccessibleName("Equivalence status");

    equivCountLabel_ = new QLabel("Equivalent: 0", this);
    nonEquivCountLabel_ = new QLabel("Non-Equivalent: 0", this);
    abortedCountLabel_ = new QLabel("Aborted: 0", this);
    unmappedCountLabel_ = new QLabel("Unmapped: 0", this);
    errorCountLabel_ = new QLabel("Error: 0", this);
    errorCountLabel_->setVisible(false);

    summaryLabel_ = new QLabel("Equivalent: 0  |  Non-Equivalent: 0  |  Aborted: 0  |  Unmapped: 0", this);
    summaryLabel_->setAccessibleName("Equivalence summary counts");
    summaryLabel_->setVisible(false);

    summaryBar->addWidget(headerLabel_);
    summaryBar->addWidget(statusBadge_);
    summaryBar->addStretch(1);
    summaryBar->addWidget(equivCountLabel_);
    summaryBar->addWidget(nonEquivCountLabel_);
    summaryBar->addWidget(abortedCountLabel_);
    summaryBar->addWidget(unmappedCountLabel_);
    summaryBar->addWidget(errorCountLabel_);
    root->addLayout(summaryBar);

    auto* mainSplit = new QSplitter(Qt::Vertical, this);
    mainSplit->setChildrenCollapsible(false);

    // Side-by-side Golden / Revised cone trees
    auto* coneSplit = new QSplitter(Qt::Horizontal, mainSplit);
    coneSplit->setChildrenCollapsible(false);

    auto* goldenBox = new QWidget(coneSplit);
    auto* goldenLayout = new QVBoxLayout(goldenBox);
    goldenLayout->setContentsMargins(0, 0, 0, 0);
    goldenLayout->setSpacing(3);
    goldenTitle_ = new QLabel("Golden Cone", goldenBox);
    goldenTree_ = new QTreeWidget(goldenBox);
    goldenTree_->setAccessibleName("Golden logic cone");
    goldenTree_->setHeaderLabels({"Node", "Kind", "Cell", "Tags"});
    goldenTree_->header()->setStretchLastSection(true);
    new EmptyHint(goldenTree_, "Load an equivalence cone to inspect Golden fanin nodes.");
    goldenLayout->addWidget(goldenTitle_);
    goldenLayout->addWidget(goldenTree_, 1);

    auto* revisedBox = new QWidget(coneSplit);
    auto* revisedLayout = new QVBoxLayout(revisedBox);
    revisedLayout->setContentsMargins(0, 0, 0, 0);
    revisedLayout->setSpacing(3);
    revisedTitle_ = new QLabel("Revised Cone", revisedBox);
    revisedTree_ = new QTreeWidget(revisedBox);
    revisedTree_->setAccessibleName("Revised logic cone");
    revisedTree_->setHeaderLabels({"Node", "Kind", "Cell", "Tags"});
    revisedTree_->header()->setStretchLastSection(true);
    new EmptyHint(revisedTree_, "Load an equivalence cone to inspect Revised fanin nodes.");
    revisedLayout->addWidget(revisedTitle_);
    revisedLayout->addWidget(revisedTree_, 1);

    coneSplit->setStretchFactor(0, 1);
    coneSplit->setStretchFactor(1, 1);

    // Support points & counterexample pattern table
    auto* patternBox = new QWidget(mainSplit);
    auto* patternLayout = new QVBoxLayout(patternBox);
    patternLayout->setContentsMargins(0, 0, 0, 0);
    patternLayout->setSpacing(3);
    patternLayout->addWidget(new QLabel("Support Points & Counterexample Patterns", patternBox));
    patternTable_ = new QTableWidget(patternBox);
    patternTable_->setAccessibleName("Counterexample patterns");
    patternTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    patternTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    patternTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    patternTable_->verticalHeader()->setVisible(false);
    patternTable_->verticalHeader()->setDefaultSectionSize(24);
    patternTable_->horizontalHeader()->setStretchLastSection(true);
    new EmptyHint(patternTable_, "No counterexample patterns recorded for this compare point.");
    patternLayout->addWidget(patternTable_, 1);

    // Ranked error candidates table + actions
    auto* candBox = new QWidget(mainSplit);
    auto* candLayout = new QVBoxLayout(candBox);
    candLayout->setContentsMargins(0, 0, 0, 0);
    candLayout->setSpacing(3);
    auto* candHeader = new QHBoxLayout();
    candHeader->addWidget(new QLabel("Ranked Error Candidates", candBox));
    candHeader->addStretch(1);
    openSourceBtn_ = new QPushButton("Open Source", candBox);
    openSourceBtn_->setProperty("api", "equiv_open_source");
    openSourceBtn_->setEnabled(false);
    exportTbBtn_ = new QPushButton("Export Testbench…", candBox);
    exportTbBtn_->setProperty("api", "equiv_export_testbench");
    exportTbBtn_->setEnabled(false);
    candHeader->addWidget(openSourceBtn_);
    candHeader->addWidget(exportTbBtn_);
    candLayout->addLayout(candHeader);

    candidateTable_ = new QTableWidget(candBox);
    candidateTable_->setAccessibleName("Ranked error candidates");
    candidateTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    candidateTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    candidateTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    candidateTable_->verticalHeader()->setVisible(false);
    candidateTable_->verticalHeader()->setDefaultSectionSize(26);
    candidateTable_->horizontalHeader()->setStretchLastSection(true);
    new EmptyHint(candidateTable_, "No suspect error candidates scored for this compare point.");
    candLayout->addWidget(candidateTable_, 1);

    mainSplit->setStretchFactor(0, 3);
    mainSplit->setStretchFactor(1, 2);
    mainSplit->setStretchFactor(2, 2);
    root->addWidget(mainSplit, 1);

    statusLabel_ = new QLabel(this);
    statusLabel_->setAccessibleName("Equivalence debug status");
    statusLabel_->setWordWrap(true);
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(statusLabel_);

    connect(goldenTree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        onTreeItemActivated(true, item);
    });
    connect(revisedTree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        onTreeItemActivated(false, item);
    });
    connect(goldenTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!syncingSelection_ && cur) onTreeItemActivated(true, cur);
    });
    connect(revisedTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!syncingSelection_ && cur) onTreeItemActivated(false, cur);
    });
    connect(goldenTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        onTreeItemActivated(true, item);
        openSelectedSource();
    });
    connect(revisedTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        onTreeItemActivated(false, item);
        openSelectedSource();
    });
    connect(candidateTable_, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        updateActionButtons();
    });
    connect(candidateTable_, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
        openSelectedSource();
    });
    connect(patternTable_, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        updateActionButtons();
    });
    connect(openSourceBtn_, &QPushButton::clicked, this, [this] { openSelectedSource(); });
    connect(exportTbBtn_, &QPushButton::clicked, this, [this] { exportSelectedTestbench(); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] {
        applyThemeColors();
    });

    applyThemeColors();
}

bool EquivDebugPanel::setCone(const EquivCone& cone, QString* error) {
    QString err;
    if (!cone.validate(&err)) {
        statusLabel_->setText(err);
        return fail(error, err);
    }
    cone_ = cone;
    hasCone_ = true;
    selectedGoldenId_.clear();
    selectedRevisedId_.clear();
    rebuildSummary();
    rebuildTrees();
    rebuildPatternTable();
    rebuildCandidateTable();
    if (!cone_.counterExamples.isEmpty()) patternTable_->setCurrentCell(0, 0);
    if (!cone_.candidates.isEmpty()) candidateTable_->setCurrentCell(0, 0);
    updateActionButtons();
    statusLabel_->setText(cone_.message.isEmpty()
                              ? QString("Loaded compare point '%1' (%2).")
                                    .arg(cone_.comparePoint, equivStatusLabel(cone_.status))
                              : cone_.message);
    return true;
}

void EquivDebugPanel::clear() {
    cone_ = EquivCone{};
    hasCone_ = false;
    selectedGoldenId_.clear();
    selectedRevisedId_.clear();
    headerLabel_->setText("No equivalence cone loaded");
    statusBadge_->clear();
    goldenTitle_->setText("Golden Cone");
    revisedTitle_->setText("Revised Cone");
    equivCountLabel_->setText("Equivalent: 0");
    nonEquivCountLabel_->setText("Non-Equivalent: 0");
    abortedCountLabel_->setText("Aborted: 0");
    unmappedCountLabel_->setText("Unmapped: 0");
    errorCountLabel_->setText("Error: 0");
    errorCountLabel_->setVisible(false);
    summaryLabel_->setText("Equivalent: 0  |  Non-Equivalent: 0  |  Aborted: 0  |  Unmapped: 0");
    goldenTree_->clear();
    revisedTree_->clear();
    patternTable_->clear();
    patternTable_->setRowCount(0);
    patternTable_->setColumnCount(0);
    candidateTable_->clear();
    candidateTable_->setRowCount(0);
    candidateTable_->setColumnCount(0);
    statusLabel_->clear();
    updateActionButtons();
}

bool EquivDebugPanel::loadJsonFile(const QString& path, QString* error) {
    if (path.trimmed().isEmpty()) {
        const QString msg = "JSON file path must not be empty.";
        statusLabel_->setText(msg);
        return fail(error, msg);
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        const QString msg = QString("Could not read '%1': %2.").arg(path, file.errorString());
        statusLabel_->setText(msg);
        return fail(error, msg);
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        const QString msg = parseError.error != QJsonParseError::NoError
                                ? QString("Malformed JSON in '%1': %2.").arg(path, parseError.errorString())
                                : QString("Expected a JSON object in '%1'.").arg(path);
        statusLabel_->setText(msg);
        return fail(error, msg);
    }
    EquivCone parsed;
    QString err;
    if (!EquivCone::fromJson(doc.object(), &parsed, &err)) {
        statusLabel_->setText(err);
        return fail(error, err);
    }
    return setCone(parsed, error);
}

bool EquivDebugPanel::selectNode(bool goldenSide, const QString& nodeId) {
    if (!hasCone_ || nodeId.isEmpty()) return false;
    QTreeWidget* tree = goldenSide ? goldenTree_ : revisedTree_;
    QTreeWidgetItem* found = nullptr;
    for (int i = 0; i < tree->topLevelItemCount() && !found; ++i) {
        std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
            if (!item || found) return;
            if (item->data(0, Qt::UserRole).toString() == nodeId) {
                found = item;
                return;
            }
            for (int c = 0; c < item->childCount(); ++c) walk(item->child(c));
        };
        walk(tree->topLevelItem(i));
    }
    if (!found) return false;
    onTreeItemActivated(goldenSide, found);
    return true;
}

QString EquivDebugPanel::selectedGoldenNodeId() const { return selectedGoldenId_; }
QString EquivDebugPanel::selectedRevisedNodeId() const { return selectedRevisedId_; }

void EquivDebugPanel::selectCounterExample(int index) {
    if (index >= 0 && index < patternTable_->rowCount()) patternTable_->setCurrentCell(index, 0);
}

int EquivDebugPanel::selectedCounterExample() const { return patternTable_->currentRow(); }

void EquivDebugPanel::selectCandidate(int index) {
    if (index >= 0 && index < candidateTable_->rowCount()) candidateTable_->setCurrentCell(index, 0);
}

int EquivDebugPanel::selectedCandidate() const { return candidateTable_->currentRow(); }

bool EquivDebugPanel::currentSourceTarget(QString* file, int* line, QString* cell) const {
    if (!hasCone_) return false;
    const int candRow = candidateTable_->currentRow();
    if (candRow >= 0 && candRow < cone_.candidates.size()) {
        const ErrorCandidate& c = cone_.candidates.at(candRow);
        if (!c.sourceFile.isEmpty() && c.sourceLine > 0) {
            if (file) *file = c.sourceFile;
            if (line) *line = c.sourceLine;
            if (cell) *cell = c.cellRef;
            return true;
        }
    }
    const auto checkNodes = [&](const QList<LogicNode>& nodes, const QString& nodeId) {
        if (nodeId.isEmpty()) return false;
        for (const LogicNode& n : nodes) {
            if (n.id == nodeId && !n.sourceFile.isEmpty() && n.sourceLine > 0) {
                if (file) *file = n.sourceFile;
                if (line) *line = n.sourceLine;
                if (cell) *cell = n.cellRef;
                return true;
            }
        }
        return false;
    };
    if (checkNodes(cone_.goldenNodes, selectedGoldenId_)) return true;
    if (checkNodes(cone_.revisedNodes, selectedRevisedId_)) return true;
    return false;
}

bool EquivDebugPanel::openSelectedSource() {
    QString file;
    int line = 0;
    QString cell;
    if (!currentSourceTarget(&file, &line, &cell)) {
        statusLabel_->setText("No source file and line recorded for the current selection.");
        return false;
    }
    emit jumpRequested(file, line, cell);
    statusLabel_->setText(QString("Opened source %1:%2.").arg(QFileInfo(file).fileName()).arg(line));
    return true;
}

bool EquivDebugPanel::exportSelectedTestbench(const QString& filePath) {
    if (!hasCone_ || cone_.counterExamples.isEmpty()) {
        statusLabel_->setText("Load a cone with at least one counterexample before exporting a testbench.");
        return false;
    }
    int row = patternTable_->currentRow();
    if (row < 0 || row >= cone_.counterExamples.size()) row = 0;
    QString target = filePath;
    if (target.isEmpty()) {
        const QString defaultName = QString("equiv_tb_%1.v").arg(sanitizeModuleSuffix(cone_.comparePoint));
        target = QFileDialog::getSaveFileName(this, "Export Counterexample Testbench", defaultName,
                                              "Verilog Files (*.v *.sv);;All Files (*)");
        if (target.isEmpty()) return false;
    }
    QString err;
    if (!exportEquivTestbench(cone_, cone_.counterExamples.at(row), target, &err)) {
        statusLabel_->setText(err);
        return false;
    }
    statusLabel_->setText(QString("Exported testbench to %1.").arg(target));
    emit testbenchExported(target);
    return true;
}

void EquivDebugPanel::rebuildSummary() {
    headerLabel_->setText(QString("%1   |   Golden: %2  vs  Revised: %3")
                              .arg(cone_.comparePoint, cone_.goldenName, cone_.revisedName));
    statusBadge_->setText(equivStatusLabel(cone_.status));
    goldenTitle_->setText(QString("Golden Cone (%1)").arg(cone_.goldenName));
    revisedTitle_->setText(QString("Revised Cone (%1)").arg(cone_.revisedName));

    const EquivSummary& s = cone_.summary;
    equivCountLabel_->setText(QString("Equivalent: %1").arg(s.equivalent));
    nonEquivCountLabel_->setText(QString("Non-Equivalent: %1").arg(s.nonEquivalent));
    abortedCountLabel_->setText(QString("Aborted: %1").arg(s.aborted));
    unmappedCountLabel_->setText(QString("Unmapped: %1").arg(s.unmapped));
    errorCountLabel_->setText(QString("Error: %1").arg(s.error));
    errorCountLabel_->setVisible(s.error > 0);

    QString combined = QString("Equivalent: %1  |  Non-Equivalent: %2  |  Aborted: %3  |  Unmapped: %4")
                           .arg(s.equivalent)
                           .arg(s.nonEquivalent)
                           .arg(s.aborted)
                           .arg(s.unmapped);
    if (s.error > 0) combined += QString("  |  Error: %1").arg(s.error);
    summaryLabel_->setText(combined);
    const Theme& t = Theme::current();
    const auto paintLabel = [](QLabel* label, const QColor& c, bool bold) {
        if (!label || !c.isValid()) return;
        label->setStyleSheet(QString("color: %1;%2").arg(c.name(), bold ? " font-weight: 600;" : ""));
    };
    paintLabel(equivCountLabel_, pickThemeColor(t.pass, Qt::darkGreen), true);
    paintLabel(nonEquivCountLabel_, pickThemeColor(t.fail, Qt::red), true);
    paintLabel(abortedCountLabel_, pickThemeColor(t.warn, Qt::darkYellow), true);
    paintLabel(unmappedCountLabel_, pickThemeColor(t.muted, Qt::darkGray), false);
    paintLabel(errorCountLabel_, pickThemeColor(t.fail, Qt::red), true);
    paintLabel(statusBadge_, equivStatusColor(cone_.status, t), true);
}

void EquivDebugPanel::rebuildTrees() {
    syncingSelection_ = true;
    QMap<QString, QTreeWidgetItem*> goldenItems;
    QMap<QString, QTreeWidgetItem*> revisedItems;
    buildSideTree(goldenTree_, cone_.goldenNodes, cone_, true, &goldenItems);
    buildSideTree(revisedTree_, cone_.revisedNodes, cone_, false, &revisedItems);
    goldenTree_->resizeColumnToContents(0);
    revisedTree_->resizeColumnToContents(0);
    syncingSelection_ = false;
}

void EquivDebugPanel::rebuildPatternTable() {
    QStringList supports;
    QSet<QString> seen;
    for (const CounterExample& cex : cone_.counterExamples) {
        for (const QString& s : cex.supportNames) {
            if (!seen.contains(s)) {
                seen.insert(s);
                supports.append(s);
            }
        }
    }

    QStringList headers;
    headers << "Pattern" << "Cycle";
    headers << supports;
    headers << "Golden" << "Revised" << "Result";

    patternTable_->clear();
    patternTable_->setColumnCount(headers.size());
    patternTable_->setHorizontalHeaderLabels(headers);
    patternTable_->setRowCount(cone_.counterExamples.size());

    // Reference passing pattern (if present) so differing support bits can be subtly highlighted.
    QMap<QString, int> passRef;
    for (const CounterExample& cex : cone_.counterExamples) {
        if (!cex.isMismatch()) {
            for (int i = 0; i < cex.supportNames.size(); ++i) {
                passRef.insert(cex.supportNames.at(i), cex.inputBits.at(i));
            }
            break;
        }
    }

    const Theme& t = Theme::current();
    const QColor failFg = pickThemeColor(t.fail, Qt::red);
    const QColor passFg = pickThemeColor(t.pass, Qt::darkGreen);
    const QColor warnBg = tintColor(pickThemeColor(t.warn, Qt::darkYellow), 45);
    const QColor failBg = tintColor(failFg, 55);

    const int goldenCol = 2 + supports.size();
    const int revisedCol = goldenCol + 1;
    const int resultCol = revisedCol + 1;

    for (int r = 0; r < cone_.counterExamples.size(); ++r) {
        const CounterExample& cex = cone_.counterExamples.at(r);
        QMap<QString, int> values;
        for (int i = 0; i < cex.supportNames.size(); ++i) values.insert(cex.supportNames.at(i), cex.inputBits.at(i));

        patternTable_->setItem(r, 0, new QTableWidgetItem(cex.id));
        patternTable_->setItem(r, 1, new QTableWidgetItem(QString::number(cex.cycle)));
        for (int i = 0; i < supports.size(); ++i) {
            const QString& name = supports.at(i);
            auto* item = new QTableWidgetItem(values.contains(name) ? QString::number(values.value(name)) : QString("—"));
            item->setTextAlignment(Qt::AlignCenter);
            if (cex.isMismatch() && values.contains(name) && passRef.contains(name) &&
                values.value(name) != passRef.value(name)) {
                item->setBackground(warnBg);
                item->setToolTip(QString("'%1' differs from passing pattern (%2 vs %3).")
                                     .arg(name)
                                     .arg(values.value(name))
                                     .arg(passRef.value(name)));
            }
            patternTable_->setItem(r, 2 + i, item);
        }

        auto* gItem = new QTableWidgetItem(QString::number(cex.goldenBit));
        auto* vItem = new QTableWidgetItem(QString::number(cex.revisedBit));
        auto* resItem = new QTableWidgetItem(cex.isMismatch() ? "Mismatch" : "Match");
        gItem->setTextAlignment(Qt::AlignCenter);
        vItem->setTextAlignment(Qt::AlignCenter);
        resItem->setTextAlignment(Qt::AlignCenter);
        if (cex.isMismatch()) {
            QFont bold = gItem->font();
            bold.setBold(true);
            for (QTableWidgetItem* cell : {gItem, vItem, resItem}) {
                cell->setBackground(failBg);
                cell->setForeground(failFg);
                cell->setFont(bold);
                cell->setToolTip(QString("Golden bit %1 differs from Revised bit %2.").arg(cex.goldenBit).arg(cex.revisedBit));
            }
        } else {
            resItem->setForeground(passFg);
        }
        patternTable_->setItem(r, goldenCol, gItem);
        patternTable_->setItem(r, revisedCol, vItem);
        patternTable_->setItem(r, resultCol, resItem);
    }
    patternTable_->resizeColumnsToContents();
}

void EquivDebugPanel::rebuildCandidateTable() {
    candidateTable_->clear();
    candidateTable_->setColumnCount(7);
    candidateTable_->setHorizontalHeaderLabels({"Rank", "Signal", "Score", "Hits / Misses", "False Alarms", "Reason", "Source"});
    candidateTable_->setRowCount(cone_.candidates.size());

    const Theme& t = Theme::current();
    const QColor barColor = pickThemeColor(t.fail, Qt::red);
    const QColor warnColor = pickThemeColor(t.warn, Qt::darkYellow);
    const QColor okColor = pickThemeColor(t.via, Qt::cyan);

    for (int r = 0; r < cone_.candidates.size(); ++r) {
        const ErrorCandidate& c = cone_.candidates.at(r);
        auto* rankItem = new QTableWidgetItem(QString::number(r + 1));
        rankItem->setTextAlignment(Qt::AlignCenter);
        auto* sigItem = new QTableWidgetItem(c.signalName);
        sigItem->setData(Qt::UserRole, c.nodeId);
        sigItem->setToolTip(c.nodeId);

        auto* scoreItem = new QTableWidgetItem(QString::number(c.score, 'f', 3));
        scoreItem->setData(Qt::UserRole, c.score);
        scoreItem->setTextAlignment(Qt::AlignCenter);

        auto* bar = new QProgressBar(candidateTable_);
        bar->setRange(0, 1000);
        bar->setValue(static_cast<int>(std::llround(c.score * 1000.0)));
        bar->setFormat(QString::number(c.score * 100.0, 'f', 1) + "%");
        bar->setTextVisible(true);
        const QColor fill = c.score >= 0.75 ? barColor : c.score >= 0.4 ? warnColor : okColor;
        bar->setStyleSheet(QString("QProgressBar { border: 1px solid palette(mid); text-align: center; } "
                                   "QProgressBar::chunk { background-color: %1; }")
                               .arg(fill.name()));

        auto* hmItem = new QTableWidgetItem(QString("%1 / %2").arg(c.hitCount).arg(c.missCount));
        hmItem->setTextAlignment(Qt::AlignCenter);
        auto* fpItem = new QTableWidgetItem(QString::number(c.falseAlarmCount));
        fpItem->setTextAlignment(Qt::AlignCenter);
        auto* reasonItem = new QTableWidgetItem(c.reason);
        reasonItem->setToolTip(c.reason);
        auto* srcItem = new QTableWidgetItem(formatSourceText(c.sourceFile, c.sourceLine));
        if (!c.sourceFile.isEmpty() && c.sourceLine > 0) {
            srcItem->setToolTip(QString("%1:%2").arg(c.sourceFile).arg(c.sourceLine));
        }

        candidateTable_->setItem(r, 0, rankItem);
        candidateTable_->setItem(r, 1, sigItem);
        candidateTable_->setItem(r, 2, scoreItem);
        candidateTable_->setCellWidget(r, 2, bar);
        candidateTable_->setItem(r, 3, hmItem);
        candidateTable_->setItem(r, 4, fpItem);
        candidateTable_->setItem(r, 5, reasonItem);
        candidateTable_->setItem(r, 6, srcItem);
    }
    candidateTable_->resizeColumnsToContents();
    if (candidateTable_->columnWidth(2) < 96) candidateTable_->setColumnWidth(2, 96);
}

void EquivDebugPanel::applyThemeColors() {
    const Theme& t = Theme::current();
    const auto paintLabel = [](QLabel* label, const QColor& c, bool bold) {
        if (!label || !c.isValid()) return;
        label->setStyleSheet(QString("color: %1;%2").arg(c.name(), bold ? " font-weight: 600;" : ""));
    };
    paintLabel(equivCountLabel_, pickThemeColor(t.pass, Qt::darkGreen), true);
    paintLabel(nonEquivCountLabel_, pickThemeColor(t.fail, Qt::red), true);
    paintLabel(abortedCountLabel_, pickThemeColor(t.warn, Qt::darkYellow), true);
    paintLabel(unmappedCountLabel_, pickThemeColor(t.muted, Qt::darkGray), false);
    paintLabel(errorCountLabel_, pickThemeColor(t.fail, Qt::red), true);
    if (hasCone_) paintLabel(statusBadge_, equivStatusColor(cone_.status, t), true);
    if (hasCone_) {
        const int prevPat = patternTable_->currentRow();
        const int prevCand = candidateTable_->currentRow();
        const QString prevGolden = selectedGoldenId_;
        const QString prevRevised = selectedRevisedId_;
        rebuildPatternTable();
        rebuildCandidateTable();
        if (prevPat >= 0 && prevPat < patternTable_->rowCount()) patternTable_->setCurrentCell(prevPat, 0);
        if (prevCand >= 0 && prevCand < candidateTable_->rowCount()) candidateTable_->setCurrentCell(prevCand, 0);
        syncingSelection_ = true;
        applyTreeHighlight(goldenTree_, prevGolden, false);
        applyTreeHighlight(revisedTree_, prevRevised, true);
        syncingSelection_ = false;
    }
}

void EquivDebugPanel::onTreeItemActivated(bool goldenSide, QTreeWidgetItem* item) {
    if (!item || syncingSelection_) return;
    const QString nodeId = item->data(0, Qt::UserRole).toString();
    const QString pairId = pairedNodeId(cone_, goldenSide, nodeId);
    if (goldenSide) highlightPair(nodeId, pairId);
    else highlightPair(pairId, nodeId);
}

void EquivDebugPanel::highlightPair(const QString& goldenId, const QString& revisedId) {
    syncingSelection_ = true;
    selectedGoldenId_ = goldenId;
    selectedRevisedId_ = revisedId;
    applyTreeHighlight(goldenTree_, goldenId, false);
    applyTreeHighlight(revisedTree_, revisedId, true);
    syncingSelection_ = false;
    updateActionButtons();
    if (!goldenId.isEmpty() && !revisedId.isEmpty()) {
        statusLabel_->setText(QString("Paired: %1 <-> %2").arg(goldenId, revisedId));
    } else if (!goldenId.isEmpty()) {
        statusLabel_->setText(QString("Golden node '%1' has no paired Revised node.").arg(goldenId));
    } else if (!revisedId.isEmpty()) {
        statusLabel_->setText(QString("Revised node '%1' has no paired Golden node.").arg(revisedId));
    }
    emit pairSelected(goldenId, revisedId);
}

void EquivDebugPanel::applyTreeHighlight(QTreeWidget* tree, const QString& targetId, bool isCounterpart) {
    const Theme& t = Theme::current();
    const QColor pairBg = tintColor(pickThemeColor(t.via, Qt::cyan), isCounterpart ? 68 : 48);
    const QBrush clearBg;
    QTreeWidgetItem* matched = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
            if (!item) return;
            const bool hit = !targetId.isEmpty() && item->data(0, Qt::UserRole).toString() == targetId;
            QFont f = item->font(0);
            f.setBold(hit);
            for (int col = 0; col < tree->columnCount(); ++col) {
                item->setBackground(col, hit ? QBrush(pairBg) : clearBg);
                item->setFont(col, f);
            }
            if (hit) matched = item;
            for (int c = 0; c < item->childCount(); ++c) walk(item->child(c));
        };
        walk(tree->topLevelItem(i));
    }
    if (matched) {
        tree->setCurrentItem(matched);
        tree->scrollToItem(matched);
    } else {
        tree->clearSelection();
        tree->setCurrentItem(nullptr);
    }
}

void EquivDebugPanel::updateActionButtons() {
    openSourceBtn_->setEnabled(currentSourceTarget(nullptr, nullptr, nullptr));
    exportTbBtn_->setEnabled(hasCone_ && !cone_.counterExamples.isEmpty());
}

}  // namespace app
