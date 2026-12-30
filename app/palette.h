#pragma once
// The command palette (Cmd+K) and the form behind it. Every command in the registry can be found by name or by what it
// does, along with views, objects, docs, and settings. A command with parameters opens a form generated from its JSON
// schema, so a command added anywhere is reachable from the GUI the moment it exists.
#include "app/session.h"

#include <QDialog>
#include <QJsonObject>

#include <functional>
#include <vector>

class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QVBoxLayout;

namespace app {

// Subsequence match of query in text, case-insensitive: higher is better, < 0 is no match. Runs of consecutive
// characters and starts of words score up.
int fuzzyScore(const QString& query, const QString& text);

// What a form's field can hold: the workspace's values for it (libraries, cells, runs, ...), or a file or folder to browse for
struct FieldChoices {
    QStringList values;
    bool file = false, folder = false;  // Browse…: a file, a folder
};
// The workspace's values for a command's parameter, given what the form holds now (the cell list follows the library field, ...)
using ChoiceSource = std::function<FieldChoices(const QString& command, const QString& param, const QJsonObject& schema, const QJsonObject& current)>;

class CommandForm : public QDialog {
    Q_OBJECT
public:
    // Where every form's fields find their choices: the shell sets it once (a form without it offers none)
    static void setChoiceSource(ChoiceSource source);
    // prefill: values for parameters of the same name (the selected library, cell, ...)
    CommandForm(const cmd::Command& c, const QJsonObject& prefill, QWidget* parent = nullptr);
    // The arguments as typed: empty optional fields left out, each field parsed per its schema. False and the reason
    // when a field does not parse or the result fails the command's schema (the form stays open).
    bool arguments(QJsonObject* out, QString* error) const;
    // Lenient live snapshot of non-empty fields for action-echo previews while typing.
    QJsonObject previewArguments() const;
    QWidget* field(const QString& name) const;  // QLineEdit, QComboBox or QCheckBox
    // What Run does with the arguments: "" and the form closes, or what went wrong, shown in it with all that was typed
    void setRun(std::function<QString(const QJsonObject&)> run) { run_ = std::move(run); }
    // Optional footer placed above the Run/Cancel buttons (e.g. an action echo bar). Takes ownership.
    void setFooterWidget(QWidget* footer);
    QWidget* footerWidget() const { return footer_; }

signals:
    void fieldsChanged();

private:
    QJsonObject current() const;  // what the fields hold now, leniently: the text of each
    void browse(QLineEdit* line, const QString& name, bool list, bool folder);
    void offer(QLineEdit* line, const QString& name, const QString& type, const QJsonObject& schema, const QPoint& at);
    struct Field { QString name, type; QWidget* widget; };
    const cmd::Command& command_;
    std::vector<Field> fields_;
    std::function<QString(const QJsonObject&)> run_;
    QVBoxLayout* layout_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QWidget* footer_ = nullptr;
    QLabel* problem_;
};

class CommandPalette : public QDialog {
    Q_OBJECT
public:
    enum class Category { Auto, Command, View, Object, Doc, Setting };
    struct Entry {
        QString title, detail, icon;
        std::function<void()> run;
        Category category = Category::Auto;

        static Entry command(QString title, QString detail, std::function<void()> run, QString icon = "console") {
            return {std::move(title), std::move(detail), std::move(icon), std::move(run), Category::Command};
        }
        static Entry view(QString title, QString detail, std::function<void()> run, QString icon = "view") {
            return {std::move(title), std::move(detail), std::move(icon), std::move(run), Category::View};
        }
        static Entry object(QString title, QString detail, std::function<void()> run, QString icon = "cell") {
            return {std::move(title), std::move(detail), std::move(icon), std::move(run), Category::Object};
        }
        static Entry doc(QString title, QString detail, std::function<void()> run, QString icon = "view") {
            return {std::move(title), std::move(detail), std::move(icon), std::move(run), Category::Doc};
        }
        static Entry setting(QString title, QString detail, std::function<void()> run, QString icon = "command") {
            return {std::move(title), std::move(detail), std::move(icon), std::move(run), Category::Setting};
        }
    };
    struct FilterStats {
        int total = 0;
        int matched = 0;
        QString prefix;  // ">", "@", "?", "#", or ""
        QString text;    // query text after stripping any category prefix
        int commands = 0;
        int views = 0;
        int objects = 0;
        int docs = 0;
        int settings = 0;
    };

    static Category resolveCategory(const Entry& entry);
    static QString categoryName(Category category);   // "command", "view", "object", "doc", "setting"
    static QString categoryLabel(Category category);  // "Command", "View", "Object", "Doc", "Setting"

    CommandPalette(std::vector<Entry> entries, QWidget* parent = nullptr);
    void setQuery(const QString& q);
    QString query() const;
    QStringList shown() const;  // the titles listed now, best first
    int rowCount() const;
    const Entry* itemAt(int row) const;
    FilterStats filterStats() const { return stats_; }
    void activateCurrent();

private:
    void filter();
    std::vector<Entry> entries_;
    FilterStats stats_;
    QLineEdit* query_;
    QListWidget* list_;
    QLabel* hint_;
    bool eventFilter(QObject* o, QEvent* e) override;
};

}  // namespace app
