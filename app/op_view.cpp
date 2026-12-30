#include "app/op_view.h"

#include "sim/calc.h"

#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <memory>
#include <set>
#include <vector>

namespace app {

namespace {
struct Col { const char* key; const char* title; bool mos; bool bjt; };
const std::vector<Col> kCols = {
    {"name", "Name", false, false},    {"cell", "Cell", false, false},
    {"region", "Region", true, false}, {"id", "Id (A)", true, false},
    {"vgs", "Vgs (V)", true, false},   {"vds", "Vds (V)", true, false},
    {"vbs", "Vbs (V)", true, false},   {"vth", "Vth (V)", true, false},
    {"vov", "Vov (V)", true, false},   {"vdsat", "Vdsat (V)", true, false},
    {"gm", "gm (S)", false, false},    {"gds", "gds (S)", true, false},
    {"gmb", "gmb (S)", true, false},   {"gm_id", "gm/Id (1/V)", true, false},
    {"cgg", "Cgg (F)", true, false},   {"cgs", "Cgs (F)", true, false},
    {"cgd", "Cgd (F)", true, false},   {"cgb", "Cgb (F)", true, false},
    {"cdd", "Cdd (F)", true, false},   {"css", "Css (F)", true, false},
    {"cdb", "Cdb (F)", true, false},   {"csb", "Csb (F)", true, false},
    {"ic", "Ic (A)", false, true},     {"ib", "Ib (A)", false, true},
    {"vbe", "Vbe (V)", false, true},   {"vce", "Vce (V)", false, true},
    {"beta", "beta", false, true},     {"go", "go (S)", false, true},
    {"gpi", "gpi (S)", false, true},
};
QString si(const QJsonValue& v) { return QString::fromStdString(sim::si(v.toDouble(), 4)); }
QPointF point(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    return a.size() == 2 ? QPointF(a[0].toDouble(), a[1].toDouble()) : QPointF(v.toObject().value("x").toDouble(), v.toObject().value("y").toDouble());
}
QJsonObject asked(const QJsonObject& where, const QString& time, const QString& run, const QString& instance = {}) {
    QJsonObject a = where;
    if (!time.isEmpty()) a["time"] = time;
    if (!run.isEmpty()) a["run"] = run;
    if (!instance.isEmpty()) a["instance"] = instance;
    return a;
}
QString placeLabel(const QJsonObject& p) {
    const QString inst = p.value("instance").toString(), run = p.value("run").toString().section('/', -1);
    return inst.isEmpty() ? QString("%1/%2 (%3)").arg(p.value("cell").toString(), p.value("view").toString(), run)
                          : QString("%1/%2 at %3 (%4)").arg(p.value("library").toString(), p.value("cell").toString(), inst, run);
}
QString fromText(const QJsonObject& op) {
    const QString inst = op.value("instance").toString();
    return op.value("run").toString().section('/', -3) + (inst.isEmpty() ? QString() : " at " + inst);
}
QString missingText(const QJsonObject& op) {
    QStringList missing;
    for (const auto& m : op.value("not_available").toArray()) missing << m.toString();
    return missing.isEmpty() ? QString() : ". Not available: " + missing.join(", ");
}
QJsonArray placesOf(Session& session, const QJsonObject& where, const QString& time) {
    QJsonObject q = where;
    if (!time.isEmpty()) q["transient"] = true;
    const cmd::Result p = session.call("op_places", q);
    return p.ok ? p.value.toArray() : QJsonArray();
}
}  // namespace

std::vector<Text> operatingPointNotes(Session& session, const QJsonObject& where, const QString& time, const QString& run, QString& said, const std::function<QPointF(const QString&)>& under) {
    std::vector<Text> out;
    cmd::Result r = session.call("op_points", asked(where, time, run));
    if (!r.ok && run.isEmpty()) {
        const QJsonArray places = placesOf(session, where, time);
        if (!places.isEmpty()) {
            const QJsonObject p = places[0].toObject();
            const QJsonObject pw{{"library", p.value("library")}, {"cell", p.value("cell")}, {"view", p.value("view")}};
            const cmd::Result sub = session.call("op_points", asked(pw, time, p.value("run").toString(), p.value("instance").toString()));
            if (sub.ok) r = sub;
        }
    }
    if (!r.ok) {
        said = "✗ " + r.error;
        return out;
    }
    const QJsonObject op = r.value.toObject(), nodes = op.value("nodes").toObject(), currents = op.value("currents").toObject();
    const QJsonObject view = session.call("view_get", where).value.toObject(), k = session.call("schematic_check", where).value.toObject();
    const QJsonObject kLabels = k.value("labels").toObject(), kWires = k.value("wires").toObject();
    const QJsonArray devices = op.value("devices").toArray();
    // each net once: at its first name, else on its first wire
    std::set<QString> done;
    const auto net = [&](const QString& name, QPointF at) {
        const QString n = name == "gnd!" ? "0" : name.toLower();
        if (n == "0" || !nodes.contains(n) || !done.insert(n).second) return;
        out.push_back({at + QPointF(10, -10), si(nodes.value(n)) + "V", "upperLeft", Role::Marker});
    };
    for (const auto& l : view.value("labels").toArray()) {
        const QJsonObject lo = l.toObject();
        net(kLabels.value(QString::number((qint64)lo.value("id").toDouble())).toString(), point(lo.value("at")));
    }
    for (const auto& w : view.value("wires").toArray()) {
        const QJsonObject wo = w.toObject();
        net(kWires.value(QString::number((qint64)wo.value("id").toDouble())).toString(), point(wo.value("points").toArray().at(0)));
    }
    for (const auto& iv : view.value("instances").toArray()) {
        const QString name = iv.toObject().value("name").toString();
        QStringList lines;
        for (const auto& dv : devices) {
            const QJsonObject d = dv.toObject();
            if (d.value("name").toString() != name) continue;
            if (d.contains("error")) {
                lines << "op: unavailable";
            } else if (d.value("kind").toString() == "bjt") {
                lines << "ic " + si(d.value("ic")) + "A";
                QString second = "ib " + si(d.value("ib")) + "A";
                if (d.contains("beta")) second += "  beta " + si(d.value("beta"));
                lines << second << "gm " + si(d.value("gm")) + "S";
            } else {
                const QString region = d.value("region").toString();
                lines << (region.isEmpty() ? QString() : region + "  ") + "id " + si(d.value("id")) + "A";
                QStringList bias;
                if (d.contains("vth")) bias << "vth " + si(d.value("vth")) + "V";
                if (d.contains("vov")) bias << "vov " + si(d.value("vov")) + "V";
                if (d.contains("vdsat")) bias << "vdsat " + si(d.value("vdsat")) + "V";
                if (!bias.isEmpty()) lines << bias.join("  ");
                QString small = "gm " + si(d.value("gm")) + "S  gds " + si(d.value("gds")) + "S";
                if (d.contains("gm_id")) small += "  gm/id " + si(d.value("gm_id"));
                lines << small;
            }
        }
        // a source's current (its element is its name, or its prefix before it)
        for (const QString& element : {name.toLower(), "v" + name.toLower()})
            if (lines.isEmpty() && currents.contains(element)) lines << "i " + si(currents.value(element)) + "A";
        for (int n = 0; n < lines.size(); ++n) out.push_back({under(name) - QPointF(0, 45 * n), lines[n], "upperLeft", Role::Marker});
    }
    said = out.empty() ? "Operating point: nothing of this view is in the run"
                       : QString("Operating point%1 from %2%3%4")
                             .arg(time.isEmpty() ? QString() : " at " + time + " s", fromText(op),
                                  op.value("stale").toBool() ? " — the schematic has changed since this run, simulate again" : "",
                                  missingText(op));
    return out;
}

void openOperatingPointTable(Session& session, const QJsonObject& where, const QString& time, const QString& run, QWidget* parent) {
    auto* d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle("Operating points of " + where.value("cell").toString());
    auto* layout = new QVBoxLayout(d);
    auto* placeRow = new QHBoxLayout;
    auto* placeLabel_ = new QLabel("Place:", d);
    auto* placeBox = new QComboBox(d);
    placeBox->setAccessibleName("operating point place");
    placeBox->setProperty("api", "op_places");
    placeRow->addWidget(placeLabel_);
    placeRow->addWidget(placeBox, 1);
    layout->addLayout(placeRow);
    QStringList header;
    for (const auto& c : kCols) header << c.title;
    auto* t = new QTableWidget(0, (int)kCols.size(), d);
    t->setAccessibleName("Operating points");
    t->setHorizontalHeaderLabels(header);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->verticalHeader()->hide();
    layout->addWidget(t);
    auto* said = new QLabel(d);
    said->setAccessibleName("operating point table status");
    said->setWordWrap(true);
    layout->addWidget(said);

    auto currentArgs = std::make_shared<QJsonObject>(asked(where, time, run));
    const auto render = [t, said](const cmd::Result& r) {
        const QJsonObject op = r.value.toObject();
        const QJsonArray devices = op.value("devices").toArray();
        bool hasMos = false, hasBjt = false;
        for (const auto& dv : devices) {
            const QString kind = dv.toObject().value("kind").toString();
            if (kind == "bjt") hasBjt = true;
            else if (kind == "mos" || dv.toObject().contains("id")) hasMos = true;
        }
        t->setRowCount((int)devices.size());
        for (int row = 0; row < devices.size(); ++row) {
            const QJsonObject x = devices[row].toObject();
            const QString err = x.value("error").toString();
            for (int c = 0; c < (int)kCols.size(); ++c) {
                const QJsonValue v = x.value(kCols[(size_t)c].key);
                const QString text = v.isDouble() ? si(v) : v.isString() ? v.toString() : (!err.isEmpty() && c == 2 ? QString("unavailable") : QString());
                auto* item = new QTableWidgetItem(text);
                if (!err.isEmpty()) item->setToolTip(err);
                t->setItem(row, c, item);
            }
        }
        const bool showMos = hasMos || !hasBjt;
        for (int c = 0; c < (int)kCols.size(); ++c) t->setColumnHidden(c, (kCols[(size_t)c].mos && !showMos) || (kCols[(size_t)c].bjt && !hasBjt));
        t->resizeColumnsToContents();
        if (!r.ok) said->setText("✗ " + r.error);
        else if (devices.isEmpty()) said->setText("This design has no transistors.");
        else said->setText(QString("%1 device%2 from %3%4%5")
                               .arg(devices.size())
                               .arg(devices.size() == 1 ? "" : "s", fromText(op),
                                    op.value("stale").toBool() ? " — the schematic has changed since this run, simulate again" : "",
                                    missingText(op)));
    };

    QJsonArray choices;
    const cmd::Result ownRes = session.call("op_points", *currentArgs);
    if (run.isEmpty()) {
        const QJsonArray found = placesOf(session, where, time);
        if (ownRes.ok) {
            const QJsonObject own{{"library", where.value("library")}, {"cell", where.value("cell")}, {"view", where.value("view")},
                                  {"run", ownRes.value.toObject().value("run")}, {"instance", ""}};
            choices.append(own);
            for (const auto& fv : found) {
                const QJsonObject p = fv.toObject();
                if (p.value("library") != own.value("library") || p.value("cell") != own.value("cell") || p.value("view") != own.value("view") ||
                    p.value("run") != own.value("run") || p.value("instance") != own.value("instance"))
                    choices.append(p);
            }
        } else {
            choices = found;
        }
    }
    const bool showPlaces = choices.size() > 1 || (!choices.isEmpty() && !choices[0].toObject().value("instance").toString().isEmpty());
    placeLabel_->setVisible(showPlaces);
    placeBox->setVisible(showPlaces);
    for (const auto& cv : choices) {
        const QJsonObject p = cv.toObject();
        placeBox->addItem(placeLabel(p), p);
    }
    if (ownRes.ok) {
        render(ownRes);
    } else if (!choices.isEmpty()) {
        const QJsonObject p = choices[0].toObject();
        const QJsonObject pw{{"library", p.value("library")}, {"cell", p.value("cell")}, {"view", p.value("view")}};
        *currentArgs = asked(pw, time, p.value("run").toString(), p.value("instance").toString());
        render(session.call("op_points", *currentArgs));
    } else {
        render(ownRes);
    }
    QObject::connect(placeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), d, [&session, placeBox, time, currentArgs, render](int index) {
        if (index < 0) return;
        const QJsonObject p = placeBox->itemData(index).toJsonObject();
        const QJsonObject pw{{"library", p.value("library")}, {"cell", p.value("cell")}, {"view", p.value("view")}};
        *currentArgs = asked(pw, time, p.value("run").toString(), p.value("instance").toString());
        render(session.call("op_points", *currentArgs));
    });

    auto* row = new QHBoxLayout;
    auto* file = new QLineEdit("op_" + where.value("cell").toString() + ".csv", d);
    file->setAccessibleName("csv file");
    auto* save = new QPushButton("Save CSV", d);
    save->setProperty("api", "op_table");
    row->addWidget(file, 1);
    row->addWidget(save);
    layout->addLayout(row);
    QObject::connect(save, &QPushButton::clicked, d, [&session, currentArgs, file, said] {
        QJsonObject a = *currentArgs;
        a["file"] = file->text().trimmed();
        const cmd::Result w = session.call("op_table", a);
        said->setText(w.ok ? "Saved " + file->text().trimmed() + " in the workspace's folder" : "✗ " + w.error);
    });
    d->resize(1080, 380);
    d->show();
}

}  // namespace app
