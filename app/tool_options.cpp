#include "app/tool_options.h"

#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>

namespace app {

ToolOptions::ToolOptions(QWidget* over, std::map<QString, std::vector<ToolOption>> known) : QFrame(over), known_(std::move(known)), row_(new QHBoxLayout(this)) {
    setAutoFillBackground(true);
    setFrameShape(QFrame::StyledPanel);
    setAccessibleName("Tool options");
    row_->setContentsMargins(10, 6, 10, 6);
    row_->setSpacing(8);
    over->installEventFilter(this);
    hide();
}

const ToolOption* ToolOptions::find(const QString& tool, const QString& name) const {
    const auto it = known_.find(tool);
    if (it != known_.end())
        for (const ToolOption& o : it->second)
            if (o.name == name) return &o;
    return nullptr;
}

QString ToolOptions::value(const QString& tool, const QString& name) const {
    const ToolOption* o = find(tool, name);
    if (!o) return {};
    const auto it = told_.find(tool + "/" + name);
    return it == told_.end() ? o->standard : it->second;
}

QString ToolOptions::set(const QString& tool, const QString& name, const QString& given) {
    const ToolOption* o = find(tool, name);
    if (!o) return "the " + tool + " tool has no option " + name;
    const QString v = given.trimmed();
    bool number = true;
    if (o->kind == ToolOption::Microns && !v.isEmpty() && !(v.toDouble(&number) > 0 && number)) return o->title + " is a length in microns, not '" + given + "'";
    if (o->kind == ToolOption::Count && !(v.toInt(&number) >= 1 && number && v.toInt() <= 10000)) return o->title + " is a whole number from 1, not '" + given + "'";
    if (o->kind == ToolOption::Choice && !o->choices.contains(v)) return o->title + " is one of " + o->choices.join(", ") + ", not '" + given + "'";
    if (value(tool, name) == v) return {};
    told_[tool + "/" + name] = v;
    if (tool == tool_ && isVisible()) {
        const auto& of = known_.at(tool);
        for (size_t k = 0; k < of.size() && k < fields_.size(); ++k) {
            if (of[k].name != name || fields_[k]->hasFocus()) continue;
            const QSignalBlocker quiet(fields_[k]);
            if (auto* box = qobject_cast<QComboBox*>(fields_[k])) box->setCurrentText(v);
            else static_cast<QLineEdit*>(fields_[k])->setText(v);
        }
    }
    emit changed();
    return {};
}

QJsonArray ToolOptions::listed(const QString& tool) const {
    static const char* kinds[] = {"microns", "count", "choice", "text"};
    QJsonArray out;
    if (!has(tool)) return out;
    for (const ToolOption& o : known_.at(tool)) {
        QJsonObject one{{"name", o.name}, {"title", o.title}, {"kind", kinds[o.kind]}, {"value", value(tool, o.name)}, {"about", o.about}};
        if (!o.choices.isEmpty()) one["choices"] = QJsonArray::fromStringList(o.choices);
        out.append(one);
    }
    return out;
}

void ToolOptions::show(const QString& tool) {
    if (tool == tool_ && has(tool) && isVisible()) return;
    tool_ = tool;
    fields_.clear();
    while (QLayoutItem* i = row_->takeAt(0)) {
        if (i->widget()) i->widget()->hide(), i->widget()->deleteLater();
        delete i;
    }
    if (!has(tool)) return hide();
    for (const ToolOption& o : known_.at(tool)) {
        QWidget* field;
        const auto tell = [this, tool, name = o.name](const QString& v) {
            if (const QString why = set(tool, name, v); !why.isEmpty()) emit refused(why);
        };
        if (o.kind == ToolOption::Choice) {
            auto* box = new QComboBox(this);
            box->addItems(o.choices);
            box->setCurrentText(value(tool, o.name));
            connect(box, &QComboBox::currentTextChanged, this, tell);
            field = box;
        } else {
            auto* line = new QLineEdit(value(tool, o.name), this);
            line->setFixedWidth(o.kind == ToolOption::Text ? 140 : 64);
            if (o.standard.isEmpty() && o.kind == ToolOption::Microns) line->setPlaceholderText("auto");
            connect(line, &QLineEdit::textChanged, this, tell);
            field = line;
        }
        field->setAccessibleName(o.title);
        field->setAccessibleDescription(o.about);
        field->setToolTip(o.about);
        field->installEventFilter(this);
        auto* title = new QLabel(o.title, this);
        title->setBuddy(field);
        row_->addWidget(title);
        row_->addWidget(field);
        title->show();
        field->show();
        fields_.push_back(field);
    }
    QFrame::show();
    place();
    raise();
}

void ToolOptions::place() {
    adjustSize();
    move(10, std::max(0, parentWidget()->height() - height() - 10));
}

bool ToolOptions::take() {
    if (!isVisible() || fields_.empty()) return false;
    fields_[0]->setFocus(Qt::ShortcutFocusReason);
    if (auto* line = qobject_cast<QLineEdit*>(fields_[0])) line->selectAll();
    return true;
}

bool ToolOptions::eventFilter(QObject* o, QEvent* e) {
    if (o == parentWidget()) {
        if (e->type() == QEvent::Resize && isVisible()) place();
        return false;
    }
    // Return and Esc in a field give the keyboard back to the drawing, and are not the tool's own Finish and Cancel
    if (e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape) {
            e->accept();
            if (e->type() == QEvent::KeyPress) parentWidget()->setFocus();
            return e->type() == QEvent::KeyPress;
        }
    }
    return false;
}

}  // namespace app
