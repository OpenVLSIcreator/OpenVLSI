#include "app/fault_overlay.h"

#include <QCheckBox>
#include <QFile>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace app {

QList<SchematicFault> filterSchematicFaults(const QList<SchematicFault>& faults,
                                              const QString& namedFilter,
                                              const QString& blockFilter,
                                              bool hideBuffers,
                                              const QStringList& expandNets) {
    const QString nf = namedFilter.trimmed();
    const QString bf = blockFilter.trimmed();
    QList<SchematicFault> out;
    for (const SchematicFault& f : faults) {
        if (hideBuffers && f.kind.compare(QStringLiteral("buffer"), Qt::CaseInsensitive) == 0) continue;
        if (!nf.isEmpty() && !f.name.contains(nf, Qt::CaseInsensitive)) continue;
        if (!bf.isEmpty() && !f.block.contains(bf, Qt::CaseInsensitive)) continue;
        if (!expandNets.isEmpty() && !expandNets.contains(f.net)) continue;
        out.append(f);
    }
    return out;
}

FaultOverlayPanel::FaultOverlayPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Schematic fault overlay"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    nameEdit_ = new QLineEdit(this);
    nameEdit_->setPlaceholderText(QStringLiteral("Show named..."));
    blockEdit_ = new QLineEdit(this);
    blockEdit_->setPlaceholderText(QStringLiteral("Show block..."));
    form->addRow(QStringLiteral("Show Named"), nameEdit_);
    form->addRow(QStringLiteral("Show Block"), blockEdit_);
    root->addLayout(form);

    hideBufBox_ = new QCheckBox(QStringLiteral("Hide buffers"), this);
    hideBufBox_->setProperty("api", "ui_fault_overlay");
    root->addWidget(hideBufBox_);

    list_ = new QListWidget(this);
    root->addWidget(list_, 1);

    connect(nameEdit_, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(blockEdit_, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(hideBufBox_, &QCheckBox::toggled, this, [this] { refill(); });
}

void FaultOverlayPanel::setFaults(const QList<SchematicFault>& faults) {
    faults_ = faults;
    refill();
}

bool FaultOverlayPanel::loadFaultsFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<SchematicFault> out;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
        for (const auto& v : doc.array()) {
            const auto o = v.toObject();
            out.append({o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("block")).toString(),
                        o.value(QStringLiteral("net")).toString(), o.value(QStringLiteral("kind")).toString(),
                        o.value(QStringLiteral("message")).toString()});
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("name,"))) continue;
            const QStringList c = t.split(QLatin1Char(','));
            if (c.size() < 5) continue;
            out.append({c[0].trimmed(), c[1].trimmed(), c[2].trimmed(), c[3].trimmed(), c[4].trimmed()});
        }
    }
    if (out.isEmpty()) return false;
    setFaults(out);
    return true;
}

bool FaultOverlayPanel::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("name,block,net,kind,message\n");
    for (const auto& fl : faults_)
        f.write(QStringLiteral("%1,%2,%3,%4,%5\n").arg(fl.name, fl.block, fl.net, fl.kind, fl.message).toUtf8());
    return true;
}

void FaultOverlayPanel::setNamedFilter(const QString& name) {
    nameEdit_->setText(name);
}

void FaultOverlayPanel::setBlockFilter(const QString& block) {
    blockEdit_->setText(block);
}

void FaultOverlayPanel::setHideBuffers(bool hide) {
    hideBufBox_->setChecked(hide);
}

void FaultOverlayPanel::expandFromNets(const QStringList& nets) {
    expandedNets_ = nets;
    refill();
}

QList<SchematicFault> FaultOverlayPanel::visibleFaults() const {
    return filterSchematicFaults(faults_, nameEdit_->text(), blockEdit_->text(), hideBufBox_->isChecked(), expandedNets_);
}

void FaultOverlayPanel::refill() {
    list_->clear();
    for (const SchematicFault& f : visibleFaults()) {
        list_->addItem(QStringLiteral("[%1] %2 (%3, net=%4): %5").arg(f.kind, f.name, f.block, f.net, f.message));
    }
}

QJsonObject FaultOverlayPanel::stateJson() const {
    QJsonArray vis;
    for (const SchematicFault& f : visibleFaults()) {
        vis.append(QJsonObject{{"name", f.name}, {"block", f.block}, {"net", f.net}, {"kind", f.kind}});
    }
    return QJsonObject{
        {"total", faults_.size()},
        {"visibleCount", vis.size()},
        {"hideBuffers", hideBufBox_->isChecked()},
        {"expandedNets", QJsonArray::fromStringList(expandedNets_)},
        {"visible", vis},
    };
}

}  // namespace app
