#include "app/eco_buffer.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace app {

EcoBufferRequest checkEcoPlacement(const QString& cellName, const QString& targetNet,
                                   QPointF atUm, const QList<QRectF>& keepouts) {
    EcoBufferRequest r{cellName.trimmed(), targetNet.trimmed(), atUm, true, QStringLiteral("Placement is legal.")};
    if (r.cellName.isEmpty()) {
        r.legal = false;
        r.reason = QStringLiteral("Select a buffer cell from the library.");
        return r;
    }
    for (const QRectF& ko : keepouts) {
        if (ko.contains(atUm)) {
            r.legal = false;
            r.reason = QStringLiteral("Placement falls inside a keep-out region.");
            return r;
        }
    }
    return r;
}

EcoBufferWidget::EcoBufferWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Manual ECO buffer insertion"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    cellCombo_ = new QComboBox(this);
    xSpin_ = new QDoubleSpinBox(this);
    xSpin_->setRange(-1e6, 1e6);
    ySpin_ = new QDoubleSpinBox(this);
    ySpin_->setRange(-1e6, 1e6);
    form->addRow(QStringLiteral("Buffer cell"), cellCombo_);
    net_ = new QLineEdit(this);
    net_->setPlaceholderText(QStringLiteral("its name in the routed netlist, as the timing paths give it"));
    form->addRow(QStringLiteral("After the driver of net"), net_);
    xSpin_->hide(), ySpin_->hide();  // (flow_eco finds the place)
    root->addLayout(form);

    auto* insertBtn = new QPushButton(QStringLiteral("Insert ECO Buffer…"), this);
    insertBtn->setProperty("api", "ui_eco_buffer");
    root->addWidget(insertBtn);
    status_ = new QLabel(QStringLiteral("Ready"), this);
    root->addWidget(status_);
    root->addStretch(1);

    connect(insertBtn, &QPushButton::clicked, this, [this] {
        if (net_->text().trimmed().isEmpty() || cellCombo_->currentText().isEmpty()) return status_->setText(QStringLiteral("Say which cell, and after which net's driver"));
        const auto req = validateSelection(net_->text().trimmed(), QPointF(xSpin_->value(), ySpin_->value()));
        if (req.legal) status_->setText(QString()), emit insertRequested(req);
    });
}

void EcoBufferWidget::setLibraryBuffers(const QStringList& cells) {
    cellCombo_->clear();
    cellCombo_->addItems(cells);
}

bool EcoBufferWidget::loadBuffersFromLiberty(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const QRegularExpression re(QStringLiteral("\\bcell\\s*\\(\\s*\"?([A-Za-z0-9_]*[Bb][Uu][Ff][A-Za-z0-9_]*)\"?\\s*\\)"));
    QStringList bufs;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QString c = it.next().captured(1);
        if (!bufs.contains(c)) bufs.append(c);
    }
    if (bufs.isEmpty()) return false;
    setLibraryBuffers(bufs);
    return true;
}

bool EcoBufferWidget::exportEcoTcl(const QString& path, const QString& instName) const {
    if (!last_.legal || last_.cellName.isEmpty() || last_.targetNet.isEmpty()) return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    const QString tcl = QStringLiteral(
        "# Neutral ECO buffer insertion\n"
        "insert_buffer -net {%1} -buffer_cell {%2} -inst {%3} -location {%4 %5}\n")
        .arg(last_.targetNet, last_.cellName, instName).arg(last_.atUm.x()).arg(last_.atUm.y());
    f.write(tcl.toUtf8());
    return true;
}

void EcoBufferWidget::setKeepouts(const QList<QRectF>& keepouts) { keepouts_ = keepouts; }

EcoBufferRequest EcoBufferWidget::validateSelection(const QString& targetNet, QPointF atUm) {
    last_ = checkEcoPlacement(cellCombo_->currentText(), targetNet, atUm, keepouts_);
    xSpin_->setValue(atUm.x());
    ySpin_->setValue(atUm.y());
    status_->setText(last_.reason);
    return last_;
}

QJsonObject EcoBufferWidget::stateJson() const {
    return QJsonObject{{"cell", last_.cellName}, {"x", last_.atUm.x()}, {"y", last_.atUm.y()}, {"legal", last_.legal}, {"reason", last_.reason}};
}

}  // namespace app
