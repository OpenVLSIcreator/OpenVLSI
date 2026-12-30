#include "app/rtl_xprobe.h"

#include <QDirIterator>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace app {

RtlCrossProbeHub::RtlCrossProbeHub(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("RTL cross-probe hub"));
    auto* root = new QVBoxLayout(this);
    auto* row = new QHBoxLayout();
    input_ = new QLineEdit(this);
    input_->setPlaceholderText(QStringLiteral("Symbol / instance / net..."));
    auto* go = new QPushButton(QStringLiteral("Probe"), this);
    go->setProperty("api", "ui_rtl_xprobe");
    row->addWidget(input_, 1);
    row->addWidget(go);
    root->addLayout(row);

    status_ = new QLabel(QStringLiteral("0 links registered"), this);
    root->addWidget(status_);
    list_ = new QListWidget(this);
    root->addWidget(list_, 1);

    connect(go, &QPushButton::clicked, this, [this] { probe(input_->text()); });
}

void RtlCrossProbeHub::registerLink(const RtlSourceLink& link) {
    links_.append(link);
    list_->addItem(QStringLiteral("[%1] %2 -> %3:%4").arg(link.domain, link.symbol, link.file).arg(link.line));
    status_->setText(QStringLiteral("%1 link(s) registered").arg(links_.size()));
}

int RtlCrossProbeHub::indexVerilogDir(const QString& rootDir) {
    if (rootDir.trimmed().isEmpty()) return 0;
    const QRegularExpression modRe(QStringLiteral("^\\s*module\\s+([A-Za-z_][A-Za-z0-9_$]*)"));
    const QRegularExpression sigRe(QStringLiteral("^\\s*(?:input|output|inout|wire|reg|logic)\\b[^;]*\\b([A-Za-z_][A-Za-z0-9_$]*)\\s*[,;)]"));
    int added = 0;
    QDirIterator it(rootDir, {QStringLiteral("*.v"), QStringLiteral("*.sv")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString fp = it.next();
        QFile f(fp);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        int lineNo = 0;
        while (!f.atEnd()) {
            ++lineNo;
            const QString line = QString::fromUtf8(f.readLine());
            if (auto mm = modRe.match(line); mm.hasMatch()) {
                registerLink({mm.captured(1), fp, lineNo, QStringLiteral("hierarchy")});
                ++added;
            } else if (auto ms = sigRe.match(line); ms.hasMatch()) {
                registerLink({ms.captured(1), fp, lineNo, QStringLiteral("source")});
                ++added;
            }
        }
    }
    return added;
}

bool RtlCrossProbeHub::saveLinksJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& l : links_)
        arr.append(QJsonObject{{"symbol", l.symbol}, {"file", l.file}, {"line", l.line}, {"domain", l.domain}});
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool RtlCrossProbeHub::loadLinksJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    links_.clear();
    list_->clear();
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        registerLink({o.value(QStringLiteral("symbol")).toString(), o.value(QStringLiteral("file")).toString(),
                      o.value(QStringLiteral("line")).toInt(1), o.value(QStringLiteral("domain")).toString()});
    }
    return true;
}

bool RtlCrossProbeHub::probe(const QString& symbol, RtlSourceLink* out) {
    const QString sym = symbol.trimmed();
    for (const RtlSourceLink& l : links_) {
        if (l.symbol == sym) {
            lastSymbol_ = l.symbol;
            if (out) *out = l;
            status_->setText(QStringLiteral("Jumped to %1 (%2:%3)").arg(l.symbol, l.file).arg(l.line));
            emit jumped(l.symbol, l.file, l.line);
            return true;
        }
    }
    status_->setText(QStringLiteral("No RTL link for '%1'").arg(sym));
    return false;
}

QJsonObject RtlCrossProbeHub::stateJson() const {
    return QJsonObject{{"links", links_.size()}, {"lastSymbol", lastSymbol_}};
}

}  // namespace app
