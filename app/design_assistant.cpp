#include "app/design_assistant.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace app {

DesignAssistantWidget::DesignAssistantWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Design assistant"));
    auto* root = new QVBoxLayout(this);
    progress_ = new QLabel(QStringLiteral("0 / 0 steps completed"), this);
    root->addWidget(progress_);

    list_ = new QListWidget(this);
    root->addWidget(list_, 1);

    auto* openBtn = new QPushButton(QStringLiteral("Open Step"), this);
    openBtn->setProperty("api", "ui_design_assistant");
    root->addWidget(openBtn);

    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const QString id = item->data(Qt::UserRole).toString();
        for (AssistantStep& s : steps_) {
            if (s.id == id) s.done = (item->checkState() == Qt::Checked);
        }
        int done = completedCount();
        progress_->setText(QStringLiteral("%1 / %2 steps completed").arg(done).arg(steps_.size()));
    });
    connect(openBtn, &QPushButton::clicked, this, [this] {
        if (auto* item = list_->currentItem()) launchStep(item->data(Qt::UserRole).toString());
    });
}

void DesignAssistantWidget::setSteps(const QList<AssistantStep>& steps) {
    steps_ = steps;
    refill();
}

bool DesignAssistantWidget::saveChecklistJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(stateJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool DesignAssistantWidget::loadChecklistJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    QList<AssistantStep> out;
    for (const auto& v : doc.object().value(QStringLiteral("steps")).toArray()) {
        const auto o = v.toObject();
        out.append({o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("title")).toString(),
                    o.value(QStringLiteral("command")).toString(), o.value(QStringLiteral("description")).toString(),
                    o.value(QStringLiteral("done")).toBool(false)});
    }
    if (out.isEmpty()) return false;
    setSteps(out);
    return true;
}

bool DesignAssistantWidget::markDone(const QString& id, bool done) {
    for (int i = 0; i < steps_.size(); ++i) {
        if (steps_[i].id != id) continue;
        steps_[i].done = done;
        list_->blockSignals(true);
        if (auto* item = list_->item(i)) item->setCheckState(done ? Qt::Checked : Qt::Unchecked);
        list_->blockSignals(false);
        progress_->setText(QStringLiteral("%1 / %2 steps completed").arg(completedCount()).arg(steps_.size()));
        return true;
    }
    return false;
}

int DesignAssistantWidget::completedCount() const {
    int n = 0;
    for (const AssistantStep& s : steps_) if (s.done) ++n;
    return n;
}

void DesignAssistantWidget::launchStep(const QString& id) {
    for (const AssistantStep& s : steps_) {
        if (s.id == id) {
            emit stepLaunched(s.id, s.command);
            return;
        }
    }
}

void DesignAssistantWidget::refill() {
    list_->blockSignals(true);
    list_->clear();
    for (const AssistantStep& s : steps_) {
        auto* item = new QListWidgetItem(QStringLiteral("%1: %2").arg(s.title, s.description), list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(s.done ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, s.id);
    }
    list_->blockSignals(false);
    const auto next = std::find_if(steps_.begin(), steps_.end(), [](const AssistantStep& s) { return !s.done; });
    if (next != steps_.end()) list_->setCurrentRow(int(next - steps_.begin()));
    progress_->setText(QStringLiteral("%1 / %2 steps completed").arg(completedCount()).arg(steps_.size()));
}

QJsonObject DesignAssistantWidget::stateJson() const {
    QJsonArray arr;
    for (const AssistantStep& s : steps_) {
        arr.append(QJsonObject{{"id", s.id}, {"title", s.title}, {"command", s.command}, {"done", s.done}});
    }
    return QJsonObject{{"completed", completedCount()}, {"total", steps_.size()}, {"steps", arr}};
}

}  // namespace app
