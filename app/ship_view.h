#pragma once
// Ship It: what a shuttle run asks of a chip, line by line, each with its state read from the reports on disk and a button that goes to where it is mended or runs the
// check; the project's own facts as a form; and the folder to hand in. All of it is ship_checklist, project_set and ship_package.
#include "app/session.h"

#include <QJsonObject>
#include <QMainWindow>

#include <functional>

class QComboBox;
class QFormLayout;
class QLabel;
class QScrollArea;
class QTabWidget;
class QTimer;
class QTreeWidget;

namespace app {

class TtCheck;

class ShipView : public QMainWindow {
    Q_OBJECT
public:
    // of: library, cell and view, or run
    ShipView(Session& session, const QJsonObject& of, QWidget* parent = nullptr);
    QJsonObject of() const { return of_; }
    QString name() const;                        // "first/chip", "gcd/run.1"
    bool chooseShuttle(const QString& name);     // false: it does not take this chip's process
    void showPage(bool project);
    TtCheck* shuttleCheck();                     // shows the page of Tiny Tapeout's own check; null for another shuttle
    bool mend(const QString& id, bool explain = false);  // what the line's button does; false, and why in message
    bool write(bool draft);                      // the folder; where it is, or why there is none, in message
    void check();                                // reads all reports again
    QJsonObject shown() const;                   // for ship_view: shuttle, page, verdict, lines, message
    void setForm(std::function<bool(const QString& command, const QJsonObject& prefill)> form) { form_ = std::move(form); }

protected:
    void showEvent(QShowEvent* e) override;

private:
    void later();                                // checks again, once, when it is next seen
    void fillForm();
    void set(const QString& fact, const QJsonValue& value);
    void goTo(const QString& fact, const QString& key);
    bool say(const QString& what, bool bad = false);  // returns !bad
    QString marks() const;                       // the states of the runs a line may read: when they change, it is looked at again

    Session& session_;
    QJsonObject of_, last_;
    QString shuttle_, seen_;
    bool dirty_ = true, filling_ = false;
    std::function<bool(const QString&, const QJsonObject&)> form_;
    QComboBox* shuttles_;
    QLabel *about_, *verdict_, *detail_, *message_;
    QTabWidget* pages_;
    QTreeWidget* lines_;
    QScrollArea* project_;
    TtCheck* check_;
    QTimer *poll_, *once_;
};

}  // namespace app
