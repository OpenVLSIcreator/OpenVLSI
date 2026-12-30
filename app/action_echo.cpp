#include "app/action_echo.h"

#include <QClipboard>
#include <QComboBox>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QStringList>

#include <cmath>

namespace app {

namespace {

bool isAsciiLetter(QChar ch) {
    const ushort u = ch.unicode();
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
}

bool isAsciiDigit(QChar ch) {
    const ushort u = ch.unicode();
    return u >= '0' && u <= '9';
}

bool isSimpleTclToken(const QString& text, bool forbidLeadingDash) {
    if (text.isEmpty()) return false;
    if (forbidLeadingDash && text[0] == '-') return false;
    for (const QChar ch : text) {
        if (isAsciiLetter(ch) || isAsciiDigit(ch) || ch == '_' || ch == '.' || ch == ':' || ch == '-') continue;
        return false;
    }
    return true;
}

bool isPythonKeyword(const QString& text) {
    static const QSet<QString> kKeywords = {
        "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class",
        "continue", "def", "del", "elif", "else", "except", "finally", "for", "from", "global",
        "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise", "return",
        "try", "while", "with", "yield",
    };
    return kKeywords.contains(text);
}

bool isPythonIdentifier(const QString& text) {
    if (text.isEmpty() || isPythonKeyword(text)) return false;
    if (!isAsciiLetter(text[0]) && text[0] != '_') return false;
    for (qsizetype i = 1; i < text.size(); ++i) {
        const QChar ch = text[i];
        if (!isAsciiLetter(ch) && !isAsciiDigit(ch) && ch != '_') return false;
    }
    return true;
}

bool canUsePythonMethodAttr(const QString& command) {
    // tools/openvlsi.py's Client.__getattr__ rejects names starting with '_' and defines call/commands/close.
    if (!isPythonIdentifier(command) || command.startsWith('_')) return false;
    return command != "call" && command != "commands" && command != "close";
}

QString formatFiniteNumber(double d) {
    if (d == 0.0) return "0";
    if (std::floor(d) == d && std::abs(d) < 9e15) return QString::number(static_cast<qint64>(d));
    const QByteArray arr = QJsonDocument(QJsonArray{d}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(arr.mid(1, arr.size() - 2));
}

QString sanitizeComment(QString text) {
    text.replace('\r', ' ');
    text.replace('\n', ' ');
    return text.trimmed();
}

}  // namespace

QString ActionEcho::formatName(EchoFormat format) {
    switch (format) {
    case EchoFormat::Json: return "json";
    case EchoFormat::Tcl: return "tcl";
    case EchoFormat::Python: return "python";
    }
    return "json";
}

QString ActionEcho::formatLabel(EchoFormat format) {
    switch (format) {
    case EchoFormat::Json: return "JSON";
    case EchoFormat::Tcl: return "Tcl";
    case EchoFormat::Python: return "Python";
    }
    return "JSON";
}

bool ActionEcho::parseFormat(const QString& text, EchoFormat* out) {
    const QString key = text.trimmed().toLower();
    if (key == "json" || key == "jsonl") {
        if (out) *out = EchoFormat::Json;
        return true;
    }
    if (key == "tcl") {
        if (out) *out = EchoFormat::Tcl;
        return true;
    }
    if (key == "python" || key == "py") {
        if (out) *out = EchoFormat::Python;
        return true;
    }
    return false;
}

QString ActionEcho::format(const QString& command, const QJsonObject& args, EchoFormat fmt) {
    switch (fmt) {
    case EchoFormat::Json: return formatJson(command, args);
    case EchoFormat::Tcl: return formatTcl(command, args);
    case EchoFormat::Python: return formatPython(command, args);
    }
    return formatJson(command, args);
}

QString ActionEcho::formatJson(const QString& command, const QJsonObject& args) {
    const QString cmd = command.trimmed();
    if (cmd.isEmpty()) return {};
    if (args.isEmpty()) return cmd;
    return cmd + " " + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact));
}

QString ActionEcho::formatTclString(const QString& text) {
    QString out;
    out.reserve(text.size() + 2);
    out += '"';
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        switch (u) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '$': out += "\\$"; break;
        case '[': out += "\\["; break;
        case ']': out += "\\]"; break;
        case '{': out += "\\{"; break;
        case '}': out += "\\}"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\v': out += "\\v"; break;
        case '\a': out += "\\a"; break;
        default:
            if (u < 0x20 || u == 0x7f) {
                out += QString("\\u%1").arg(u, 4, 16, QLatin1Char('0'));
            } else {
                out += ch;
            }
            break;
        }
    }
    out += '"';
    return out;
}

QString ActionEcho::formatTclValue(const QJsonValue& value) {
    if (value.isBool()) return value.toBool() ? "true" : "false";
    if (value.isDouble()) {
        const double d = value.toDouble();
        if (std::isnan(d)) return "\"nan\"";
        if (std::isinf(d)) return d < 0 ? "\"-inf\"" : "\"inf\"";
        return formatFiniteNumber(d);
    }
    if (value.isString()) return formatTclString(value.toString());
    if (value.isArray()) {
        const QJsonArray arr = value.toArray();
        if (arr.isEmpty()) return "{}";
        QStringList parts;
        parts.reserve(arr.size() + 1);
        parts << "list";
        for (const QJsonValue& item : arr) parts << formatTclValue(item);
        return "[" + parts.join(' ') + "]";
    }
    if (value.isObject()) {
        const QJsonObject obj = value.toObject();
        if (obj.isEmpty()) return "{}";
        QStringList parts;
        parts.reserve(obj.size() * 2 + 2);
        parts << "dict" << "create";
        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
            parts << formatTclString(it.key()) << formatTclValue(it.value());
        }
        return "[" + parts.join(' ') + "]";
    }
    return "\"\"";  // matches TclGlue::toTcl(QJsonValue::Null)
}

QString ActionEcho::formatTcl(const QString& command, const QJsonObject& args) {
    const QString cmd = command.trimmed();
    if (cmd.isEmpty()) return {};
    QStringList parts;
    parts.reserve(args.size() * 2 + 1);
    parts << (isSimpleTclToken(cmd, true) ? cmd : formatTclString(cmd));
    for (auto it = args.constBegin(); it != args.constEnd(); ++it) {
        const QString flag = "-" + it.key();
        parts << (isSimpleTclToken(it.key(), false) ? flag : formatTclString(flag));
        parts << formatTclValue(it.value());
    }
    return parts.join(' ');
}

QString ActionEcho::formatPythonString(const QString& text) {
    QString out;
    out.reserve(text.size() + 2);
    out += '"';
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        switch (u) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\v': out += "\\v"; break;
        case '\a': out += "\\a"; break;
        case 0x2028: out += "\\u2028"; break;
        case 0x2029: out += "\\u2029"; break;
        default:
            if (u < 0x20 || u == 0x7f) {
                out += QString("\\x%1").arg(u, 2, 16, QLatin1Char('0'));
            } else {
                out += ch;
            }
            break;
        }
    }
    out += '"';
    return out;
}

QString ActionEcho::formatPythonValue(const QJsonValue& value) {
    if (value.isBool()) return value.toBool() ? "True" : "False";
    if (value.isDouble()) {
        const double d = value.toDouble();
        if (std::isnan(d)) return "float(\"nan\")";
        if (std::isinf(d)) return d < 0 ? "float(\"-inf\")" : "float(\"inf\")";
        return formatFiniteNumber(d);
    }
    if (value.isString()) return formatPythonString(value.toString());
    if (value.isArray()) {
        const QJsonArray arr = value.toArray();
        QStringList items;
        items.reserve(arr.size());
        for (const QJsonValue& item : arr) items << formatPythonValue(item);
        return "[" + items.join(", ") + "]";
    }
    if (value.isObject()) {
        const QJsonObject obj = value.toObject();
        QStringList pairs;
        pairs.reserve(obj.size());
        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
            pairs << formatPythonString(it.key()) + ": " + formatPythonValue(it.value());
        }
        return "{" + pairs.join(", ") + "}";
    }
    return "None";
}

QString ActionEcho::formatPython(const QString& command, const QJsonObject& args) {
    const QString cmd = command.trimmed();
    if (cmd.isEmpty()) return {};

    bool allKeywordSafe = true;
    for (auto it = args.constBegin(); it != args.constEnd(); ++it) {
        if (!isPythonIdentifier(it.key())) {
            allKeywordSafe = false;
            break;
        }
    }

    QStringList renderedArgs;
    if (allKeywordSafe) {
        renderedArgs.reserve(args.size());
        for (auto it = args.constBegin(); it != args.constEnd(); ++it) {
            renderedArgs << it.key() + "=" + formatPythonValue(it.value());
        }
    } else {
        renderedArgs << "**" + formatPythonValue(args);
    }

    if (canUsePythonMethodAttr(cmd)) {
        return "ov." + cmd + "(" + renderedArgs.join(", ") + ")";
    }
    QStringList callArgs;
    callArgs << formatPythonString(cmd);
    callArgs.append(renderedArgs);
    return "ov.call(" + callArgs.join(", ") + ")";
}

QString exportJournalScript(const QList<JournalEntry>& entries, EchoFormat format,
                            bool includeReadOnly, QString* error) {
    if (error) error->clear();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].command.trimmed().isEmpty()) {
            if (error) *error = QString("entry %1: command name must not be empty").arg(i + 1);
            return {};
        }
    }

    QList<JournalEntry> selected;
    int skippedReadOnly = 0;
    for (const JournalEntry& entry : entries) {
        if (entry.readOnly && !includeReadOnly) {
            ++skippedReadOnly;
            continue;
        }
        selected.append(entry);
    }

    if (format == EchoFormat::Json) {
        if (selected.isEmpty()) return {};
        QStringList lines;
        lines.reserve(selected.size());
        for (const JournalEntry& entry : selected) {
            lines << QString::fromUtf8(QJsonDocument(entry.toJson()).toJson(QJsonDocument::Compact));
        }
        return lines.join('\n') + '\n';
    }

    if (format == EchoFormat::Tcl) {
        QStringList lines;
        lines << "# OpenVLSI command script (Tcl)";
        if (skippedReadOnly > 0) lines << QString("# Skipped %1 read-only command(s).").arg(skippedReadOnly);
        lines << "";
        for (const JournalEntry& entry : selected) {
            const QString line = ActionEcho::formatTcl(entry.command, entry.args);
            if (!entry.ok) {
                const QString reason = sanitizeComment(entry.error);
                lines << (reason.isEmpty() ? QString("# [failed] %1").arg(line)
                                           : QString("# [failed: %1] %2").arg(reason, line));
            } else {
                lines << line;
            }
        }
        return lines.join('\n') + '\n';
    }

    QStringList lines;
    lines << "# OpenVLSI command script (Python)";
    if (skippedReadOnly > 0) lines << QString("# Skipped %1 read-only command(s).").arg(skippedReadOnly);
    lines << "import os";
    lines << "import openvlsi";
    lines << "";
    lines << "WORKSPACE = os.environ.get(\"OPENVLSI_WORKSPACE\", \"openvlsi.libs\")";
    lines << "";
    lines << "def main():";
    lines << "    with openvlsi.connect(WORKSPACE) as ov:";
    int runnableCount = 0;
    for (const JournalEntry& entry : selected) {
        const QString line = ActionEcho::formatPython(entry.command, entry.args);
        if (!entry.ok) {
            const QString reason = sanitizeComment(entry.error);
            lines << (reason.isEmpty() ? QString("        # [failed] %1").arg(line)
                                       : QString("        # [failed: %1] %2").arg(reason, line));
        } else {
            lines << "        " + line;
            ++runnableCount;
        }
    }
    if (runnableCount == 0) lines << "        pass";
    lines << "";
    lines << "if __name__ == \"__main__\":";
    lines << "    main()";
    return lines.join('\n') + '\n';
}

ActionEchoBar::ActionEchoBar(EchoFormat initialFormat, QWidget* parent)
    : QWidget(parent), format_(initialFormat) {
    qRegisterMetaType<app::EchoFormat>("app::EchoFormat");
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 2);
    layout->setSpacing(6);

    auto* label = new QLabel("Command", this);
    label->setProperty("role", "muted");

    formatBox_ = new QComboBox(this);
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Tcl), static_cast<int>(EchoFormat::Tcl));
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Python), static_cast<int>(EchoFormat::Python));
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Json), static_cast<int>(EchoFormat::Json));
    formatBox_->setAccessibleName("Command format");
    formatBox_->setToolTip("Language for the live command preview");
    const int idx = formatBox_->findData(static_cast<int>(format_));
    if (idx >= 0) formatBox_->setCurrentIndex(idx);

    preview_ = new QLineEdit(this);
    preview_->setReadOnly(true);
    preview_->setFont(QFont("Menlo"));
    preview_->setPlaceholderText("Equivalent command appears here");
    preview_->setAccessibleName("Equivalent command");

    copyButton_ = new QPushButton("Copy", this);
    copyButton_->setAutoDefault(false);
    copyButton_->setEnabled(false);
    copyButton_->setAccessibleName("Copy command");
    copyButton_->setToolTip("Copy the equivalent command to the clipboard");

    layout->addWidget(label);
    layout->addWidget(formatBox_);
    layout->addWidget(preview_, 1);
    layout->addWidget(copyButton_);

    connect(formatBox_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        const auto next = static_cast<EchoFormat>(formatBox_->itemData(index).toInt());
        if (next == format_) return;
        format_ = next;
        refresh();
        emit formatChanged(format_);
    });
    connect(copyButton_, &QPushButton::clicked, this, [this] { copy(); });
}

void ActionEchoBar::setCommand(const QString& command, const QJsonObject& args) {
    command_ = command.trimmed();
    args_ = args;
    refresh();
}

void ActionEchoBar::clear() {
    command_.clear();
    args_ = QJsonObject{};
    refresh();
}

void ActionEchoBar::setFormat(EchoFormat format) {
    if (format_ == format) return;
    format_ = format;
    const int idx = formatBox_->findData(static_cast<int>(format_));
    if (idx >= 0) {
        const QSignalBlocker blocker(formatBox_);
        formatBox_->setCurrentIndex(idx);
    }
    refresh();
    emit formatChanged(format_);
}

EchoFormat ActionEchoBar::format() const { return format_; }

QString ActionEchoBar::commandText() const { return preview_->text(); }

bool ActionEchoBar::copy() {
    const QString text = preview_->text();
    if (text.isEmpty()) return false;
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (!clipboard) return false;
    clipboard->setText(text);
    emit copied(text);
    return true;
}

void ActionEchoBar::refresh() {
    const QString rendered = command_.isEmpty() ? QString() : ActionEcho::format(command_, args_, format_);
    preview_->setText(rendered);
    preview_->setCursorPosition(0);
    copyButton_->setEnabled(!rendered.isEmpty());
}

}  // namespace app
