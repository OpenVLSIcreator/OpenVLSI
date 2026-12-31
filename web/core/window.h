#pragma once
#include "app/session.h"

#include <QJsonArray>

void openWindow(app::Session& session);  // adds the window's commands and the lessons'
void closeWindow();                      // before the session goes
void plotsAre(const QJsonArray& now);    // as the page has them: [{run, traces: [{expression}]}]
