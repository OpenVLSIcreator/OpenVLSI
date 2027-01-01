#include "app/onboarding_widget.h"

#include "app/lessons.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QVBoxLayout>

namespace app {

namespace {

constexpr const char* kDismissKey = "onboarding/welcomeDismissed";

// A text over several lines that keeps the height they take: a layout in a scroll area asks for one line's
class Words : public QLabel {
public:
    Words(const QString& text, QWidget* parent) : QLabel(text, parent) {
        setWordWrap(true);
        setProperty("role", "muted");
    }
    void resizeEvent(QResizeEvent* e) override {
        QLabel::resizeEvent(e);
        setMinimumHeight(0);  // (which heightForWidth counts too)
        setMinimumHeight(heightForWidth(width()));
    }
};

// One thing to open: its name, and under it what it is
QPushButton* row(QVBoxLayout* in, QWidget* parent, const QString& title, const QString& about, const char* api) {
    auto* name = new QPushButton(QString(title).replace("&", "&&"), parent);
    name->setObjectName("linkButton");
    name->setProperty("api", api);
    name->setCursor(Qt::PointingHandCursor);
    name->setToolTip(about);
    in->addWidget(name, 0, Qt::AlignLeft);
    in->addWidget(new Words(about, parent));
    in->addSpacing(8);
    return name;
}
}  // namespace

QVBoxLayout* OnboardingWidget::section(const QString& title) {
    auto* box = new QWidget(this);
    auto* in = new QVBoxLayout(box);
    in->setContentsMargins(0, 0, 0, 6);
    in->setSpacing(1);
    auto* head = new QLabel(title, box);
    head->setProperty("role", "heading");
    in->addWidget(head);
    layout()->addWidget(box);
    return in;
}

OnboardingWidget::OnboardingWidget(Session& session, Lessons* lessons, QWidget* parent) : QWidget(parent), session_(session), lessons_(lessons) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    banner_ = new QWidget(this);
    auto* welcome = new QHBoxLayout(banner_);
    welcome->setContentsMargins(0, 0, 0, 6);
    welcome->addWidget(new Words("New here? The first lesson takes twenty minutes: two transistors drawn, simulated and timed.", banner_), 1);
    auto* begin = new QPushButton("Start it", banner_);
    begin->setDefault(true);
    begin->setProperty("api", "lesson_start");
    connect(begin, &QPushButton::clicked, this, [this] { session_.call("lesson_start", {{"lesson", "inverter"}}); });
    auto* later = new QPushButton("Not now", banner_);
    later->setProperty("api", "ui_onboarding");
    connect(later, &QPushButton::clicked, this, [this] { setBannerDismissed(true); });
    welcome->addWidget(begin);
    welcome->addWidget(later);
    root->addWidget(banner_);

    auto* examples = section("Examples");
    for (const auto& v : session_.look("starter_list").value.toArray()) {
        const QJsonObject e = v.toObject();
        connect(row(examples, this, e["title"].toString(), e["summary"].toString(), "starter_open"), &QPushButton::clicked, this, [this, id = e["id"].toString()] { openStarter(id); });
    }
    first_ = section("Learn by doing");
    further_ = section("Further lessons");
    auto* here = section("This computer");
    computer_ = new Words("", this);
    here->addWidget(computer_);

    feedback_ = new Words("", this);
    feedback_->hide();
    root->addWidget(feedback_);
    root->addStretch(1);
    refresh();
}

void OnboardingWidget::openStarter(const QString& id) {
    feedback_->hide();
    const cmd::Result r = session_.call("starter_open", {{"starter", id}});
    if (!r.ok) {
        feedback_->setText("Could not open starter: " + r.error);
        feedback_->show();
        return;
    }
    const QJsonObject out = r.value.toObject();
    const QString openView = out.value("open_view").toString();
    if (!openView.isEmpty()) {
        const QStringList parts = openView.split('/');
        if (parts.size() == 3) {
            session_.call("editor_open", {{"library", parts[0]}, {"cell", parts[1]}, {"view", parts[2]}});
            if (parts[2] == "layout") {
                session_.call("layout_view_fit", {{"library", parts[0]}, {"cell", parts[1]}, {"view", parts[2]}});
            }
        }
    }
    if (id == "analog_rc_bench") {
        const QString runDir = out.value("simulation").toObject().value("run").toString();
        if (!runDir.isEmpty()) {
            session_.call("waveform_plot", {{"run", runDir}, {"expression", "VT(in)"}});
            session_.call("waveform_plot", {{"run", runDir}, {"expression", "VT(out)"}});
            session_.call("waveform_fit", {{"run", runDir}});
        }
    } else if (id == "analog_pex_crossprobe") {
        // Open Schematic on the left, Layout on the right split, plus Pre vs Post-PEX Bode overlay & cross-probe vout
        session_.call("editor_open", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"view", "layout"}});
        session_.call("ui_split_view", {{"tab", "miller_amp layout"}, {"side", "right"}});
        const QString preDir = out.value("simulation").toObject().value("run").toString();
        const QString postDir = out.value("post_pex_simulation").toObject().value("run").toString();
        if (!preDir.isEmpty()) {
            session_.call("waveform_open", {{"run", preDir}});
            session_.call("waveform_plot", {{"run", preDir}, {"expression", "dB20(VF(\"vout\"))"}});
            session_.call("waveform_plot", {{"run", preDir}, {"expression", "phase(VF(\"vout\"))"}});
            if (!postDir.isEmpty()) {
                session_.call("waveform_overlay", {{"run", preDir}, {"add", postDir}});
            }
            session_.call("waveform_fit", {{"run", preDir}});
            session_.call("ui_split_view", {{"tab", "miller_amp"}, {"side", "right"}});
        }
        session_.call("editor_open", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"view", "schematic"}});
        session_.call("cross_probe", {{"library", "starter_pex"}, {"cell", "miller_amp"}, {"net", "vout"}, {"open", false}});
    } else if (id == "tinytapeout_sky130_dsp") {
        session_.call("ui_stage", {{"stage", "rtl"}});
        session_.call("rtl_open", {{"file", out.value("rtl")}, {"design", out.value("design")}});
    }
    feedback_->setText("Ready: " + out.value("title").toString());
    feedback_->show();
    refresh();
    emit starterLaunched(id, out);
}

void OnboardingWidget::refresh() {
    const cmd::Result res = session_.look("onboarding_status");
    if (!res.ok) return;
    const QJsonObject st = res.value.toObject();

    if (lessons_) {
        for (QVBoxLayout* in : {first_, further_})
            while (in->count() > 1) {  // all but the heading
                QLayoutItem* gone = in->takeAt(1);
                if (QWidget* w = gone->widget()) w->hide(), w->deleteLater();
                delete gone;
            }
        static const QRegularExpression marked("\\[\\[(?:[^\\]|]*\\|)?([^\\]]+)\\]\\]");  // [[word|as written]]
        for (const auto& v : lessons_->list()) {
            const QJsonObject l = v.toObject();
            const QString far = l["done"].toBool() ? QString("Done.") : l["begun"].toBool() ? QString("At step %1 of %2.").arg(l["step"].toInt() + 1).arg(l["steps"].toInt()) : QString("%1 minutes.").arg(l["minutes"].toInt());
            QVBoxLayout* in = l["track"] == "foundations" ? first_ : further_;
            connect(row(in, this, l["title"].toString(), l["about"].toString().replace(marked, "\\1") + " " + far, "lesson_start"), &QPushButton::clicked, this,
                    [this, id = l["lesson"].toString()] { session_.call("lesson_start", {{"lesson", id}}); });
        }
    }

    QStringList lacks;
    if (!st["treespice_ready"].toBool()) lacks << "TreeSPICE is not beside the app: nothing can be simulated.";
    const int tools = st["flow_tools_ready"].toInt(), all = st["flow_tools_total"].toInt(5);
    if (tools < all) lacks << QString("%1 of the %2 tools that turn Verilog into a chip and check a layout are here. scripts/setup_eda_tools.sh brings the others.").arg(tools).arg(all);
    computer_->setText(lacks.isEmpty() ? QString("Everything is here: the simulator, %1 processes, and the tools that build and check a chip.").arg(st["kits"].toArray().size()) : lacks.join(" "));

    banner_->setVisible(!bannerDismissed() && st["empty_workspace"].toBool());
}

void OnboardingWidget::setBannerDismissed(bool dismissed) {
    QSettings().setValue(kDismissKey, dismissed);
    banner_->setVisible(!dismissed);
}

bool OnboardingWidget::bannerDismissed() const {
    return QSettings().value(kDismissKey, false).toBool();
}

}  // namespace app
