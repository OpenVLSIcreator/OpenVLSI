#pragma once
#include "app/session.h"

#include <QJsonObject>

void openWindow(app::Session& session);  // adds the window's commands and the lessons'
void closeWindow();                      // before the session goes
void windowIs(const QJsonObject& now);   // as the page has it: {tabs: [title], benches: {device, eye}, plots: [{run, traces: [{expression}]}]}
