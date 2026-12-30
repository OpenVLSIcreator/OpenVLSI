#pragma once
// A run's operating point on a schematic (op_points): the voltage at each net's name (or a wire of it), each transistor's current, gm and gds and
// each source's current beside it; and the same for every transistor as a table that can be saved as CSV.
#include "app/scene.h"
#include "app/session.h"

#include <functional>
#include <QJsonObject>
#include <QString>

#include <vector>

class QWidget;

namespace app {

// where: {library, cell, view}; time "" the operating point. The texts to draw over the view's content; said: what was shown, or why not.
// under: where an instance's values begin, below what is written beside it
std::vector<Text> operatingPointNotes(Session& session, const QJsonObject& where, const QString& time, const QString& run, QString& said,
                                      const std::function<QPointF(const QString&)>& under);
void openOperatingPointTable(Session& session, const QJsonObject& where, const QString& time, const QString& run, QWidget* parent);

}  // namespace app
