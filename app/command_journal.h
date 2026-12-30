#pragma once
// Ordered, thread-safe, replayable journal of commands executed in a session. Serializes as JSONL (one JSON object per
// line) and fails closed with line numbers when loading malformed input.
#include "app/session.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMetaType>
#include <QObject>
#include <QString>

#include <functional>
#include <mutex>
#include <vector>

namespace app {

struct JournalEntry {
    qint64 seq = 0;
    qint64 timestampMs = 0;
    QString command;
    QJsonObject args;
    bool ok = true;
    QString error;
    bool readOnly = false;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, JournalEntry* out, QString* error = nullptr);
};

struct ReplaySummary {
    int replayed = 0;
    int skipped = 0;
    int failed = 0;
    int failedLine = 0;  // 1-based entry index in the replayed journal where the first failure occurred (0 if none)
    QString error;
    QJsonArray results;

    QJsonObject toJson() const;
};

class CommandJournal : public QObject {
    Q_OBJECT
public:
    using ReplayRunner = std::function<QJsonObject(const QString& cmd, const QJsonObject& args, QString* err)>;

    explicit CommandJournal(QObject* parent = nullptr);

    // Records one executed command; timestampMs < 0 uses the current wall-clock epoch time in ms.
    JournalEntry record(const QString& command, const QJsonObject& args, bool ok,
                        const QString& error = {}, bool readOnly = false, qint64 timestampMs = -1);

    // Connects Session::called to record(...) so every command run through the session is captured.
    void attachSession(Session* session);

    std::vector<JournalEntry> entries(bool includeReadOnly = true) const;
    int size(bool includeReadOnly = true) const;
    void clear();

    QString toJsonl(bool includeReadOnly = true) const;
    // Atomically parses all lines before replacing the journal; leaves existing entries intact on error.
    bool fromJsonl(const QString& text, QString* error = nullptr);
    static bool parseJsonl(const QString& text, std::vector<JournalEntry>* out, QString* error = nullptr);

    ReplaySummary replay(ReplayRunner run, bool includeReadOnly = false, bool stopOnError = true) const;
    static ReplaySummary replayEntries(const std::vector<JournalEntry>& entries, ReplayRunner run,
                                       bool includeReadOnly = false, bool stopOnError = true);

signals:
    void recorded(const app::JournalEntry& entry);
    void cleared();
    void loaded(int count);

private:
    mutable std::mutex mutex_;
    std::vector<JournalEntry> entries_;
    qint64 nextSeq_ = 0;
};

// Registers journal_dump (readOnly), journal_replay, journal_clear, journal_save, and journal_load on s.
void addJournalCommands(Session& s, CommandJournal* journal);

}  // namespace app

Q_DECLARE_METATYPE(app::JournalEntry)
