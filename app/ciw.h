#pragma once
// The command window (Virtuoso's CIW): the session's main window. Its log echoes every change any window makes (and
// anything typed) with its result; its input line runs `command {json arguments}` (Python joins it later). Its menus
// open the tools; it owns the editor windows (editor_open, a command of the GUI session only).
#include "app/action_echo.h"
#include "app/session.h"

#include <QList>
#include <QMainWindow>
#include "app/signoff.h"

#include <QPointer>

#include <functional>
#include <map>

class QCheckBox;
class QComboBox;
class QCompleter;
class QEvent;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStringListModel;

namespace app {

class LibraryManager;
class ViewEditor;
class AdeExplorer;
class WaveformViewer;
class LayoutViewer;
class KitView;
class ShipView;
class NetlistView;
class Verifier;
class ExploreView;
class FlowRunView;
class FormalView;
class PatternsView;
class CoverageView;
class FloorplanView;
class TestRunView;
class RtlEditor;

class Ciw : public QMainWindow {
    Q_OBJECT
public:
    explicit Ciw(Session& session, QWidget* parent = nullptr);
    // `name` or `name {json object}`; false (and the reason in the log) when it does not parse or the command fails
    bool runLine(const QString& line);
    const QStringList& commandHistory() const { return history_; }
    // Where tools open: the shell's tabs. Unset, each is a window of its own.
    void setHost(std::function<void(QWidget*)> host) { host_ = std::move(host); }
    void setForms(std::function<bool(const QString&, const QJsonObject&)> forms) { forms_ = std::move(forms); }  // a command's form, filled in as far as it goes; whether it ran
    QString logText() const;
    void note(const QString& text, bool bad = false);  // a line of the log that no command wrote: a job that started or ended
    // Attaches a session journal for Copy / Save Script export (does not call CommandJournal::attachSession).
    void setJournal(CommandJournal* journal);
    CommandJournal* journal() const { return journal_.data(); }
    void setEchoFormat(EchoFormat format);
    EchoFormat echoFormat() const { return echoFormat_; }
    void setRecordUiActions(bool enabled);
    bool recordUiActions() const { return recordUiActions_; }
    QString exportScript(EchoFormat format, bool includeReadOnly, QString* error = nullptr) const;
    QString exportScript(QString* error = nullptr) const;
    bool copyScript(EchoFormat format, bool includeReadOnly, QString* error = nullptr) const;
    bool saveScript(const QString& path, EchoFormat format, bool includeReadOnly, QString* error = nullptr);
    LibraryManager* libraryManager();  // opened on first use
    ViewEditor* editor(const QString& lib, const QString& cell, const QString& view) const;  // open, or null
    AdeExplorer* explorer(const QString& lib, const QString& cell, const QString& view) const;
    LayoutViewer* layout(const QString& lib, const QString& cell, const QString& view) const;
    Verifier* verifier(const QString& lib, const QString& cell, const QString& view) const;
    NetlistView* netlistView(const QString& lib, const QString& cell, const QString& view) const;  // an open config or extracted view
    FlowRunView* flowView(const QString& run) const;
    TestRunView* testView(const QString& run) const;
    RtlEditor* rtlEditor(const QString& file, const QString& design);  // opened, and shown, if need be
    SignoffView* signoffView(const QString& run, SignoffView::Kind kind);  // opened, and shown, if need be
    std::vector<WaveformViewer*> viewers() const;  // those open
    WaveformViewer* viewer(const QString& run) const;  // the open viewer on a run directory, or null
    void changeLayout(const QString& run, const QJsonObject& change);  // flow_eco's form, filled in with it
    WaveformViewer* openViewer(cmd::Context& c, const QString& run);  // that viewer, opened if need be, in front

signals:
    void echoFormatChanged(app::EchoFormat format);
    void recordUiActionsChanged(bool enabled);

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    void refreshCompleter();
    QList<JournalEntry> scriptEntries() const;
    void append(const QString& html);
    void present(QWidget* tool);
    std::function<void(QWidget*)> host_;
    std::function<bool(const QString&, const QJsonObject&)> forms_;
    Session& session_;
    QPointer<CommandJournal> journal_;
    QList<JournalEntry> localEntries_;
    qint64 localSeq_ = 0;
    EchoFormat echoFormat_ = EchoFormat::Json;
    bool recordUiActions_ = false;
    QComboBox* formatBox_ = nullptr;
    QCheckBox* recordUiBox_ = nullptr;
    QPushButton* copyButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPlainTextEdit* log_;
    QLineEdit* input_;
    QCompleter* completer_ = nullptr;
    QStringListModel* completerModel_ = nullptr;
    QStringList history_;
    int historyIndex_ = -1;
    QString historyDraft_;
    LibraryManager* libraryManager_ = nullptr;
    std::map<QString, QPointer<QWidget>> editors_;  // "lib/cell/view": a ViewEditor or an AdeExplorer
    std::map<QString, QPointer<FlowRunView>> flowViews_;
    std::map<QString, QPointer<ExploreView>> exploreViews_;
    std::map<QString, QPointer<FormalView>> formalViews_;
    std::map<QString, QPointer<PatternsView>> patternsViews_;
    std::map<QString, QPointer<FloorplanView>> floorplanViews_;
    std::map<QString, QPointer<KitView>> kitViews_;
    std::map<QString, QPointer<ShipView>> shipViews_;
    std::map<QString, QPointer<CoverageView>> coverageViews_;  // by the design files their tests are of
    std::map<QString, QPointer<TestRunView>> testViews_;
    std::map<QString, QPointer<RtlEditor>> rtlEditors_;
    std::map<QString, QPointer<SignoffView>> signoffViews_;
    std::vector<QPointer<WaveformViewer>> viewers_;  // in the order they were opened (a probe goes to the newest)
    bool typed_ = false;  // the call in progress came from the input line (reads are echoed only then)
};

}  // namespace app
