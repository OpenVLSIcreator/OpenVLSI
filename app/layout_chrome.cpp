#include "app/layout_chrome.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolBar>
#include <QVBoxLayout>
#include <cmath>

namespace app {

LayoutChromeWidget::LayoutChromeWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Layout canvas chrome"));
    auto* root = new QHBoxLayout(this);

    editStrip_ = new QToolBar(this);
    editStrip_->setOrientation(Qt::Vertical);
    for (const char* name : {"Draw Rect", "Draw Path", "Move", "Copy", "Delete"}) {
        QAction* act = editStrip_->addAction(QString::fromLatin1(name));
        act->setToolTip(QString::fromLatin1(name));
        act->setProperty("api", "ui_layout_chrome");
        editActions_.append(act);
    }
    root->addWidget(editStrip_);

    auto* col = new QVBoxLayout();
    banner_ = new QLabel(this);
    prompt_ = new QLabel(this);
    legend_ = new QLabel(this);
    col->addWidget(banner_);
    col->addWidget(prompt_);
    col->addWidget(legend_);
    col->addStretch(1);
    root->addLayout(col, 1);

    apply();
}

void LayoutChromeWidget::updateState(const LayoutChromeState& state) {
    state_ = state;
    apply();
}

void LayoutChromeWidget::setReadOnly(bool ro) {
    state_.readOnly = ro;
    apply();
}

int LayoutChromeWidget::visibleEditButtonCount() const {
    int n = 0;
    for (const QAction* a : editActions_) {
        if (a->isVisible()) ++n;
    }
    return n;
}

QString LayoutChromeWidget::bannerText() const { return banner_->text(); }
QString LayoutChromeWidget::legendText() const { return legend_->text(); }

void LayoutChromeWidget::apply() {
    const double dx = state_.cursorX - state_.originX;
    const double dy = state_.cursorY - state_.originY;
    const double dist = std::hypot(dx, dy);
    banner_->setText(QStringLiteral("X:%1 Y:%2  Sel:%3  dX:%4 dY:%5  Dist:%6  Cmd:%7  Step:%8%9")
                         .arg(state_.cursorX, 0, 'f', 3)
                         .arg(state_.cursorY, 0, 'f', 3)
                         .arg(state_.selectionCount)
                         .arg(dx, 0, 'f', 3)
                         .arg(dy, 0, 'f', 3)
                         .arg(dist, 0, 'f', 3)
                         .arg(state_.commandName)
                         .arg(state_.step)
                         .arg(state_.readOnly ? QStringLiteral("  [READ-ONLY]") : QString()));
    prompt_->setText(QStringLiteral("Prompt: %1").arg(state_.prompt));
    legend_->setText(QStringLiteral("L: %1   M: %2   R: %3").arg(state_.leftAction, state_.midAction, state_.rightAction));
    for (QAction* a : editActions_) a->setVisible(!state_.readOnly);
}

QJsonObject LayoutChromeWidget::stateJson() const {
    const double dx = state_.cursorX - state_.originX;
    const double dy = state_.cursorY - state_.originY;
    return QJsonObject{
        {"banner", banner_->text()},
        {"prompt", state_.prompt},
        {"legend", legend_->text()},
        {"dx", dx},
        {"dy", dy},
        {"dist", std::hypot(dx, dy)},
        {"readOnly", state_.readOnly},
        {"visibleEditButtons", visibleEditButtonCount()},
    };
}

}  // namespace app
