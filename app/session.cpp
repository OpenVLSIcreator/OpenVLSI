#include "app/session.h"

#include <QCoreApplication>

namespace app {

Session::Session(const QString& workspaceFile, QObject* parent)
    : QObject(parent), workspace_(std::make_unique<oadb::Workspace>(oadb::Workspace::load(workspaceFile.toStdString()))) {
    cmd::addCoreCommands(registry_);
    cmd::addSchematicCommands(registry_);
    cmd::addSimulationCommands(registry_);
    cmd::addAdeCommands(registry_);
    cmd::addPdkCommands(registry_);
    cmd::addChipCommands(registry_);
    cmd::addKitCommands(registry_);
    cmd::addLayoutCommands(registry_);
    cmd::addLayoutEditCommands(registry_);
    cmd::addVerifierCommands(registry_);
    cmd::addFlowCommands(registry_);
    cmd::addTestCommands(registry_);
    cmd::addCharCommands(registry_);
    cmd::addJobCommands(registry_);
    cmd::addFormalCommands(registry_);
    cmd::addDftCommands(registry_);
    cmd::addVerifyCommands(registry_);
    cmd::addShipCommands(registry_);
    cmd::addSignoffCommands(registry_);
    cmd::addRtlCommands(registry_);
    cmd::addWorkflowCommands(registry_);
    cmd::addOnboardingCommands(registry_);
    // the bundle's own treespice, beside the app's executable
    ctx_ = std::make_unique<cmd::Context>(cmd::Context{*workspace_, (QCoreApplication::applicationDirPath() + "/treespice").toStdString()});
}

QString Session::workspaceFile() const { return QString::fromStdString(workspace_->file()); }

cmd::Result Session::call(const QString& name, const QJsonObject& args) {
    ++depth_;
    const cmd::Result r = registry_.call(*ctx_, name, args);
    --depth_;
    const cmd::Command* c = registry_.find(name);
    const bool readOnly = c && c->readOnly;
    emit called(name, args, r, readOnly);
    if (r.ok && !readOnly) {
        ++depth_;  // what a refresh reads belongs to this call
        emit changed();
        --depth_;
    }
    return r;
}

cmd::Result Session::look(const QString& name, const QJsonObject& args) {
    const cmd::Command* c = registry_.find(name);
    if (!c || !c->readOnly) return {false, {}, "no command that only reads is called '" + name + "'"};
    if (const QString wrong = cmd::validate(c->params, args); !wrong.isEmpty()) return {false, {}, wrong};
    ctx_->registry = &registry_;
    try {
        return {true, c->run(*ctx_, args), {}};
    } catch (const std::exception& e) {
        return {false, {}, QString::fromUtf8(e.what())};
    }
}

}  // namespace app
