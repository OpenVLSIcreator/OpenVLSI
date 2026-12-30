#pragma once
// A time source's wave, drawn as its parameters are typed (part_wave: the simulator's own formula). OK sets them on the instance. From the
// instance's right-click menu in the schematic editor, or editor_wave.
#include "app/session.h"

#include <QString>

class QWidget;

namespace app {

// Opens it for an instance of a schematic; "" , else why not (it is no time source)
QString openWaveDialog(Session& session, const QString& lib, const QString& cell, const QString& view, const QString& instance, QWidget* parent);

}  // namespace app
