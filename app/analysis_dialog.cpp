#include "app/analysis_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

AnalysisDialog::AnalysisDialog(Session& session, const QJsonObject& view, const QString& test, const QString& type, QWidget* parent)
    : QDialog(parent), session_(session), view_(view), test_(test) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(test.isEmpty() ? "New Test: Analyses" : "Analyses of " + test);
    QJsonObject held;
    for (const auto& t : session_.call("ade_setup_get", view_).value.toObject()["tests"].toArray())
        if (t.toObject()["name"] == test) held = t.toObject();

    auto* layout = new QVBoxLayout(this);
    auto* top = new QFormLayout;
    name_ = new QLineEdit(test, this);
    name_->setAccessibleName("test name");
    name_->setReadOnly(!test.isEmpty());
    design_ = new QComboBox(this);
    design_->setEditable(true);
    design_->setAccessibleName("test design");
    for (const auto& l : session_.call("workspace_libraries").value.toArray()) {
        const QJsonObject cells = session_.call("library_views", {{"library", l}}).value.toObject();
        for (auto c = cells.begin(); c != cells.end(); ++c)
            for (const auto& v : c.value().toArray())
                if (v.toObject()["type"] == "schematic" || v.toObject()["type"] == "config") design_->addItem(l.toString() + "/" + c.key() + "/" + v.toObject()["view"].toString());
    }
    const QString own = view_["library"].toString() + "/" + view_["cell"].toString() + "/schematic";
    design_->setCurrentText(held.isEmpty() ? (design_->findText(own) >= 0 ? own : design_->itemText(0)) : held["design"].toString());
    top->addRow("Test", name_);
    top->addRow("Design", design_);
    layout->addLayout(top);

    auto* row = new QHBoxLayout;
    list_ = new QTreeWidget(this);
    list_->setHeaderHidden(true);
    list_->setRootIsDecorated(false);
    list_->setAccessibleName("analyses");
    list_->setMinimumWidth(220);
    pages_ = new QStackedWidget(this);
    row->addWidget(list_);
    row->addWidget(pages_, 1);
    layout->addLayout(row, 1);

    for (const auto& av : session_.call("analysis_forms").value.toArray()) {
        const QJsonObject a = av.toObject();
        const QString kind = a["type"].toString();
        QJsonObject have;
        for (const auto& x : held["analyses"].toArray())
            if (x.toObject()["type"] == kind) { have = x.toObject(); break; }
        auto* item = new QTreeWidgetItem(list_, {a["title"].toString()});
        item->setData(0, Qt::UserRole, kind);
        item->setToolTip(0, a["about"].toString());
        item->setCheckState(0, have.isEmpty() ? Qt::Unchecked : Qt::Checked);

        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        auto* about = new QLabel(a["about"].toString(), page);
        about->setWordWrap(true);
        form->addRow(about);
        if (a.contains("note")) {
            auto* n = new QLabel(a["note"].toString(), page);
            n->setWordWrap(true);
            n->setProperty("role", "muted");
            form->addRow(n);
        }
        for (const auto& fv : a["fields"].toArray()) {
            const QJsonObject f = fv.toObject();
            const QString name = f["name"].toString(), fk = f["kind"].toString(), unit = f["unit"].toString();
            const QString value = !have.isEmpty() ? have[name].toString() : f["standard"].toString();
            QWidget* w;
            if (fk == "flag") {
                auto* box = new QCheckBox(f["help"].toString(), page);
                box->setChecked(value == "1");
                connect(box, &QCheckBox::toggled, this, [this, item] { item->setCheckState(0, Qt::Checked); update(); });
                w = box;
            } else if (fk == "choice" || fk == "node" || fk == "source" || fk == "vsource" || fk == "voltage" || fk == "output") {
                auto* box = new QComboBox(page);
                for (const auto& c : f["choices"].toArray()) box->addItem(c.toString());
                box->setEditable(fk != "choice");
                box->setCurrentText(value);
                box->setProperty("kind", fk);
                connect(box, &QComboBox::currentTextChanged, this, [this] { update(); });
                connect(box, &QComboBox::textActivated, this, [item] { item->setCheckState(0, Qt::Checked); });
                if (box->lineEdit()) connect(box->lineEdit(), &QLineEdit::textEdited, this, [item] { item->setCheckState(0, Qt::Checked); });
                w = box;
            } else {
                auto* line = new QLineEdit(value, page);
                line->setPlaceholderText(f["required"].toBool() ? "needed" : "optional");
                connect(line, &QLineEdit::textChanged, this, [this] { update(); });
                connect(line, &QLineEdit::textEdited, this, [item] { item->setCheckState(0, Qt::Checked); });  // filling a form in asks for it
                w = line;
            }
            w->setAccessibleName(kind + " " + name);
            w->setToolTip(f["help"].toString());
            w->setMinimumWidth(260);
            form->addRow(f["title"].toString() + (unit.isEmpty() ? "" : " (" + unit + ")"), w);
            fields_[kind][name] = w;
        }
        pages_->addWidget(page);
    }
    card_ = new QLabel(this);
    card_->setAccessibleName("card");
    card_->setFont(QFont("Menlo"));
    card_->setWordWrap(true);
    card_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    note_ = new QLabel(this);
    note_->setAccessibleName("analysis problem");
    note_->setWordWrap(true);
    layout->addWidget(card_);
    layout->addWidget(note_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    for (QPushButton* b : {buttons->button(QDialogButtonBox::Ok), buttons->button(QDialogButtonBox::Cancel)}) b->setProperty("api", "ade_setup_set");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &AnalysisDialog::apply);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this] {
        pages_->setCurrentIndex(list_->indexOfTopLevelItem(list_->currentItem()));
        update();
    });
    connect(design_, &QComboBox::currentTextChanged, this, [this] { offer(); });
    offer();
    const QJsonArray as = held["analyses"].toArray();
    show_(!type.isEmpty() ? type : as.isEmpty() ? QString("op") : as[0].toObject()["type"].toString());
    resize(760, 520);
}

void AnalysisDialog::show_(const QString& type) {
    for (int k = 0; k < list_->topLevelItemCount(); ++k)
        if (list_->topLevelItem(k)->data(0, Qt::UserRole) == type) list_->setCurrentItem(list_->topLevelItem(k));
}

void AnalysisDialog::offer() {
    const QStringList d = design_->currentText().split('/');
    QJsonObject names;
    if (d.size() == 3) names = session_.call("analysis_names", {{"library", d[0]}, {"cell", d[1]}, {"view", d[2]}}).value.toObject();
    const auto list = [&](const char* key) {
        QStringList out;
        for (const auto& v : names[key].toArray()) out << v.toString();
        return out;
    };
    const QStringList nets = list("nets"), v = list("vsources"), i = list("isources"), r = list("resistors");
    for (auto& [type, fields] : fields_)
        for (auto& [name, w] : fields) {
            auto* box = qobject_cast<QComboBox*>(w);
            if (!box || !box->isEditable()) continue;
            const QString kind = box->property("kind").toString(), held = box->currentText();
            QStringList items;
            if (kind == "node") items = nets;
            else if (kind == "vsource") items = v;
            else if (kind == "source") items = type == "dc" ? v + i + r + QStringList{"temp"} : v + i;
            else {
                for (const QString& n : nets)
                    if (n != "0") items << "v(" + n + ")";
                if (kind == "output")
                    for (const QString& s : v) items << "i(" + s + ")";
            }
            box->blockSignals(true);
            box->clear();
            box->addItem("");
            box->addItems(items);
            box->setCurrentText(held);
            box->blockSignals(false);
        }
    update();
}

QJsonObject AnalysisDialog::values(const QString& type) const {
    QJsonObject a{{"type", type}};
    const auto it = fields_.find(type);
    if (it == fields_.end()) return a;
    for (const auto& [name, w] : it->second) {
        QString v;
        if (auto* box = qobject_cast<QCheckBox*>(w)) v = box->isChecked() ? "1" : "";
        else if (auto* combo = qobject_cast<QComboBox*>(w)) v = combo->currentText().trimmed();
        else v = static_cast<QLineEdit*>(w)->text().simplified();
        if (!v.isEmpty()) a[name] = v;
    }
    return a;
}

void AnalysisDialog::update() {
    if (!card_ || !list_->currentItem()) return;
    const cmd::Result r = session_.call("analysis_card", {{"analysis", values(list_->currentItem()->data(0, Qt::UserRole).toString())}});
    card_->setText(r.ok ? "Will run:  " + r.value.toString() : QString(r.error).remove("setup: analysis.").remove("setup: analysis: "));
}

void AnalysisDialog::apply() {
    const auto refuse = [this](const QString& why) { note_->setText("✗ " + why); };
    if (name_->text().trimmed().isEmpty()) return refuse("give the test a name");
    QJsonObject setup = session_.call("ade_setup_get", view_).value.toObject();
    QJsonArray tests = setup["tests"].toArray();
    qsizetype at = 0;
    while (at < tests.size() && tests[at].toObject()["name"] != name_->text().trimmed()) ++at;
    if (at < tests.size() && test_.isEmpty()) return refuse("there is a test of that name already");
    QJsonObject test = at < tests.size() ? tests[at].toObject() : QJsonObject{{"name", name_->text().trimmed()}, {"enabled", true}};
    test["design"] = design_->currentText().trimmed();

    // the analyses as they stood, each ticked one as its form holds it (a second of a kind, typed by hand, stays)
    QJsonArray out;
    QStringList done;
    for (int k = 0; k < list_->topLevelItemCount(); ++k)
        if (list_->topLevelItem(k)->checkState(0) != Qt::Checked) done << "-" + list_->topLevelItem(k)->data(0, Qt::UserRole).toString();
    for (const auto& x : test["analyses"].toArray()) {
        const QString type = x.toObject()["type"].toString();
        if (done.contains("-" + type)) continue;
        out.append(done.contains(type) ? x.toObject() : values(type));
        done << type;
    }
    for (int k = 0; k < list_->topLevelItemCount(); ++k) {
        const QString type = list_->topLevelItem(k)->data(0, Qt::UserRole).toString();
        if (list_->topLevelItem(k)->checkState(0) == Qt::Checked && !done.contains(type)) out.append(values(type));
    }
    if (out.isEmpty()) return refuse("tick at least one analysis");
    for (const auto& x : out) {
        const cmd::Result r = session_.call("analysis_card", {{"analysis", x}});
        if (!r.ok) {
            show_(x.toObject()["type"].toString());
            return refuse(QString(r.error).remove("setup: analysis.").remove("setup: analysis: "));
        }
    }
    test["analyses"] = out;
    if (at < tests.size()) tests[at] = test;
    else tests.append(test);
    setup["tests"] = tests;
    QJsonObject a = view_;
    a["setup"] = setup;
    const cmd::Result r = session_.call("ade_setup_set", a);
    if (!r.ok) return refuse(r.error);
    accept();
}

}  // namespace app
