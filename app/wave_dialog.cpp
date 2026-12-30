#include "app/wave_dialog.h"

#include "app/plot.h"
#include "app/theme.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <memory>
#include <vector>

namespace app {

QString openWaveDialog(Session& session, const QString& lib, const QString& cell, const QString& view, const QString& instance, QWidget* parent) {
    const QJsonObject where{{"library", lib}, {"cell", cell}, {"view", view}};
    const cmd::Result got = session.call("view_get", where);
    if (!got.ok) return got.error;
    QJsonObject held;
    for (const auto& i : got.value.toObject()["instances"].toArray())
        if (i.toObject()["name"] == instance) held = i.toObject();
    if (held.isEmpty()) return "there is no instance " + instance;
    const QString master = held["master"].toString(), mlib = master.section('/', 0, 0), mcell = master.section('/', 1, 1);
    const cmd::Result table = session.call("part_parameters", {{"cell", mcell}});
    const QJsonObject part = table.value.toArray().at(0).toObject();
    if (mlib != "analogLib" || !table.ok || !part["wave"].toBool()) return instance + " is not one of analogLib's time sources (vsin, vpulse, vpwl, ...)";

    auto* d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle("Wave of " + instance + " (" + part["title"].toString() + ")");
    auto* layout = new QVBoxLayout(d);
    auto* row = new QHBoxLayout;
    auto* form = new QFormLayout;
    row->addLayout(form);
    auto* plot = new Plot(d);
    plot->setAccessibleName("Source wave");
    plot->setMinimumSize(420, 280);
    row->addWidget(plot, 1);
    layout->addLayout(row);

    const QJsonObject own = held["params"].toObject();
    auto fields = std::make_shared<std::vector<std::pair<QJsonObject, QWidget*>>>();
    for (const auto& pv : part["parameters"].toArray()) {
        const QJsonObject p = pv.toObject();
        const QString name = p["name"].toString(), unit = p["unit"].toString(), standard = p["standard"].toString();
        const QString value = own.contains(name) ? own[name].toString() : standard;
        QWidget* w;
        if (p.contains("choices")) {
            auto* box = new QComboBox(d);
            for (const auto& c : p["choices"].toArray()) box->addItem(c.toString());
            box->setCurrentText(value);
            w = box;
        } else {
            auto* line = new QLineEdit(value, d);
            line->setPlaceholderText(standard);
            w = line;
        }
        w->setAccessibleName("wave " + name);
        w->setToolTip(p["about"].toString());
        w->setMinimumWidth(200);
        form->addRow(p["title"].toString() + (unit.isEmpty() ? QString() : " (" + unit + ")"), w);
        fields->push_back({p, w});
    }
    auto* stop = new QLineEdit(d);
    stop->setAccessibleName("wave stop");
    stop->setPlaceholderText("a span that shows it");
    form->addRow("Draw up to (s)", stop);
    auto* problem = new QLabel(d);
    problem->setAccessibleName("wave problem");
    problem->setWordWrap(true);
    layout->addWidget(problem);

    const auto values = [fields] {
        QJsonObject v;
        for (const auto& [p, w] : *fields) {
            const auto* box = qobject_cast<QComboBox*>(w);
            const QString text = box ? box->currentText() : static_cast<QLineEdit*>(w)->text().simplified();
            if (!text.isEmpty()) v[p["name"].toString()] = text;
        }
        return v;
    };
    const auto draw = [&session, plot, problem, stop, values, mcell] {
        QJsonObject a{{"cell", mcell}, {"params", values()}};
        if (!stop->text().trimmed().isEmpty()) a["stop"] = stop->text().trimmed();
        const cmd::Result r = session.call("part_wave", a);
        problem->setText(r.ok ? QString() : "✗ " + r.error);
        if (!r.ok) return;
        PlotTrace t{mcell, Theme::current().via, {}, {}};
        for (const auto& x : r.value.toObject()["t"].toArray()) t.x.push_back(x.toDouble());
        for (const auto& y : r.value.toObject()["v"].toArray()) t.y.push_back(y.toDouble());
        plot->setTraces({t}, false, "time (s)");
    };
    for (const auto& [p, w] : *fields) {
        if (auto* box = qobject_cast<QComboBox*>(w)) QObject::connect(box, &QComboBox::currentTextChanged, d, draw);
        else QObject::connect(static_cast<QLineEdit*>(w), &QLineEdit::textChanged, d, draw);
    }
    QObject::connect(stop, &QLineEdit::textChanged, d, draw);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, d);
    buttons->button(QDialogButtonBox::Ok)->setProperty("api", "instance_set_params");
    buttons->button(QDialogButtonBox::Cancel)->setProperty("api", "instance_set_params");
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, d, [&session, d, problem, values, fields, where, instance, mcell] {
        const QJsonObject now = values();
        if (const cmd::Result r = session.call("part_wave", {{"cell", mcell}, {"params", now}}); !r.ok) return problem->setText("✗ " + r.error);
        QJsonObject params;  // a standard value is left to the cell ("" removes the instance's)
        for (const auto& [p, w] : *fields) {
            const QString name = p["name"].toString(), v = now[name].toString();
            params[name] = v == p["standard"].toString() ? QString() : v;
        }
        QJsonObject a = where;
        a["instance"] = instance, a["params"] = params;
        const cmd::Result r = session.call("instance_set_params", a);
        if (!r.ok) return problem->setText("✗ " + r.error);
        d->accept();
    });
    draw();
    d->open();
    return {};
}

}  // namespace app
