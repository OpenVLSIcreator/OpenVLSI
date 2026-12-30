#include "app/sim_launcher.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QThread>
#include <QToolBar>
#include <QVBoxLayout>

namespace app {

namespace {
QString defaultLauncherConfigPath() {
    const QString env = qEnvironmentVariable("OPENVLSI_SETTINGS");
    const QString base = env.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) : env;
    return QDir(base).filePath(QStringLiteral("sim_launcher.json"));
}

QString quoteShellArg(const QString& s) {
    if (!s.contains(' ') && !s.contains('\'') && !s.contains('"')) return s;
    QString escaped = s;
    escaped.replace('\'', QStringLiteral("'\\''"));
    return QStringLiteral("'%1'").arg(escaped);
}
}  // namespace

QString SimLauncherConfig::buildCommandPreview() const {
    const QString eng = simulator.trimmed().isEmpty() ? QStringLiteral("treespice") : simulator.trimmed();
    QStringList parts;
    parts << eng;
    if (cpuCount > 1) parts << QStringLiteral("-j") << QString::number(cpuCount);
    if (!inputFile.trimmed().isEmpty()) parts << quoteShellArg(inputFile.trimmed());
    if (!listingFile.trimmed().isEmpty()) parts << QStringLiteral("-o") << quoteShellArg(listingFile.trimmed());
    return parts.join(' ');
}

bool SimLauncherConfig::validate(QString* error) const {
    if (inputFile.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Input netlist file is required.");
        return false;
    }
    if (cpuCount < 1) {
        if (error) *error = QStringLiteral("CPU count must be at least 1.");
        return false;
    }
    static const QStringList kEngines = {QStringLiteral("treespice"), QStringLiteral("ngspice"), QStringLiteral("xyce")};
    if (!kEngines.contains(simulator)) {
        if (error) *error = QStringLiteral("Unsupported simulator '%1'.").arg(simulator);
        return false;
    }
    return true;
}

QJsonObject SimLauncherConfig::toJson() const {
    return QJsonObject{
        {"schemaVersion", 1},
        {"inputFile", inputFile},
        {"title", title},
        {"listingFile", listingFile},
        {"simulator", simulator},
        {"version", version},
        {"cpuCount", cpuCount},
    };
}

bool SimLauncherConfig::fromJson(const QJsonObject& obj, SimLauncherConfig* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported sim launcher schemaVersion.");
        return false;
    }
    SimLauncherConfig c;
    c.inputFile = obj.value("inputFile").toString();
    c.title = obj.value("title").toString();
    c.listingFile = obj.value("listingFile").toString();
    c.simulator = obj.value("simulator").toString(QStringLiteral("treespice"));
    c.version = obj.value("version").toString(QStringLiteral("default"));
    c.cpuCount = obj.value("cpuCount").toInt(1);
    if (c.cpuCount < 1) {
        if (error) *error = QStringLiteral("cpuCount must be >= 1.");
        return false;
    }
    static const QStringList kEngines = {QStringLiteral("treespice"), QStringLiteral("ngspice"), QStringLiteral("xyce")};
    if (!kEngines.contains(c.simulator)) {
        if (error) *error = QStringLiteral("Unsupported simulator '%1'.").arg(c.simulator);
        return false;
    }
    *out = std::move(c);
    return true;
}

bool SimLauncherConfig::saveToFile(const QString& path, QString* error) const {
    const QFileInfo fi(path);
    if (!fi.dir().exists() && !QDir().mkpath(fi.absolutePath())) {
        if (error) *error = QStringLiteral("Cannot create directory '%1'.").arg(fi.absolutePath());
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("Cannot write '%1': %2").arg(path, f.errorString());
        return false;
    }
    const QByteArray bytes = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (f.write(bytes) != bytes.size()) {
        if (error) *error = QStringLiteral("Short write to '%1'.").arg(path);
        return false;
    }
    return true;
}

bool SimLauncherConfig::loadFromFile(const QString& path, SimLauncherConfig* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot read '%1': %2").arg(path, f.errorString());
        return false;
    }
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("Invalid JSON in '%1': %2").arg(path, pe.errorString());
        return false;
    }
    return fromJson(doc.object(), out, error);
}

SimLauncherWidget::SimLauncherWidget(const QString& configPath, QWidget* parent)
    : QWidget(parent), configPath_(configPath.isEmpty() ? defaultLauncherConfigPath() : configPath) {
    setAccessibleName(QStringLiteral("Simulator Launcher"));
    auto* root = new QVBoxLayout(this);

    auto* bar = new QToolBar(this);
    auto* simBtn = new QPushButton(QStringLiteral("Simulate"), bar);
    simBtn->setProperty("api", "ui_sim_launcher");
    auto* wavesBtn = new QPushButton(QStringLiteral("Open Waves"), bar);
    wavesBtn->setProperty("api", "ui_sim_launcher");
    auto* listBtn = new QPushButton(QStringLiteral("Open Listing"), bar);
    listBtn->setProperty("api", "ui_sim_launcher");
    auto* saveBtn = new QPushButton(QStringLiteral("Save Config"), bar);
    saveBtn->setProperty("api", "ui_sim_launcher");
    bar->addWidget(simBtn);
    bar->addWidget(wavesBtn);
    bar->addWidget(listBtn);
    bar->addWidget(saveBtn);
    root->addWidget(bar);

    auto* form = new QFormLayout();
    inputEdit_ = new QLineEdit(this);
    inputEdit_->setPlaceholderText(QStringLiteral("path/to/deck.cir"));
    titleEdit_ = new QLineEdit(this);
    titleEdit_->setPlaceholderText(QStringLiteral("Run title"));
    listingEdit_ = new QLineEdit(this);
    listingEdit_->setPlaceholderText(QStringLiteral("path/to/output.lis"));
    simCombo_ = new QComboBox(this);
    simCombo_->addItems({QStringLiteral("treespice"), QStringLiteral("ngspice"), QStringLiteral("xyce")});
    versionEdit_ = new QLineEdit(QStringLiteral("default"), this);
    cpuSpin_ = new QSpinBox(this);
    cpuSpin_->setRange(1, std::max(1, QThread::idealThreadCount() * 2));
    cpuSpin_->setValue(1);

    form->addRow(QStringLiteral("Input file"), inputEdit_);
    form->addRow(QStringLiteral("Title"), titleEdit_);
    form->addRow(QStringLiteral("Listing file"), listingEdit_);
    form->addRow(QStringLiteral("Simulator"), simCombo_);
    form->addRow(QStringLiteral("Version"), versionEdit_);
    form->addRow(QStringLiteral("CPU count"), cpuSpin_);
    root->addLayout(form);

    preview_ = new QLabel(this);
    preview_->setWordWrap(true);
    preview_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(preview_);

    status_ = new QLabel(this);
    root->addWidget(status_);

    for (QLineEdit* e : {inputEdit_, titleEdit_, listingEdit_, versionEdit_}) {
        connect(e, &QLineEdit::textChanged, this, [this] { updatePreview(); });
    }
    connect(simCombo_, &QComboBox::currentTextChanged, this, [this] { updatePreview(); });
    connect(cpuSpin_, &QSpinBox::valueChanged, this, [this] { updatePreview(); });

    connect(simBtn, &QPushButton::clicked, this, [this] {
        const SimLauncherConfig cfg = config();
        QString err;
        if (!cfg.validate(&err)) {
            status_->setText(err);
            return;
        }
        persist();
        status_->setText(QStringLiteral("Ready to run: %1").arg(cfg.buildCommandPreview()));
        emit simulateRequested(cfg);
    });
    connect(wavesBtn, &QPushButton::clicked, this, [this] { emit openWavesRequested(listingEdit_->text().trimmed()); });
    connect(listBtn, &QPushButton::clicked, this, [this] { emit openListingRequested(listingEdit_->text().trimmed()); });
    connect(saveBtn, &QPushButton::clicked, this, [this] {
        QString err;
        status_->setText(persist(&err) ? QStringLiteral("Saved launcher config.") : err);
    });

    if (QFile::exists(configPath_)) restore();
    updatePreview();
}

void SimLauncherWidget::setConfig(const SimLauncherConfig& cfg) {
    inputEdit_->setText(cfg.inputFile);
    titleEdit_->setText(cfg.title);
    listingEdit_->setText(cfg.listingFile);
    const int idx = simCombo_->findText(cfg.simulator);
    if (idx >= 0) simCombo_->setCurrentIndex(idx);
    versionEdit_->setText(cfg.version);
    cpuSpin_->setValue(std::max(1, cfg.cpuCount));
    updatePreview();
}

SimLauncherConfig SimLauncherWidget::config() const {
    SimLauncherConfig c;
    c.inputFile = inputEdit_->text().trimmed();
    c.title = titleEdit_->text().trimmed();
    c.listingFile = listingEdit_->text().trimmed();
    c.simulator = simCombo_->currentText();
    c.version = versionEdit_->text().trimmed();
    c.cpuCount = cpuSpin_->value();
    return c;
}

bool SimLauncherWidget::persist(QString* error) {
    return config().saveToFile(configPath_, error);
}

bool SimLauncherWidget::restore(QString* error) {
    SimLauncherConfig c;
    if (!SimLauncherConfig::loadFromFile(configPath_, &c, error)) return false;
    setConfig(c);
    return true;
}

void SimLauncherWidget::updatePreview() {
    preview_->setText(QStringLiteral("Command: %1").arg(config().buildCommandPreview()));
}

QJsonObject SimLauncherWidget::stateJson() const {
    const SimLauncherConfig c = config();
    QString err;
    const bool valid = c.validate(&err);
    return QJsonObject{
        {"config", c.toJson()},
        {"command", c.buildCommandPreview()},
        {"valid", valid},
        {"error", err},
        {"configPath", configPath_},
    };
}

}  // namespace app
