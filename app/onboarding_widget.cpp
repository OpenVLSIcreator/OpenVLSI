#include "app/onboarding_widget.h"

#include "app/lessons.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace app {

namespace {

constexpr const char* kDismissKey = "onboarding/welcomeDismissed";

QFrame* makeCard(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("onboardingCard");
    f->setFrameShape(QFrame::StyledPanel);
    f->setStyleSheet(
        "#onboardingCard {"
        "  border: 1px solid rgba(128, 128, 128, 0.28);"
        "  border-radius: 8px;"
        "  background: rgba(128, 128, 128, 0.06);"
        "}");
    return f;
}

QPushButton* makeActionButton(const QString& text, const char* api, QWidget* parent, bool primary = false) {
    auto* b = new QPushButton(text, parent);
    b->setProperty("api", api);
    b->setCursor(Qt::PointingHandCursor);
    if (primary) {
        b->setStyleSheet(
            "QPushButton { padding: 5px 12px; border-radius: 5px; font-weight: 600;"
            "  background: #2563eb; color: #ffffff; border: 1px solid #1d4ed8; }"
            "QPushButton:hover { background: #1d4ed8; }");
    } else {
        b->setStyleSheet(
            "QPushButton { padding: 4px 10px; border-radius: 5px;"
            "  border: 1px solid rgba(128, 128, 128, 0.38); background: rgba(128, 128, 128, 0.08); }"
            "QPushButton:hover { background: rgba(128, 128, 128, 0.16); }");
    }
    return b;
}

QLabel* makeBadge(const QString& text, bool offline, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setStyleSheet(offline
        ? "QLabel { font-size: 11px; font-weight: 600; padding: 2px 7px; border-radius: 9px;"
          "  color: #15803d; background: rgba(34, 197, 94, 0.16); }"
        : "QLabel { font-size: 11px; font-weight: 600; padding: 2px 7px; border-radius: 9px;"
          "  color: #1d4ed8; background: rgba(59, 130, 246, 0.16); }");
    return l;
}

}  // namespace

OnboardingWidget::OnboardingWidget(Session& session, Lessons* lessons, QWidget* parent)
    : QWidget(parent), session_(session), lessons_(lessons) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    banner_ = qobject_cast<QFrame*>(buildWelcomeBanner());
    root->addWidget(banner_);
    root->addWidget(buildStartersSection());
    root->addWidget(buildReadinessCard());
    root->addWidget(buildTracksSection());

    feedback_ = new QLabel(this);
    feedback_->setWordWrap(true);
    feedback_->setProperty("role", "muted");
    feedback_->hide();
    root->addWidget(feedback_);
    root->addStretch(1);

    refresh();
}

QWidget* OnboardingWidget::buildWelcomeBanner() {
    auto* card = new QFrame(this);
    card->setObjectName("welcomeBanner");
    card->setStyleSheet(
        "#welcomeBanner {"
        "  border: 1px solid rgba(37, 99, 235, 0.45);"
        "  border-radius: 8px;"
        "  background: rgba(37, 99, 235, 0.09);"
        "}");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(12, 9, 12, 9);
    lay->setSpacing(4);

    auto* top = new QHBoxLayout;
    auto* title = new QLabel("Welcome to OpenVLSI", card);
    title->setStyleSheet("font-weight: 700; font-size: 14px;");
    top->addWidget(title);
    top->addStretch(1);
    auto* dismiss = makeActionButton("Dismiss", "ui_onboarding", card);
    connect(dismiss, &QPushButton::clicked, this, [this] { setBannerDismissed(true); });
    top->addWidget(dismiss);
    lay->addLayout(top);

    auto* body = new QLabel(
        "Pick a one-click starter project below to see live TreeSPICE waveforms or 3D SkyWater 130nm layouts right away, "
        "or start the interactive Academy walkthrough.",
        card);
    body->setWordWrap(true);
    lay->addWidget(body);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    auto* tour = makeActionButton("Start First Circuit Walkthrough", "lesson_start", card, true);
    connect(tour, &QPushButton::clicked, this, [this] {
        session_.call("lesson_start", {{"lesson", "inverter"}});
    });
    auto* quickSim = makeActionButton("Run 1-Click Analog Filter Bench", "starter_open", card);
    connect(quickSim, &QPushButton::clicked, this, [this] { openStarter("analog_rc_bench"); });
    actions->addWidget(tour);
    actions->addWidget(quickSim);
    actions->addStretch(1);
    lay->addLayout(actions);
    return card;
}

QWidget* OnboardingWidget::buildStartersSection() {
    auto* box = new QWidget(this);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    auto* hdr = new QLabel("Starter Projects", box);
    hdr->setProperty("role", "heading");
    lay->addWidget(hdr);

    struct StarterCardSpec {
        const char* id;
        const char* title;
        const char* badge;
        bool offline;
        const char* desc;
        const char* btn;
    };
    const StarterCardSpec specs[] = {
        {"analog_pex_crossprobe",
         "Closed-Loop Miller Op-Amp (Pre vs Post-PEX & 3-Way Cross-Probe)",
         "Works Offline",
         true,
         "Opens a 2-stage Miller op-amp schematic + matched Sky130 layout side-by-side with Pre vs Post-PEX TreeSPICE Bode overlay and live 3-way cross-probing.",
         "Open Closed-Loop Demo"},
        {"analog_rc_bench",
         "Analog RC Filter + TreeSPICE Bench",
         "Works Offline",
         true,
         "Draws a 15.9 MHz RC low-pass filter, runs ERC, configures ADE maestro, and plots live TreeSPICE waveforms.",
         "Open && Simulate"},
        {"layout_3d_starter",
         "SkyWater 130nm Metal Stackup & 3D EM",
         "Works Offline",
         true,
         "Draws a multi-layer SkyWater 130nm (li1 to met4) differential pair ready for 2D layout, 3D stackup, and 2D MoM E-field.",
         "Open Layout"},
        {"tinytapeout_sky130_dsp",
         "Tiny Tapeout SkyWater 130nm DSP",
         "RTL + Shuttle",
         false,
         "Stages a 1x1 Tiny Tapeout (161 x 111.52 um, zero met5) 4-tap folded FIR + PDM DAC Verilog design and project metadata.",
         "Stage RTL && Metadata"},
    };

    for (const auto& sp : specs) {
        auto* card = makeCard(box);
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(12, 10, 12, 10);
        cl->setSpacing(5);

        auto* row = new QHBoxLayout;
        auto* t = new QLabel(sp.title, card);
        t->setStyleSheet("font-weight: 600;");
        row->addWidget(t);
        row->addWidget(makeBadge(sp.badge, sp.offline, card));
        row->addStretch(1);
        auto* go = makeActionButton(sp.btn, "starter_open", card, QString::fromLatin1(sp.id) == "analog_pex_crossprobe");
        const QString id = QString::fromLatin1(sp.id);
        connect(go, &QPushButton::clicked, this, [this, id] { openStarter(id); });
        row->addWidget(go);
        cl->addLayout(row);

        auto* d = new QLabel(sp.desc, card);
        d->setWordWrap(true);
        d->setProperty("role", "muted");
        cl->addWidget(d);

        if (id == "layout_3d_starter") {
            auto* toolsRow = new QHBoxLayout;
            toolsRow->setSpacing(6);
            auto* b3d = makeActionButton("Open 2.5D / 3D Visualizer", "ui_layout_3d", card);
            connect(b3d, &QPushButton::clicked, this, [this] { session_.call("ui_layout_3d"); });
            auto* bphys = makeActionButton("Open Device Physics Visualizer", "ui_physics_visualizer", card);
            connect(bphys, &QPushButton::clicked, this, [this] { session_.call("ui_physics_visualizer"); });
            toolsRow->addWidget(b3d);
            toolsRow->addWidget(bphys);
            toolsRow->addStretch(1);
            cl->addLayout(toolsRow);
        }
        lay->addWidget(card);
    }
    return box;
}

QWidget* OnboardingWidget::buildReadinessCard() {
    auto* card = makeCard(this);
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(12, 10, 12, 10);
    lay->setSpacing(6);

    auto* top = new QHBoxLayout;
    auto* hdr = new QLabel("Environment Readiness", card);
    hdr->setStyleSheet("font-weight: 600;");
    top->addWidget(hdr);
    top->addStretch(1);
    auto* checkTools = makeActionButton("Inspect EDA Tools", "ui_help", card);
    connect(checkTools, &QPushButton::clicked, this, [this] { session_.call("ui_help", {{"topic", "tools"}}); });
    top->addWidget(checkTools);
    lay->addLayout(top);

    auto makeRow = [&](QLabel*& target) {
        target = new QLabel(card);
        target->setWordWrap(true);
        lay->addWidget(target);
    };
    makeRow(statusTreeSpice_);
    makeRow(statusKits_);
    makeRow(statusFlowTools_);
    makeRow(statusLessons_);
    return card;
}

QWidget* OnboardingWidget::buildTracksSection() {
    auto* box = new QWidget(this);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto* hdr = new QLabel("Interactive Academy Tracks", box);
    hdr->setProperty("role", "heading");
    lay->addWidget(hdr);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    const std::pair<QString, QString> tracks[] = {
        {"1. First Inverter && Amp", "inverter"},
        {"2. Manual Full-Custom SoC", "manual_soc_by_hand"},
        {"3. TreeSPICE Grad Math", "treespice_grad_mna_lu"},
    };
    for (const auto& tr : tracks) {
        const QString lessonId = tr.second;
        auto* b = makeActionButton(tr.first, "lesson_start", box);
        connect(b, &QPushButton::clicked, this, [this, lessonId] {
            session_.call("lesson_start", {{"lesson", lessonId}});
        });
        row->addWidget(b);
    }
    row->addStretch(1);
    lay->addLayout(row);
    return box;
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
    }
    feedback_->setText("Ready: " + out.value("title").toString());
    feedback_->show();
    refresh();
    emit starterLaunched(id, out);
}

void OnboardingWidget::refresh() {
    const cmd::Result res = session_.call("onboarding_status");
    if (!res.ok) return;
    const QJsonObject st = res.value.toObject();

    const bool tsOk = st.value("treespice_ready").toBool();
    statusTreeSpice_->setText(tsOk ? "[Ready] TreeSPICE simulator bundled and ready"
                                   : "[Missing] TreeSPICE executable not found beside app");

    QStringList kits;
    for (const auto& k : st.value("kits").toArray()) kits << k.toString();
    QStringList shuttles;
    for (const auto& s : st.value("shuttles").toArray()) shuttles << s.toString();
    statusKits_->setText(QString("[Ready] %1 built-in PDK kits (%2) and %3 shuttle specs")
                             .arg(kits.size())
                             .arg(kits.join(", "))
                             .arg(shuttles.size()));

    const int readyTools = st.value("flow_tools_ready").toInt();
    const int totalTools = st.value("flow_tools_total").toInt(5);
    if (readyTools == totalTools) {
        statusFlowTools_->setText(QString("[Ready] Digital RTL-to-GDSII toolchain detected (%1/%2: Yosys, OpenROAD, KLayout, Verilator, Icarus)")
                                      .arg(readyTools)
                                      .arg(totalTools));
    } else {
        statusFlowTools_->setText(QString("[Optional] Digital flow tools detected: %1/%2 (run scripts/setup_eda_tools.sh to enable RTL-to-GDSII and KLayout DRC/LVS)")
                                      .arg(readyTools)
                                      .arg(totalTools));
    }

    int doneLessons = 0, totalLessons = 0;
    if (lessons_) {
        const QJsonArray list = lessons_->list();
        totalLessons = list.size();
        for (const auto& v : list)
            if (v.toObject().value("done").toBool()) ++doneLessons;
    }
    statusLessons_->setText(QString("[Academy] %1 / %2 interactive lessons completed").arg(doneLessons).arg(totalLessons));

    const bool showBanner = !bannerDismissed() && st.value("empty_workspace").toBool();
    banner_->setVisible(showBanner);
}

void OnboardingWidget::setBannerDismissed(bool dismissed) {
    QSettings().setValue(kDismissKey, dismissed);
    banner_->setVisible(!dismissed);
}

bool OnboardingWidget::bannerDismissed() const {
    return QSettings().value(kDismissKey, false).toBool();
}

}  // namespace app
