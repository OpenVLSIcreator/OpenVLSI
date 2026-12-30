#pragma once
// Object-kind-adaptive Property Inspector tabs (P2 gap F10):
// path -> Summary / Clock / Data / Schematic
// instance -> Summary / Pins / Params / Power
// net -> Summary / Fanout / RC / Constraints
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTabWidget;

namespace app {

enum class InspectObjectKind { Path, Instance, Net };

QStringList inspectorTabsForKind(InspectObjectKind kind);

class ObjectInspectorWidget : public QWidget {
    Q_OBJECT
public:
    explicit ObjectInspectorWidget(QWidget* parent = nullptr);

    void setObject(InspectObjectKind kind, const QString& name,
                   const QMap<QString, QMap<QString, QString>>& tabFields = {});
    bool loadObjectJson(const QString& path);
    bool exportObjectJson(const QString& path) const;
    QStringList currentTabs() const;
    InspectObjectKind kind() const { return kind_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {520, 380}; }

private:
    InspectObjectKind kind_ = InspectObjectKind::Instance;
    QString name_;
    QLabel* title_ = nullptr;
    QTabWidget* tabs_ = nullptr;
};

}  // namespace app
