#include "app/rf_em_codesign.h"

#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>
#include <cmath>

namespace app {

namespace {
double freqScaleToGhz(const QString& unit) {
    const QString u = unit.toUpper();
    if (u == QStringLiteral("HZ")) return 1e-9;
    if (u == QStringLiteral("KHZ")) return 1e-6;
    if (u == QStringLiteral("MHZ")) return 1e-3;
    if (u == QStringLiteral("GHZ")) return 1.0;
    if (u == QStringLiteral("THZ")) return 1e3;
    return 1.0;
}
}  // namespace

TouchstoneSummary parseTouchstoneFile(const QString& path) {
    TouchstoneSummary out;
    QFileInfo fi(path);
    const QRegularExpression extRe(QStringLiteral("^s(\\d+)p$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = extRe.match(fi.suffix());
    if (!m.hasMatch()) {
        out.error = QStringLiteral("Expected .sNp Touchstone extension");
        return out;
    }
    out.ports = m.captured(1).toInt();
    if (out.ports < 1 || out.ports > 64) {
        out.error = QStringLiteral("Port count out of range (1..64)");
        return out;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        out.error = QStringLiteral("Cannot open %1").arg(path);
        return out;
    }
    QTextStream in(&f);
    QStringList tokens;
    bool sawOption = false;
    out.freqUnit = QStringLiteral("GHZ");
    out.paramType = QStringLiteral("S");
    out.format = QStringLiteral("MA");
    while (!in.atEnd()) {
        QString line = in.readLine();
        const int bang = line.indexOf(QLatin1Char('!'));
        if (bang >= 0) line = line.left(bang);
        line = line.trimmed();
        if (line.isEmpty()) continue;
        if (line.startsWith(QLatin1Char('#'))) {
            sawOption = true;
            const QStringList opt = line.mid(1).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            for (int i = 0; i < opt.size(); ++i) {
                const QString tok = opt[i].toUpper();
                if (tok == QStringLiteral("HZ") || tok == QStringLiteral("KHZ") || tok == QStringLiteral("MHZ") ||
                    tok == QStringLiteral("GHZ") || tok == QStringLiteral("THZ")) out.freqUnit = tok;
                else if (tok == QStringLiteral("S") || tok == QStringLiteral("Y") || tok == QStringLiteral("Z") ||
                         tok == QStringLiteral("H") || tok == QStringLiteral("G")) out.paramType = tok;
                else if (tok == QStringLiteral("DB") || tok == QStringLiteral("MA") || tok == QStringLiteral("RI")) out.format = tok;
                else if (tok == QStringLiteral("R") && i + 1 < opt.size()) {
                    bool ok = false;
                    const double r = opt[++i].toDouble(&ok);
                    if (ok && r > 0.0) out.refOhm = r;
                }
            }
            continue;
        }
        if (line.startsWith(QLatin1Char('['))) continue;  // Touchstone v2 metadata keyword
        tokens.append(line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts));
    }
    if (!sawOption) {
        out.error = QStringLiteral("Missing Touchstone option line (# ...)");
        return out;
    }
    const int n = out.ports;
    const int valsPerFreq = 1 + 2 * n * n;
    if (tokens.size() < valsPerFreq || (tokens.size() % valsPerFreq) != 0) {
        out.error = QStringLiteral("Unexpected token count %1 (expected multiple of %2 for %3-port)")
                        .arg(tokens.size()).arg(valsPerFreq).arg(n);
        return out;
    }
    const double scale = freqScaleToGhz(out.freqUnit);
    const int nFreq = tokens.size() / valsPerFreq;
    out.freqsGhz.reserve(nFreq);
    for (int fiIdx = 0; fiIdx < nFreq; ++fiIdx) {
        bool ok = false;
        const double fv = tokens[fiIdx * valsPerFreq].toDouble(&ok);
        if (!ok) {
            out.error = QStringLiteral("Invalid frequency token");
            return out;
        }
        out.freqsGhz.push_back(fv * scale);
    }
    out.sMatrixFirst.resize(n);
    for (int r = 0; r < n; ++r) out.sMatrixFirst[r].resize(n);
    // Touchstone spec: 2-port (.s2p) order is ALWAYS S11 S21 S12 S22 (transposed vs N>=3 row-major).
    for (int idx = 0; idx < n * n; ++idx) {
        const int off = 1 + 2 * idx;
        bool okA = false, okB = false;
        const double a = tokens[off].toDouble(&okA);
        const double b = tokens[off + 1].toDouble(&okB);
        if (!okA || !okB) {
            out.error = QStringLiteral("Invalid S-parameter token");
            return out;
        }
        std::complex<double> val;
        if (out.format == QStringLiteral("RI")) {
            val = {a, b};
        } else if (out.format == QStringLiteral("DB")) {
            const double mag = std::pow(10.0, a / 20.0);
            const double rad = b * (M_PI / 180.0);
            val = std::polar(mag, rad);
        } else {
            const double rad = b * (M_PI / 180.0);
            val = std::polar(a, rad);
        }
        int r = idx / n;
        int c = idx % n;
        if (n == 2) {
            // idx 0->(0,0)=S11, 1->(1,0)=S21, 2->(0,1)=S12, 3->(1,1)=S22
            if (idx == 1) { r = 1; c = 0; }
            else if (idx == 2) { r = 0; c = 1; }
        }
        out.sMatrixFirst[r][c] = val;
    }
    out.valid = true;
    return out;
}

RfEmCodesignWidget::RfEmCodesignWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("RF and EM co-design"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    touchstone_ = new QLineEdit(this);
    touchstone_->setPlaceholderText(QStringLiteral("path/to/em_block.s4p"));
    touchstone_->setProperty("api", "ui_rf_em_codesign");
    fStart_ = new QDoubleSpinBox(this);
    fStart_->setRange(0.0, 1000.0);
    fStart_->setValue(0.1);
    fStop_ = new QDoubleSpinBox(this);
    fStop_->setRange(0.1, 1000.0);
    fStop_->setValue(40.0);
    ports_ = new QDoubleSpinBox(this);
    ports_->setDecimals(0);
    ports_->setRange(1, 64);
    ports_->setValue(2);
    form->addRow(QStringLiteral("EM S-param file"), touchstone_);
    form->addRow(QStringLiteral("Start freq (GHz)"), fStart_);
    form->addRow(QStringLiteral("Stop freq (GHz)"), fStop_);
    form->addRow(QStringLiteral("Ports"), ports_);
    root->addLayout(form);
    summary_ = new QLabel(QStringLiteral("Valid range"), this);
    root->addWidget(summary_);
    root->addStretch(1);
    connect(touchstone_, &QLineEdit::editingFinished, this, [this] {
        const QString p = touchstone_->text().trimmed();
        if (!p.isEmpty()) loadTouchstone(p);
    });
}

void RfEmCodesignWidget::setParams(const QString& netlist, double fStartGhz, double fStopGhz, int ports) {
    touchstone_->setText(netlist);
    fStart_->setValue(fStartGhz);
    fStop_->setValue(fStopGhz);
    ports_->setValue(ports);
    summary_->setText(fStopGhz > fStartGhz ? QStringLiteral("EM sweep %1-%2 GHz, %3 port(s)").arg(fStartGhz).arg(fStopGhz).arg(ports)
                                           : QStringLiteral("Invalid frequency range"));
}

bool RfEmCodesignWidget::loadTouchstone(const QString& path) {
    loaded_ = parseTouchstoneFile(path);
    touchstone_->setText(path);
    if (!loaded_.valid) {
        summary_->setText(QStringLiteral("Touchstone error: %1").arg(loaded_.error));
        return false;
    }
    ports_->setValue(loaded_.ports);
    if (!loaded_.freqsGhz.isEmpty()) {
        fStart_->setValue(loaded_.freqsGhz.first());
        fStop_->setValue(loaded_.freqsGhz.last());
    }
    summary_->setText(QStringLiteral("Loaded %1-port %2 (%3, Z0=%4 Ω): %5 pts, %6-%7 GHz")
                          .arg(loaded_.ports).arg(loaded_.paramType, loaded_.format)
                          .arg(loaded_.refOhm).arg(loaded_.freqsGhz.size())
                          .arg(fStart_->value()).arg(fStop_->value()));
    return true;
}

bool RfEmCodesignWidget::exportPalaceConfigJson(const QString& path, const QString& meshFile, int order) const {
    if (meshFile.trimmed().isEmpty() || !(fStop_->value() > fStart_->value())) return false;
    const int nPorts = static_cast<int>(ports_->value());
    const double z0 = loaded_.valid ? loaded_.refOhm : 50.0;
    QJsonArray lumped;
    for (int i = 1; i <= nPorts; ++i) {
        lumped.append(QJsonObject{
            {"Index", i},
            {"Attributes", QJsonArray{2 + i}},
            {"R", z0},
            {"Direction", "+Z"},
            {"Excitation", i}
        });
    }
    const QJsonObject cfg{
        {"Problem", QJsonObject{
            {"Type", "Driven"},
            {"Verbose", 2},
            {"Output", "palace_out"},
            {"OutputFormats", QJsonObject{{"Paraview", false}}}
        }},
        {"Model", QJsonObject{{"Mesh", meshFile}, {"L0", 1e-6}}},
        {"Domains", QJsonObject{
            {"Materials", QJsonArray{
                QJsonObject{
                    {"Attributes", QJsonArray{1}},
                    {"Permeability", 1.0},
                    {"Permittivity", 1.0}
                }
            }}
        }},
        {"Boundaries", QJsonObject{
            {"PEC", QJsonObject{{"Attributes", QJsonArray{2}}}},
            {"LumpedPort", lumped}
        }},
        {"Solver", QJsonObject{
            {"Order", std::max(1, order)},
            {"Device", "CPU"},
            {"Driven", QJsonObject{
                {"MinFreq", fStart_->value()},
                {"MaxFreq", fStop_->value()},
                {"FreqStep", (fStop_->value() - fStart_->value()) / 10.0},
                {"SaveStep", 0}
            }},
            {"Linear", QJsonObject{
                {"Type", "Default"},
                {"KSPType", "GMRES"},
                {"Tol", 1e-8},
                {"MaxIts", 100}
            }}
        }}
    };
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    return true;
}

bool RfEmCodesignWidget::runPalace(const QString& configPath, QString* output, int timeoutMs) {
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("palace"));
    if (exe.isEmpty()) {
        if (output) *output = QStringLiteral("palace executable not found on PATH");
        summary_->setText(QStringLiteral("Palace FEM solver unavailable on PATH"));
        return false;
    }
    if (!QFileInfo::exists(configPath)) {
        if (output) *output = QStringLiteral("Config not found: %1").arg(configPath);
        return false;
    }
    QProcess proc;
    proc.start(exe, {configPath});
    if (!proc.waitForStarted(3000)) return false;
    const bool ok = proc.waitForFinished(timeoutMs);
    if (!ok) proc.kill();
    if (output) *output = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
    return ok && proc.exitCode() == 0;
}

QJsonObject RfEmCodesignWidget::stateJson() const {
    return QJsonObject{
        {"file", touchstone_->text()},
        {"fStartGhz", fStart_->value()},
        {"fStopGhz", fStop_->value()},
        {"ports", static_cast<int>(ports_->value())},
        {"valid", fStop_->value() > fStart_->value()},
        {"touchstoneLoaded", loaded_.valid},
        {"freqPoints", loaded_.freqsGhz.size()},
        {"format", loaded_.format},
        {"refOhm", loaded_.refOhm},
    };
}

}  // namespace app
