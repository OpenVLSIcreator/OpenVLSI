#pragma once
// Everything a person can do in the window, as commands: the API reaches the running app the same way the mouse does.
// bindActions records which command each menu item and button is; tests/test_api fails on any that has none, so a new control
// cannot ship without its API.
#include <QString>

#include <initializer_list>
#include <utility>

class QWidget;

namespace app {

class Session;
class Shell;

void addUiCommands(Session& session, Shell& shell);
// The input layer (app/ui_input.cpp): where a control is on the screen, and input delivered as the platform delivers it
void addInputCommands(Session& session, Shell& shell);
bool writeApiReference(Session& session, const QString& file);  // docs/api.md
QString apiReference(Session& session);  // its text (Help > Command Reference)

// By visible text: every QAction and QPushButton of the widget with that text gets the command as its "api" property.
void bindActions(QWidget* widget, std::initializer_list<std::pair<const char*, const char*>> table);

}  // namespace app
