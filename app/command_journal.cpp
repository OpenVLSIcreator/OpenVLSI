#include "app/command_journal.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace app {

namespace {

bool isWholeNumber(const QJsonValue& v) {
    return v.isDouble() && std::isfinite(v.toDouble()) && std::floor(v.toDouble()) == v.toDouble();
}

QString readTextFile(const QString& path, QString* error) {
    const QString clean = path.trimmed();
    if (clean.isEmpty()) {
        if (error) *error = "path must not be empty";
        return {};
    }
    const QFileInfo info(clean);
    if (!info.exists()) {
        if (error) *error = "file does not exist: " + clean;
        return {};
    }
    if (!info.isFile()) {
        if (error) *error = "path is not a regular file: " + clean;
        return {};
    }
    QFile file(clean);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = "could not open " + clean + " for reading: " + file.errorString();
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

bool writeTextFile(const QString& path, const QString& text, QString* error) {
    const QString clean = path.trimmed();
    if (clean.isEmpty()) {
        if (error) *error = "path must not be empty";
        return false;
    }
    const QFileInfo info(clean);
    if (info.exists() && info.isDir()) {
        if (error) *error = "path is a directory, not a file: " + clean;
        return false;
    }
    const QFileInfo parent(info.dir().path());
    if (!parent.exists() || !parent.isDir()) {
        if (error) *error = "parent directory does not exist: " + info.dir().path();
        return false;
    }
    QSaveFile file(clean);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = "could not open " + clean + " for writing: " + file.errorString();
        return false;
    }
    const QByteArray bytes = text.toUtf8();
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        if (error) *error = "could not write " + clean + ": " + file.errorString();
        return false;
    }
    if (!file.commit()) {
        if (error) *error = "could not save " + clean + ": " + file.errorString();
        return false;
    }
    return true;
}

[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }

}  // namespace

QJsonObject JournalEntry::toJson() const {
    QJsonObject obj{
        {"seq", seq},
        {"timestampMs", timestampMs},
        {"command", command},
        {"args", args},
        {"ok", ok},
        {"readOnly", readOnly},
    };
    if (!ok || !error.isEmpty()) obj["error"] = error;
    return obj;
}

bool JournalEntry::fromJson(const QJsonObject& obj, JournalEntry* out, QString* error) {
    const auto fail = [&](const QString& msg) {
        if (error) *error = msg;
        return false;
    };
    if (!obj.contains("command") || !obj.value("command").isString() || obj.value("command").toString().trimmed().isEmpty())
        return fail("missing or invalid 'command' (expected a non-empty string)");
    if (obj.contains("args") && !obj.value("args").isObject())
        return fail("'args' must be a JSON object");
    if (obj.contains("seq") && (!isWholeNumber(obj.value("seq")) || obj.value("seq").toDouble() < 0))
        return fail("'seq' must be a non-negative integer");
    if (obj.contains("timestampMs") && (!isWholeNumber(obj.value("timestampMs")) || obj.value("timestampMs").toDouble() < 0))
        return fail("'timestampMs' must be a non-negative integer");
    if (obj.contains("ok") && !obj.value("ok").isBool())
        return fail("'ok' must be a boolean");
    if (obj.contains("error") && !obj.value("error").isString())
        return fail("'error' must be a string");
    if (obj.contains("readOnly") && !obj.value("readOnly").isBool())
        return fail("'readOnly' must be a boolean");

    JournalEntry parsed;
    parsed.seq = obj.contains("seq") ? (qint64)obj.value("seq").toDouble() : 0;
    parsed.timestampMs = obj.contains("timestampMs") ? (qint64)obj.value("timestampMs").toDouble() : 0;
    parsed.command = obj.value("command").toString().trimmed();
    parsed.args = obj.contains("args") ? obj.value("args").toObject() : QJsonObject{};
    parsed.ok = obj.contains("ok") ? obj.value("ok").toBool() : true;
    parsed.error = obj.value("error").toString();
    parsed.readOnly = obj.contains("readOnly") ? obj.value("readOnly").toBool() : false;
    if (out) *out = std::move(parsed);
    return true;
}

QJsonObject ReplaySummary::toJson() const {
    return QJsonObject{
        {"replayed", replayed},
        {"skipped", skipped},
        {"failed", failed},
        {"failedLine", failedLine},
        {"error", error},
        {"results", results},
    };
}

CommandJournal::CommandJournal(QObject* parent) : QObject(parent) {
    qRegisterMetaType<app::JournalEntry>("app::JournalEntry");
}

JournalEntry CommandJournal::record(const QString& command, const QJsonObject& args, bool ok,
                                    const QString& error, bool readOnly, qint64 timestampMs) {
    JournalEntry entry;
    entry.command = command;
    entry.args = args;
    entry.ok = ok;
    entry.error = error;
    entry.readOnly = readOnly;
    entry.timestampMs = timestampMs < 0 ? QDateTime::currentMSecsSinceEpoch() : timestampMs;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        entry.seq = ++nextSeq_;
        entries_.push_back(entry);
    }
    emit recorded(entry);
    return entry;
}

void CommandJournal::attachSession(Session* session) {
    if (!session) throw std::invalid_argument("CommandJournal::attachSession: session must not be null");
    connect(session, &Session::called, this, [this](const QString& name, const QJsonObject& args, const cmd::Result& result, bool readOnly) {
        record(name, args, result.ok, result.error, readOnly);
    });
}

std::vector<JournalEntry> CommandJournal::entries(bool includeReadOnly) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (includeReadOnly) return entries_;
    std::vector<JournalEntry> out;
    out.reserve(entries_.size());
    for (const JournalEntry& e : entries_)
        if (!e.readOnly) out.push_back(e);
    return out;
}

int CommandJournal::size(bool includeReadOnly) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (includeReadOnly) return (int)entries_.size();
    return (int)std::count_if(entries_.begin(), entries_.end(), [](const JournalEntry& e) { return !e.readOnly; });
}

void CommandJournal::clear() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.clear();
        nextSeq_ = 0;
    }
    emit cleared();
}

QString CommandJournal::toJsonl(bool includeReadOnly) const {
    const std::vector<JournalEntry> snap = entries(includeReadOnly);
    if (snap.empty()) return {};
    QStringList lines;
    lines.reserve((qsizetype)snap.size());
    for (const JournalEntry& e : snap)
        lines << QString::fromUtf8(QJsonDocument(e.toJson()).toJson(QJsonDocument::Compact));
    return lines.join('\n') + '\n';
}

bool CommandJournal::parseJsonl(const QString& text, std::vector<JournalEntry>* out, QString* error) {
    std::vector<JournalEntry> parsed;
    const QStringList lines = text.split('\n');
    qint64 autoSeq = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const int lineNo = i + 1;
        QString line = lines[i];
        if (line.endsWith('\r')) line.chop(1);
        if (line.trimmed().isEmpty()) continue;

        QJsonParseError parseErr;
        const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &parseErr);
        if (parseErr.error != QJsonParseError::NoError) {
            if (error) *error = QString("line %1: malformed JSON: %2").arg(lineNo).arg(parseErr.errorString());
            return false;
        }
        if (!doc.isObject()) {
            if (error) *error = QString("line %1: expected a JSON object").arg(lineNo);
            return false;
        }
        JournalEntry entry;
        QString entryErr;
        if (!JournalEntry::fromJson(doc.object(), &entry, &entryErr)) {
            if (error) *error = QString("line %1: %2").arg(lineNo).arg(entryErr);
            return false;
        }
        if (entry.seq == 0) entry.seq = autoSeq + 1;
        autoSeq = std::max(autoSeq, entry.seq);
        parsed.push_back(std::move(entry));
    }
    if (out) *out = std::move(parsed);
    return true;
}

bool CommandJournal::fromJsonl(const QString& text, QString* error) {
    std::vector<JournalEntry> parsed;
    if (!parseJsonl(text, &parsed, error)) return false;
    qint64 maxSeq = 0;
    for (const JournalEntry& e : parsed) maxSeq = std::max(maxSeq, e.seq);
    const int count = (int)parsed.size();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_ = std::move(parsed);
        nextSeq_ = maxSeq;
    }
    emit loaded(count);
    return true;
}

ReplaySummary CommandJournal::replayEntries(const std::vector<JournalEntry>& entries, ReplayRunner run,
                                            bool includeReadOnly, bool stopOnError) {
    ReplaySummary summary;
    if (!run) {
        summary.failed = 1;
        summary.failedLine = 0;
        summary.error = "replay handler is missing";
        return summary;
    }
    for (int i = 0; i < (int)entries.size(); ++i) {
        const int lineNo = i + 1;
        const JournalEntry& entry = entries[i];
        if (entry.readOnly && !includeReadOnly) {
            ++summary.skipped;
            continue;
        }
        QString err;
        const QJsonObject value = run(entry.command, entry.args, &err);
        if (!err.isEmpty()) {
            ++summary.failed;
            if (summary.failedLine == 0) {
                summary.failedLine = lineNo;
                summary.error = err;
            }
            summary.results.append(QJsonObject{
                {"line", lineNo}, {"seq", entry.seq}, {"command", entry.command}, {"ok", false}, {"error", err}});
            if (stopOnError) break;
        } else {
            ++summary.replayed;
            summary.results.append(QJsonObject{
                {"line", lineNo}, {"seq", entry.seq}, {"command", entry.command}, {"ok", true}, {"value", value}});
        }
    }
    return summary;
}

ReplaySummary CommandJournal::replay(ReplayRunner run, bool includeReadOnly, bool stopOnError) const {
    return replayEntries(entries(true), std::move(run), includeReadOnly, stopOnError);
}

void addJournalCommands(Session& s, CommandJournal* journal) {
    if (!journal) throw std::invalid_argument("addJournalCommands: journal must not be null");
    Session* session = &s;

    {
        cmd::Command dump{
            "journal_dump",
            "Returns the recorded command journal entries and JSONL text.",
            cmd::object({}, {
                {"include_read_only", cmd::param("boolean", "include read-only commands (default true)")},
                {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"json", "jsonl"}}, {"description", "output shape: json (default) or jsonl"}}},
            }),
            [journal](cmd::Context&, const QJsonObject& a) {
                const bool includeReadOnly = a.contains("include_read_only") ? a.value("include_read_only").toBool() : true;
                const QString format = a.contains("format") ? a.value("format").toString() : QString("json");
                const std::vector<JournalEntry> list = journal->entries(includeReadOnly);
                const QString jsonl = journal->toJsonl(includeReadOnly);
                if (format == "jsonl") return QJsonValue(QJsonObject{{"count", (int)list.size()}, {"jsonl", jsonl}});
                QJsonArray arr;
                for (const JournalEntry& e : list) arr.append(e.toJson());
                return QJsonValue(QJsonObject{{"count", (int)list.size()}, {"entries", arr}, {"jsonl", jsonl}});
            },
            true};
        s.addCommand(std::move(dump));
    }

    s.addCommand({
        "journal_replay",
        "Replays commands from the current journal, a JSONL file, or inline JSONL text, returning a replay summary.",
        cmd::object({}, {
            {"path", cmd::param("string", "JSONL file to replay instead of the current journal")},
            {"jsonl", cmd::param("string", "inline JSONL text to replay instead of the current journal")},
            {"include_read_only", cmd::param("boolean", "also replay read-only commands (default false)")},
            {"stop_on_error", cmd::param("boolean", "stop at the first failed command (default true)")},
        }),
        [session, journal](cmd::Context&, const QJsonObject& a) {
            if (a.contains("path") && a.contains("jsonl"))
                refuse("give either 'path' or 'jsonl', not both");
            const bool includeReadOnly = a.contains("include_read_only") ? a.value("include_read_only").toBool() : false;
            const bool stopOnError = a.contains("stop_on_error") ? a.value("stop_on_error").toBool() : true;
            std::vector<JournalEntry> toRun;
            if (a.contains("path") || a.contains("jsonl")) {
                QString err;
                const QString text = a.contains("path") ? readTextFile(a.value("path").toString(), &err) : a.value("jsonl").toString();
                if (!err.isEmpty()) refuse(err);
                if (!CommandJournal::parseJsonl(text, &toRun, &err)) refuse(err);
            } else {
                toRun = journal->entries(true);
            }
            const auto runner = [session](const QString& cmdName, const QJsonObject& args, QString* err) -> QJsonObject {
                if (cmdName == "journal_replay") {
                    if (err) *err = "journal_replay cannot replay itself";
                    return {};
                }
                const cmd::Result r = session->call(cmdName, args);
                if (!r.ok) {
                    if (err) *err = r.error;
                    return {};
                }
                return r.value.isObject() ? r.value.toObject() : QJsonObject{{"value", r.value}};
            };
            return QJsonValue(CommandJournal::replayEntries(toRun, runner, includeReadOnly, stopOnError).toJson());
        },
        false});

    s.addCommand({
        "journal_clear",
        "Clears all recorded entries from the command journal.",
        cmd::object({}),
        [journal](cmd::Context&, const QJsonObject&) {
            const int prev = journal->size(true);
            journal->clear();
            return QJsonValue(QJsonObject{{"cleared", true}, {"previous_count", prev}});
        },
        false});

    s.addCommand({
        "journal_save",
        "Writes the command journal to a JSONL file.",
        cmd::object({{"path", cmd::param("string", "destination JSONL file path")}}, {
            {"include_read_only", cmd::param("boolean", "include read-only commands (default true)")},
        }),
        [journal](cmd::Context&, const QJsonObject& a) {
            const bool includeReadOnly = a.contains("include_read_only") ? a.value("include_read_only").toBool() : true;
            const QString path = a.value("path").toString().trimmed();
            const int count = journal->size(includeReadOnly);
            const QString text = journal->toJsonl(includeReadOnly);
            QString err;
            if (!writeTextFile(path, text, &err)) refuse(err);
            return QJsonValue(QJsonObject{{"path", path}, {"count", count}});
        },
        false});

    s.addCommand({
        "journal_load",
        "Loads commands from a JSONL file into the journal, replacing current entries only if every line is valid.",
        cmd::object({{"path", cmd::param("string", "source JSONL file path")}}),
        [journal](cmd::Context&, const QJsonObject& a) {
            const QString path = a.value("path").toString().trimmed();
            QString err;
            const QString text = readTextFile(path, &err);
            if (!err.isEmpty()) refuse(err);
            if (!journal->fromJsonl(text, &err)) refuse(err);
            return QJsonValue(QJsonObject{{"path", path}, {"count", journal->size(true)}});
        },
        false});
}

}  // namespace app
