#pragma once
// A GUI session: the workspace, the command registry, and the one path every window's action takes
// (Session::call → cmd::Registry::call). Windows never write the database themselves: an action the GUI can do is a
// command anything else (a script, an agent through openvlsi-mcp) can do too.
#include "cmd/registry.h"
#include "oadb/oadb.h"

#include <QObject>

#include <map>
#include <memory>

namespace app {

class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(const QString& workspaceFile, QObject* parent = nullptr);
    cmd::Result call(const QString& name, const QJsonObject& args = {});
    cmd::Result look(const QString& name, const QJsonObject& args = {});  // a command that only reads, and no one is told: for what looks again every second (a lesson's checks)
    const cmd::Registry& registry() const { return registry_; }
    void addCommand(cmd::Command c) { registry_.add(std::move(c)); }  // the GUI's own (editor_open, ...)
    QString workspaceFile() const;
    oadb::Workspace& workspace() { return *workspace_; }
    std::map<QString, QJsonObject> cameFrom;  // "library/cell/view" descended into: the view Return goes back to
    std::map<QString, QString> cameBy;        // and the instance it was descended through
    // Nets marked in the schematic editors (Mark Net), seen from level to level: the view each was marked in, its bits there, its colour
    struct NetMark { QString view; QStringList bits; int hue; };
    std::vector<NetMark> netMarks;
    int marksMade = 0;
    // "library/cell/view" edited in place: `around`, the placements it is seen through from the outermost in ({library, cell, view, instance, col, row}); and until its
    // window has looked, `centre` and `scale`: where the window it was entered from stood
    std::map<QString, QJsonObject> inPlace;
    int depth() const { return depth_; }  // > 0: this call runs inside another (a window refreshing, a command's own reads)

signals:
    void called(const QString& name, const QJsonObject& args, const cmd::Result& result, bool readOnly);  // every call
    void changed();  // a call that writes succeeded: views of the database refresh

private:
    std::unique_ptr<oadb::Workspace> workspace_;
    cmd::Registry registry_;
    std::unique_ptr<cmd::Context> ctx_;
    int depth_ = 0;
};

}  // namespace app
