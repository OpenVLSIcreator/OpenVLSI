#pragma once
// Live command echo formatting, copyable preview bar, and journal script exporter (JSON / Tcl / Python).
// Keeps every GUI action's equivalent CLI/script command visible beside the control that runs it.
#include "app/command_journal.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QPushButton;

namespace app {

enum class EchoFormat {
    Json,
    Tcl,
    Python,
};

struct ActionEcho {
    static QString formatName(EchoFormat format);   // "json", "tcl", "python"
    static QString formatLabel(EchoFormat format);  // "JSON", "Tcl", "Python"
    static bool parseFormat(const QString& text, EchoFormat* out);

    static QString format(const QString& command, const QJsonObject& args, EchoFormat format);
    static QString formatJson(const QString& command, const QJsonObject& args);
    static QString formatTcl(const QString& command, const QJsonObject& args);
    static QString formatPython(const QString& command, const QJsonObject& args);

    static QString formatTclString(const QString& text);
    static QString formatTclValue(const QJsonValue& value);
    static QString formatPythonString(const QString& text);
    static QString formatPythonValue(const QJsonValue& value);
};

// Exports journal entries as an executable Tcl script, Python script (using tools/openvlsi.py), or JSONL log.
// Fails closed (returns empty string and populates *error) if any entry has an empty command name.
QString exportJournalScript(const QList<JournalEntry>& entries, EchoFormat format,
                            bool includeReadOnly = false, QString* error = nullptr);

// Compact single-row live command preview designed for CommandForm::setFooterWidget(...) and custom dialogs.
class ActionEchoBar : public QWidget {
    Q_OBJECT
public:
    explicit ActionEchoBar(EchoFormat initialFormat = EchoFormat::Tcl, QWidget* parent = nullptr);

    void setCommand(const QString& command, const QJsonObject& args = {});
    void clear();

    void setFormat(EchoFormat format);
    EchoFormat format() const;

    QString commandText() const;
    QString commandName() const { return command_; }
    QJsonObject commandArgs() const { return args_; }

    bool copy();

    QComboBox* formatSelector() const { return formatBox_; }
    QLineEdit* previewField() const { return preview_; }
    QPushButton* copyButton() const { return copyButton_; }

signals:
    void formatChanged(app::EchoFormat format);
    void copied(const QString& text);

private:
    void refresh();

    EchoFormat format_ = EchoFormat::Tcl;
    QString command_;
    QJsonObject args_;
    QComboBox* formatBox_ = nullptr;
    QLineEdit* preview_ = nullptr;
    QPushButton* copyButton_ = nullptr;
};

}  // namespace app

Q_DECLARE_METATYPE(app::EchoFormat)
