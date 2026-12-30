#include "app/constraint_table.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace app {

namespace {

constexpr const char* kDisabledPrefix = "# [disabled] ";
constexpr const char* kDisabledPrefixTrimmed = "# [disabled]";

void setErr(QString* error, const QString& msg) {
    if (error) *error = msg;
}

bool isFiniteDouble(double v) { return std::isfinite(v); }

QString formatNum(double v) {
    const double clean = (v == 0.0) ? 0.0 : v;
    return QString::number(clean, 'g', 12);
}

QString prefixLines(const QString& text, const QString& prefix) {
    const QStringList lines = text.split('\n');
    QStringList out;
    out.reserve(lines.size());
    for (const QString& line : lines) out << (prefix + line);
    return out.join('\n');
}

QString shortList(const QStringList& items, int maxItems = 3) {
    if (items.isEmpty()) return "-";
    if (items.size() <= maxItems) return items.join(", ");
    return items.mid(0, maxItems).join(", ") + QString(" +%1").arg(items.size() - maxItems);
}

QColor tintColor(const QColor& base, double alpha) {
    QColor c = base;
    c.setAlphaF(alpha);
    return c;
}

QString normalizeNewlines(QString text) {
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    return text;
}

// ── Tcl / SDC lexer helpers ───────────────────────────────────────────────────────────────────────────────────────

struct SdcToken {
    QString value;
    QString raw;
    bool wasQuoted = false;
    bool wasBraced = false;
    bool wasBracketed = false;
    bool hasDynamicSub = false;
};

struct RawStatement {
    int startLine = 1;
    QString text;      // line-continuation folded text (for parsing)
    QString origText;  // original verbatim text (for passthrough preservation)
    bool isComment = false;
    bool isBlank = false;
    bool disabledPrefixed = false;
};

bool isHorizontalSpace(QChar ch) { return ch == ' ' || ch == '\t'; }

int hexDigitValue(QChar ch) {
    const ushort u = ch.unicode();
    if (u >= '0' && u <= '9') return u - '0';
    if (u >= 'a' && u <= 'f') return 10 + (u - 'a');
    if (u >= 'A' && u <= 'F') return 10 + (u - 'A');
    return -1;
}

bool decodeTclBackslash(const QString& s, int* pos, QString* out) {
    // Expects s[*pos] == '\\'
    int i = *pos + 1;
    const int n = s.size();
    if (i >= n) {
        out->append('\\');
        *pos = n;
        return true;
    }
    const QChar c = s[i];
    if (c == '\n') {
        ++i;
        while (i < n && isHorizontalSpace(s[i])) ++i;
        out->append(' ');
        *pos = i;
        return true;
    }
    ++i;
    switch (c.unicode()) {
    case 'a': out->append('\a'); break;
    case 'b': out->append('\b'); break;
    case 'f': out->append('\f'); break;
    case 'n': out->append('\n'); break;
    case 'r': out->append('\r'); break;
    case 't': out->append('\t'); break;
    case 'v': out->append('\v'); break;
    case '\\': out->append('\\'); break;
    case '"': out->append('"'); break;
    case '$': out->append('$'); break;
    case '[': out->append('['); break;
    case ']': out->append(']'); break;
    case '{': out->append('{'); break;
    case '}': out->append('}'); break;
    case 'u': {
        int val = 0;
        int digits = 0;
        while (digits < 4 && i < n) {
            const int hv = hexDigitValue(s[i]);
            if (hv < 0) break;
            val = (val << 4) | hv;
            ++i;
            ++digits;
        }
        if (digits > 0) {
            out->append(QChar(static_cast<ushort>(val)));
        } else {
            out->append('u');
        }
        break;
    }
    case 'x': {
        int val = 0;
        int digits = 0;
        while (digits < 2 && i < n) {
            const int hv = hexDigitValue(s[i]);
            if (hv < 0) break;
            val = (val << 4) | hv;
            ++i;
            ++digits;
        }
        if (digits > 0) {
            out->append(QChar(static_cast<ushort>(val)));
        } else {
            out->append('x');
        }
        break;
    }
    default:
        if (c >= '0' && c <= '7') {
            int val = c.unicode() - '0';
            int digits = 1;
            while (digits < 3 && i < n && s[i] >= '0' && s[i] <= '7') {
                val = (val << 3) | (s[i].unicode() - '0');
                ++i;
                ++digits;
            }
            out->append(QChar(static_cast<ushort>(val & 0xff)));
        } else {
            out->append(c);
        }
        break;
    }
    *pos = i;
    return true;
}

void pushDiag(SdcImportResult* result, int line, int rowId, SdcSeverity sev,
              const QString& message, const QString& sdc = {}) {
    if (!result) return;
    SdcDiagnostic d;
    d.line = line;
    d.rowId = rowId;
    d.severity = sev;
    d.message = message;
    d.sdc = sdc;
    result->diagnostics.append(d);
    if (sev == SdcSeverity::Warning) ++result->warningCount;
    if (sev == SdcSeverity::Error) {
        ++result->errorCount;
        result->ok = false;
    }
}

bool splitSdcStatements(const QString& input, QList<RawStatement>* out, SdcImportResult* result) {
    out->clear();
    const QString s = normalizeNewlines(input);
    const int n = s.size();
    int i = 0;
    int line = 1;
    bool allOk = true;

    while (i < n) {
        // Skip leading horizontal whitespace at command boundary
        int wsStart = i;
        while (i < n && isHorizontalSpace(s[i])) ++i;
        if (i >= n) break;

        if (s[i] == '\n') {
            RawStatement st;
            st.startLine = line;
            st.isBlank = true;
            out->append(st);
            ++i;
            ++line;
            continue;
        }
        if (s[i] == ';') {
            ++i;
            continue;
        }

        // Comment line (Tcl comments only start at command boundary)
        if (s[i] == '#') {
            const int startLine = line;
            QString orig;
            while (i < n) {
                if (s[i] == '\\' && i + 1 < n && s[i + 1] == '\n') {
                    // Odd number of trailing backslashes continues the comment
                    orig += "\\\n";
                    i += 2;
                    ++line;
                    continue;
                }
                if (s[i] == '\\' && i + 1 < n && s[i + 1] == '\\') {
                    orig += "\\\\";
                    i += 2;
                    continue;
                }
                if (s[i] == '\n') {
                    ++i;
                    ++line;
                    break;
                }
                orig += s[i];
                ++i;
            }
            // Check for disabled marker emitted by exportSdcText()
            if (orig.startsWith(kDisabledPrefix)) {
                RawStatement st;
                st.startLine = startLine;
                st.origText = orig.mid(QString(kDisabledPrefix).size());
                st.text = st.origText;
                st.disabledPrefixed = true;
                st.isComment = st.origText.trimmed().startsWith('#');
                st.isBlank = st.origText.trimmed().isEmpty();
                out->append(st);
            } else if (orig.trimmed() == kDisabledPrefixTrimmed) {
                RawStatement st;
                st.startLine = startLine;
                st.origText = "";
                st.text = "";
                st.disabledPrefixed = true;
                st.isBlank = true;
                out->append(st);
            } else {
                RawStatement st;
                st.startLine = startLine;
                st.origText = orig;
                st.text = orig;
                st.isComment = true;
                out->append(st);
            }
            continue;
        }

        // Regular SDC command statement
        const int stmtStartLine = line;
        QString folded;
        QString orig = s.mid(wsStart, i - wsStart);
        int braceDepth = 0;
        int bracketDepth = 0;
        bool inQuotes = false;
        bool stmtError = false;

        while (i < n) {
            const QChar c = s[i];
            if (c == '\\') {
                if (i + 1 < n && s[i + 1] == '\n') {
                    orig += "\\\n";
                    i += 2;
                    ++line;
                    while (i < n && isHorizontalSpace(s[i])) {
                        orig += s[i];
                        ++i;
                    }
                    folded += ' ';
                    continue;
                }
                if (i + 1 < n) {
                    if (s[i + 1] == '\n') ++line;
                    orig += s.mid(i, 2);
                    folded += s.mid(i, 2);
                    i += 2;
                    continue;
                }
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (braceDepth > 0) {
                if (c == '{') ++braceDepth;
                else if (c == '}') --braceDepth;
                else if (c == '\n') ++line;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (inQuotes) {
                if (c == '"') inQuotes = false;
                else if (c == '\n') ++line;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (c == '"') {
                inQuotes = true;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (c == '{') {
                ++braceDepth;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (c == '[') {
                ++bracketDepth;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if (c == ']') {
                if (bracketDepth == 0) {
                    pushDiag(result, stmtStartLine, 0, SdcSeverity::Error,
                             "Unexpected closing bracket ']' in SDC command.", orig.trimmed());
                    allOk = false;
                    stmtError = true;
                    // Consume rest of line so we do not cascade
                    while (i < n && s[i] != '\n') ++i;
                    if (i < n) { ++i; ++line; }
                    break;
                }
                --bracketDepth;
                orig += c;
                folded += c;
                ++i;
                continue;
            }
            if ((c == ';' || c == '\n') && bracketDepth == 0) {
                ++i;
                if (c == '\n') ++line;
                break;
            }
            if (c == '\n') ++line;
            orig += c;
            folded += c;
            ++i;
        }

        if (stmtError) continue;

        if (braceDepth > 0) {
            pushDiag(result, stmtStartLine, 0, SdcSeverity::Error,
                     "Unclosed brace '{' in SDC command.", orig.trimmed());
            allOk = false;
            continue;
        }
        if (inQuotes) {
            pushDiag(result, stmtStartLine, 0, SdcSeverity::Error,
                     "Unclosed quote '\"' in SDC command.", orig.trimmed());
            allOk = false;
            continue;
        }
        if (bracketDepth > 0) {
            pushDiag(result, stmtStartLine, 0, SdcSeverity::Error,
                     "Unclosed bracket '[' in SDC command.", orig.trimmed());
            allOk = false;
            continue;
        }

        const QString trimmed = folded.trimmed();
        if (trimmed.isEmpty()) continue;

        RawStatement st;
        st.startLine = stmtStartLine;
        st.text = trimmed;
        st.origText = orig.trimmed();
        out->append(st);
    }
    return allOk;
}

bool tokenizeTclWords(const QString& text, QList<SdcToken>* out, QString* error) {
    out->clear();
    const int n = text.size();
    int i = 0;

    while (i < n) {
        while (i < n && (isHorizontalSpace(text[i]) || text[i] == '\n')) ++i;
        if (i >= n) break;

        SdcToken tok;
        const int tokStart = i;

        if (text[i] == '{') {
            tok.wasBraced = true;
            ++i;
            int depth = 1;
            QString val;
            while (i < n && depth > 0) {
                const QChar c = text[i];
                if (c == '\\') {
                    if (i + 1 < n && text[i + 1] == '\n') {
                        i += 2;
                        while (i < n && isHorizontalSpace(text[i])) ++i;
                        val += ' ';
                        continue;
                    }
                    if (i + 1 < n && (text[i + 1] == '{' || text[i + 1] == '}' || text[i + 1] == '\\')) {
                        val += text.mid(i, 2);
                        i += 2;
                        continue;
                    }
                    val += c;
                    ++i;
                    continue;
                }
                if (c == '{') ++depth;
                else if (c == '}') {
                    --depth;
                    if (depth == 0) { ++i; break; }
                }
                val += c;
                ++i;
            }
            if (depth != 0) {
                setErr(error, "Unclosed brace '{' in SDC argument.");
                return false;
            }
            if (i < n && !isHorizontalSpace(text[i]) && text[i] != '\n') {
                setErr(error, "Unexpected characters after closing brace '}' in SDC argument.");
                return false;
            }
            tok.value = val;
            tok.raw = text.mid(tokStart, i - tokStart);
            out->append(tok);
            continue;
        }

        if (text[i] == '"') {
            tok.wasQuoted = true;
            ++i;
            QString val;
            bool closed = false;
            while (i < n) {
                const QChar c = text[i];
                if (c == '\\') {
                    decodeTclBackslash(text, &i, &val);
                    continue;
                }
                if (c == '"') {
                    closed = true;
                    ++i;
                    break;
                }
                if (c == '$' || c == '[') tok.hasDynamicSub = true;
                val += c;
                ++i;
            }
            if (!closed) {
                setErr(error, "Unclosed quote '\"' in SDC argument.");
                return false;
            }
            if (i < n && !isHorizontalSpace(text[i]) && text[i] != '\n') {
                setErr(error, "Unexpected characters after closing quote '\"' in SDC argument.");
                return false;
            }
            tok.value = val;
            tok.raw = text.mid(tokStart, i - tokStart);
            out->append(tok);
            continue;
        }

        if (text[i] == '[') {
            tok.wasBracketed = true;
            ++i;
            int brDepth = 1;
            int braceDepth = 0;
            bool inQuotes = false;
            const int innerStart = i;
            while (i < n && brDepth > 0) {
                const QChar c = text[i];
                if (c == '\\' && i + 1 < n) {
                    i += 2;
                    continue;
                }
                if (braceDepth > 0) {
                    if (c == '{') ++braceDepth;
                    else if (c == '}') --braceDepth;
                    ++i;
                    continue;
                }
                if (inQuotes) {
                    if (c == '"') inQuotes = false;
                    ++i;
                    continue;
                }
                if (c == '"') inQuotes = true;
                else if (c == '{') ++braceDepth;
                else if (c == '[') ++brDepth;
                else if (c == ']') {
                    --brDepth;
                    if (brDepth == 0) break;
                }
                ++i;
            }
            if (brDepth != 0) {
                setErr(error, "Unclosed bracket '[' in SDC argument.");
                return false;
            }
            tok.value = text.mid(innerStart, i - innerStart);
            ++i;
            if (i < n && !isHorizontalSpace(text[i]) && text[i] != '\n') {
                setErr(error, "Unexpected characters after closing bracket ']' in SDC argument.");
                return false;
            }
            tok.raw = text.mid(tokStart, i - tokStart);
            out->append(tok);
            continue;
        }

        // Bare word
        QString val;
        while (i < n && !isHorizontalSpace(text[i]) && text[i] != '\n') {
            const QChar c = text[i];
            if (c == '\\') {
                decodeTclBackslash(text, &i, &val);
                continue;
            }
            if (c == '$' || c == '[') tok.hasDynamicSub = true;
            if (c == ']' || c == '{' || c == '}' || c == '"') {
                // Reject unbalanced bare delimiters in known commands via dynamic flag
                tok.hasDynamicSub = true;
            }
            val += c;
            ++i;
        }
        tok.value = val;
        tok.raw = text.mid(tokStart, i - tokStart);
        out->append(tok);
    }
    return true;
}

bool tokenizeTclList(const QString& text, QStringList* out, QString* error) {
    out->clear();
    QList<SdcToken> tokens;
    if (!tokenizeTclWords(text, &tokens, error)) return false;
    for (const SdcToken& tok : tokens) {
        if (tok.wasBracketed) {
            setErr(error, "Unexpected command substitution inside Tcl list.");
            return false;
        }
        out->append(tok.value);
    }
    return true;
}

bool isFlagToken(const SdcToken& tok) {
    if (tok.wasQuoted || tok.wasBraced || tok.wasBracketed) return false;
    if (tok.value.size() < 2 || tok.value[0] != '-') return false;
    const QChar c1 = tok.value[1];
    if (c1.isDigit() || c1 == '.') return false;
    return true;
}

bool parseStrictDoubleTok(const SdcToken& tok, const QString& label, double* out, QString* error) {
    if (tok.wasBracketed || tok.hasDynamicSub) {
        setErr(error, QString("%1 cannot use Tcl substitution ('%2').").arg(label, tok.raw));
        return false;
    }
    bool ok = false;
    const double v = tok.value.trimmed().toDouble(&ok);
    if (!ok || !isFiniteDouble(v)) {
        setErr(error, QString("%1 must be a finite number (got '%2').").arg(label, tok.value));
        return false;
    }
    *out = v;
    return true;
}

bool parseStrictIntTok(const SdcToken& tok, const QString& label, int* out, QString* error) {
    if (tok.wasBracketed || tok.hasDynamicSub) {
        setErr(error, QString("%1 cannot use Tcl substitution ('%2').").arg(label, tok.raw));
        return false;
    }
    bool ok = false;
    const int v = tok.value.trimmed().toInt(&ok);
    if (!ok) {
        setErr(error, QString("%1 must be a whole number (got '%2').").arg(label, tok.value));
        return false;
    }
    *out = v;
    return true;
}

bool parsePlainNameTok(const SdcToken& tok, const QString& label, QString* out, QString* error) {
    if (tok.wasBracketed || tok.hasDynamicSub) {
        setErr(error, QString("%1 cannot use Tcl substitution ('%2').").arg(label, tok.raw));
        return false;
    }
    if (tok.value.trimmed().isEmpty() || tok.value.contains(QChar('\0'))) {
        setErr(error, QString("%1 must not be blank.").arg(label));
        return false;
    }
    *out = tok.value;
    return true;
}

bool parseListExprToken(const SdcToken& tok, const QString& label, QStringList* out, QString* error) {
    out->clear();
    if (tok.wasBracketed) {
        QList<SdcToken> inner;
        if (!tokenizeTclWords(tok.value, &inner, error)) return false;
        if (inner.isEmpty() || inner[0].value != "list") {
            setErr(error, QString("Unsupported command substitution '[%1]' in %2; use [list ...] or braces.")
                              .arg(tok.value, label));
            return false;
        }
        for (int i = 1; i < inner.size(); ++i) {
            if (inner[i].wasBracketed || inner[i].hasDynamicSub) {
                setErr(error, QString("Nested Tcl substitution is not supported in %1.").arg(label));
                return false;
            }
            out->append(inner[i].value);
        }
        return true;
    }
    if (tok.wasBraced) {
        return tokenizeTclList(tok.value, out, error);
    }
    if (tok.hasDynamicSub) {
        setErr(error, QString("Unsupported Tcl substitution in %1 ('%2'). Brace bus names like {din[0]}.").arg(label, tok.raw));
        return false;
    }
    if (tok.value.isEmpty()) {
        setErr(error, QString("%1 must not be empty.").arg(label));
        return false;
    }
    out->append(tok.value);
    return true;
}

bool parseGetterKind(const QString& cmd, PathObjectKind* out) {
    if (cmd == "get_ports") { *out = PathObjectKind::Ports; return true; }
    if (cmd == "get_pins") { *out = PathObjectKind::Pins; return true; }
    if (cmd == "get_clocks") { *out = PathObjectKind::Clocks; return true; }
    if (cmd == "get_cells") { *out = PathObjectKind::Cells; return true; }
    if (cmd == "get_nets") { *out = PathObjectKind::Nets; return true; }
    return false;
}

bool parseObjectSpec(const SdcToken& tok, PathObjectKind defaultKind, const QString& cmdName,
                     const QString& role, PathObjectKind* kindOut, QStringList* namesOut,
                     bool allowAnyGetter, QString* error) {
    namesOut->clear();
    if (tok.wasBracketed) {
        QList<SdcToken> inner;
        if (!tokenizeTclWords(tok.value, &inner, error)) return false;
        if (inner.isEmpty()) {
            setErr(error, QString("Empty command substitution in %1 %2.").arg(cmdName, role));
            return false;
        }
        const QString getter = inner[0].value;
        if (getter == "list") {
            *kindOut = defaultKind;
            for (int i = 1; i < inner.size(); ++i) {
                if (inner[i].wasBracketed || inner[i].hasDynamicSub) {
                    setErr(error, QString("Unsupported nested substitution in %1 %2.").arg(cmdName, role));
                    return false;
                }
                namesOut->append(inner[i].value);
            }
            if (namesOut->isEmpty()) {
                setErr(error, QString("%1 %2 list must not be empty.").arg(cmdName, role));
                return false;
            }
            return true;
        }
        PathObjectKind pk = defaultKind;
        if (!parseGetterKind(getter, &pk)) {
            setErr(error, QString("Unsupported object selector '[%1]' in %2; use [%3 ...].")
                              .arg(tok.value, cmdName, pathObjectGetter(defaultKind)));
            return false;
        }
        if (!allowAnyGetter && pk != defaultKind) {
            setErr(error, QString("Expected %1 in %2 %3, not %4.")
                              .arg(pathObjectGetter(defaultKind), cmdName, role, getter));
            return false;
        }
        if (inner.size() != 2) {
            setErr(error, QString("%1 inside %2 %3 expects exactly one pattern or list argument.")
                              .arg(getter, cmdName, role));
            return false;
        }
        *kindOut = pk;
        return parseListExprToken(inner[1], cmdName + " " + role, namesOut, error);
    }

    *kindOut = defaultKind;
    return parseListExprToken(tok, cmdName + " " + role, namesOut, error);
}

bool isKnownSdcCommand(const QString& cmd) {
    static const QSet<QString> kKnown = {
        "create_clock",
        "create_generated_clock",
        "set_input_delay",
        "set_output_delay",
        "set_false_path",
        "set_multicycle_path",
        "set_max_delay",
        "set_min_delay",
        "set_clock_groups",
        "set_clock_uncertainty",
    };
    return kKnown.contains(cmd);
}

bool parseKnownCommandTokens(const QList<SdcToken>& tokens, TimingConstraint* out, QString* error) {
    if (tokens.isEmpty()) {
        setErr(error, "Empty SDC command.");
        return false;
    }
    const QString cmd = tokens[0].value;
    TimingConstraint c;

    auto requireNext = [&](int& i, const QString& flag) -> const SdcToken* {
        if (i + 1 >= tokens.size()) {
            setErr(error, QString("%1 flag '%2' requires a value.").arg(cmd, flag));
            return nullptr;
        }
        ++i;
        return &tokens[i];
    };

    if (cmd == "create_clock") {
        c.kind = ConstraintKind::CreateClock;
        bool hasPeriod = false;
        bool hasName = false;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-name") {
                    const SdcToken* v = requireNext(i, "-name");
                    if (!v || !parsePlainNameTok(*v, "Clock name", &c.name, error)) return false;
                    hasName = true;
                } else if (t.value == "-period") {
                    const SdcToken* v = requireNext(i, "-period");
                    if (!v || !parseStrictDoubleTok(*v, "Clock period", &c.period, error)) return false;
                    hasPeriod = true;
                } else if (t.value == "-waveform") {
                    const SdcToken* v = requireNext(i, "-waveform");
                    if (!v) return false;
                    QStringList edges;
                    if (!parseListExprToken(*v, "Waveform", &edges, error)) return false;
                    if (edges.size() != 2) {
                        setErr(error, "create_clock -waveform expects exactly two numbers {rise fall}.");
                        return false;
                    }
                    bool okR = false, okF = false;
                    c.riseEdge = edges[0].toDouble(&okR);
                    c.fallEdge = edges[1].toDouble(&okF);
                    if (!okR || !okF || !isFiniteDouble(c.riseEdge) || !isFiniteDouble(c.fallEdge)) {
                        setErr(error, "create_clock -waveform edges must be finite numbers.");
                        return false;
                    }
                    c.useWaveform = true;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in create_clock.").arg(t.value));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (!hasPeriod) {
            setErr(error, "create_clock requires -period.");
            return false;
        }
        if (positional.size() != 1) {
            setErr(error, "create_clock requires a port list (e.g. [get_ports {clk}]).");
            return false;
        }
        PathObjectKind pk = PathObjectKind::Ports;
        if (!parseObjectSpec(positional[0], PathObjectKind::Ports, cmd, "ports", &pk, &c.ports, false, error)) {
            return false;
        }
        if (!hasName && c.ports.size() == 1) c.name = c.ports.first();
    } else if (cmd == "create_generated_clock") {
        c.kind = ConstraintKind::GeneratedClock;
        bool hasName = false, hasSource = false;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-name") {
                    const SdcToken* v = requireNext(i, "-name");
                    if (!v || !parsePlainNameTok(*v, "Generated clock name", &c.name, error)) return false;
                    hasName = true;
                } else if (t.value == "-source") {
                    const SdcToken* v = requireNext(i, "-source");
                    if (!v) return false;
                    QStringList srcs;
                    if (!parseObjectSpec(*v, PathObjectKind::Pins, cmd, "-source", &c.sourceKind, &srcs, true, error)) {
                        return false;
                    }
                    if (c.sourceKind != PathObjectKind::Pins && c.sourceKind != PathObjectKind::Ports) {
                        setErr(error, "create_generated_clock -source must use get_pins or get_ports.");
                        return false;
                    }
                    if (srcs.size() != 1) {
                        setErr(error, "create_generated_clock -source must specify exactly one pin or port.");
                        return false;
                    }
                    c.sourcePin = srcs.first();
                    hasSource = true;
                } else if (t.value == "-master_clock") {
                    const SdcToken* v = requireNext(i, "-master_clock");
                    if (!v || !parsePlainNameTok(*v, "Master clock", &c.masterClock, error)) return false;
                } else if (t.value == "-divide_by") {
                    const SdcToken* v = requireNext(i, "-divide_by");
                    if (!v || !parseStrictIntTok(*v, "Divide by", &c.divideBy, error)) return false;
                    c.hasDivideBy = true;
                } else if (t.value == "-multiply_by") {
                    const SdcToken* v = requireNext(i, "-multiply_by");
                    if (!v || !parseStrictIntTok(*v, "Multiply by", &c.multiplyBy, error)) return false;
                    c.hasMultiplyBy = true;
                } else if (t.value == "-invert") {
                    c.invert = true;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in create_generated_clock.").arg(t.value));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (!hasName) { setErr(error, "create_generated_clock requires -name."); return false; }
        if (!hasSource) { setErr(error, "create_generated_clock requires -source."); return false; }
        if (positional.size() != 1) {
            setErr(error, "create_generated_clock requires target pins or ports.");
            return false;
        }
        if (!parseObjectSpec(positional[0], PathObjectKind::Pins, cmd, "targets", &c.targetKind, &c.ports, true, error)) {
            return false;
        }
        if (c.targetKind != PathObjectKind::Pins && c.targetKind != PathObjectKind::Ports) {
            setErr(error, "create_generated_clock targets must use get_pins or get_ports.");
            return false;
        }
    } else if (cmd == "set_input_delay" || cmd == "set_output_delay") {
        c.kind = (cmd == "set_input_delay") ? ConstraintKind::InputDelay : ConstraintKind::OutputDelay;
        bool hasClock = false, hasMax = false, hasMin = false;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-clock") {
                    const SdcToken* v = requireNext(i, "-clock");
                    if (!v || !parsePlainNameTok(*v, "Reference clock", &c.clock, error)) return false;
                    hasClock = true;
                } else if (t.value == "-clock_fall") {
                    c.clockEdge = ClockEdge::Fall;
                } else if (t.value == "-max") {
                    hasMax = true;
                } else if (t.value == "-min") {
                    hasMin = true;
                } else if (t.value == "-add_delay") {
                    c.addDelay = true;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in %2.").arg(t.value, cmd));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (!hasClock) { setErr(error, QString("%1 requires -clock.").arg(cmd)); return false; }
        if (hasMax && !hasMin) c.delayBound = DelayBound::Max;
        else if (hasMin && !hasMax) c.delayBound = DelayBound::Min;
        else c.delayBound = DelayBound::Both;
        if (positional.size() != 2) {
            setErr(error, QString("%1 requires a delay value and port list.").arg(cmd));
            return false;
        }
        if (!parseStrictDoubleTok(positional[0], "Delay value", &c.delay, error)) return false;
        PathObjectKind pk = PathObjectKind::Ports;
        if (!parseObjectSpec(positional[1], PathObjectKind::Ports, cmd, "ports", &pk, &c.ports, false, error)) {
            return false;
        }
    } else if (cmd == "set_false_path") {
        c.kind = ConstraintKind::FalsePath;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (!isFlagToken(t)) {
                setErr(error, QString("Unexpected argument '%1' in set_false_path.").arg(t.raw));
                return false;
            }
            if (t.value == "-from") {
                const SdcToken* v = requireNext(i, "-from");
                if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-from", &c.fromKind, &c.from, true, error)) return false;
            } else if (t.value == "-through") {
                const SdcToken* v = requireNext(i, "-through");
                if (!v || !parseObjectSpec(*v, PathObjectKind::Pins, cmd, "-through", &c.throughKind, &c.through, true, error)) return false;
            } else if (t.value == "-to") {
                const SdcToken* v = requireNext(i, "-to");
                if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-to", &c.toKind, &c.to, true, error)) return false;
            } else {
                setErr(error, QString("Unsupported flag '%1' in set_false_path.").arg(t.value));
                return false;
            }
        }
    } else if (cmd == "set_multicycle_path") {
        c.kind = ConstraintKind::MulticyclePath;
        bool hasSetup = false, hasHold = false, hasStart = false, hasEnd = false;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-setup") hasSetup = true;
                else if (t.value == "-hold") hasHold = true;
                else if (t.value == "-start") hasStart = true;
                else if (t.value == "-end") hasEnd = true;
                else if (t.value == "-from") {
                    const SdcToken* v = requireNext(i, "-from");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-from", &c.fromKind, &c.from, true, error)) return false;
                } else if (t.value == "-through") {
                    const SdcToken* v = requireNext(i, "-through");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Pins, cmd, "-through", &c.throughKind, &c.through, true, error)) return false;
                } else if (t.value == "-to") {
                    const SdcToken* v = requireNext(i, "-to");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-to", &c.toKind, &c.to, true, error)) return false;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in set_multicycle_path.").arg(t.value));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (hasSetup && hasHold) {
            setErr(error, "set_multicycle_path cannot specify both -setup and -hold on the same line.");
            return false;
        }
        if (hasStart && hasEnd) {
            setErr(error, "set_multicycle_path cannot specify both -start and -end.");
            return false;
        }
        if (hasStart) c.referenceEdge = MulticycleEdge::Start;
        if (hasEnd) c.referenceEdge = MulticycleEdge::End;
        if (positional.size() != 1) {
            setErr(error, "set_multicycle_path requires exactly one cycle count.");
            return false;
        }
        int cycles = 0;
        if (!parseStrictIntTok(positional[0], "Multicycle count", &cycles, error)) return false;
        if (hasHold) {
            c.hasHoldCycles = true;
            c.holdCycles = cycles;
        } else {
            c.hasSetupCycles = true;
            c.setupCycles = cycles;
        }
    } else if (cmd == "set_max_delay" || cmd == "set_min_delay") {
        c.kind = (cmd == "set_max_delay") ? ConstraintKind::MaxDelay : ConstraintKind::MinDelay;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-ignore_clock_latency") c.ignoreClockLatency = true;
                else if (t.value == "-from") {
                    const SdcToken* v = requireNext(i, "-from");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-from", &c.fromKind, &c.from, true, error)) return false;
                } else if (t.value == "-through") {
                    const SdcToken* v = requireNext(i, "-through");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Pins, cmd, "-through", &c.throughKind, &c.through, true, error)) return false;
                } else if (t.value == "-to") {
                    const SdcToken* v = requireNext(i, "-to");
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-to", &c.toKind, &c.to, true, error)) return false;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in %2.").arg(t.value, cmd));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (positional.size() != 1) {
            setErr(error, QString("%1 requires exactly one delay value.").arg(cmd));
            return false;
        }
        if (!parseStrictDoubleTok(positional[0], "Delay value", &c.delay, error)) return false;
    } else if (cmd == "set_clock_groups") {
        c.kind = ConstraintKind::ClockGroups;
        int relCount = 0;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (!isFlagToken(t)) {
                setErr(error, QString("Unexpected argument '%1' in set_clock_groups.").arg(t.raw));
                return false;
            }
            if (t.value == "-name") {
                const SdcToken* v = requireNext(i, "-name");
                if (!v || !parsePlainNameTok(*v, "Clock group name", &c.name, error)) return false;
            } else if (t.value == "-asynchronous") {
                c.groupRelation = ClockGroupRelation::Asynchronous;
                ++relCount;
            } else if (t.value == "-logically_exclusive") {
                c.groupRelation = ClockGroupRelation::LogicallyExclusive;
                ++relCount;
            } else if (t.value == "-physically_exclusive") {
                c.groupRelation = ClockGroupRelation::PhysicallyExclusive;
                ++relCount;
            } else if (t.value == "-allow_paths") {
                c.allowPaths = true;
            } else if (t.value == "-group") {
                const SdcToken* v = requireNext(i, "-group");
                if (!v) return false;
                PathObjectKind pk = PathObjectKind::Clocks;
                QStringList grp;
                if (!parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-group", &pk, &grp, false, error)) return false;
                c.clockGroups.append(grp);
            } else {
                setErr(error, QString("Unsupported flag '%1' in set_clock_groups.").arg(t.value));
                return false;
            }
        }
        if (relCount != 1) {
            setErr(error, "set_clock_groups requires exactly one of -asynchronous, -logically_exclusive, or -physically_exclusive.");
            return false;
        }
    } else if (cmd == "set_clock_uncertainty") {
        c.kind = ConstraintKind::ClockUncertainty;
        bool hasSetup = false, hasHold = false, hasFrom = false, hasTo = false;
        QList<SdcToken> positional;
        for (int i = 1; i < tokens.size(); ++i) {
            const SdcToken& t = tokens[i];
            if (isFlagToken(t)) {
                if (t.value == "-setup") hasSetup = true;
                else if (t.value == "-hold") hasHold = true;
                else if (t.value == "-from") {
                    const SdcToken* v = requireNext(i, "-from");
                    PathObjectKind pk = PathObjectKind::Clocks;
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-from", &pk, &c.from, false, error)) return false;
                    hasFrom = true;
                } else if (t.value == "-to") {
                    const SdcToken* v = requireNext(i, "-to");
                    PathObjectKind pk = PathObjectKind::Clocks;
                    if (!v || !parseObjectSpec(*v, PathObjectKind::Clocks, cmd, "-to", &pk, &c.to, false, error)) return false;
                    hasTo = true;
                } else {
                    setErr(error, QString("Unsupported flag '%1' in set_clock_uncertainty.").arg(t.value));
                    return false;
                }
            } else {
                positional.append(t);
            }
        }
        if (hasSetup && hasHold) {
            setErr(error, "set_clock_uncertainty cannot specify both -setup and -hold on the same line.");
            return false;
        }
        if (hasFrom != hasTo) {
            setErr(error, "set_clock_uncertainty inter-clock mode requires both -from and -to.");
            return false;
        }
        c.interClock = (hasFrom && hasTo);
        double unc = 0.0;
        if (c.interClock) {
            if (positional.size() != 1) {
                setErr(error, "Inter-clock set_clock_uncertainty requires exactly one uncertainty value.");
                return false;
            }
            if (!parseStrictDoubleTok(positional[0], "Uncertainty value", &unc, error)) return false;
        } else {
            if (positional.size() != 2) {
                setErr(error, "set_clock_uncertainty requires an uncertainty value and target clock list.");
                return false;
            }
            if (!parseStrictDoubleTok(positional[0], "Uncertainty value", &unc, error)) return false;
            PathObjectKind pk = PathObjectKind::Clocks;
            if (!parseObjectSpec(positional[1], PathObjectKind::Clocks, cmd, "clocks", &pk, &c.clocks, false, error)) {
                return false;
            }
        }
        if (hasSetup) {
            c.hasSetupUncertainty = true;
            c.setupUncertainty = unc;
        } else if (hasHold) {
            c.hasHoldUncertainty = true;
            c.holdUncertainty = unc;
        } else {
            c.hasSetupUncertainty = true;
            c.setupUncertainty = unc;
            c.hasHoldUncertainty = true;
            c.holdUncertainty = unc;
        }
    } else {
        setErr(error, QString("Unsupported SDC command '%1'.").arg(cmd));
        return false;
    }

    if (!c.validate(error)) return false;
    *out = c;
    return true;
}

bool tryMergePairedRow(ConstraintRow* prev, const ConstraintRow& cur) {
    if (!prev || prev->isPassthrough || cur.isPassthrough) return false;
    if (prev->enabled != cur.enabled) return false;
    if (prev->constraint.kind != cur.constraint.kind) return false;

    TimingConstraint& a = prev->constraint;
    const TimingConstraint& b = cur.constraint;

    if (a.kind == ConstraintKind::MulticyclePath) {
        const bool scopeMatch = a.referenceEdge == b.referenceEdge &&
                                a.from == b.from && a.fromKind == b.fromKind &&
                                a.through == b.through && a.throughKind == b.throughKind &&
                                a.to == b.to && a.toKind == b.toKind;
        if (scopeMatch && a.hasSetupCycles && !a.hasHoldCycles && !b.hasSetupCycles && b.hasHoldCycles) {
            a.hasHoldCycles = true;
            a.holdCycles = b.holdCycles;
            return true;
        }
    } else if (a.kind == ConstraintKind::ClockUncertainty) {
        const bool scopeMatch = a.interClock == b.interClock &&
                                (a.interClock ? (a.from == b.from && a.to == b.to) : (a.clocks == b.clocks));
        if (scopeMatch && a.hasSetupUncertainty && !a.hasHoldUncertainty &&
            !b.hasSetupUncertainty && b.hasHoldUncertainty) {
            a.hasHoldUncertainty = true;
            a.holdUncertainty = b.holdUncertainty;
            return true;
        }
    }
    return false;
}

bool parseStrictJsonInt(const QJsonObject& obj, const QString& key, int* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        setErr(error, QString("Field '%1' must be a whole number.").arg(key));
        return false;
    }
    const double d = v.toDouble();
    if (!isFiniteDouble(d) || std::floor(d) != d || d < -2147483648.0 || d > 2147483647.0) {
        setErr(error, QString("Field '%1' must be a finite whole number.").arg(key));
        return false;
    }
    *out = static_cast<int>(d);
    return true;
}

bool parseStrictJsonBool(const QJsonObject& obj, const QString& key, bool* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) {
        setErr(error, QString("Field '%1' must be true or false.").arg(key));
        return false;
    }
    *out = v.toBool();
    return true;
}

bool parseStrictJsonString(const QJsonObject& obj, const QString& key, QString* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isString()) {
        setErr(error, QString("Field '%1' must be text.").arg(key));
        return false;
    }
    *out = v.toString();
    return true;
}

bool checkKeys(const QJsonObject& obj, const QSet<QString>& allowed, const QString& where, QString* error) {
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            setErr(error, QString("Unknown field '%1' in %2.").arg(it.key(), where));
            return false;
        }
    }
    return true;
}

bool atomicWriteUtf8(const QString& path, const QByteArray& bytes, QString* error) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        setErr(error, "Output file path must not be blank.");
        return false;
    }
    QSaveFile file(trimmed);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setErr(error, QString("Could not open '%1' for writing: %2.").arg(trimmed, file.errorString()));
        return false;
    }
    if (file.write(bytes) != bytes.size()) {
        const QString reason = file.errorString();
        file.cancelWriting();
        setErr(error, QString("Could not write '%1': %2.").arg(trimmed, reason));
        return false;
    }
    if (!file.commit()) {
        setErr(error, QString("Could not commit '%1': %2.").arg(trimmed, file.errorString()));
        return false;
    }
    return true;
}

QStringList splitCsvTargets(const QString& text) {
    QStringList out;
    for (const QString& part : text.split(',')) {
        const QString t = part.trimmed();
        if (!t.isEmpty()) out << t;
    }
    return out;
}

QString rowKindDisplay(const ConstraintRow& row) {
    if (row.isPassthrough) {
        if (row.isBlankLine()) return "Blank";
        if (row.isCommentLine()) return "Comment";
        return "Passthrough";
    }
    return constraintKindLabel(row.constraint.kind);
}

QString singleLineSdc(const QString& sdc) {
    if (!sdc.contains('\n')) return sdc;
    return sdc.split('\n').join("; ");
}

}  // namespace

// ── Public enum & diagnostic helpers ──────────────────────────────────────────────────────────────────────────────

QString sdcSeverityName(SdcSeverity severity) {
    switch (severity) {
    case SdcSeverity::Info: return "info";
    case SdcSeverity::Warning: return "warning";
    case SdcSeverity::Error: return "error";
    }
    return "error";
}

QJsonObject SdcDiagnostic::toJson() const {
    QJsonObject obj;
    if (line > 0) obj.insert("line", line);
    if (rowId > 0) obj.insert("row_id", rowId);
    obj.insert("severity", sdcSeverityName(severity));
    obj.insert("message", message);
    if (!sdc.isEmpty()) obj.insert("sdc", sdc);
    return obj;
}

QString SdcImportResult::summary() const {
    QStringList parts;
    parts << QString("%1 constraint(s)").arg(importedCount);
    if (passthroughCount > 0) parts << QString("%1 passthrough").arg(passthroughCount);
    if (warningCount > 0) parts << QString("%1 warning(s)").arg(warningCount);
    if (errorCount > 0) parts << QString("%1 error(s)").arg(errorCount);
    return parts.join(" · ");
}

QString SdcImportResult::firstError() const {
    for (const SdcDiagnostic& d : diagnostics) {
        if (d.severity == SdcSeverity::Error) {
            return d.line > 0 ? QString("Line %1: %2").arg(d.line).arg(d.message) : d.message;
        }
    }
    return {};
}

bool ConstraintRow::isBlankLine() const {
    return isPassthrough && rawSdc.trimmed().isEmpty();
}

bool ConstraintRow::isCommentLine() const {
    return isPassthrough && rawSdc.trimmed().startsWith('#');
}

bool ConstraintRow::isUnknownCommand() const {
    return isPassthrough && !isBlankLine() && !isCommentLine();
}

QString ConstraintRow::effectiveSdc(QString* error) const {
    if (error) error->clear();
    if (isPassthrough) {
        if (enabled) return rawSdc;
        return rawSdc.isEmpty() ? QString(kDisabledPrefixTrimmed) : prefixLines(rawSdc, kDisabledPrefix);
    }
    const QString sdc = constraint.toSdc(error);
    if (sdc.isEmpty()) return {};
    return enabled ? sdc : prefixLines(sdc, kDisabledPrefix);
}

bool ConstraintRow::operator==(const ConstraintRow& o) const {
    return id == o.id && enabled == o.enabled && comment == o.comment &&
           isPassthrough == o.isPassthrough &&
           (isPassthrough ? (rawSdc == o.rawSdc) : (constraint == o.constraint));
}

QString constraintCategoryName(ConstraintCategory category) {
    switch (category) {
    case ConstraintCategory::All: return "all";
    case ConstraintCategory::Clocks: return "clocks";
    case ConstraintCategory::GeneratedClocks: return "generated_clocks";
    case ConstraintCategory::IoDelays: return "io_delays";
    case ConstraintCategory::FalsePaths: return "false_paths";
    case ConstraintCategory::MulticyclePaths: return "multicycle_paths";
    case ConstraintCategory::DelayBounds: return "delay_bounds";
    case ConstraintCategory::ClockGroups: return "clock_groups";
    case ConstraintCategory::ClockUncertainty: return "clock_uncertainty";
    case ConstraintCategory::Passthrough: return "passthrough";
    case ConstraintCategory::Invalid: return "invalid";
    }
    return "all";
}

QString constraintCategoryLabel(ConstraintCategory category) {
    switch (category) {
    case ConstraintCategory::All: return "All";
    case ConstraintCategory::Clocks: return "Clocks";
    case ConstraintCategory::GeneratedClocks: return "Generated Clocks";
    case ConstraintCategory::IoDelays: return "I/O Delays";
    case ConstraintCategory::FalsePaths: return "False Paths";
    case ConstraintCategory::MulticyclePaths: return "Multicycle Paths";
    case ConstraintCategory::DelayBounds: return "Delay Bounds";
    case ConstraintCategory::ClockGroups: return "Clock Groups";
    case ConstraintCategory::ClockUncertainty: return "Clock Uncertainty";
    case ConstraintCategory::Passthrough: return "Passthrough / Other";
    case ConstraintCategory::Invalid: return "Invalid";
    }
    return "All";
}

bool parseConstraintCategory(const QString& text, ConstraintCategory* out) {
    const QString key = text.trimmed().toLower();
    static const ConstraintCategory kAll[] = {
        ConstraintCategory::All,
        ConstraintCategory::Clocks,
        ConstraintCategory::GeneratedClocks,
        ConstraintCategory::IoDelays,
        ConstraintCategory::FalsePaths,
        ConstraintCategory::MulticyclePaths,
        ConstraintCategory::DelayBounds,
        ConstraintCategory::ClockGroups,
        ConstraintCategory::ClockUncertainty,
        ConstraintCategory::Passthrough,
        ConstraintCategory::Invalid,
    };
    for (ConstraintCategory c : kAll) {
        if (key == constraintCategoryName(c)) {
            if (out) *out = c;
            return true;
        }
    }
    return false;
}

bool rowMatchesCategory(const ConstraintRow& row, ConstraintCategory category) {
    if (category == ConstraintCategory::All) return true;
    if (category == ConstraintCategory::Invalid) {
        return !row.isPassthrough && !row.constraint.validate(nullptr);
    }
    if (row.isPassthrough) return category == ConstraintCategory::Passthrough;
    switch (row.constraint.kind) {
    case ConstraintKind::CreateClock: return category == ConstraintCategory::Clocks;
    case ConstraintKind::GeneratedClock: return category == ConstraintCategory::GeneratedClocks;
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay: return category == ConstraintCategory::IoDelays;
    case ConstraintKind::FalsePath: return category == ConstraintCategory::FalsePaths;
    case ConstraintKind::MulticyclePath: return category == ConstraintCategory::MulticyclePaths;
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay: return category == ConstraintCategory::DelayBounds;
    case ConstraintKind::ClockGroups: return category == ConstraintCategory::ClockGroups;
    case ConstraintKind::ClockUncertainty: return category == ConstraintCategory::ClockUncertainty;
    }
    return false;
}

bool parseSdcCommand(const QString& text, TimingConstraint* out, QString* error) {
    if (error) error->clear();
    if (!out) {
        setErr(error, "Output constraint pointer is null.");
        return false;
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        setErr(error, "SDC command must not be blank.");
        return false;
    }

    SdcImportResult res;
    QList<RawStatement> stmts;
    if (!splitSdcStatements(trimmed, &stmts, &res)) {
        setErr(error, res.firstError());
        return false;
    }

    QList<ConstraintRow> rows;
    for (const RawStatement& st : stmts) {
        if (st.isBlank || st.isComment) continue;
        QList<SdcToken> tokens;
        QString tokErr;
        if (!tokenizeTclWords(st.text, &tokens, &tokErr)) {
            setErr(error, tokErr);
            return false;
        }
        if (tokens.isEmpty()) continue;
        const QString cmd = tokens[0].value;
        if (!isKnownSdcCommand(cmd)) {
            setErr(error, QString("Unsupported SDC command '%1'.").arg(cmd));
            return false;
        }
        ConstraintRow row;
        row.enabled = !st.disabledPrefixed;
        QString parseErr;
        if (!parseKnownCommandTokens(tokens, &row.constraint, &parseErr)) {
            setErr(error, parseErr);
            return false;
        }
        if (!rows.isEmpty() && tryMergePairedRow(&rows.last(), row)) continue;
        rows.append(row);
    }

    if (rows.isEmpty()) {
        setErr(error, "Enter a valid SDC timing constraint command.");
        return false;
    }
    if (rows.size() > 1) {
        setErr(error, "Enter a single SDC constraint (or a paired -setup and -hold command).");
        return false;
    }
    *out = rows.first().constraint;
    return true;
}

QString formatConstraintKeyParams(const TimingConstraint& c) {
    switch (c.kind) {
    case ConstraintKind::CreateClock: {
        QString s = QString("period=%1").arg(formatNum(c.period));
        if (c.useWaveform) s += QString(" wave=%1:%2").arg(formatNum(c.riseEdge), formatNum(c.fallEdge));
        return s;
    }
    case ConstraintKind::GeneratedClock: {
        QStringList parts;
        if (c.hasMultiplyBy) parts << QString("x%1").arg(c.multiplyBy);
        if (c.hasDivideBy) parts << QString("/%1").arg(c.divideBy);
        if (c.invert) parts << "inv";
        return parts.join(' ');
    }
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay: {
        QStringList flags;
        if (c.delayBound != DelayBound::Both) flags << delayBoundName(c.delayBound);
        if (c.clockEdge == ClockEdge::Fall) flags << "fall";
        if (c.addDelay) flags << "add";
        return flags.isEmpty() ? formatNum(c.delay)
                               : QString("%1 (%2)").arg(formatNum(c.delay), flags.join(", "));
    }
    case ConstraintKind::FalsePath:
        return "excluded";
    case ConstraintKind::MulticyclePath: {
        QStringList parts;
        if (c.hasSetupCycles) parts << QString("setup=%1").arg(c.setupCycles);
        if (c.hasHoldCycles) parts << QString("hold=%1").arg(c.holdCycles);
        if (c.referenceEdge != MulticycleEdge::Default) parts << multicycleEdgeName(c.referenceEdge);
        return parts.join(' ');
    }
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        return c.ignoreClockLatency ? QString("%1 ignore_latency").arg(formatNum(c.delay)) : formatNum(c.delay);
    case ConstraintKind::ClockGroups: {
        QString s = QString("%1 (%2 groups)").arg(clockGroupRelationName(c.groupRelation)).arg(c.clockGroups.size());
        if (c.allowPaths) s += " allow_paths";
        return s;
    }
    case ConstraintKind::ClockUncertainty: {
        QStringList parts;
        if (c.hasSetupUncertainty) parts << QString("setup=%1").arg(formatNum(c.setupUncertainty));
        if (c.hasHoldUncertainty) parts << QString("hold=%1").arg(formatNum(c.holdUncertainty));
        return parts.join(' ');
    }
    }
    return {};
}

bool applyConstraintKeyParams(const TimingConstraint& base, const QString& text,
                              TimingConstraint* out, QString* error) {
    if (error) error->clear();
    if (!out) {
        setErr(error, "Output constraint pointer is null.");
        return false;
    }
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty()) {
        setErr(error, "Key parameters cannot be blank.");
        return false;
    }
    TimingConstraint c = base;
    QString normalized = cleaned;
    normalized.replace(',', ' ');
    normalized.replace('(', ' ');
    normalized.replace(')', ' ');
    const QStringList parts = normalized.split(' ', Qt::SkipEmptyParts);

    auto parseD = [&](const QString& s, const QString& label, double* dst) -> bool {
        bool ok = false;
        const double v = s.toDouble(&ok);
        if (!ok || !isFiniteDouble(v)) {
            setErr(error, QString("%1 must be a finite number (got '%2').").arg(label, s));
            return false;
        }
        *dst = v;
        return true;
    };
    auto parseI = [&](const QString& s, const QString& label, int* dst) -> bool {
        bool ok = false;
        const int v = s.toInt(&ok);
        if (!ok) {
            setErr(error, QString("%1 must be a whole number (got '%2').").arg(label, s));
            return false;
        }
        *dst = v;
        return true;
    };

    switch (c.kind) {
    case ConstraintKind::CreateClock: {
        bool sawWave = false;
        for (const QString& p : parts) {
            if (p.startsWith("period=")) {
                if (!parseD(p.mid(7), "Clock period", &c.period)) return false;
            } else if (p.startsWith("wave=")) {
                const QStringList wf = p.mid(5).split(':');
                if (wf.size() != 2 || !parseD(wf[0], "Rise edge", &c.riseEdge) ||
                    !parseD(wf[1], "Fall edge", &c.fallEdge)) {
                    setErr(error, "Waveform must be formatted as wave=rise:fall.");
                    return false;
                }
                c.useWaveform = true;
                sawWave = true;
            } else if (p.contains(':')) {
                const QStringList wf = p.split(':');
                if (wf.size() != 2 || !parseD(wf[0], "Rise edge", &c.riseEdge) ||
                    !parseD(wf[1], "Fall edge", &c.fallEdge)) {
                    setErr(error, "Waveform must be formatted as rise:fall.");
                    return false;
                }
                c.useWaveform = true;
                sawWave = true;
            } else if (p == "nowave") {
                c.useWaveform = false;
                sawWave = true;
            } else {
                if (!parseD(p, "Clock period", &c.period)) return false;
            }
        }
        if (!sawWave && c.useWaveform && c.fallEdge > c.period) {
            // Keep waveform consistent when period shrinks below old edges if caller passed only period
            if (c.period > 0.0) {
                c.riseEdge = 0.0;
                c.fallEdge = c.period * 0.5;
            }
        }
        break;
    }
    case ConstraintKind::GeneratedClock: {
        bool hasDiv = false, hasMul = false, inv = false;
        int div = 0, mul = 0;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low.startsWith('/') || low.startsWith("div=")) {
                const QString num = low.startsWith('/') ? p.mid(1) : p.mid(4);
                if (!parseI(num, "Divide by", &div)) return false;
                hasDiv = true;
            } else if (low.startsWith('x') || low.startsWith('*') || low.startsWith("mul=")) {
                const QString num = low.startsWith("mul=") ? p.mid(4) : p.mid(1);
                if (!parseI(num, "Multiply by", &mul)) return false;
                hasMul = true;
            } else if (low == "inv" || low == "invert") {
                inv = true;
            } else {
                setErr(error, QString("Unknown generated clock parameter '%1'. Use e.g. '/2', 'x3 /2', or 'inv'.").arg(p));
                return false;
            }
        }
        if (!hasDiv && !hasMul) {
            setErr(error, "Generated clock needs /N or xM.");
            return false;
        }
        c.hasDivideBy = hasDiv;
        c.divideBy = hasDiv ? div : 1;
        c.hasMultiplyBy = hasMul;
        c.multiplyBy = hasMul ? mul : 1;
        c.invert = inv;
        break;
    }
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay: {
        bool sawDelay = false, sawMax = false, sawMin = false, sawFall = false, sawAdd = false;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low.startsWith("delay=")) {
                if (!parseD(p.mid(6), "Delay", &c.delay)) return false;
                sawDelay = true;
            } else if (low == "max") {
                sawMax = true;
            } else if (low == "min") {
                sawMin = true;
            } else if (low == "both") {
                sawMax = true;
                sawMin = true;
            } else if (low == "fall") {
                sawFall = true;
            } else if (low == "rise") {
                sawFall = false;
            } else if (low == "add" || low == "add_delay") {
                sawAdd = true;
            } else if (!sawDelay) {
                if (!parseD(p, "Delay", &c.delay)) return false;
                sawDelay = true;
            } else {
                setErr(error, QString("Unknown delay parameter '%1'.").arg(p));
                return false;
            }
        }
        if (sawMax && !sawMin) c.delayBound = DelayBound::Max;
        else if (sawMin && !sawMax) c.delayBound = DelayBound::Min;
        else if (sawMax && sawMin) c.delayBound = DelayBound::Both;
        if (parts.contains("fall", Qt::CaseInsensitive) || parts.contains("rise", Qt::CaseInsensitive)) {
            c.clockEdge = sawFall ? ClockEdge::Fall : ClockEdge::Rise;
        }
        if (parts.contains("add", Qt::CaseInsensitive) || parts.contains("add_delay", Qt::CaseInsensitive)) {
            c.addDelay = sawAdd;
        }
        break;
    }
    case ConstraintKind::FalsePath:
        if (cleaned.toLower() != "excluded") {
            setErr(error, "False path has no numeric parameters; edit the SDC column or use Edit Form.");
            return false;
        }
        break;
    case ConstraintKind::MulticyclePath: {
        bool hasSetup = false, hasHold = false, sawKey = false;
        int setup = c.setupCycles, hold = c.holdCycles;
        MulticycleEdge edge = c.referenceEdge;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low.startsWith("setup=")) {
                if (!parseI(p.mid(6), "Setup cycles", &setup)) return false;
                hasSetup = true; sawKey = true;
            } else if (low.startsWith("hold=")) {
                if (!parseI(p.mid(5), "Hold cycles", &hold)) return false;
                hasHold = true; sawKey = true;
            } else if (low == "start") {
                edge = MulticycleEdge::Start;
            } else if (low == "end") {
                edge = MulticycleEdge::End;
            } else if (low == "default") {
                edge = MulticycleEdge::Default;
            } else if (!sawKey && parts.size() == 1) {
                if (!parseI(p, "Setup cycles", &setup)) return false;
                hasSetup = true; sawKey = true;
            } else {
                setErr(error, QString("Unknown multicycle parameter '%1'. Use e.g. 'setup=3 hold=2 end'.").arg(p));
                return false;
            }
        }
        if (sawKey) {
            c.hasSetupCycles = hasSetup;
            c.setupCycles = hasSetup ? setup : 1;
            c.hasHoldCycles = hasHold;
            c.holdCycles = hasHold ? hold : 0;
        }
        c.referenceEdge = edge;
        break;
    }
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay: {
        bool sawDelay = false;
        bool ign = false;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low.startsWith("delay=")) {
                if (!parseD(p.mid(6), "Delay", &c.delay)) return false;
                sawDelay = true;
            } else if (low == "ignore_latency" || low == "ignore_clock_latency") {
                ign = true;
            } else if (!sawDelay) {
                if (!parseD(p, "Delay", &c.delay)) return false;
                sawDelay = true;
            } else {
                setErr(error, QString("Unknown delay bound parameter '%1'.").arg(p));
                return false;
            }
        }
        if (sawDelay) c.ignoreClockLatency = ign;
        else c.ignoreClockLatency = ign || c.ignoreClockLatency;
        break;
    }
    case ConstraintKind::ClockGroups: {
        bool sawRel = false;
        bool allow = false;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low == "async" || low == "asynchronous") {
                c.groupRelation = ClockGroupRelation::Asynchronous; sawRel = true;
            } else if (low == "logical" || low == "logically_exclusive") {
                c.groupRelation = ClockGroupRelation::LogicallyExclusive; sawRel = true;
            } else if (low == "physical" || low == "physically_exclusive") {
                c.groupRelation = ClockGroupRelation::PhysicallyExclusive; sawRel = true;
            } else if (low == "allow_paths") {
                allow = true;
            } else if (low == "groups" || low == "group" || p.toInt() > 0) {
                continue;  // ignore decorative "(2 groups)" suffix
            } else {
                setErr(error, QString("Unknown clock group parameter '%1'. Use async, logical, or physical.").arg(p));
                return false;
            }
        }
        if (!sawRel && !allow) {
            setErr(error, "Specify async, logical, or physical (and optionally allow_paths).");
            return false;
        }
        c.allowPaths = allow;
        break;
    }
    case ConstraintKind::ClockUncertainty: {
        bool hasSetup = false, hasHold = false;
        double setup = c.setupUncertainty, hold = c.holdUncertainty;
        for (const QString& p : parts) {
            const QString low = p.toLower();
            if (low.startsWith("setup=")) {
                if (!parseD(p.mid(6), "Setup uncertainty", &setup)) return false;
                hasSetup = true;
            } else if (low.startsWith("hold=")) {
                if (!parseD(p.mid(5), "Hold uncertainty", &hold)) return false;
                hasHold = true;
            } else if (parts.size() == 1) {
                if (!parseD(p, "Setup uncertainty", &setup)) return false;
                hasSetup = true;
            } else {
                setErr(error, QString("Unknown uncertainty parameter '%1'. Use e.g. 'setup=0.15 hold=0.05'.").arg(p));
                return false;
            }
        }
        if (!hasSetup && !hasHold) {
            setErr(error, "Specify setup=<value> and/or hold=<value>.");
            return false;
        }
        c.hasSetupUncertainty = hasSetup;
        c.setupUncertainty = hasSetup ? setup : 0.0;
        c.hasHoldUncertainty = hasHold;
        c.holdUncertainty = hasHold ? hold : 0.0;
        break;
    }
    }

    if (!c.validate(error)) return false;
    *out = c;
    return true;
}

QString formatConstraintTargetSummary(const ConstraintRow& row) {
    if (row.isPassthrough) {
        if (row.isBlankLine()) return "(blank line)";
        if (row.isCommentLine()) return row.rawSdc.trimmed();
        const QString t = row.rawSdc.trimmed();
        return t.section(' ', 0, 0);
    }
    const TimingConstraint& c = row.constraint;
    auto pathStr = [&]() -> QString {
        QStringList segs;
        if (!c.from.isEmpty()) segs << shortList(c.from, 2);
        if (!c.through.isEmpty()) segs << ("thru " + shortList(c.through, 1));
        if (!c.to.isEmpty()) segs << shortList(c.to, 2);
        return segs.isEmpty() ? "-" : segs.join(" -> ");
    };
    switch (c.kind) {
    case ConstraintKind::CreateClock:
        return QString("%1 (%2)").arg(c.name, shortList(c.ports, 2));
    case ConstraintKind::GeneratedClock:
        return QString("%1 <- %2 (%3)").arg(c.name, c.sourcePin, shortList(c.ports, 1));
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay:
        return QString("%1 @ %2").arg(shortList(c.ports, 2), c.clock);
    case ConstraintKind::FalsePath:
    case ConstraintKind::MulticyclePath:
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        return pathStr();
    case ConstraintKind::ClockGroups: {
        QStringList grpNames;
        for (const QStringList& g : c.clockGroups) grpNames << ("{" + g.join(' ') + "}");
        const QString body = grpNames.join(" | ");
        return c.name.isEmpty() ? body : QString("%1: %2").arg(c.name, body);
    }
    case ConstraintKind::ClockUncertainty:
        return c.interClock ? QString("%1 -> %2").arg(shortList(c.from, 2), shortList(c.to, 2))
                            : shortList(c.clocks, 3);
    }
    return {};
}

// ── ConstraintStore ───────────────────────────────────────────────────────────────────────────────────────────────

ConstraintStore::ConstraintStore(QObject* parent) : QObject(parent) {}

int ConstraintStore::allocateId() { return nextId_++; }

void ConstraintStore::pushUndoSnapshot() {
    undoStack_.append(rows_);
    if (undoStack_.size() > kMaxUndoSteps) undoStack_.removeFirst();
    redoStack_.clear();
}

int ConstraintStore::addConstraint(const TimingConstraint& constraint, const QString& comment, bool enabled) {
    return insertConstraint(rows_.size(), constraint, comment, enabled);
}

int ConstraintStore::addPassthrough(const QString& rawSdc, const QString& comment, bool enabled) {
    pushUndoSnapshot();
    ConstraintRow row;
    row.id = allocateId();
    row.enabled = enabled;
    row.isPassthrough = true;
    row.rawSdc = rawSdc;
    row.comment = comment;
    rows_.append(row);
    emit changed();
    return row.id;
}

int ConstraintStore::insertConstraint(int index, const TimingConstraint& constraint, const QString& comment, bool enabled) {
    const int pos = std::clamp(index, 0, static_cast<int>(rows_.size()));
    pushUndoSnapshot();
    ConstraintRow row;
    row.id = allocateId();
    row.enabled = enabled;
    row.constraint = constraint;
    row.comment = comment;
    rows_.insert(pos, row);
    emit changed();
    return row.id;
}

bool ConstraintStore::updateConstraint(int id, const TimingConstraint& constraint, QString* error) {
    const int idx = indexOfId(id);
    if (idx < 0) {
        setErr(error, QString("Constraint row #%1 was not found.").arg(id));
        return false;
    }
    if (rows_[idx].isPassthrough) {
        setErr(error, QString("Row #%1 is a passthrough SDC line; use replaceRowWithConstraint to convert it.").arg(id));
        return false;
    }
    if (!constraint.validate(error)) return false;
    pushUndoSnapshot();
    rows_[idx].constraint = constraint;
    emit changed();
    return true;
}

bool ConstraintStore::updatePassthrough(int id, const QString& rawSdc, QString* error) {
    const int idx = indexOfId(id);
    if (idx < 0) {
        setErr(error, QString("Constraint row #%1 was not found.").arg(id));
        return false;
    }
    if (!rows_[idx].isPassthrough) {
        setErr(error, QString("Row #%1 is a structured constraint, not a passthrough line.").arg(id));
        return false;
    }
    if (rows_[idx].isUnknownCommand() && rawSdc.trimmed().isEmpty()) {
        setErr(error, "Passthrough SDC command cannot be blank.");
        return false;
    }
    pushUndoSnapshot();
    rows_[idx].rawSdc = rawSdc;
    emit changed();
    return true;
}

bool ConstraintStore::replaceRowWithConstraint(int id, const TimingConstraint& constraint, QString* error) {
    const int idx = indexOfId(id);
    if (idx < 0) {
        setErr(error, QString("Constraint row #%1 was not found.").arg(id));
        return false;
    }
    if (!constraint.validate(error)) return false;
    pushUndoSnapshot();
    rows_[idx].isPassthrough = false;
    rows_[idx].rawSdc.clear();
    rows_[idx].constraint = constraint;
    emit changed();
    return true;
}

bool ConstraintStore::removeConstraint(int id) {
    const int idx = indexOfId(id);
    if (idx < 0) return false;
    pushUndoSnapshot();
    rows_.removeAt(idx);
    emit changed();
    return true;
}

int ConstraintStore::duplicateConstraint(int id) {
    const int idx = indexOfId(id);
    if (idx < 0) return 0;
    pushUndoSnapshot();
    ConstraintRow copy = rows_[idx];
    copy.id = allocateId();
    rows_.insert(idx + 1, copy);
    emit changed();
    return copy.id;
}

bool ConstraintStore::moveConstraint(int id, int newIndex) {
    const int idx = indexOfId(id);
    if (idx < 0 || newIndex < 0 || newIndex >= rows_.size()) return false;
    if (idx == newIndex) return true;
    pushUndoSnapshot();
    rows_.move(idx, newIndex);
    emit changed();
    return true;
}

bool ConstraintStore::moveConstraintBy(int id, int delta) {
    const int idx = indexOfId(id);
    if (idx < 0) return false;
    return moveConstraint(id, idx + delta);
}

bool ConstraintStore::setEnabled(int id, bool enabled) {
    const int idx = indexOfId(id);
    if (idx < 0) return false;
    if (rows_[idx].enabled == enabled) return true;
    pushUndoSnapshot();
    rows_[idx].enabled = enabled;
    emit changed();
    return true;
}

bool ConstraintStore::setComment(int id, const QString& comment) {
    const int idx = indexOfId(id);
    if (idx < 0) return false;
    if (rows_[idx].comment == comment) return true;
    pushUndoSnapshot();
    rows_[idx].comment = comment;
    emit changed();
    return true;
}

void ConstraintStore::clear() {
    if (rows_.isEmpty()) return;
    pushUndoSnapshot();
    rows_.clear();
    emit changed();
}

int ConstraintStore::indexOfId(int id) const {
    for (int i = 0; i < rows_.size(); ++i) {
        if (rows_[i].id == id) return i;
    }
    return -1;
}

const ConstraintRow* ConstraintStore::findById(int id) const {
    const int idx = indexOfId(id);
    return idx >= 0 ? &rows_[idx] : nullptr;
}

void ConstraintStore::replaceAll(const QList<ConstraintRow>& newRows) {
    pushUndoSnapshot();
    QList<ConstraintRow> normalized;
    normalized.reserve(newRows.size());
    QSet<int> usedIds;
    int maxId = nextId_ - 1;
    for (ConstraintRow row : newRows) {
        if (row.id <= 0 || usedIds.contains(row.id)) row.id = ++maxId;
        usedIds.insert(row.id);
        maxId = std::max(maxId, row.id);
        normalized.append(row);
    }
    rows_ = normalized;
    nextId_ = maxId + 1;
    emit changed();
}

bool ConstraintStore::undo() {
    if (undoStack_.isEmpty()) return false;
    redoStack_.append(rows_);
    rows_ = undoStack_.takeLast();
    for (const ConstraintRow& r : rows_) nextId_ = std::max(nextId_, r.id + 1);
    emit changed();
    return true;
}

bool ConstraintStore::redo() {
    if (redoStack_.isEmpty()) return false;
    undoStack_.append(rows_);
    rows_ = redoStack_.takeLast();
    for (const ConstraintRow& r : rows_) nextId_ = std::max(nextId_, r.id + 1);
    emit changed();
    return true;
}

void ConstraintStore::clearHistory() {
    undoStack_.clear();
    redoStack_.clear();
}

bool ConstraintStore::parseSdcStatements(const QString& text, QList<ConstraintRow>* outRows,
                                         SdcImportResult* result) {
    outRows->clear();
    QList<RawStatement> stmts;
    splitSdcStatements(text, &stmts, result);

    int localNextId = 1;
    for (const RawStatement& st : stmts) {
        if (st.isBlank) {
            ConstraintRow row;
            row.id = localNextId++;
            row.enabled = !st.disabledPrefixed;
            row.isPassthrough = true;
            row.rawSdc = "";
            outRows->append(row);
            if (result) ++result->blankCount;
            continue;
        }
        if (st.isComment) {
            ConstraintRow row;
            row.id = localNextId++;
            row.enabled = !st.disabledPrefixed;
            row.isPassthrough = true;
            row.rawSdc = st.origText;
            outRows->append(row);
            if (result) ++result->commentCount;
            continue;
        }

        QList<SdcToken> tokens;
        QString tokErr;
        if (!tokenizeTclWords(st.text, &tokens, &tokErr)) {
            pushDiag(result, st.startLine, 0, SdcSeverity::Error, tokErr, st.origText);
            continue;
        }
        if (tokens.isEmpty()) continue;

        const QString cmd = tokens[0].value;
        if (!isKnownSdcCommand(cmd)) {
            ConstraintRow row;
            row.id = localNextId++;
            row.enabled = !st.disabledPrefixed;
            row.isPassthrough = true;
            row.rawSdc = st.origText;
            outRows->append(row);
            if (result) ++result->passthroughCount;
            pushDiag(result, st.startLine, row.id, SdcSeverity::Warning,
                     QString("Unsupported SDC command '%1' preserved verbatim as passthrough.").arg(cmd),
                     st.origText);
            continue;
        }

        ConstraintRow row;
        row.enabled = !st.disabledPrefixed;
        QString parseErr;
        if (!parseKnownCommandTokens(tokens, &row.constraint, &parseErr)) {
            pushDiag(result, st.startLine, 0, SdcSeverity::Error, parseErr, st.origText);
            continue;
        }

        if (!outRows->isEmpty() && tryMergePairedRow(&outRows->last(), row)) {
            continue;
        }
        row.id = localNextId++;
        outRows->append(row);
        if (result) ++result->importedCount;
    }

    return result ? (result->errorCount == 0) : true;
}

bool ConstraintStore::importSdcText(const QString& text, SdcImportResult* result, bool replace) {
    SdcImportResult local;
    QList<ConstraintRow> parsed;
    const bool ok = parseSdcStatements(text, &parsed, &local);
    if (!ok) {
        if (result) *result = local;
        return false;
    }

    pushUndoSnapshot();
    if (replace) {
        rows_.clear();
        nextId_ = 1;
    }
    for (ConstraintRow& r : parsed) {
        r.id = allocateId();
        rows_.append(r);
    }
    // Remap diagnostic rowIds when appending
    if (!replace) {
        const int base = rows_.size() - parsed.size();
        for (SdcDiagnostic& d : local.diagnostics) {
            if (d.rowId > 0 && d.rowId <= parsed.size()) d.rowId = rows_[base + d.rowId - 1].id;
        }
    }
    if (result) *result = local;
    emit changed();
    return true;
}

bool ConstraintStore::loadSdcFile(const QString& path, SdcImportResult* result, bool replace) {
    const QString trimmed = path.trimmed();
    QFile file(trimmed);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        SdcImportResult fail;
        pushDiag(&fail, 0, 0, SdcSeverity::Error,
                 QString("Could not open '%1' for reading: %2.").arg(trimmed, file.errorString()));
        if (result) *result = fail;
        return false;
    }
    const QString text = QString::fromUtf8(file.readAll());
    return importSdcText(text, result, replace);
}

QString ConstraintStore::exportSdcText(QString* error) const {
    if (error) error->clear();
    QStringList lines;
    lines.reserve(rows_.size());
    for (int i = 0; i < rows_.size(); ++i) {
        QString rowErr;
        const QString sdc = rows_[i].effectiveSdc(&rowErr);
        if (!rowErr.isEmpty()) {
            setErr(error, QString("Row %1 (id %2): %3").arg(i + 1).arg(rows_[i].id).arg(rowErr));
            return {};
        }
        lines << sdc;
    }
    if (lines.isEmpty()) return {};
    return lines.join('\n') + '\n';
}

bool ConstraintStore::saveSdcFile(const QString& path, QString* error) const {
    QString sdcErr;
    const QString sdc = exportSdcText(&sdcErr);
    if (!sdcErr.isEmpty()) {
        setErr(error, sdcErr);
        return false;
    }
    return atomicWriteUtf8(path, sdc.toUtf8(), error);
}

QJsonObject ConstraintStore::toJson(QString* error) const {
    if (error) error->clear();
    QJsonArray arr;
    for (int i = 0; i < rows_.size(); ++i) {
        const ConstraintRow& r = rows_[i];
        QJsonObject item;
        item.insert("id", r.id);
        item.insert("enabled", r.enabled);
        if (!r.comment.isEmpty()) item.insert("comment", r.comment);
        if (r.isPassthrough) {
            item.insert("kind", "passthrough");
            item.insert("raw_sdc", r.rawSdc);
        } else {
            QString cErr;
            const QJsonObject cObj = r.constraint.toJson(&cErr);
            if (!cErr.isEmpty()) {
                setErr(error, QString("Row %1 (id %2): %3").arg(i + 1).arg(r.id).arg(cErr));
                return {};
            }
            item.insert("kind", "constraint");
            item.insert("constraint", cObj);
        }
        arr.append(item);
    }
    return QJsonObject{
        {"version", kConstraintStoreSchemaVersion},
        {"rows", arr},
    };
}

bool ConstraintStore::fromJson(const QJsonObject& obj, QString* error) {
    if (error) error->clear();
    static const QSet<QString> kRootKeys{"version", "rows"};
    if (!checkKeys(obj, kRootKeys, "constraint store", error)) return false;

    int version = 0;
    if (!parseStrictJsonInt(obj, "version", &version, error)) return false;
    if (version != kConstraintStoreSchemaVersion) {
        setErr(error, QString("Unsupported constraint store schema version %1 (expected %2).")
                          .arg(version)
                          .arg(kConstraintStoreSchemaVersion));
        return false;
    }

    const QJsonValue rowsVal = obj.value("rows");
    if (!rowsVal.isArray()) {
        setErr(error, "Field 'rows' must be an array.");
        return false;
    }
    const QJsonArray arr = rowsVal.toArray();
    QList<ConstraintRow> parsed;
    parsed.reserve(arr.size());
    QSet<int> seenIds;
    int maxId = 0;

    for (int i = 0; i < arr.size(); ++i) {
        if (!arr[i].isObject()) {
            setErr(error, QString("Constraint row %1 must be a JSON object.").arg(i + 1));
            return false;
        }
        const QJsonObject rObj = arr[i].toObject();
        ConstraintRow row;
        if (!parseStrictJsonInt(rObj, "id", &row.id, error)) return false;
        if (row.id <= 0 || seenIds.contains(row.id)) {
            setErr(error, QString("Constraint row %1 has invalid or duplicate id %2.").arg(i + 1).arg(row.id));
            return false;
        }
        seenIds.insert(row.id);
        maxId = std::max(maxId, row.id);

        if (!parseStrictJsonBool(rObj, "enabled", &row.enabled, error)) return false;
        if (rObj.contains("comment") && !parseStrictJsonString(rObj, "comment", &row.comment, error)) return false;

        QString rowKind;
        if (!parseStrictJsonString(rObj, "kind", &rowKind, error)) return false;
        if (rowKind == "passthrough") {
            static const QSet<QString> kKeys{"id", "enabled", "comment", "kind", "raw_sdc"};
            if (!checkKeys(rObj, kKeys, QString("row %1").arg(i + 1), error)) return false;
            row.isPassthrough = true;
            if (!parseStrictJsonString(rObj, "raw_sdc", &row.rawSdc, error)) return false;
        } else if (rowKind == "constraint") {
            static const QSet<QString> kKeys{"id", "enabled", "comment", "kind", "constraint"};
            if (!checkKeys(rObj, kKeys, QString("row %1").arg(i + 1), error)) return false;
            const QJsonValue cv = rObj.value("constraint");
            if (!cv.isObject()) {
                setErr(error, QString("Row %1 field 'constraint' must be a JSON object.").arg(i + 1));
                return false;
            }
            if (!TimingConstraint::fromJson(cv.toObject(), &row.constraint, error)) {
                setErr(error, QString("Row %1: %2").arg(i + 1).arg(error ? *error : QString()));
                return false;
            }
        } else {
            setErr(error, QString("Row %1 has unknown kind '%2'.").arg(i + 1).arg(rowKind));
            return false;
        }
        parsed.append(row);
    }

    pushUndoSnapshot();
    rows_ = parsed;
    nextId_ = maxId + 1;
    emit changed();
    return true;
}

bool ConstraintStore::saveJsonFile(const QString& path, QString* error) const {
    QString jsonErr;
    const QJsonObject obj = toJson(&jsonErr);
    if (!jsonErr.isEmpty()) {
        setErr(error, jsonErr);
        return false;
    }
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    return atomicWriteUtf8(path, bytes, error);
}

bool ConstraintStore::loadJsonFile(const QString& path, QString* error) {
    const QString trimmed = path.trimmed();
    QFile file(trimmed);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QString("Could not open '%1' for reading: %2.").arg(trimmed, file.errorString()));
        return false;
    }
    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        setErr(error, QString("Could not parse JSON in '%1': %2.")
                          .arg(trimmed, parseErr.error != QJsonParseError::NoError
                                            ? parseErr.errorString()
                                            : "expected top-level JSON object"));
        return false;
    }
    return fromJson(doc.object(), error);
}

SdcDiagnostic ConstraintStore::checkRow(int id) const {
    SdcDiagnostic d;
    d.rowId = id;
    const ConstraintRow* row = findById(id);
    if (!row) {
        d.severity = SdcSeverity::Error;
        d.message = QString("Constraint row #%1 was not found.").arg(id);
        return d;
    }
    if (row->isPassthrough) {
        d.sdc = row->rawSdc;
        if (row->isBlankLine()) {
            d.severity = SdcSeverity::Info;
            d.message = "Blank line preserved.";
        } else if (row->isCommentLine()) {
            d.severity = SdcSeverity::Info;
            d.message = "Comment preserved verbatim.";
        } else {
            d.severity = SdcSeverity::Warning;
            d.message = "Unsupported SDC command preserved verbatim as passthrough.";
        }
        return d;
    }
    QString err;
    const QString sdc = row->constraint.toSdc(&err);
    if (sdc.isEmpty()) {
        d.severity = SdcSeverity::Error;
        d.message = err;
        return d;
    }
    d.severity = SdcSeverity::Info;
    d.message = row->enabled ? "Valid." : "Valid (disabled).";
    d.sdc = row->effectiveSdc();
    return d;
}

QList<SdcDiagnostic> ConstraintStore::checkAll(bool includeOk) const {
    QList<SdcDiagnostic> out;
    for (const ConstraintRow& r : rows_) {
        const SdcDiagnostic d = checkRow(r.id);
        if (includeOk || d.severity != SdcSeverity::Info) out.append(d);
    }
    return out;
}

int ConstraintStore::errorCount() const {
    int count = 0;
    for (const ConstraintRow& r : rows_) {
        if (!r.isPassthrough && !r.constraint.validate(nullptr)) ++count;
    }
    return count;
}

int ConstraintStore::warningCount() const {
    int count = 0;
    for (const ConstraintRow& r : rows_) {
        if (r.isUnknownCommand()) ++count;
    }
    return count;
}

int ConstraintStore::countForCategory(ConstraintCategory category) const {
    int count = 0;
    for (const ConstraintRow& r : rows_) {
        if (rowMatchesCategory(r, category)) ++count;
    }
    return count;
}

// ── ConstraintTableWidget ─────────────────────────────────────────────────────────────────────────────────────────

ConstraintTableWidget::ConstraintTableWidget(QWidget* parent)
    : ConstraintTableWidget(nullptr, parent) {}

ConstraintTableWidget::ConstraintTableWidget(ConstraintStore* store, QWidget* parent)
    : QWidget(parent), store_(store), ownsStore_(store == nullptr) {
    if (!store_) store_ = new ConstraintStore(this);
    setAccessibleName("Constraint table");
    buildUi();
    connectSignals();
    applyTheme();
    refresh();
}

void ConstraintTableWidget::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Top compact toolbar
    auto* toolbar = new QHBoxLayout;
    toolbar->setSpacing(6);

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setPlaceholderText("Filter by name, target, comment, or SDC…");
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setAccessibleName("Filter constraints");

    auto makeBtn = [this](const QString& text, const QString& accessName, const QString& tip) {
        auto* b = new QPushButton(text, this);
        b->setAutoDefault(false);
        b->setAccessibleName(accessName);
        b->setToolTip(tip);
        return b;
    };
    addBtn_ = makeBtn("+ Add", "Add constraint", "Open constraint form dialog to add a constraint");
    editBtn_ = makeBtn("Edit Form…", "Edit constraint in form", "Edit the selected constraint in the form dialog");
    dupBtn_ = makeBtn("Duplicate", "Duplicate constraint", "Duplicate the selected constraint row");
    delBtn_ = makeBtn("Delete", "Delete constraint", "Remove the selected constraint row");
    importBtn_ = makeBtn("Import SDC…", "Import SDC", "Import constraints from a .sdc file");
    exportBtn_ = makeBtn("Export SDC…", "Export SDC", "Export constraints atomically to a .sdc file");
    validateBtn_ = makeBtn("Validate All", "Validate all constraints", "Check every row and refresh diagnostics");

    toolbar->addWidget(filterEdit_, 1);
    toolbar->addWidget(addBtn_);
    toolbar->addWidget(editBtn_);
    toolbar->addWidget(dupBtn_);
    toolbar->addWidget(delBtn_);
    toolbar->addWidget(importBtn_);
    toolbar->addWidget(exportBtn_);
    toolbar->addWidget(validateBtn_);
    root->addLayout(toolbar);

    // Center splitter: Browser Tree (left) | Spreadsheet (right)
    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setAccessibleName("Constraint browser splitter");

    tree_ = new QTreeWidget(splitter_);
    tree_->setAccessibleName("Constraint categories");
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({"Category", "Count"});
    tree_->setRootIsDecorated(false);
    tree_->setAlternatingRowColors(false);
    tree_->setMinimumWidth(185);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

    static const ConstraintCategory kTreeCats[] = {
        ConstraintCategory::All,
        ConstraintCategory::Clocks,
        ConstraintCategory::GeneratedClocks,
        ConstraintCategory::IoDelays,
        ConstraintCategory::FalsePaths,
        ConstraintCategory::MulticyclePaths,
        ConstraintCategory::DelayBounds,
        ConstraintCategory::ClockGroups,
        ConstraintCategory::ClockUncertainty,
        ConstraintCategory::Passthrough,
        ConstraintCategory::Invalid,
    };
    for (ConstraintCategory cat : kTreeCats) {
        auto* item = new QTreeWidgetItem(tree_);
        item->setText(0, constraintCategoryLabel(cat));
        item->setText(1, "0");
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, static_cast<int>(cat));
    }
    tree_->setCurrentItem(tree_->topLevelItem(0));

    table_ = new QTableWidget(splitter_);
    table_->setAccessibleName("Constraints spreadsheet");
    table_->setColumnCount(ColCount);
    table_->setHorizontalHeaderLabels({"On", "#", "Kind", "Name / Target", "Key Params",
                                       "Equivalent SDC Command", "Status"});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->verticalHeader()->setVisible(false);
    table_->setAlternatingRowColors(true);
    table_->setWordWrap(false);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);

    QHeaderView* hh = table_->horizontalHeader();
    hh->setSectionResizeMode(ColOn, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColIndex, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColKind, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColTarget, QHeaderView::Interactive);
    hh->setSectionResizeMode(ColParams, QHeaderView::Interactive);
    hh->setSectionResizeMode(ColSdc, QHeaderView::Stretch);
    hh->setSectionResizeMode(ColStatus, QHeaderView::ResizeToContents);
    table_->setColumnWidth(ColTarget, 170);
    table_->setColumnWidth(ColParams, 150);

    splitter_->addWidget(tree_);
    splitter_->addWidget(table_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setSizes({210, 880});
    root->addWidget(splitter_, 1);

    // Bottom diagnostics / status strip
    auto* strip = new QVBoxLayout;
    strip->setSpacing(4);
    auto* statusRow = new QHBoxLayout;
    statusRow->setSpacing(10);
    statusSummary_ = new QLabel(this);
    statusSummary_->setAccessibleName("Constraint status summary");
    diagMessage_ = new QLabel(this);
    diagMessage_->setAccessibleName("Constraint diagnostic message");
    diagMessage_->setWordWrap(true);
    statusRow->addWidget(statusSummary_);
    statusRow->addWidget(diagMessage_, 1);
    strip->addLayout(statusRow);

    sdcPreview_ = new QPlainTextEdit(this);
    sdcPreview_->setReadOnly(true);
    sdcPreview_->setFont(QFont("Menlo"));
    sdcPreview_->setFixedHeight(44);
    sdcPreview_->setPlaceholderText("Select a row to preview its full SDC command.");
    sdcPreview_->setAccessibleName("Selected constraint SDC preview");
    strip->addWidget(sdcPreview_);
    root->addLayout(strip);
}

void ConstraintTableWidget::connectSignals() {
    connect(store_, &ConstraintStore::changed, this, [this] {
        // Prune inline errors for removed rows
        QSet<int> alive;
        for (const ConstraintRow& r : store_->rows()) alive.insert(r.id);
        for (auto it = inlineErrors_.begin(); it != inlineErrors_.end();) {
            if (!alive.contains(it.key())) it = inlineErrors_.erase(it);
            else ++it;
        }
        refresh();
        emit storeChanged();
    });
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        filterText_ = text;
        refreshTable();
        refreshStatusStrip();
        refreshToolbarState();
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!cur) return;
        const auto next = static_cast<ConstraintCategory>(cur->data(0, Qt::UserRole).toInt());
        if (next == category_) return;
        category_ = next;
        refreshTable();
        refreshStatusStrip();
        refreshToolbarState();
    });
    connect(table_, &QTableWidget::cellChanged, this, &ConstraintTableWidget::handleItemChanged);
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        if (filling_) return;
        refreshStatusStrip();
        refreshToolbarState();
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (isAdderTableRow(row)) return;
        if (col == ColParams || col == ColSdc) return;  // inline edit columns
        const int id = rowIdAtTableRow(row);
        if (id > 0) emit constraintActivated(id);
    });
    connect(table_, &QTableWidget::customContextMenuRequested, this, &ConstraintTableWidget::showContextMenu);

    connect(addBtn_, &QPushButton::clicked, this, [this] { addConstraintFromDialog(); });
    connect(editBtn_, &QPushButton::clicked, this, [this] { editSelectedInDialog(); });
    connect(dupBtn_, &QPushButton::clicked, this, [this] { duplicateSelected(); });
    connect(delBtn_, &QPushButton::clicked, this, [this] { deleteSelected(); });
    connect(importBtn_, &QPushButton::clicked, this, [this] { importWithDialog(); });
    connect(exportBtn_, &QPushButton::clicked, this, [this] { exportWithDialog(); });
    connect(validateBtn_, &QPushButton::clicked, this, [this] { validateAll(); });

    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(applyTheme()));
}

void ConstraintTableWidget::applyTheme() {
    refreshTable();
    refreshTreeCounts();
    refreshStatusStrip();
}

void ConstraintTableWidget::refresh() {
    refreshTreeCounts();
    refreshTable();
    refreshStatusStrip();
    refreshToolbarState();
}

void ConstraintTableWidget::setEditable(bool editable) {
    if (editable_ == editable) return;
    editable_ = editable;
    table_->setEditTriggers(editable_
                                ? (QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed)
                                : QAbstractItemView::NoEditTriggers);
    refresh();
}

void ConstraintTableWidget::selectCategory(ConstraintCategory category) {
    category_ = category;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = tree_->topLevelItem(i);
        if (static_cast<ConstraintCategory>(item->data(0, Qt::UserRole).toInt()) == category) {
            const QSignalBlocker blocker(tree_);
            tree_->setCurrentItem(item);
            break;
        }
    }
    refreshTable();
    refreshStatusStrip();
    refreshToolbarState();
}

void ConstraintTableWidget::setFilterText(const QString& text) {
    filterText_ = text;
    if (filterEdit_->text() != text) {
        const QSignalBlocker blocker(filterEdit_);
        filterEdit_->setText(text);
    }
    refreshTable();
    refreshStatusStrip();
    refreshToolbarState();
}

QString ConstraintTableWidget::filterText() const { return filterText_; }

int ConstraintTableWidget::rowIdAtTableRow(int tableRow) const {
    if (tableRow < 0 || tableRow >= table_->rowCount()) return 0;
    const QTableWidgetItem* idxItem = table_->item(tableRow, ColIndex);
    if (!idxItem) return 0;
    return idxItem->data(Qt::UserRole).toInt();
}

int ConstraintTableWidget::tableRowForId(int rowId) const {
    if (rowId <= 0) return -1;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (rowIdAtTableRow(r) == rowId) return r;
    }
    return -1;
}

bool ConstraintTableWidget::isAdderTableRow(int tableRow) const {
    return editable_ && tableRow >= 0 && tableRow == table_->rowCount() - 1;
}

int ConstraintTableWidget::selectedRowId() const {
    return rowIdAtTableRow(table_->currentRow());
}

bool ConstraintTableWidget::selectRowById(int rowId) {
    const int r = tableRowForId(rowId);
    if (r < 0) return false;
    table_->setCurrentCell(r, ColTarget);
    table_->selectRow(r);
    refreshStatusStrip();
    refreshToolbarState();
    return true;
}

QList<int> ConstraintTableWidget::visibleRowIds() const {
    QList<int> ids;
    for (int r = 0; r < table_->rowCount(); ++r) {
        const int id = rowIdAtTableRow(r);
        if (id > 0) ids.append(id);
    }
    return ids;
}

bool ConstraintTableWidget::rowMatchesFilter(const ConstraintRow& row) const {
    const QString needle = filterText_.trimmed().toLower();
    if (needle.isEmpty()) return true;
    const QString kindLbl = rowKindDisplay(row).toLower();
    const QString target = formatConstraintTargetSummary(row).toLower();
    const QString params = row.isPassthrough ? QString("verbatim") : formatConstraintKeyParams(row.constraint).toLower();
    const QString sdc = row.effectiveSdc().toLower();
    const QString comment = row.comment.toLower();
    return kindLbl.contains(needle) || target.contains(needle) || params.contains(needle) ||
           sdc.contains(needle) || comment.contains(needle);
}

void ConstraintTableWidget::refreshTreeCounts() {
    const Theme& t = Theme::current();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = tree_->topLevelItem(i);
        const auto cat = static_cast<ConstraintCategory>(item->data(0, Qt::UserRole).toInt());
        int count = store_->countForCategory(cat);
        if (cat == ConstraintCategory::Invalid) {
            QSet<int> badIds;
            for (const ConstraintRow& r : store_->rows()) {
                if (!r.isPassthrough && !r.constraint.validate(nullptr)) badIds.insert(r.id);
            }
            for (auto it = inlineErrors_.constBegin(); it != inlineErrors_.constEnd(); ++it) {
                badIds.insert(it.key());
            }
            count = badIds.size();
        }
        item->setText(1, QString::number(count));
        if (cat == ConstraintCategory::Invalid) {
            item->setForeground(0, count > 0 ? t.fail : t.muted);
            item->setForeground(1, count > 0 ? t.fail : t.muted);
        } else if (cat == ConstraintCategory::Passthrough) {
            item->setForeground(0, count > 0 ? t.warn : t.ink);
            item->setForeground(1, count > 0 ? t.warn : t.muted);
        } else {
            item->setForeground(0, t.ink);
            item->setForeground(1, t.muted);
        }
    }
}

void ConstraintTableWidget::refreshTable() {
    const int keepId = pendingRowId_ > 0 ? pendingRowId_ : selectedRowId();
    pendingRowId_ = 0;

    // Save adder drafts before rebuilding rows
    if (adderKind_) adderKindDraftIndex_ = adderKind_->currentIndex();
    if (adderTarget_) adderTargetDraft_ = adderTarget_->text();
    if (adderParams_) adderParamsDraft_ = adderParams_->text();
    if (adderSdc_) adderSdcDraft_ = adderSdc_->text();

    const Theme& t = Theme::current();
    QFont mono("Menlo");
    mono.setPointSizeF(std::max(9.0, font().pointSizeF() - 0.5));

    const QList<ConstraintRow>& allRows = store_->rows();
    QList<int> shownIndices;
    for (int i = 0; i < allRows.size(); ++i) {
        const ConstraintRow& r = allRows[i];
        const bool hasInlineErr = inlineErrors_.contains(r.id);
        const bool catMatch = rowMatchesCategory(r, category_) ||
                              (category_ == ConstraintCategory::Invalid && hasInlineErr);
        if (catMatch && rowMatchesFilter(r)) shownIndices.append(i);
    }

    filling_ = true;
    adderKind_ = nullptr;
    adderTarget_ = nullptr;
    adderParams_ = nullptr;
    adderSdc_ = nullptr;
    table_->clearContents();
    table_->setRowCount(shownIndices.size() + (editable_ ? 1 : 0));

    int restoreRow = -1;
    for (int tr = 0; tr < shownIndices.size(); ++tr) {
        const int storeIdx = shownIndices[tr];
        const ConstraintRow& r = allRows[storeIdx];
        if (r.id == keepId) restoreRow = tr;

        const bool hasInlineErr = inlineErrors_.contains(r.id);
        const SdcDiagnostic diag = store_->checkRow(r.id);
        const bool isInvalid = (diag.severity == SdcSeverity::Error) || hasInlineErr;
        const bool isWarn = !isInvalid && (diag.severity == SdcSeverity::Warning);

        // ColOn
        auto* onItem = new QTableWidgetItem;
        onItem->setFlags((editable_ ? Qt::ItemIsUserCheckable : Qt::NoItemFlags) |
                         Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        onItem->setCheckState(r.enabled ? Qt::Checked : Qt::Unchecked);
        table_->setItem(tr, ColOn, onItem);

        // ColIndex (stores row id in Qt::UserRole)
        auto* idxItem = new QTableWidgetItem(QString::number(storeIdx + 1));
        idxItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        idxItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        idxItem->setData(Qt::UserRole, r.id);
        idxItem->setForeground(t.muted);
        table_->setItem(tr, ColIndex, idxItem);

        // ColKind
        auto* kindItem = new QTableWidgetItem(rowKindDisplay(r));
        kindItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        kindItem->setForeground(r.enabled ? t.ink : t.muted);
        table_->setItem(tr, ColKind, kindItem);

        // ColTarget
        auto* tgtItem = new QTableWidgetItem(formatConstraintTargetSummary(r));
        tgtItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        tgtItem->setForeground(r.enabled ? t.ink : t.muted);
        if (!r.comment.isEmpty()) tgtItem->setToolTip(r.comment);
        table_->setItem(tr, ColTarget, tgtItem);

        // ColParams
        const QString paramsText = r.isPassthrough ? QString("verbatim") : formatConstraintKeyParams(r.constraint);
        auto* paramsItem = new QTableWidgetItem(paramsText);
        Qt::ItemFlags pFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (editable_ && !r.isPassthrough) pFlags |= Qt::ItemIsEditable;
        paramsItem->setFlags(pFlags);
        paramsItem->setForeground(r.isPassthrough || !r.enabled ? t.muted : t.ink);
        table_->setItem(tr, ColParams, paramsItem);

        // ColSdc
        QString sdcErr;
        const QString rawSdc = r.isPassthrough ? r.rawSdc : r.constraint.toSdc(&sdcErr);
        const QString displaySdc = singleLineSdc(rawSdc);
        auto* sdcItem = new QTableWidgetItem(displaySdc);
        sdcItem->setFont(mono);
        Qt::ItemFlags sFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (editable_) sFlags |= Qt::ItemIsEditable;
        sdcItem->setFlags(sFlags);
        sdcItem->setForeground(r.enabled ? (r.isUnknownCommand() ? t.warn : t.ink) : t.muted);
        sdcItem->setToolTip(rawSdc);
        table_->setItem(tr, ColSdc, sdcItem);

        // ColStatus
        QString statusText = "OK";
        QColor statusColor = t.pass;
        QString statusTip = diag.message;
        if (hasInlineErr) {
            statusText = "Error";
            statusColor = t.fail;
            statusTip = inlineErrors_.value(r.id).second;
        } else if (isInvalid) {
            statusText = "Error";
            statusColor = t.fail;
        } else if (r.isBlankLine()) {
            statusText = "Blank";
            statusColor = t.muted;
        } else if (r.isCommentLine()) {
            statusText = "Comment";
            statusColor = t.muted;
        } else if (isWarn) {
            statusText = "Passthrough";
            statusColor = t.warn;
        } else if (!r.enabled) {
            statusText = "Disabled";
            statusColor = t.muted;
        }
        auto* statusItem = new QTableWidgetItem(statusText);
        statusItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        statusItem->setForeground(statusColor);
        statusItem->setToolTip(statusTip);
        table_->setItem(tr, ColStatus, statusItem);

        if (isInvalid) {
            const QColor bg = tintColor(t.fail, t.dark ? 0.22 : 0.14);
            for (int c = 0; c < ColCount; ++c) table_->item(tr, c)->setBackground(bg);
            if (hasInlineErr) {
                const int errCol = inlineErrors_.value(r.id).first;
                if (QTableWidgetItem* badCell = table_->item(tr, errCol)) {
                    badCell->setForeground(t.fail);
                    badCell->setToolTip(inlineErrors_.value(r.id).second);
                }
            }
        } else if (isWarn) {
            const QColor bg = tintColor(t.warn, t.dark ? 0.14 : 0.10);
            for (int c = 0; c < ColCount; ++c) table_->item(tr, c)->setBackground(bg);
        }
    }

    if (editable_) populateAdderRow(shownIndices.size());

    if (restoreRow >= 0) {
        table_->setCurrentCell(restoreRow, ColTarget);
        table_->selectRow(restoreRow);
    }
    filling_ = false;
}

void ConstraintTableWidget::populateAdderRow(int tableRow) {
    const Theme& t = Theme::current();
    const QColor bg = tintColor(t.via, t.dark ? 0.10 : 0.07);

    auto* onItem = new QTableWidgetItem("+");
    onItem->setFlags(Qt::ItemIsEnabled);
    onItem->setTextAlignment(Qt::AlignCenter);
    onItem->setForeground(t.via);
    onItem->setBackground(bg);
    table_->setItem(tableRow, ColOn, onItem);

    auto* idxItem = new QTableWidgetItem("New");
    idxItem->setFlags(Qt::ItemIsEnabled);
    idxItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    idxItem->setForeground(t.muted);
    idxItem->setBackground(bg);
    idxItem->setData(Qt::UserRole, 0);
    table_->setItem(tableRow, ColIndex, idxItem);

    adderKind_ = new QComboBox(table_);
    adderKind_->setAccessibleName("New constraint kind");
    adderKind_->addItem("Auto (SDC)", -1);
    for (ConstraintKind k : allConstraintKinds()) {
        adderKind_->addItem(constraintKindLabel(k), static_cast<int>(k));
    }
    adderKind_->setCurrentIndex(std::clamp(adderKindDraftIndex_, 0, adderKind_->count() - 1));
    table_->setCellWidget(tableRow, ColKind, adderKind_);

    adderTarget_ = new QLineEdit(table_);
    adderTarget_->setAccessibleName("New constraint name or target");
    adderTarget_->setText(adderTargetDraft_);
    table_->setCellWidget(tableRow, ColTarget, adderTarget_);

    adderParams_ = new QLineEdit(table_);
    adderParams_->setAccessibleName("New constraint key parameters");
    adderParams_->setText(adderParamsDraft_);
    table_->setCellWidget(tableRow, ColParams, adderParams_);

    QFont mono("Menlo");
    mono.setPointSizeF(std::max(9.0, font().pointSizeF() - 0.5));
    adderSdc_ = new QLineEdit(table_);
    adderSdc_->setFont(mono);
    adderSdc_->setAccessibleName("New constraint SDC command");
    adderSdc_->setText(adderSdcDraft_);
    table_->setCellWidget(tableRow, ColSdc, adderSdc_);

    auto* statusItem = new QTableWidgetItem(adderError_.isEmpty() ? "Enter to add" : "Error");
    statusItem->setFlags(Qt::ItemIsEnabled);
    statusItem->setForeground(adderError_.isEmpty() ? t.muted : t.fail);
    statusItem->setBackground(adderError_.isEmpty() ? bg : tintColor(t.fail, t.dark ? 0.22 : 0.14));
    statusItem->setToolTip(adderError_.isEmpty() ? "Type a constraint or SDC line and press Enter" : adderError_);
    table_->setItem(tableRow, ColStatus, statusItem);

    updateAdderPlaceholders();

    connect(adderKind_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        adderKindDraftIndex_ = idx;
        adderError_.clear();
        updateAdderPlaceholders();
        if (isAdderTableRow(table_->rowCount() - 1)) {
            if (QTableWidgetItem* st = table_->item(table_->rowCount() - 1, ColStatus)) {
                st->setText("Enter to add");
                st->setForeground(Theme::current().muted);
            }
        }
    });
    auto wireCommit = [this](QLineEdit* edit) {
        connect(edit, &QLineEdit::returnPressed, this, [this] { commitAdderRow(nullptr); });
        connect(edit, &QLineEdit::textChanged, this, [this] {
            if (adderTarget_) adderTargetDraft_ = adderTarget_->text();
            if (adderParams_) adderParamsDraft_ = adderParams_->text();
            if (adderSdc_) adderSdcDraft_ = adderSdc_->text();
        });
    };
    wireCommit(adderTarget_);
    wireCommit(adderParams_);
    wireCommit(adderSdc_);
}

void ConstraintTableWidget::updateAdderPlaceholders() {
    if (!adderKind_ || !adderTarget_ || !adderParams_ || !adderSdc_) return;
    const int kindData = adderKind_->currentData().toInt();
    if (kindData < 0) {
        adderTarget_->setEnabled(false);
        adderTarget_->setPlaceholderText("(parsed from SDC)");
        adderParams_->setEnabled(false);
        adderParams_->setPlaceholderText("(parsed from SDC)");
        adderSdc_->setPlaceholderText("create_clock -name clk -period 10 [get_ports {clk}]");
        return;
    }
    const auto k = static_cast<ConstraintKind>(kindData);
    adderTarget_->setEnabled(true);
    adderParams_->setEnabled(true);
    switch (k) {
    case ConstraintKind::CreateClock:
        adderTarget_->setPlaceholderText("clk");
        adderParams_->setPlaceholderText("period=10");
        break;
    case ConstraintKind::GeneratedClock:
        adderTarget_->setPlaceholderText("clk_div2");
        adderParams_->setPlaceholderText("/2");
        break;
    case ConstraintKind::InputDelay:
        adderTarget_->setPlaceholderText("din");
        adderParams_->setPlaceholderText("2.0 max");
        break;
    case ConstraintKind::OutputDelay:
        adderTarget_->setPlaceholderText("dout");
        adderParams_->setPlaceholderText("2.0 max");
        break;
    case ConstraintKind::FalsePath:
        adderTarget_->setPlaceholderText("clk_a -> clk_b");
        adderParams_->setPlaceholderText("excluded");
        break;
    case ConstraintKind::MulticyclePath:
        adderTarget_->setPlaceholderText("clk_a -> clk_b");
        adderParams_->setPlaceholderText("setup=2 hold=1");
        break;
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        adderTarget_->setPlaceholderText("din -> dout");
        adderParams_->setPlaceholderText(k == ConstraintKind::MaxDelay ? "4.5" : "1.0");
        break;
    case ConstraintKind::ClockGroups:
        adderTarget_->setPlaceholderText("clk_a | clk_b");
        adderParams_->setPlaceholderText("async");
        break;
    case ConstraintKind::ClockUncertainty:
        adderTarget_->setPlaceholderText("clk");
        adderParams_->setPlaceholderText("setup=0.15 hold=0.05");
        break;
    }
    adderSdc_->setPlaceholderText("Optional: paste full SDC line to override");
}

void ConstraintTableWidget::setAdderConstraintKind(int comboIndex) {
    adderKindDraftIndex_ = comboIndex;
    if (adderKind_) adderKind_->setCurrentIndex(std::clamp(comboIndex, 0, adderKind_->count() - 1));
}

void ConstraintTableWidget::setAdderTargetText(const QString& text) {
    adderTargetDraft_ = text;
    if (adderTarget_) adderTarget_->setText(text);
}

void ConstraintTableWidget::setAdderParamsText(const QString& text) {
    adderParamsDraft_ = text;
    if (adderParams_) adderParams_->setText(text);
}

void ConstraintTableWidget::setAdderSdcText(const QString& text) {
    adderSdcDraft_ = text;
    if (adderSdc_) adderSdc_->setText(text);
}

bool ConstraintTableWidget::commitAdderRow(QString* error) {
    if (error) error->clear();
    if (!editable_) {
        setErr(error, "Constraint table is read-only.");
        return false;
    }
    const int kindData = adderKind_ ? adderKind_->currentData().toInt() : -1;
    const QString sdcText = (adderSdc_ ? adderSdc_->text() : adderSdcDraft_).trimmed();
    const QString targetText = (adderTarget_ ? adderTarget_->text() : adderTargetDraft_).trimmed();
    const QString paramsText = (adderParams_ ? adderParams_->text() : adderParamsDraft_).trimmed();

    TimingConstraint c;
    QString err;
    bool ok = false;

    if (!sdcText.isEmpty() || kindData < 0) {
        ok = parseSdcCommand(sdcText, &c, &err);
    } else {
        c = TimingConstraint::makeDefault(static_cast<ConstraintKind>(kindData));
        if (!targetText.isEmpty()) {
            switch (c.kind) {
            case ConstraintKind::CreateClock:
                c.name = targetText;
                c.ports = {targetText};
                break;
            case ConstraintKind::GeneratedClock:
                c.name = targetText;
                break;
            case ConstraintKind::InputDelay:
            case ConstraintKind::OutputDelay:
                c.ports = splitCsvTargets(targetText);
                break;
            case ConstraintKind::FalsePath:
            case ConstraintKind::MulticyclePath:
            case ConstraintKind::MaxDelay:
            case ConstraintKind::MinDelay: {
                const QStringList segs = targetText.split("->");
                if (segs.size() == 2) {
                    c.from = splitCsvTargets(segs[0]);
                    c.through.clear();
                    c.to = splitCsvTargets(segs[1]);
                } else if (segs.size() == 3) {
                    c.from = splitCsvTargets(segs[0]);
                    c.through = splitCsvTargets(segs[1]);
                    c.to = splitCsvTargets(segs[2]);
                } else {
                    err = "Target must use 'from -> to' (or 'from -> through -> to').";
                    break;
                }
                break;
            }
            case ConstraintKind::ClockGroups: {
                const QStringList grps = targetText.split('|');
                c.clockGroups.clear();
                for (const QString& g : grps) {
                    const QStringList clks = splitCsvTargets(g);
                    if (!clks.isEmpty()) c.clockGroups.append(clks);
                }
                break;
            }
            case ConstraintKind::ClockUncertainty:
                c.interClock = targetText.contains("->");
                if (c.interClock) {
                    const QStringList segs = targetText.split("->");
                    if (segs.size() != 2) {
                        err = "Inter-clock uncertainty target must use 'from -> to'.";
                        break;
                    }
                    c.from = splitCsvTargets(segs[0]);
                    c.to = splitCsvTargets(segs[1]);
                } else {
                    c.clocks = splitCsvTargets(targetText);
                }
                break;
            }
        }
        if (err.isEmpty() && !paramsText.isEmpty()) {
            applyConstraintKeyParams(c, paramsText, &c, &err);
        }
        ok = err.isEmpty() && c.validate(&err);
    }

    if (!ok) {
        adderError_ = err;
        lastActionSeverity_ = SdcSeverity::Error;
        lastActionMessage_ = "Add failed: " + err;
        if (error) *error = err;
        const Theme& t = Theme::current();
        const int adderRow = table_->rowCount() - 1;
        if (adderRow >= 0 && table_->item(adderRow, ColStatus)) {
            QTableWidgetItem* st = table_->item(adderRow, ColStatus);
            st->setText("Error");
            st->setForeground(t.fail);
            st->setBackground(tintColor(t.fail, t.dark ? 0.22 : 0.14));
            st->setToolTip(err);
        }
        if (adderSdc_) adderSdc_->setStyleSheet(QString("border: 1px solid %1;").arg(t.fail.name()));
        refreshStatusStrip();
        return false;
    }

    adderError_.clear();
    adderTargetDraft_.clear();
    adderParamsDraft_.clear();
    adderSdcDraft_.clear();
    const int newId = store_->addConstraint(c);
    pendingRowId_ = newId;
    lastActionSeverity_ = SdcSeverity::Info;
    lastActionMessage_ = QString("Added %1.").arg(constraintKindLabel(c.kind));
    refresh();
    return true;
}

void ConstraintTableWidget::handleItemChanged(int tableRow, int column) {
    if (filling_ || !editable_ || isAdderTableRow(tableRow)) return;
    const int rowId = rowIdAtTableRow(tableRow);
    const ConstraintRow* row = store_->findById(rowId);
    if (!row) return;

    QTableWidgetItem* item = table_->item(tableRow, column);
    if (!item) return;

    if (column == ColOn) {
        const bool nextEnabled = (item->checkState() == Qt::Checked);
        if (nextEnabled != row->enabled) {
            pendingRowId_ = rowId;
            store_->setEnabled(rowId, nextEnabled);
        }
        return;
    }

    const QString text = item->text();
    const Theme& t = Theme::current();

    if (column == ColParams) {
        if (row->isPassthrough) return;
        TimingConstraint updated;
        QString err;
        if (!applyConstraintKeyParams(row->constraint, text, &updated, &err)) {
            setInlineError(rowId, column, err);
            filling_ = true;
            item->setForeground(t.fail);
            item->setToolTip(err);
            for (int c = 0; c < ColCount; ++c) {
                if (QTableWidgetItem* cell = table_->item(tableRow, c)) {
                    cell->setBackground(tintColor(t.fail, t.dark ? 0.22 : 0.14));
                }
            }
            if (QTableWidgetItem* st = table_->item(tableRow, ColStatus)) {
                st->setText("Error");
                st->setForeground(t.fail);
                st->setToolTip(err);
            }
            filling_ = false;
            lastActionSeverity_ = SdcSeverity::Error;
            lastActionMessage_ = QString("Row #%1 edit rejected: %2").arg(rowId).arg(err);
            refreshTreeCounts();
            refreshStatusStrip();
            return;
        }
        clearInlineError(rowId);
        pendingRowId_ = rowId;
        store_->updateConstraint(rowId, updated, nullptr);
        lastActionSeverity_ = SdcSeverity::Info;
        lastActionMessage_ = QString("Updated %1.").arg(constraintKindLabel(updated.kind));
        refreshStatusStrip();
        return;
    }

    if (column == ColSdc) {
        const QString trimmed = text.trimmed();
        TimingConstraint parsed;
        QString err;
        if (parseSdcCommand(trimmed, &parsed, &err)) {
            clearInlineError(rowId);
            pendingRowId_ = rowId;
            if (row->isPassthrough) store_->replaceRowWithConstraint(rowId, parsed, nullptr);
            else store_->updateConstraint(rowId, parsed, nullptr);
            lastActionSeverity_ = SdcSeverity::Info;
            lastActionMessage_ = QString("Updated %1 from SDC.").arg(constraintKindLabel(parsed.kind));
            refreshStatusStrip();
            return;
        }
        // If passthrough and not a malformed known command, allow raw passthrough update if non-empty
        if (row->isPassthrough && !trimmed.isEmpty()) {
            const QString firstWord = trimmed.section(' ', 0, 0);
            static const QSet<QString> kKnown = {
                "create_clock", "create_generated_clock", "set_input_delay", "set_output_delay",
                "set_false_path", "set_multicycle_path", "set_max_delay", "set_min_delay",
                "set_clock_groups", "set_clock_uncertainty",
            };
            if (!kKnown.contains(firstWord)) {
                clearInlineError(rowId);
                pendingRowId_ = rowId;
                store_->updatePassthrough(rowId, text, nullptr);
                lastActionSeverity_ = SdcSeverity::Warning;
                lastActionMessage_ = "Updated passthrough SDC line.";
                refreshStatusStrip();
                return;
            }
        }
        // Fail closed: keep valid data in ConstraintStore, flag row in red!
        setInlineError(rowId, column, err);
        filling_ = true;
        item->setForeground(t.fail);
        item->setToolTip(err);
        for (int c = 0; c < ColCount; ++c) {
            if (QTableWidgetItem* cell = table_->item(tableRow, c)) {
                cell->setBackground(tintColor(t.fail, t.dark ? 0.22 : 0.14));
            }
        }
        if (QTableWidgetItem* st = table_->item(tableRow, ColStatus)) {
            st->setText("Error");
            st->setForeground(t.fail);
            st->setToolTip(err);
        }
        filling_ = false;
        lastActionSeverity_ = SdcSeverity::Error;
        lastActionMessage_ = QString("Row #%1 SDC rejected: %2").arg(rowId).arg(err);
        refreshTreeCounts();
        refreshStatusStrip();
    }
}

void ConstraintTableWidget::setInlineError(int rowId, int column, const QString& message) {
    inlineErrors_.insert(rowId, {column, message});
}

void ConstraintTableWidget::clearInlineError(int rowId) {
    inlineErrors_.remove(rowId);
}

QString ConstraintTableWidget::inlineEditError(int rowId) const {
    return inlineErrors_.contains(rowId) ? inlineErrors_.value(rowId).second : QString();
}

void ConstraintTableWidget::refreshStatusStrip() {
    const Theme& t = Theme::current();
    int constraints = 0;
    int passthrough = 0;
    int errors = 0;
    int warnings = 0;
    for (const ConstraintRow& r : store_->rows()) {
        if (r.isPassthrough) {
            if (r.isUnknownCommand()) {
                ++passthrough;
                ++warnings;
            }
        } else {
            ++constraints;
            if (!r.constraint.validate(nullptr)) ++errors;
        }
    }
    errors += inlineErrors_.size();

    QString summary = QString("%1 constraint%2").arg(constraints).arg(constraints == 1 ? "" : "s");
    if (passthrough > 0) summary += QString(" · %1 passthrough").arg(passthrough);
    summary += QString(" · %1 error%2").arg(errors).arg(errors == 1 ? "" : "s");
    summary += QString(" · %1 warning%2").arg(warnings).arg(warnings == 1 ? "" : "s");
    statusSummary_->setText(summary);
    const QColor sumColor = errors > 0 ? t.fail : (warnings > 0 ? t.warn : t.pass);
    statusSummary_->setStyleSheet(QString("font-weight: 600; color: %1;").arg(sumColor.name()));

    const int rowId = selectedRowId();
    if (!adderError_.isEmpty() && isAdderTableRow(table_->currentRow())) {
        diagMessage_->setText(adderError_);
        diagMessage_->setStyleSheet(QString("color: %1;").arg(t.fail.name()));
        sdcPreview_->clear();
        return;
    }
    if (rowId > 0) {
        if (inlineErrors_.contains(rowId)) {
            diagMessage_->setText(inlineErrors_.value(rowId).second);
            diagMessage_->setStyleSheet(QString("color: %1;").arg(t.fail.name()));
        } else {
            const SdcDiagnostic d = store_->checkRow(rowId);
            diagMessage_->setText(d.message);
            const QColor col = d.severity == SdcSeverity::Error
                                   ? t.fail
                                   : (d.severity == SdcSeverity::Warning ? t.warn : t.muted);
            diagMessage_->setStyleSheet(QString("color: %1;").arg(col.name()));
        }
        const ConstraintRow* row = store_->findById(rowId);
        if (row) {
            QString err;
            const QString sdc = row->effectiveSdc(&err);
            sdcPreview_->setPlainText(err.isEmpty() ? sdc : QString());
        } else {
            sdcPreview_->clear();
        }
    } else if (!lastActionMessage_.isEmpty()) {
        diagMessage_->setText(lastActionMessage_);
        const QColor col = lastActionSeverity_ == SdcSeverity::Error
                               ? t.fail
                               : (lastActionSeverity_ == SdcSeverity::Warning ? t.warn : t.muted);
        diagMessage_->setStyleSheet(QString("color: %1;").arg(col.name()));
        sdcPreview_->clear();
    } else {
        diagMessage_->setText("Select a row to inspect or edit constraints.");
        diagMessage_->setStyleSheet(QString("color: %1;").arg(t.muted.name()));
        sdcPreview_->clear();
    }
}

void ConstraintTableWidget::refreshToolbarState() {
    const int rowId = selectedRowId();
    const ConstraintRow* row = store_->findById(rowId);
    const bool hasRow = (row != nullptr);
    const bool isStructured = hasRow && !row->isPassthrough;

    addBtn_->setEnabled(editable_);
    editBtn_->setEnabled(editable_ && isStructured);
    dupBtn_->setEnabled(editable_ && hasRow);
    delBtn_->setEnabled(editable_ && hasRow);
    importBtn_->setEnabled(editable_);
}

bool ConstraintTableWidget::addConstraintFromDialog() {
    if (!editable_) return false;
    ConstraintFormDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted || !dlg.isValid()) return false;
    const int id = store_->addConstraint(dlg.constraint());
    pendingRowId_ = id;
    lastActionSeverity_ = SdcSeverity::Info;
    lastActionMessage_ = QString("Added %1.").arg(constraintKindLabel(dlg.constraint().kind));
    refresh();
    return true;
}

bool ConstraintTableWidget::editSelectedInDialog() {
    if (!editable_) return false;
    const int rowId = selectedRowId();
    const ConstraintRow* row = store_->findById(rowId);
    if (!row || row->isPassthrough) return false;
    ConstraintFormDialog dlg(row->constraint, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.isValid()) return false;
    QString err;
    if (!editRow(rowId, dlg.constraint(), &err)) {
        lastActionSeverity_ = SdcSeverity::Error;
        lastActionMessage_ = err;
        refreshStatusStrip();
        return false;
    }
    return true;
}

bool ConstraintTableWidget::editRow(int rowId, const TimingConstraint& constraint, QString* error) {
    if (!store_->updateConstraint(rowId, constraint, error)) return false;
    clearInlineError(rowId);
    pendingRowId_ = rowId;
    lastActionSeverity_ = SdcSeverity::Info;
    lastActionMessage_ = QString("Updated %1.").arg(constraintKindLabel(constraint.kind));
    refresh();
    return true;
}

int ConstraintTableWidget::duplicateSelected() {
    if (!editable_) return 0;
    const int rowId = selectedRowId();
    const int newId = store_->duplicateConstraint(rowId);
    if (newId > 0) {
        pendingRowId_ = newId;
        lastActionSeverity_ = SdcSeverity::Info;
        lastActionMessage_ = "Duplicated constraint.";
        refresh();
    }
    return newId;
}

bool ConstraintTableWidget::deleteSelected() {
    if (!editable_) return false;
    const int rowId = selectedRowId();
    if (!store_->removeConstraint(rowId)) return false;
    clearInlineError(rowId);
    lastActionSeverity_ = SdcSeverity::Info;
    lastActionMessage_ = "Removed constraint.";
    refresh();
    return true;
}

bool ConstraintTableWidget::toggleSelectedEnabled() {
    if (!editable_) return false;
    const int rowId = selectedRowId();
    const ConstraintRow* row = store_->findById(rowId);
    if (!row) return false;
    pendingRowId_ = rowId;
    const bool ok = store_->setEnabled(rowId, !row->enabled);
    if (ok) {
        lastActionSeverity_ = SdcSeverity::Info;
        lastActionMessage_ = row->enabled ? "Enabled constraint." : "Disabled constraint.";
        refreshStatusStrip();
    }
    return ok;
}

bool ConstraintTableWidget::moveSelectedUp() {
    if (!editable_) return false;
    const int rowId = selectedRowId();
    pendingRowId_ = rowId;
    return store_->moveConstraintBy(rowId, -1);
}

bool ConstraintTableWidget::moveSelectedDown() {
    if (!editable_) return false;
    const int rowId = selectedRowId();
    pendingRowId_ = rowId;
    return store_->moveConstraintBy(rowId, +1);
}

bool ConstraintTableWidget::copySelectedSdc() {
    const int rowId = selectedRowId();
    const ConstraintRow* row = store_->findById(rowId);
    if (!row) return false;
    QString err;
    const QString sdc = row->effectiveSdc(&err);
    if (sdc.isEmpty() && !err.isEmpty()) {
        lastActionSeverity_ = SdcSeverity::Error;
        lastActionMessage_ = err;
        refreshStatusStrip();
        return false;
    }
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(sdc);
        lastActionSeverity_ = SdcSeverity::Info;
        lastActionMessage_ = "Copied SDC command.";
        refreshStatusStrip();
        return true;
    }
    return false;
}

QList<SdcDiagnostic> ConstraintTableWidget::validateAll() {
    const QList<SdcDiagnostic> diags = store_->checkAll(false);
    int errs = 0, warns = 0;
    for (const SdcDiagnostic& d : diags) {
        if (d.severity == SdcSeverity::Error) ++errs;
        if (d.severity == SdcSeverity::Warning) ++warns;
    }
    errs += inlineErrors_.size();
    lastActionSeverity_ = errs > 0 ? SdcSeverity::Error : (warns > 0 ? SdcSeverity::Warning : SdcSeverity::Info);
    lastActionMessage_ = (errs == 0 && warns == 0)
                             ? "Validation passed with 0 errors and 0 warnings."
                             : QString("Validation found %1 error(s) and %2 warning(s).").arg(errs).arg(warns);
    refresh();
    return diags;
}

QMenu* ConstraintTableWidget::buildContextMenu(int rowId, QWidget* parent) {
    auto* menu = new QMenu(parent ? parent : this);
    const ConstraintRow* row = store_->findById(rowId);
    const int idx = store_->indexOfId(rowId);

    QAction* actAdd = menu->addAction("Add Constraint…");
    actAdd->setEnabled(editable_);
    connect(actAdd, &QAction::triggered, this, [this] { addConstraintFromDialog(); });

    QAction* actEdit = menu->addAction("Edit in Form…");
    actEdit->setEnabled(editable_ && row && !row->isPassthrough);
    connect(actEdit, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        editSelectedInDialog();
    });

    QAction* actDup = menu->addAction("Duplicate");
    actDup->setEnabled(editable_ && row);
    connect(actDup, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        duplicateSelected();
    });

    QAction* actToggle = menu->addAction((row && row->enabled) ? "Disable" : "Enable");
    actToggle->setEnabled(editable_ && row);
    connect(actToggle, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        toggleSelectedEnabled();
    });

    menu->addSeparator();

    QAction* actUp = menu->addAction("Move Up");
    actUp->setEnabled(editable_ && row && idx > 0);
    connect(actUp, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        moveSelectedUp();
    });

    QAction* actDown = menu->addAction("Move Down");
    actDown->setEnabled(editable_ && row && idx >= 0 && idx < store_->rowCount() - 1);
    connect(actDown, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        moveSelectedDown();
    });

    menu->addSeparator();

    QAction* actCopy = menu->addAction("Copy SDC");
    actCopy->setEnabled(row != nullptr);
    connect(actCopy, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        copySelectedSdc();
    });

    QAction* actDel = menu->addAction("Remove");
    actDel->setEnabled(editable_ && row);
    connect(actDel, &QAction::triggered, this, [this, rowId] {
        selectRowById(rowId);
        deleteSelected();
    });

    return menu;
}

void ConstraintTableWidget::showContextMenu(const QPoint& pos) {
    const int tableRow = table_->rowAt(pos.y());
    const int rowId = rowIdAtTableRow(tableRow);
    if (rowId > 0) selectRowById(rowId);
    QMenu* menu = buildContextMenu(rowId, this);
    menu->exec(table_->viewport()->mapToGlobal(pos));
    menu->deleteLater();
}

void ConstraintTableWidget::importWithDialog() {
    const QString path = QFileDialog::getOpenFileName(this, "Import Timing Constraints", {},
                                                      "Timing Constraints (*.sdc *.json);;All Files (*)");
    if (path.isEmpty()) return;
    QString err;
    if (!loadFile(path, &err)) {
        QMessageBox::warning(this, "Import Failed", err);
    }
}

void ConstraintTableWidget::exportWithDialog() {
    const QString path = QFileDialog::getSaveFileName(this, "Export Timing Constraints", "constraints.sdc",
                                                      "SDC Files (*.sdc);;JSON Files (*.json)");
    if (path.isEmpty()) return;
    QString err;
    if (!saveFile(path, &err)) {
        QMessageBox::warning(this, "Export Failed", err);
    }
}

QJsonObject ConstraintTableWidget::stateJson() const {
    QJsonArray rowArr;
    for (const ConstraintRow& r : store_->rows()) {
        const SdcDiagnostic d = store_->checkRow(r.id);
        QJsonObject item;
        item.insert("id", r.id);
        item.insert("enabled", r.enabled);
        item.insert("passthrough", r.isPassthrough);
        item.insert("kind", r.isPassthrough ? QString("passthrough") : constraintKindName(r.constraint.kind));
        item.insert("target", formatConstraintTargetSummary(r));
        QString sdcErr;
        const QString sdc = r.effectiveSdc(&sdcErr);
        item.insert("sdc", sdc);
        const bool bad = (d.severity == SdcSeverity::Error) || inlineErrors_.contains(r.id);
        item.insert("valid", !bad);
        if (bad) {
            item.insert("error", inlineErrors_.contains(r.id) ? inlineErrors_.value(r.id).second : d.message);
        }
        rowArr.append(item);
    }
    QJsonArray diagArr;
    for (const SdcDiagnostic& d : store_->checkAll(false)) diagArr.append(d.toJson());
    for (auto it = inlineErrors_.constBegin(); it != inlineErrors_.constEnd(); ++it) {
        SdcDiagnostic d;
        d.rowId = it.key();
        d.severity = SdcSeverity::Error;
        d.message = it.value().second;
        diagArr.append(d.toJson());
    }
    return QJsonObject{
        {"count", store_->rowCount()},
        {"visible_count", visibleRowIds().size()},
        {"category", constraintCategoryName(category_)},
        {"filter", filterText_},
        {"selected_id", selectedRowId()},
        {"error_count", store_->errorCount() + inlineErrors_.size()},
        {"warning_count", store_->warningCount()},
        {"passthrough_count", store_->warningCount()},
        {"editable", editable_},
        {"rows", rowArr},
        {"diagnostics", diagArr},
    };
}

bool ConstraintTableWidget::loadFile(const QString& path, QString* error) {
    const QString trimmed = path.trimmed();
    const QString suffix = QFileInfo(trimmed).suffix().toLower();
    if (suffix == "json") {
        const bool ok = store_->loadJsonFile(trimmed, error);
        if (ok) {
            inlineErrors_.clear();
            lastActionSeverity_ = SdcSeverity::Info;
            lastActionMessage_ = QString("Loaded %1 row(s) from %2.").arg(store_->rowCount()).arg(QFileInfo(trimmed).fileName());
        } else {
            lastActionSeverity_ = SdcSeverity::Error;
            lastActionMessage_ = error ? *error : "Failed to load JSON constraint file.";
        }
        refresh();
        return ok;
    }

    SdcImportResult res;
    const bool ok = store_->loadSdcFile(trimmed, &res, true);
    if (ok) {
        inlineErrors_.clear();
        lastActionSeverity_ = res.warningCount > 0 ? SdcSeverity::Warning : SdcSeverity::Info;
        lastActionMessage_ = QString("Imported %1.").arg(res.summary());
    } else {
        const QString msg = res.firstError();
        setErr(error, msg);
        lastActionSeverity_ = SdcSeverity::Error;
        lastActionMessage_ = msg;
    }
    refresh();
    return ok;
}

bool ConstraintTableWidget::saveFile(const QString& path, QString* error) const {
    const QString trimmed = path.trimmed();
    const QString suffix = QFileInfo(trimmed).suffix().toLower();
    if (suffix == "json") return store_->saveJsonFile(trimmed, error);
    return store_->saveSdcFile(trimmed, error);
}

}  // namespace app
