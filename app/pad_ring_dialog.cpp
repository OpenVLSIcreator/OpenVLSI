#include "app/pad_ring_dialog.h"

#include <QAbstractItemModel>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace app {

static const char* const kSides[] = {"south", "east", "north", "west"};

static QLabel* saying(const QString& text, const char* role, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setProperty("role", role);
    return l;
}

PadsForPins::PadsForPins(const QJsonObject& plan, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Pads for Every Pin");
    auto* column = new QVBoxLayout(this);
    column->addWidget(saying("Each pin of this schematic gets a pad: the way in or out of the chip. A digital signal goes through a buffer, an analog one through a protection resistor, and the chip and its pads each have a supply and a ground.", "muted", this));
    table_ = new QTableWidget(0, 2, this);
    table_->setAccessibleName("Pads");
    table_->setHorizontalHeaderLabels({"Pin", "Pad"});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    column->addWidget(table_, 1);
    const QJsonArray kinds = plan["kinds"].toArray();
    QStringList seen;
    for (const auto& v : plan["pads"].toArray()) {
        const QJsonObject p = v.toObject();
        const QString of = p["of"].toString(), cell = p["cell"].toString();
        if (seen.contains(of)) continue;  // a bus: its bits share a kind
        seen << of;
        const int row = table_->rowCount();
        table_->insertRow(row);
        auto* name = new QTableWidgetItem(of);
        name->setFlags(Qt::ItemIsEnabled);
        table_->setItem(row, 0, name);
        auto* box = new QComboBox(table_);
        box->setAccessibleName("Pad for " + of);
        for (const auto& k : kinds) box->addItem(k.toObject()["title"].toString(), k.toObject()["cell"].toString());
        box->setCurrentIndex(box->findData(cell));
        table_->setCellWidget(row, 1, box);
        planned_.push_back({of, cell});
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText("Add Pads");
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);
    resize(520, 460);
}

QJsonObject PadsForPins::kinds() const {
    QJsonObject out;
    for (size_t k = 0; k < planned_.size(); ++k) {
        const QString cell = static_cast<QComboBox*>(table_->cellWidget((int)k, 1))->currentData().toString();
        if (cell != planned_[k].second) out[planned_[k].first] = cell;
    }
    return out;
}

PadRingDialog::PadRingDialog(const QJsonObject& plan, QWidget* parent) : QDialog(parent), padUm_(plan["pad_um"].toDouble(1)), edgeUm_(plan["edge_um"].toDouble()) {
    setWindowTitle("Pad Ring");
    auto* column = new QVBoxLayout(this);
    column->addWidget(saying("Drag each pad to the side it goes on, and into its place there. The gaps are filled so that the ring's supplies run all round, and a bond pad goes outside each.", "muted", this));
    std::map<QString, QString> titles;
    for (const auto& k : plan["kinds"].toArray()) titles[k.toObject()["cell"].toString()] = k.toObject()["title"].toString();
    auto* grid = new QGridLayout;
    static const char* const kTitles[] = {"Bottom, left to right", "Right, bottom to top", "Top, left to right", "Left, bottom to top"};
    static const int kPlace[][2] = {{2, 1}, {1, 2}, {0, 1}, {1, 0}};
    for (int s = 0; s < 4; ++s) {
        auto* box = new QWidget(this);
        auto* in = new QVBoxLayout(box);
        in->setContentsMargins(0, 0, 0, 0);
        in->addWidget(saying(kTitles[s], "heading", box));
        side_[s] = new QListWidget(box);
        side_[s]->setAccessibleName(QString("Pads ") + kSides[s]);
        side_[s]->setDragDropMode(QAbstractItemView::DragDrop);
        side_[s]->setDefaultDropAction(Qt::MoveAction);
        side_[s]->setMinimumSize(170, 110);
        in->addWidget(side_[s]);
        grid->addWidget(box, kPlace[s][0], kPlace[s][1]);
        for (const auto& v : plan[kSides[s]].toArray()) {
            const QJsonObject p = v.toObject();
            const QString master = p["master"].toString();
            auto* item = new QListWidgetItem(p["name"].toString() + "   " + (titles.count(master) ? titles[master] : master), side_[s]);
            item->setData(Qt::UserRole, p["name"].toString());
            item->setData(Qt::UserRole + 1, master);
            item->setToolTip(master);
        }
        // a drop is a row put in and then one taken away: look once both are done
        for (const auto change : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved}) connect(side_[s]->model(), change, this, [this] { QTimer::singleShot(0, this, [this] { look(); }); });
    }
    auto* die = new QWidget(this);
    auto* middle = new QGridLayout(die);
    const auto size = [&](const char* name, int at, double um) {
        auto* box = new QDoubleSpinBox(die);
        box->setAccessibleName(name);
        box->setDecimals(0);
        box->setRange(1, 100000);
        box->setSingleStep(10);
        box->setSuffix(" µm");
        box->setValue(um);
        middle->addWidget(new QLabel(name, die), at, 0);
        middle->addWidget(box, at, 1);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { look(); });
        return box;
    };
    const QJsonArray at = plan["die"].toArray();
    width_ = size("Die width", 0, at.size() == 2 ? at[0].toDouble() : 1000);
    height_ = size("Die height", 1, at.size() == 2 ? at[1].toDouble() : 1000);
    room_ = saying("", "muted", die);
    room_->setAccessibleName("Room");
    middle->addWidget(room_, 2, 0, 1, 2);
    middle->setRowStretch(3, 1);
    grid->addWidget(die, 1, 1);
    column->addLayout(grid, 1);
    problem_ = saying("", "error", this);
    problem_->setAccessibleName("What is wrong");
    problem_->hide();
    column->addWidget(problem_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText("Place Pads");
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        const QString wrong = run_ ? run_(ring()) : QString();
        if (wrong.isEmpty()) return accept();
        problem_->setText(wrong);
        problem_->show();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);
    resize(760, 620);
    look();
}

QJsonObject PadRingDialog::ring() const {
    QJsonObject out{{"die", QJsonArray{width_->value(), height_->value()}}};
    for (int s = 0; s < 4; ++s) {
        QJsonArray pads;
        for (int k = 0; k < side_[s]->count(); ++k) pads.append(QJsonObject{{"name", side_[s]->item(k)->data(Qt::UserRole).toString()}, {"master", side_[s]->item(k)->data(Qt::UserRole + 1).toString()}});
        out[kSides[s]] = pads;
    }
    return out;
}

void PadRingDialog::look() {
    const double w = width_->value() - 2 * edgeUm_, h = height_->value() - 2 * edgeUm_;
    QStringList over;
    static const char* const kWhich[] = {"bottom", "right", "top", "left"};
    for (int s = 0; s < 4; ++s)
        if (side_[s]->count() * padUm_ > (s % 2 ? h : w)) over << kWhich[s];
    room_->setText((w > 0 && h > 0 ? QString("Inside the ring: %1 by %2 µm for the chip itself.").arg(w).arg(h) : QString("The ring alone needs more than this.")) +
                   (over.isEmpty() ? QString() : " Too many pads for the " + over.join(" and the ") + ": a side needs " + QString::number(padUm_) + " µm for each."));
}

}  // namespace app
