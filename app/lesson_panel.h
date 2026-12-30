#pragma once
// The Learn panel, beside the work: the lessons there are, or the one being done: its steps, ticked as the design shows them done, with what to do, why, and what
// to look for. "Show me" outlines the place in the window, and follows into the menu or the form it opens; "Do it for me" runs the step's commands.
#include "app/lessons.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace app {

class LessonPanel : public QWidget {
    Q_OBJECT
public:
    explicit LessonPanel(Session& session, QWidget* window);
    Lessons& lessons() { return lessons_; }
    QJsonObject point(bool on);  // {places, where: in words, at: the rectangle outlined, or null: its place is not on screen}

signals:
    void shown();                // asked for: make room
    void closed();
    void formWanted(const QString& command, const QJsonObject& prefill);

private:
    void render();
    void addCommands();
    QJsonValue outline();        // round the furthest of the step's places that is there now
    QWidget* listPage();
    QWidget* needsPage(const QJsonObject& state);
    QWidget* stepsPage(const QJsonObject& state);
    QLabel* text(const QString& marked, QWidget* parent, const char* role = nullptr);
    QPushButton* link(const QString& text, const char* api, QWidget* parent, std::function<void()> press);
    void act(const QString& command, const QJsonObject& args = {});  // a refusal is said in the panel

    Session& session_;
    Lessons lessons_;
    QWidget* window_;
    QLabel *title_, *progress_, *said_;
    QPushButton* all_;
    QScrollArea* scroll_;
    QPointer<QWidget> outline_;
    QTimer* follow_;
    bool pointing_ = false;
    QString where_;              // "Show me" in words
    QStringList opened_;         // words asked about in this step
    QString trackFilter_;        // "" = all, or "foundations" / "soc_capstone" / "treespice_grad"
    int hintsShown_ = 0;         // progressive hint count revealed for the current step
    int quizPicked_ = -1;        // selected quiz choice index for the current step
    int page_ = -2;              // the step shown last, to start its page at the top
};

}  // namespace app
