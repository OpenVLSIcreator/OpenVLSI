#pragma once
// In-app onboarding panel hosted on the Start tab:
// - Dismissible first-run welcome banner (persisted in QSettings)
// - Live environment readiness card (TreeSPICE, built-in kits/shuttles, optional digital flow tools, Academy progress)
// - One-click starter projects (Analog RC + TreeSPICE Bench, Sky130 Layout & 3D EM, Tiny Tapeout Sky130 DSP)
// - Guided Academy learning track shortcuts
#include "app/session.h"

#include <QWidget>

class QFrame;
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
    QWidget* buildWelcomeBanner();
    QWidget* buildReadinessCard();
    QWidget* buildStartersSection();
    QWidget* buildTracksSection();
    void openStarter(const QString& id);

    Session& session_;
    Lessons* lessons_ = nullptr;
    QFrame* banner_ = nullptr;
    QLabel* statusTreeSpice_ = nullptr;
    QLabel* statusKits_ = nullptr;
    QLabel* statusFlowTools_ = nullptr;
    QLabel* statusLessons_ = nullptr;
    QLabel* feedback_ = nullptr;
};

}  // namespace app
