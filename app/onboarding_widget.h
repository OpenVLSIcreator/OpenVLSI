#pragma once
// The Start tab's right half: a word of welcome until it is dismissed, the lessons with how far each has gone, the examples, and what this computer lacks.
#include "app/session.h"

#include <QWidget>

class QLabel;
class QVBoxLayout;

namespace app {

class Lessons;

class OnboardingWidget : public QWidget {
    Q_OBJECT
public:
    OnboardingWidget(Session& session, Lessons* lessons, QWidget* parent = nullptr);

    void refresh();
    void setBannerDismissed(bool dismissed);
    bool bannerDismissed() const;

signals:
    void starterLaunched(const QString& starterId, const QJsonObject& result);

private:
    QVBoxLayout* section(const QString& title);
    void openStarter(const QString& id);

    Session& session_;
    Lessons* lessons_ = nullptr;
    QWidget* banner_ = nullptr;
    QVBoxLayout *first_ = nullptr, *further_ = nullptr;  // the lessons' rows
    QLabel *computer_ = nullptr, *feedback_ = nullptr;
};

}  // namespace app
