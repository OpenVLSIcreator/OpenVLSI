#include "app/direct_plot.h"
#include "app/theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>
#include <regex>

namespace app {
namespace {

bool isSafeIdent(const QString& s) {
    const QString t = s.trimmed();
    if (t.isEmpty()) return false;
    for (QChar ch : t) {
        if (ch.unicode() == 0 || ch == '\n' || ch == '\r' || ch == ')' || ch == '(' || ch == ',') return false;
    }
    return true;
}

QString wrapModifier(const QString& inner, DirectPlotModifier mod) {
    switch (mod) {
        case DirectPlotModifier::None: return inner;
        case DirectPlotModifier::Mag: return QStringLiteral("mag(%1)").arg(inner);
        case DirectPlotModifier::dB20: return QStringLiteral("dB20(%1)").arg(inner);
        case DirectPlotModifier::dB10: return QStringLiteral("dB10(%1)").arg(inner);
        case DirectPlotModifier::Phase: return QStringLiteral("phase(%1)").arg(inner);
        case DirectPlotModifier::Real: return QStringLiteral("real(%1)").arg(inner);
        case DirectPlotModifier::Imag: return QStringLiteral("imag(%1)").arg(inner);
    }
    return inner;
}

QString fmtNum(double v) {
    return QString::number(v, 'g', 10);
}

QList<DirectPlotModifier> complexMods() {
    return {DirectPlotModifier::dB20, DirectPlotModifier::Mag, DirectPlotModifier::Phase,
            DirectPlotModifier::Real, DirectPlotModifier::Imag, DirectPlotModifier::None};
}

QList<DirectPlotModifier> powerMods() {
    return {DirectPlotModifier::dB10, DirectPlotModifier::Mag, DirectPlotModifier::None};
}

QList<DirectPlotModifier> realOnly() {
    return {DirectPlotModifier::None};
}

}  // namespace

QString directPlotModeName(DirectPlotMode mode) {
    switch (mode) {
        case DirectPlotMode::Append: return QStringLiteral("append");
        case DirectPlotMode::Replace: return QStringLiteral("replace");
        case DirectPlotMode::NewStrip: return QStringLiteral("new_strip");
        case DirectPlotMode::NewWindow: return QStringLiteral("new_window");
    }
    return QStringLiteral("append");
}

bool parseDirectPlotMode(const QString& text, DirectPlotMode* out) {
    const QString k = text.trimmed().toLower();
    DirectPlotMode m;
    if (k == QStringLiteral("append")) m = DirectPlotMode::Append;
    else if (k == QStringLiteral("replace")) m = DirectPlotMode::Replace;
    else if (k == QStringLiteral("new_strip") || k == QStringLiteral("newstrip")) m = DirectPlotMode::NewStrip;
    else if (k == QStringLiteral("new_window") || k == QStringLiteral("newwindow")) m = DirectPlotMode::NewWindow;
    else return false;
    if (out) *out = m;
    return true;
}

QString directPlotModifierName(DirectPlotModifier mod) {
    switch (mod) {
        case DirectPlotModifier::None: return QStringLiteral("none");
        case DirectPlotModifier::Mag: return QStringLiteral("mag");
        case DirectPlotModifier::dB20: return QStringLiteral("dB20");
        case DirectPlotModifier::dB10: return QStringLiteral("dB10");
        case DirectPlotModifier::Phase: return QStringLiteral("phase");
        case DirectPlotModifier::Real: return QStringLiteral("real");
        case DirectPlotModifier::Imag: return QStringLiteral("imag");
    }
    return QStringLiteral("none");
}

QString directPlotModifierLabel(DirectPlotModifier mod) {
    switch (mod) {
        case DirectPlotModifier::None: return QStringLiteral("Raw");
        case DirectPlotModifier::Mag: return QStringLiteral("Magnitude");
        case DirectPlotModifier::dB20: return QStringLiteral("dB20");
        case DirectPlotModifier::dB10: return QStringLiteral("dB10");
        case DirectPlotModifier::Phase: return QStringLiteral("Phase (deg)");
        case DirectPlotModifier::Real: return QStringLiteral("Real");
        case DirectPlotModifier::Imag: return QStringLiteral("Imag");
    }
    return QStringLiteral("Raw");
}

bool parseDirectPlotModifier(const QString& text, DirectPlotModifier* out) {
    const QString k = text.trimmed().toLower();
    DirectPlotModifier m;
    if (k == QStringLiteral("none") || k == QStringLiteral("raw") || k.isEmpty()) m = DirectPlotModifier::None;
    else if (k == QStringLiteral("mag")) m = DirectPlotModifier::Mag;
    else if (k == QStringLiteral("db20")) m = DirectPlotModifier::dB20;
    else if (k == QStringLiteral("db10")) m = DirectPlotModifier::dB10;
    else if (k == QStringLiteral("phase")) m = DirectPlotModifier::Phase;
    else if (k == QStringLiteral("real")) m = DirectPlotModifier::Real;
    else if (k == QStringLiteral("imag")) m = DirectPlotModifier::Imag;
    else return false;
    if (out) *out = m;
    return true;
}

QJsonObject DirectPlotRequest::toJson() const {
    return QJsonObject{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("analysisType"), analysisType},
        {QStringLiteral("functionId"), functionId},
        {QStringLiteral("modifier"), directPlotModifierName(modifier)},
        {QStringLiteral("primaryTarget"), primaryTarget},
        {QStringLiteral("secondaryTarget"), secondaryTarget},
        {QStringLiteral("portI"), portI},
        {QStringLiteral("portJ"), portJ},
        {QStringLiteral("harmonic"), harmonic},
        {QStringLiteral("sideband"), sideband},
        {QStringLiteral("paramA"), paramA},
        {QStringLiteral("contour"), contour},
        {QStringLiteral("plotMode"), directPlotModeName(plotMode)},
        {QStringLiteral("outputName"), outputName},
    };
}

bool DirectPlotRequest::fromJson(const QJsonObject& obj, DirectPlotRequest* out, QString* error) {
    if (!out) return false;
    const QJsonValue verVal = obj.value(QStringLiteral("schemaVersion"));
    if (!verVal.isUndefined() && (!verVal.isDouble() || verVal.toInt(-1) != 1)) {
        if (error) *error = QStringLiteral("Unsupported Direct Plot schemaVersion.");
        return false;
    }
    DirectPlotRequest r;
    r.analysisType = obj.value(QStringLiteral("analysisType")).toString().trimmed().toLower();
    r.functionId = obj.value(QStringLiteral("functionId")).toString().trimmed();
    if (!parseDirectPlotModifier(obj.value(QStringLiteral("modifier")).toString(QStringLiteral("none")), &r.modifier)) {
        if (error) *error = QStringLiteral("Unknown modifier.");
        return false;
    }
    r.primaryTarget = obj.value(QStringLiteral("primaryTarget")).toString();
    r.secondaryTarget = obj.value(QStringLiteral("secondaryTarget")).toString();
    r.portI = obj.value(QStringLiteral("portI")).toInt(1);
    r.portJ = obj.value(QStringLiteral("portJ")).toInt(1);
    r.harmonic = obj.value(QStringLiteral("harmonic")).toInt(1);
    r.sideband = obj.value(QStringLiteral("sideband")).toInt(0);
    r.paramA = obj.value(QStringLiteral("paramA")).toDouble(0.0);
    if (!std::isfinite(r.paramA)) {
        if (error) *error = QStringLiteral("Numeric parameter must be finite.");
        return false;
    }
    r.contour = obj.value(QStringLiteral("contour")).toBool(false);
    if (!parseDirectPlotMode(obj.value(QStringLiteral("plotMode")).toString(QStringLiteral("append")), &r.plotMode)) {
        if (error) *error = QStringLiteral("Unknown plot mode.");
        return false;
    }
    r.outputName = obj.value(QStringLiteral("outputName")).toString();
    QString expr;
    if (!buildDirectPlotExpression(r, &expr, error)) return false;
    *out = r;
    return true;
}

const QList<DirectPlotFunction>& allDirectPlotFunctions() {
    static const QList<DirectPlotFunction> list = {
        // Voltage / Current across analyses
        {QStringLiteral("v_op"), QStringLiteral("Node Voltage (OP)"), QStringLiteral("Voltage/Current"), {QStringLiteral("op")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Operating-point DC node voltage.")},
        {QStringLiteral("i_op"), QStringLiteral("Source Current (OP)"), QStringLiteral("Voltage/Current"), {QStringLiteral("op")}, true, false, true, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("A"), QStringLiteral("Operating-point source current.")},
        {QStringLiteral("v_dc"), QStringLiteral("Node Voltage (DC)"), QStringLiteral("Voltage/Current"), {QStringLiteral("dc")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("DC sweep node voltage.")},
        {QStringLiteral("i_dc"), QStringLiteral("Source Current (DC)"), QStringLiteral("Voltage/Current"), {QStringLiteral("dc")}, true, false, true, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("A"), QStringLiteral("DC sweep source current.")},
        {QStringLiteral("v_tran"), QStringLiteral("Node Voltage (Tran)"), QStringLiteral("Voltage/Current"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Transient node voltage.")},
        {QStringLiteral("i_tran"), QStringLiteral("Source Current (Tran)"), QStringLiteral("Voltage/Current"), {QStringLiteral("tran")}, true, false, true, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("A"), QStringLiteral("Transient source current.")},
        {QStringLiteral("v_ac"), QStringLiteral("Node Voltage (AC)"), QStringLiteral("Voltage/Current"), {QStringLiteral("ac")}, true, false, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral("V"), QStringLiteral("Complex AC node voltage.")},
        {QStringLiteral("i_ac"), QStringLiteral("Source Current (AC)"), QStringLiteral("Voltage/Current"), {QStringLiteral("ac")}, true, false, true, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::Mag, false, QStringLiteral("A"), QStringLiteral("Complex AC source current.")},
        {QStringLiteral("v_diff_ac"), QStringLiteral("Voltage Gain (Vout/Vin)"), QStringLiteral("Gain & Transfer"), {QStringLiteral("ac")}, true, true, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral(""), QStringLiteral("Complex AC transfer ratio between two nodes.")},
        {QStringLiteral("ac_bw"), QStringLiteral("Bandwidth (-dB)"), QStringLiteral("Gain & Transfer"), {QStringLiteral("ac")}, true, false, false, false, false, false, true, QStringLiteral("Drop (dB)"), 3.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("Hz"), QStringLiteral("Frequency where gain drops from the first point.")},
        {QStringLiteral("ac_ugf"), QStringLiteral("Unity Gain Frequency"), QStringLiteral("Gain & Transfer"), {QStringLiteral("ac")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("Hz"), QStringLiteral("Frequency where gain crosses 1 (0 dB).")},
        {QStringLiteral("tran_rise"), QStringLiteral("Rise Time (10–90%)"), QStringLiteral("Transient Metrics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("s"), QStringLiteral("10% to 90% rising edge transition time.")},
        {QStringLiteral("tran_fall"), QStringLiteral("Fall Time (10–90%)"), QStringLiteral("Transient Metrics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("s"), QStringLiteral("10% to 90% falling edge transition time.")},
        {QStringLiteral("tran_slew"), QStringLiteral("Slew Rate"), QStringLiteral("Transient Metrics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V/s"), QStringLiteral("Slope between 10% and 90% of a transition.")},
        {QStringLiteral("tran_rms"), QStringLiteral("RMS Value"), QStringLiteral("Transient Metrics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Time-weighted root mean square.")},
        {QStringLiteral("tran_avg"), QStringLiteral("Average Value"), QStringLiteral("Transient Metrics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Trapezoid time average.")},
        {QStringLiteral("tran_fft"), QStringLiteral("Spectrum (FFT)"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral("V"), QStringLiteral("One-sided peak phasor spectrum via FFT.")},
        {QStringLiteral("tran_psd"), QStringLiteral("Power Spectral Density"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("tran")}, true, false, false, false, false, false, false, {}, 0.0, powerMods(), DirectPlotModifier::dB10, false, QStringLiteral("V^2/Hz"), QStringLiteral("One-sided power spectral density.")},
        // Noise
        {QStringLiteral("vn_density"), QStringLiteral("Noise Density"), QStringLiteral("Noise"), {QStringLiteral("noise")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V/sqrtHz"), QStringLiteral("Output ('out') or input ('in') noise density.")},
        {QStringLiteral("vn_total"), QStringLiteral("Integrated Noise"), QStringLiteral("Noise"), {QStringLiteral("noise")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Total integrated noise ('out' or 'in').")},
        // Stability
        {QStringLiteral("stb_loop"), QStringLiteral("Loop Gain"), QStringLiteral("Stability & Loop"), {QStringLiteral("stb")}, true, false, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral(""), QStringLiteral("Loop gain transfer function (default target: loopgain).")},
        {QStringLiteral("stb_pm"), QStringLiteral("Phase Margin"), QStringLiteral("Stability & Loop"), {QStringLiteral("stb")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("deg"), QStringLiteral("180 deg + phase at unity gain.")},
        {QStringLiteral("stb_gm"), QStringLiteral("Gain Margin"), QStringLiteral("Stability & Loop"), {QStringLiteral("stb")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("dB"), QStringLiteral("Minus loop gain dB at -180 deg phase.")},
        // S-Parameters
        {QStringLiteral("sp_param"), QStringLiteral("S-Parameter S(i,j)"), QStringLiteral("S-Parameters & RF"), {QStringLiteral("sp")}, false, false, false, true, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, true, QStringLiteral(""), QStringLiteral("Scattering parameter S(i,j).")},
        {QStringLiteral("yp_param"), QStringLiteral("Y-Parameter Y(i,j)"), QStringLiteral("S-Parameters & RF"), {QStringLiteral("sp")}, false, false, false, true, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::Mag, true, QStringLiteral("S"), QStringLiteral("Admittance parameter Y(i,j).")},
        {QStringLiteral("zp_param"), QStringLiteral("Z-Parameter Z(i,j)"), QStringLiteral("S-Parameters & RF"), {QStringLiteral("sp")}, false, false, false, true, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::Mag, true, QStringLiteral("ohm"), QStringLiteral("Impedance parameter Z(i,j).")},
        {QStringLiteral("sp_noise"), QStringLiteral("RF Noise (nf/nfmin/rn/sopt)"), QStringLiteral("Noise"), {QStringLiteral("sp")}, true, false, false, false, false, false, false, {}, 0.0, {DirectPlotModifier::None, DirectPlotModifier::Mag, DirectPlotModifier::Phase}, DirectPlotModifier::None, true, QStringLiteral(""), QStringLiteral("SP noise metric: nf, nfmin, rn, or sopt.")},
        // Pole-Zero
        {QStringLiteral("pz_all"), QStringLiteral("Poles or Zeros"), QStringLiteral("Poles & Zeros"), {QStringLiteral("pz")}, true, false, false, false, false, false, false, {}, 0.0, {DirectPlotModifier::None, DirectPlotModifier::Real, DirectPlotModifier::Imag, DirectPlotModifier::Mag}, DirectPlotModifier::None, false, QStringLiteral("Hz"), QStringLiteral("All poles ('pole') or zeros ('zero') in Hz.")},
        // PSS / PAC / PNoise / HB
        {QStringLiteral("pss_time"), QStringLiteral("PSS Steady Waveform"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("pss")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Node voltage over one PSS steady period.")},
        {QStringLiteral("pss_harm_all"), QStringLiteral("PSS Harmonics Spectrum"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("pss")}, true, false, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral("V"), QStringLiteral("Harmonic phasors across k = 0..harms.")},
        {QStringLiteral("pss_harm_k"), QStringLiteral("PSS Single Harmonic"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("pss")}, true, false, false, false, true, false, false, {}, 0.0, complexMods(), DirectPlotModifier::Mag, false, QStringLiteral("V"), QStringLiteral("Phasor of harmonic k.")},
        {QStringLiteral("pss_thd"), QStringLiteral("PSS THD (%)"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("pss")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("%"), QStringLiteral("Total harmonic distortion percent.")},
        {QStringLiteral("pac_sideband"), QStringLiteral("PAC Sideband Voltage"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("pac")}, true, false, false, false, false, true, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral("V"), QStringLiteral("Periodic AC sideband m response.")},
        {QStringLiteral("pnoise_out"), QStringLiteral("Periodic Noise Density"), QStringLiteral("Noise"), {QStringLiteral("pnoise")}, false, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V/sqrtHz"), QStringLiteral("Periodic noise output spectral density.")},
        {QStringLiteral("hb_spec"), QStringLiteral("HB Spectrum"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("hb")}, true, false, false, false, false, false, false, {}, 0.0, complexMods(), DirectPlotModifier::dB20, false, QStringLiteral("V"), QStringLiteral("Harmonic-balance peak phasor spectrum.")},
        {QStringLiteral("hb_time"), QStringLiteral("HB Steady Time"), QStringLiteral("Steady State & Harmonics"), {QStringLiteral("hb")}, true, false, false, false, false, false, false, {}, 0.0, realOnly(), DirectPlotModifier::None, false, QStringLiteral("V"), QStringLiteral("Harmonic-balance waveform over one period.")},
    };
    return list;
}

QStringList directPlotAnalyses() {
    return {QStringLiteral("op"), QStringLiteral("dc"), QStringLiteral("tran"), QStringLiteral("ac"),
            QStringLiteral("noise"), QStringLiteral("stb"), QStringLiteral("sp"), QStringLiteral("pz"),
            QStringLiteral("pss"), QStringLiteral("pac"), QStringLiteral("pnoise"), QStringLiteral("hb")};
}

QList<DirectPlotFunction> directPlotFunctionsFor(const QString& analysisType) {
    const QString a = analysisType.trimmed().toLower();
    QList<DirectPlotFunction> out;
    for (const DirectPlotFunction& f : allDirectPlotFunctions()) {
        if (f.validAnalyses.contains(a)) out.append(f);
    }
    return out;
}

const DirectPlotFunction* findDirectPlotFunction(const QString& functionId) {
    for (const DirectPlotFunction& f : allDirectPlotFunctions()) {
        if (f.id == functionId) return &f;
    }
    return nullptr;
}

bool buildDirectPlotExpression(const DirectPlotRequest& req, QString* expr, QString* error) {
    const QString ana = req.analysisType.trimmed().toLower();
    const DirectPlotFunction* f = findDirectPlotFunction(req.functionId);
    if (!f) {
        if (error) *error = QStringLiteral("Unknown Direct Plot function '%1'.").arg(req.functionId);
        return false;
    }
    if (!f->validAnalyses.contains(ana)) {
        if (error) *error = QStringLiteral("Function '%1' is not valid for analysis '%2'.").arg(f->label, ana);
        return false;
    }
    if (!f->modifiers.contains(req.modifier)) {
        if (error) *error = QStringLiteral("Modifier '%1' is not valid for '%2'.").arg(directPlotModifierName(req.modifier), f->label);
        return false;
    }
    const QString t1 = req.primaryTarget.trimmed();
    const QString t2 = req.secondaryTarget.trimmed();
    if (f->needsTarget && !isSafeIdent(t1)) {
        if (error) *error = QStringLiteral("Enter a valid target name.");
        return false;
    }
    if (f->needsSecondTarget && !isSafeIdent(t2)) {
        if (error) *error = QStringLiteral("Enter a valid reference/second target name.");
        return false;
    }
    if (f->needsPorts && (req.portI < 1 || req.portJ < 1)) {
        if (error) *error = QStringLiteral("Port numbers must be 1 or greater.");
        return false;
    }
    if (f->needsHarmonic && req.harmonic < 0) {
        if (error) *error = QStringLiteral("Harmonic index must be 0 or greater.");
        return false;
    }
    if (f->needsParamA && !std::isfinite(req.paramA)) {
        if (error) *error = QStringLiteral("Numeric parameter must be finite.");
        return false;
    }

    QString core;
    const QString id = f->id;
    if (id == QStringLiteral("v_op")) core = QStringLiteral("VOP(%1)").arg(t1);
    else if (id == QStringLiteral("i_op")) core = QStringLiteral("IOP(%1)").arg(t1);
    else if (id == QStringLiteral("v_dc")) core = QStringLiteral("VDC(%1)").arg(t1);
    else if (id == QStringLiteral("i_dc")) core = QStringLiteral("IDC(%1)").arg(t1);
    else if (id == QStringLiteral("v_tran")) core = QStringLiteral("VT(%1)").arg(t1);
    else if (id == QStringLiteral("i_tran")) core = QStringLiteral("IT(%1)").arg(t1);
    else if (id == QStringLiteral("v_ac")) core = QStringLiteral("VF(%1)").arg(t1);
    else if (id == QStringLiteral("i_ac")) core = QStringLiteral("IF(%1)").arg(t1);
    else if (id == QStringLiteral("v_diff_ac")) core = QStringLiteral("VF(%1) / VF(%2)").arg(t1, t2);
    else if (id == QStringLiteral("ac_bw")) core = QStringLiteral("bandwidth(VF(%1), %2)").arg(t1, fmtNum(req.paramA > 0.0 ? req.paramA : 3.0));
    else if (id == QStringLiteral("ac_ugf")) core = QStringLiteral("ugf(VF(%1))").arg(t1);
    else if (id == QStringLiteral("tran_rise")) core = QStringLiteral("riseTime(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_fall")) core = QStringLiteral("fallTime(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_slew")) core = QStringLiteral("slewRate(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_rms")) core = QStringLiteral("rms(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_avg")) core = QStringLiteral("average(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_fft")) core = QStringLiteral("fft(VT(%1))").arg(t1);
    else if (id == QStringLiteral("tran_psd")) core = QStringLiteral("psd(VT(%1))").arg(t1);
    else if (id == QStringLiteral("vn_density")) {
        const QString lo = t1.toLower();
        if (lo != QStringLiteral("out") && lo != QStringLiteral("in")) {
            if (error) *error = QStringLiteral("Noise target must be 'out' or 'in'.");
            return false;
        }
        core = QStringLiteral("VN(%1)").arg(lo);
    } else if (id == QStringLiteral("vn_total")) {
        const QString lo = t1.toLower();
        if (lo != QStringLiteral("out") && lo != QStringLiteral("in")) {
            if (error) *error = QStringLiteral("Noise target must be 'out' or 'in'.");
            return false;
        }
        core = QStringLiteral("VNTOT(%1)").arg(lo);
    } else if (id == QStringLiteral("stb_loop")) core = QStringLiteral("STB(%1)").arg(t1);
    else if (id == QStringLiteral("stb_pm")) core = QStringLiteral("phaseMargin(STB(%1))").arg(t1);
    else if (id == QStringLiteral("stb_gm")) core = QStringLiteral("gainMargin(STB(%1))").arg(t1);
    else if (id == QStringLiteral("sp_param")) core = QStringLiteral("SP(%1, %2)").arg(req.portI).arg(req.portJ);
    else if (id == QStringLiteral("yp_param")) core = QStringLiteral("YP(%1, %2)").arg(req.portI).arg(req.portJ);
    else if (id == QStringLiteral("zp_param")) core = QStringLiteral("ZP(%1, %2)").arg(req.portI).arg(req.portJ);
    else if (id == QStringLiteral("sp_noise")) {
        const QString lo = t1.toLower();
        if (lo != QStringLiteral("nf") && lo != QStringLiteral("nfmin") && lo != QStringLiteral("rn") && lo != QStringLiteral("sopt")) {
            if (error) *error = QStringLiteral("SP noise target must be nf, nfmin, rn, or sopt.");
            return false;
        }
        core = QStringLiteral("SPN(%1)").arg(lo);
    } else if (id == QStringLiteral("pz_all")) {
        const QString lo = t1.toLower();
        if (lo != QStringLiteral("pole") && lo != QStringLiteral("zero")) {
            if (error) *error = QStringLiteral("Pole-zero target must be 'pole' or 'zero'.");
            return false;
        }
        core = QStringLiteral("PZ(%1)").arg(lo);
    } else if (id == QStringLiteral("pss_time")) core = QStringLiteral("VPSS(%1)").arg(t1);
    else if (id == QStringLiteral("pss_harm_all")) core = QStringLiteral("VH(%1)").arg(t1);
    else if (id == QStringLiteral("pss_harm_k")) core = QStringLiteral("harmonic(VH(%1), %2)").arg(t1).arg(req.harmonic);
    else if (id == QStringLiteral("pss_thd")) core = QStringLiteral("thd(VH(%1))").arg(t1);
    else if (id == QStringLiteral("pac_sideband")) core = QStringLiteral("VPAC(%1, %2)").arg(t1).arg(req.sideband);
    else if (id == QStringLiteral("pnoise_out")) core = QStringLiteral("VPN(out)");
    else if (id == QStringLiteral("hb_spec")) core = QStringLiteral("VHB(%1)").arg(t1);
    else if (id == QStringLiteral("hb_time")) core = QStringLiteral("VHBT(%1)").arg(t1);
    else {
        if (error) *error = QStringLiteral("Unhandled Direct Plot function '%1'.").arg(id);
        return false;
    }

    const QString result = wrapModifier(core, req.modifier);
    if (expr) *expr = result;
    if (error) error->clear();
    return true;
}

// ---- DirectPlotPanel ----

DirectPlotPanel::DirectPlotPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Direct Plot panel"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* topRow = new QHBoxLayout();
    analysisCombo_ = new QComboBox(this);
    analysisCombo_->setAccessibleName(QStringLiteral("Analysis"));
    for (const QString& a : directPlotAnalyses()) analysisCombo_->addItem(a.toUpper(), a);
    categoryCombo_ = new QComboBox(this);
    categoryCombo_->setAccessibleName(QStringLiteral("Category"));
    categoryCombo_->addItem(QStringLiteral("All"));
    topRow->addWidget(new QLabel(QStringLiteral("Analysis:"), this));
    topRow->addWidget(analysisCombo_);
    topRow->addSpacing(12);
    topRow->addWidget(new QLabel(QStringLiteral("Category:"), this));
    topRow->addWidget(categoryCombo_, 1);
    root->addLayout(topRow);

    auto* funcBox = new QGroupBox(QStringLiteral("Function"), this);
    auto* funcBoxLay = new QVBoxLayout(funcBox);
    auto* scroll = new QScrollArea(funcBox);
    scroll->setWidgetResizable(true);
    funcContainer_ = new QWidget(scroll);
    new QVBoxLayout(funcContainer_);
    scroll->setWidget(funcContainer_);
    funcBoxLay->addWidget(scroll);
    funcGroup_ = new QButtonGroup(this);
    root->addWidget(funcBox, 1);

    auto* modBox = new QGroupBox(QStringLiteral("Modifier"), this);
    modContainer_ = modBox;
    auto* modLay = new QHBoxLayout(modBox);
    modLay->setContentsMargins(8, 6, 8, 6);
    modGroup_ = new QButtonGroup(this);
    for (DirectPlotModifier m : {DirectPlotModifier::dB20, DirectPlotModifier::dB10, DirectPlotModifier::Mag,
                                 DirectPlotModifier::Phase, DirectPlotModifier::Real, DirectPlotModifier::Imag,
                                 DirectPlotModifier::None}) {
        auto* rb = new QRadioButton(directPlotModifierLabel(m), modBox);
        rb->setProperty("modifier", static_cast<int>(m));
        modGroup_->addButton(rb);
        modRadios_.append(rb);
        modLay->addWidget(rb);
    }
    modLay->addStretch(1);
    root->addWidget(modBox);

    auto* form = new QFormLayout();
    auto* tRow = new QHBoxLayout();
    targetEdit_ = new QLineEdit(this);
    targetEdit_->setAccessibleName(QStringLiteral("Target"));
    targetCombo_ = new QComboBox(this);
    targetCombo_->setAccessibleName(QStringLiteral("Pick target"));
    targetCombo_->setMinimumWidth(120);
    tRow->addWidget(targetEdit_, 1);
    tRow->addWidget(targetCombo_);
    form->addRow(QStringLiteral("Target:"), tRow);

    secondRow_ = new QWidget(this);
    auto* sLay = new QHBoxLayout(secondRow_);
    sLay->setContentsMargins(0, 0, 0, 0);
    secondEdit_ = new QLineEdit(secondRow_);
    secondEdit_->setAccessibleName(QStringLiteral("Reference target"));
    sLay->addWidget(secondEdit_);
    form->addRow(QStringLiteral("Reference:"), secondRow_);

    portRow_ = new QWidget(this);
    auto* pLay = new QHBoxLayout(portRow_);
    pLay->setContentsMargins(0, 0, 0, 0);
    portI_ = new QSpinBox(portRow_);
    portI_->setRange(1, 32);
    portJ_ = new QSpinBox(portRow_);
    portJ_->setRange(1, 32);
    pLay->addWidget(new QLabel(QStringLiteral("Port i:"), portRow_));
    pLay->addWidget(portI_);
    pLay->addWidget(new QLabel(QStringLiteral("Port j:"), portRow_));
    pLay->addWidget(portJ_);
    pLay->addStretch(1);
    form->addRow(QStringLiteral("Ports:"), portRow_);

    harmRow_ = new QWidget(this);
    auto* hLay = new QHBoxLayout(harmRow_);
    hLay->setContentsMargins(0, 0, 0, 0);
    harmList_ = new QListWidget(harmRow_);
    harmList_->setAccessibleName(QStringLiteral("Harmonic or sideband"));
    harmList_->setMaximumHeight(68);
    hLay->addWidget(harmList_);
    form->addRow(QStringLiteral("Harmonic / Sideband:"), harmRow_);

    paramRow_ = new QWidget(this);
    auto* paLay = new QHBoxLayout(paramRow_);
    paLay->setContentsMargins(0, 0, 0, 0);
    paramLabel_ = new QLabel(QStringLiteral("Parameter:"), paramRow_);
    paramEdit_ = new QLineEdit(paramRow_);
    paLay->addWidget(paramLabel_);
    paLay->addWidget(paramEdit_);
    form->addRow(QStringLiteral("Option:"), paramRow_);

    contourCheck_ = new QCheckBox(QStringLiteral("Contour overlay (when supported)"), this);
    form->addRow(QString(), contourCheck_);

    modeCombo_ = new QComboBox(this);
    modeCombo_->setAccessibleName(QStringLiteral("Plot mode"));
    modeCombo_->addItem(QStringLiteral("Append"), QStringLiteral("append"));
    modeCombo_->addItem(QStringLiteral("Replace"), QStringLiteral("replace"));
    modeCombo_->addItem(QStringLiteral("New Strip"), QStringLiteral("new_strip"));
    modeCombo_->addItem(QStringLiteral("New Window"), QStringLiteral("new_window"));
    form->addRow(QStringLiteral("Plot mode:"), modeCombo_);

    outNameEdit_ = new QLineEdit(this);
    outNameEdit_->setAccessibleName(QStringLiteral("Output name"));
    outNameEdit_->setPlaceholderText(QStringLiteral("Optional ADE output name"));
    form->addRow(QStringLiteral("Output name:"), outNameEdit_);

    exprPreview_ = new QLineEdit(this);
    exprPreview_->setReadOnly(true);
    exprPreview_->setFont(QFont(QStringLiteral("Menlo")));
    exprPreview_->setAccessibleName(QStringLiteral("Expression preview"));
    form->addRow(QStringLiteral("Expression:"), exprPreview_);
    root->addLayout(form);

    banner_ = new QLabel(this);
    banner_->setWordWrap(true);
    banner_->setAccessibleName(QStringLiteral("Validation status"));
    root->addWidget(banner_);

    auto* btns = new QHBoxLayout();
    copyBtn_ = new QPushButton(QStringLiteral("Copy Expression"), this);
    addOutBtn_ = new QPushButton(QStringLiteral("Add to Outputs"), this);
    plotBtn_ = new QPushButton(QStringLiteral("Plot"), this);
    plotBtn_->setDefault(true);
    btns->addStretch(1);
    btns->addWidget(copyBtn_);
    btns->addWidget(addOutBtn_);
    btns->addWidget(plotBtn_);
    root->addLayout(btns);

    connect(analysisCombo_, &QComboBox::currentIndexChanged, this, [this] {
        if (quiet_) return;
        rebuildFunctions();
    });
    connect(categoryCombo_, &QComboBox::currentIndexChanged, this, [this] {
        if (quiet_) return;
        rebuildFunctions();
    });
    connect(funcGroup_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* b) {
        currentFuncId_ = b->property("funcId").toString();
        rebuildModifiers();
        updateVisibility();
        recompute();
    });
    connect(modGroup_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* b) {
        currentMod_ = static_cast<DirectPlotModifier>(b->property("modifier").toInt());
        recompute();
    });
    connect(targetCombo_, &QComboBox::currentTextChanged, this, [this](const QString& txt) {
        if (!quiet_ && !txt.isEmpty()) targetEdit_->setText(txt);
    });
    connect(targetEdit_, &QLineEdit::textChanged, this, [this] { recompute(); });
    connect(secondEdit_, &QLineEdit::textChanged, this, [this] { recompute(); });
    connect(portI_, &QSpinBox::valueChanged, this, [this] { recompute(); });
    connect(portJ_, &QSpinBox::valueChanged, this, [this] { recompute(); });
    connect(harmList_, &QListWidget::currentRowChanged, this, [this] { recompute(); });
    connect(paramEdit_, &QLineEdit::textChanged, this, [this] { recompute(); });
    connect(contourCheck_, &QCheckBox::toggled, this, [this] { recompute(); });
    connect(modeCombo_, &QComboBox::currentIndexChanged, this, [this] { recompute(); });
    connect(outNameEdit_, &QLineEdit::textChanged, this, [this] { recompute(); });

    connect(copyBtn_, &QPushButton::clicked, this, [this] {
        if (valid_) QGuiApplication::clipboard()->setText(expr_);
    });
    connect(plotBtn_, &QPushButton::clicked, this, [this] {
        if (!valid_) return;
        const DirectPlotRequest req = currentRequest();
        emit plotRequested(expr_, req.plotMode, req);
    });
    connect(addOutBtn_, &QPushButton::clicked, this, [this] {
        if (!valid_) return;
        const DirectPlotRequest req = currentRequest();
        const QString nm = req.outputName.trimmed().isEmpty() ? req.functionId : req.outputName.trimmed();
        emit addOutputRequested(nm, expr_, req);
    });
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { applyTheme(); });

    setAnalysis(QStringLiteral("ac"));
    applyTheme();
}

void DirectPlotPanel::setContext(const DirectPlotContext& ctx) {
    ctx_ = ctx;
    portI_->setMaximum(std::max(1, ctx.portCount));
    portJ_->setMaximum(std::max(1, ctx.portCount));
    quiet_ = true;
    const QString prev = analysis();
    analysisCombo_->clear();
    const QStringList all = directPlotAnalyses();
    for (const QString& a : all) {
        const bool present = ctx.availableAnalyses.isEmpty() || ctx.availableAnalyses.contains(a, Qt::CaseInsensitive);
        analysisCombo_->addItem(present ? a.toUpper() : a.toUpper() + QStringLiteral(" (no run)"), a);
    }
    const int idx = std::max(0, analysisCombo_->findData(prev));
    analysisCombo_->setCurrentIndex(idx);
    quiet_ = false;
    rebuildFunctions();
}

void DirectPlotPanel::setAnalysis(const QString& analysisType) {
    const int idx = analysisCombo_->findData(analysisType.trimmed().toLower());
    if (idx < 0) return;
    quiet_ = true;
    analysisCombo_->setCurrentIndex(idx);
    quiet_ = false;
    rebuildFunctions();
}

QString DirectPlotPanel::analysis() const {
    return analysisCombo_->currentData().toString();
}

QStringList DirectPlotPanel::visibleFunctionIds() const {
    QStringList ids;
    for (QRadioButton* rb : funcRadios_) ids.append(rb->property("funcId").toString());
    return ids;
}

void DirectPlotPanel::rebuildFunctions() {
    const QList<DirectPlotFunction> valid = directPlotFunctionsFor(analysis());
    QStringList cats{QStringLiteral("All")};
    for (const DirectPlotFunction& f : valid) {
        if (!cats.contains(f.category)) cats.append(f.category);
    }
    quiet_ = true;
    const QString prevCat = categoryCombo_->currentText();
    categoryCombo_->clear();
    categoryCombo_->addItems(cats);
    const int catIdx = categoryCombo_->findText(prevCat);
    categoryCombo_->setCurrentIndex(catIdx >= 0 ? catIdx : 0);
    const QString chosenCat = categoryCombo_->currentText();
    quiet_ = false;

    for (QRadioButton* rb : funcRadios_) {
        funcGroup_->removeButton(rb);
        delete rb;
    }
    funcRadios_.clear();
    auto* lay = qobject_cast<QVBoxLayout*>(funcContainer_->layout());
    while (QLayoutItem* item = lay->takeAt(0)) delete item;

    QRadioButton* toCheck = nullptr;
    for (const DirectPlotFunction& f : valid) {
        if (chosenCat != QStringLiteral("All") && f.category != chosenCat) continue;
        auto* rb = new QRadioButton(QStringLiteral("%1  (%2)").arg(f.label, f.category), funcContainer_);
        rb->setToolTip(f.summary);
        rb->setProperty("funcId", f.id);
        funcGroup_->addButton(rb);
        funcRadios_.append(rb);
        lay->addWidget(rb);
        if (f.id == currentFuncId_) toCheck = rb;
    }
    lay->addStretch(1);
    if (!toCheck && !funcRadios_.isEmpty()) toCheck = funcRadios_.first();
    if (toCheck) {
        toCheck->setChecked(true);
        currentFuncId_ = toCheck->property("funcId").toString();
    } else {
        currentFuncId_.clear();
    }
    rebuildModifiers();
    updateVisibility();
    recompute();
}

void DirectPlotPanel::rebuildModifiers() {
    const DirectPlotFunction* f = findDirectPlotFunction(currentFuncId_);
    if (!f) return;
    if (!f->modifiers.contains(currentMod_)) currentMod_ = f->defaultModifier;
    for (QRadioButton* rb : modRadios_) {
        const auto m = static_cast<DirectPlotModifier>(rb->property("modifier").toInt());
        rb->setEnabled(f->modifiers.contains(m));
        rb->setChecked(m == currentMod_);
    }
}

void DirectPlotPanel::updateVisibility() {
    const DirectPlotFunction* f = findDirectPlotFunction(currentFuncId_);
    if (!f) return;
    targetEdit_->setEnabled(f->needsTarget);
    targetCombo_->setEnabled(f->needsTarget);
    quiet_ = true;
    targetCombo_->clear();
    if (f->needsTarget) {
        const QStringList hints = f->targetIsSource ? ctx_.sources : ctx_.nodes;
        if (!hints.isEmpty()) targetCombo_->addItems(hints);
    }
    if (f->id == QStringLiteral("stb_loop") || f->id == QStringLiteral("stb_pm") || f->id == QStringLiteral("stb_gm")) {
        if (targetEdit_->text().isEmpty()) targetEdit_->setText(QStringLiteral("loopgain"));
    } else if (f->id == QStringLiteral("vn_density") || f->id == QStringLiteral("vn_total")) {
        targetCombo_->addItems({QStringLiteral("out"), QStringLiteral("in")});
        if (targetEdit_->text().isEmpty()) targetEdit_->setText(QStringLiteral("out"));
    } else if (f->id == QStringLiteral("sp_noise")) {
        targetCombo_->addItems({QStringLiteral("nf"), QStringLiteral("nfmin"), QStringLiteral("rn"), QStringLiteral("sopt")});
        if (targetEdit_->text().isEmpty()) targetEdit_->setText(QStringLiteral("nf"));
    } else if (f->id == QStringLiteral("pz_all")) {
        targetCombo_->addItems({QStringLiteral("pole"), QStringLiteral("zero")});
        if (targetEdit_->text().isEmpty()) targetEdit_->setText(QStringLiteral("pole"));
    }
    quiet_ = false;

    secondRow_->setVisible(f->needsSecondTarget);
    portRow_->setVisible(f->needsPorts);
    harmRow_->setVisible(f->needsHarmonic || f->needsSideband);
    if (f->needsHarmonic || f->needsSideband) {
        quiet_ = true;
        harmList_->clear();
        const QList<int>& vals = f->needsHarmonic ? ctx_.harmonics : ctx_.sidebands;
        for (int v : vals) {
            auto* item = new QListWidgetItem(QString::number(v), harmList_);
            item->setData(Qt::UserRole, v);
        }
        if (harmList_->count() > 0) harmList_->setCurrentRow(0);
        quiet_ = false;
    }
    paramRow_->setVisible(f->needsParamA);
    if (f->needsParamA) {
        paramLabel_->setText(f->paramALabel + QStringLiteral(":"));
        if (paramEdit_->text().isEmpty()) paramEdit_->setText(fmtNum(f->paramADefault));
    }
    contourCheck_->setEnabled(f->supportsContour);
    if (!f->supportsContour) contourCheck_->setChecked(false);
}

DirectPlotRequest DirectPlotPanel::currentRequest() const {
    DirectPlotRequest r;
    r.analysisType = analysis();
    r.functionId = currentFuncId_;
    r.modifier = currentMod_;
    r.primaryTarget = targetEdit_->text().trimmed();
    r.secondaryTarget = secondEdit_->text().trimmed();
    r.portI = portI_->value();
    r.portJ = portJ_->value();
    if (QListWidgetItem* it = harmList_->currentItem()) {
        const DirectPlotFunction* f = findDirectPlotFunction(currentFuncId_);
        if (f && f->needsSideband) r.sideband = it->data(Qt::UserRole).toInt();
        else r.harmonic = it->data(Qt::UserRole).toInt();
    }
    bool ok = false;
    const double p = paramEdit_->text().trimmed().toDouble(&ok);
    const DirectPlotFunction* f = findDirectPlotFunction(currentFuncId_);
    r.paramA = ok ? p : (f ? f->paramADefault : 0.0);
    r.contour = contourCheck_->isChecked();
    DirectPlotMode m = DirectPlotMode::Append;
    parseDirectPlotMode(modeCombo_->currentData().toString(), &m);
    r.plotMode = m;
    r.outputName = outNameEdit_->text().trimmed();
    return r;
}

bool DirectPlotPanel::applyRequest(const DirectPlotRequest& req, QString* error) {
    QString e;
    if (!buildDirectPlotExpression(req, &e, error)) return false;
    setAnalysis(req.analysisType);
    currentFuncId_ = req.functionId;
    currentMod_ = req.modifier;
    for (QRadioButton* rb : funcRadios_) {
        if (rb->property("funcId").toString() == req.functionId) rb->setChecked(true);
    }
    rebuildModifiers();
    updateVisibility();
    targetEdit_->setText(req.primaryTarget);
    secondEdit_->setText(req.secondaryTarget);
    portI_->setValue(req.portI);
    portJ_->setValue(req.portJ);
    paramEdit_->setText(fmtNum(req.paramA));
    contourCheck_->setChecked(req.contour);
    const int mi = modeCombo_->findData(directPlotModeName(req.plotMode));
    if (mi >= 0) modeCombo_->setCurrentIndex(mi);
    outNameEdit_->setText(req.outputName);
    recompute();
    return true;
}

void DirectPlotPanel::recompute() {
    const DirectPlotRequest req = currentRequest();
    valid_ = buildDirectPlotExpression(req, &expr_, &error_);
    exprPreview_->setText(valid_ ? expr_ : QString());
    const Theme& t = Theme::current();
    if (valid_) {
        banner_->setText(QStringLiteral("Ready."));
        banner_->setStyleSheet(QStringLiteral("color: %1;").arg(t.pass.name()));
    } else {
        banner_->setText(error_);
        banner_->setStyleSheet(QStringLiteral("color: %1;").arg(t.fail.name()));
    }
    plotBtn_->setEnabled(valid_);
    addOutBtn_->setEnabled(valid_);
    copyBtn_->setEnabled(valid_);
    emit expressionChanged(expr_, valid_);
}

void DirectPlotPanel::applyTheme() {
    recompute();
}

QJsonObject DirectPlotPanel::stateJson() const {
    return QJsonObject{
        {QStringLiteral("valid"), valid_},
        {QStringLiteral("expression"), expr_},
        {QStringLiteral("error"), error_},
        {QStringLiteral("visible_functions"), QJsonArray::fromStringList(visibleFunctionIds())},
        {QStringLiteral("request"), currentRequest().toJson()},
    };
}

DirectPlotDialog::DirectPlotDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Direct Plot"));
    auto* lay = new QVBoxLayout(this);
    panel_ = new DirectPlotPanel(this);
    lay->addWidget(panel_, 1);
    auto* closeRow = new QHBoxLayout();
    closeRow->addStretch(1);
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    closeRow->addWidget(closeBtn);
    lay->addLayout(closeRow);
}

}  // namespace app
