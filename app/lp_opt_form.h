#pragma once
// Low-power optimization forms (P3 gap U7): clock-gating style, latch type, and integrated cell selector.
#include <QJsonObject>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QSpinBox;

namespace app {

class LowPowerOptForm : public QWidget {
    Q_OBJECT
public:
    explicit LowPowerOptForm(QWidget* parent = nullptr);
    void setOptions(const QString& style, int stages, bool integratedCell);
    bool saveConfigJson(const QString& path) const;
    bool loadConfigJson(const QString& path);
    bool exportOpenRoadTcl(const QString& path, const QString& cellPattern = {}) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {440, 240}; }

private:
    QComboBox* style_ = nullptr;
    QSpinBox* stages_ = nullptr;
    QCheckBox* icg_ = nullptr;
};

}  // namespace app
