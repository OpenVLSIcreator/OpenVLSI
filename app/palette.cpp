#include "app/palette.h"

#include "app/icons.h"
#include "app/theme.h"

#include <QComboBox>
#include <QScreen>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScrollArea>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStringListModel>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>

namespace app {

int fuzzyScore(const QString& query, const QString& text) {
    if (query.isEmpty()) return 0;
    int score = 0, at = 0, run = 0;
    for (const QChar q : query) {
        if (q.isSpace()) continue;
        const int hit = text.indexOf(q, at, Qt::CaseInsensitive);
        if (hit < 0) return -1;
        run = hit == at ? run + 1 : 0;
        score += 1 + 3 * run;
        if (hit == 0 || !text[hit - 1].isLetterOrNumber()) score += 6;
        at = hit + 1;
    }
    return score;
}

namespace {

constexpr int kBadgeRole = Qt::UserRole + 1;
constexpr int kDetailRole = Qt::UserRole + 2;
constexpr int kCategoryRole = Qt::UserRole + 3;

ChoiceSource& choiceSource() {
    static ChoiceSource source;
    return source;
}

QColor badgeColor(const QString& category, const Theme& t) {
    if (category == "command") return t.via;
    if (category == "view") return t.pass;
    if (category == "object") return t.warn;
    if (category == "doc") return t.muted;
    return t.ink;  // setting
}

bool categoryMatchesPrefix(CommandPalette::Category cat, const QString& prefix) {
    if (prefix.isEmpty()) return true;
    if (prefix == ">") return cat == CommandPalette::Category::Command;
    if (prefix == "@") return cat == CommandPalette::Category::View || cat == CommandPalette::Category::Object;
    if (prefix == "?") return cat == CommandPalette::Category::Doc;
    if (prefix == "#") return cat == CommandPalette::Category::Setting;
    return true;
}

struct ParsedQuery {
    QString prefix;
    QString text;
};

ParsedQuery parseQuery(const QString& raw) {
    const QString trimmed = raw.trimmed();
    if (!trimmed.isEmpty()) {
        const QChar first = trimmed[0];
        if (first == '>' || first == '@' || first == '?' || first == '#')
            return {QString(first), trimmed.mid(1).trimmed()};
    }
    return {{}, trimmed};
}

// matchKind: 4 exact title, 3 title prefix, 2 title substring, 1 title fuzzy, 0 detail/category match, -1 no match
struct Rank {
    int matchKind = -1;
    int score = -1;
    int titleLen = 0;
    size_t index = 0;
};

Rank scoreEntry(const QString& needle, const CommandPalette::Entry& entry, CommandPalette::Category cat) {
    if (needle.isEmpty()) return {0, 0, (int)entry.title.size(), 0};
    const int titleFuzzy = fuzzyScore(needle, entry.title);
    if (titleFuzzy >= 0) {
        int kind = 1;
        if (entry.title.compare(needle, Qt::CaseInsensitive) == 0) kind = 4;
        else if (entry.title.startsWith(needle, Qt::CaseInsensitive)) kind = 3;
        else if (entry.title.contains(needle, Qt::CaseInsensitive)) kind = 2;
        return {kind, titleFuzzy + 100, (int)entry.title.size(), 0};
    }
    const int detailFuzzy = fuzzyScore(needle, entry.detail);
    if (detailFuzzy >= 0) {
        const int bonus = entry.detail.contains(needle, Qt::CaseInsensitive) ? 40 : 0;
        return {0, detailFuzzy + bonus, (int)entry.title.size(), 0};
    }
    const QString catName = CommandPalette::categoryName(cat);
    const QString catLabel = CommandPalette::categoryLabel(cat);
    if (catName.startsWith(needle, Qt::CaseInsensitive) || catLabel.startsWith(needle, Qt::CaseInsensitive))
        return {0, 10, (int)entry.title.size(), 0};
    return {};
}

class PaletteRowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return {option.rect.width() > 0 ? option.rect.width() : 600, 44};
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const Theme& t = Theme::current();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const QRect r = option.rect;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (selected) p->fillRect(r, t.via);
        else if (hovered) p->fillRect(r, t.raised);

        const int padX = 12;
        const int iconSize = 16;
        const int topY = r.top() + 5;
        const int rowH = 18;

        const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const QRect iconRect(r.left() + padX, topY + (rowH - iconSize) / 2, iconSize, iconSize);
        if (!icon.isNull()) icon.paint(p, iconRect, Qt::AlignCenter, selected ? QIcon::Active : QIcon::Normal);

        const QString badge = index.data(kBadgeRole).toString();
        const QString category = index.data(kCategoryRole).toString();
        QFont badgeFont = option.font;
        badgeFont.setPointSizeF(std::max(9.0, option.font.pointSizeF() > 0 ? option.font.pointSizeF() - 2.0 : 10.0));
        badgeFont.setWeight(QFont::Medium);
        const QFontMetrics badgeFm(badgeFont);
        const int badgePadX = 6;
        const int badgeW = badge.isEmpty() ? 0 : badgeFm.horizontalAdvance(badge) + 2 * badgePadX;
        const int badgeH = badgeFm.height() + 2;
        const QRect badgeRect(r.right() - padX - badgeW, topY + (rowH - badgeH) / 2, badgeW, badgeH);

        if (!badge.isEmpty()) {
            const QColor accent = badgeColor(category, t);
            QColor bg = accent;
            QColor border = accent;
            QColor text = t.dark ? accent.lighter(120) : accent.darker(125);
            if (selected) {
                bg = t.viaInk;
                bg.setAlpha(30);
                border = t.viaInk;
                border.setAlpha(150);
                text = t.viaInk;
            } else {
                bg.setAlpha(t.dark ? 40 : 26);
                border.setAlpha(t.dark ? 115 : 90);
                if (category == "doc" || category == "setting") text = category == "doc" ? t.muted : t.ink;
            }
            p->setBrush(bg);
            p->setPen(QPen(border, 1));
            p->drawRoundedRect(QRectF(badgeRect).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            p->setFont(badgeFont);
            p->setPen(text);
            p->drawText(badgeRect, Qt::AlignCenter, badge);
        }

        const int textLeft = iconRect.right() + 9;
        const int titleRight = badge.isEmpty() ? r.right() - padX : badgeRect.left() - 8;
        QFont titleFont = option.font;
        titleFont.setWeight(QFont::DemiBold);
        const QFontMetrics titleFm(titleFont);
        const QString title = titleFm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, std::max(0, titleRight - textLeft));
        p->setFont(titleFont);
        p->setPen(selected ? t.viaInk : t.ink);
        p->drawText(QRect(textLeft, topY, std::max(0, titleRight - textLeft), rowH), Qt::AlignLeft | Qt::AlignVCenter, title);

        const QString rawDetail = index.data(kDetailRole).toString();
        if (!rawDetail.isEmpty()) {
            QFont detailFont = option.font;
            detailFont.setPointSizeF(std::max(9.0, option.font.pointSizeF() > 0 ? option.font.pointSizeF() - 1.5 : 10.5));
            const QFontMetrics detailFm(detailFont);
            const int detailW = std::max(0, r.right() - padX - textLeft);
            const QString detail = detailFm.elidedText(rawDetail, Qt::ElideRight, detailW);
            QColor detailColor = selected ? t.viaInk : t.muted;
            if (selected) detailColor.setAlpha(215);
            p->setFont(detailFont);
            p->setPen(detailColor);
            p->drawText(QRect(textLeft, topY + rowH + 1, detailW, r.bottom() - (topY + rowH + 3)), Qt::AlignLeft | Qt::AlignVCenter, detail);
        }

        p->restore();
    }
};

}  // namespace

void CommandForm::setChoiceSource(ChoiceSource source) { choiceSource() = std::move(source); }

QJsonObject CommandForm::current() const {
    QJsonObject out;
    for (const auto& f : fields_) {
        if (auto* combo = qobject_cast<QComboBox*>(f.widget)) out[f.name] = combo->currentText();
        else if (auto* line = qobject_cast<QLineEdit*>(f.widget)) out[f.name] = line->text().trimmed();
    }
    return out;
}

// A value into a field: a list field adds one, another takes it
static void taken(QLineEdit* line, bool list, const QString& value) {
    if (!list) return line->setText(value);
    QJsonArray items = QJsonDocument::fromJson(line->text().toUtf8()).array();
    items.append(value);
    line->setText(QString::fromUtf8(QJsonDocument(items).toJson(QJsonDocument::Compact)));
}

void CommandForm::browse(QLineEdit* line, const QString& name, bool list, bool folder) {
    const QString at = QFileInfo(line->text()).exists() ? line->text() : QString();
    const QString got = folder ? QFileDialog::getExistingDirectory(this, name, at) : QFileDialog::getOpenFileName(this, name, at);
    if (!got.isEmpty()) taken(line, list, got);
}

// A field's right-click menu: its edits, then the workspace's values for it (a list field adds one; another field takes it), and
// Browse… for a file or folder
void CommandForm::offer(QLineEdit* line, const QString& name, const QString& type, const QJsonObject& schema, const QPoint& at) {
    QMenu* menu = line->createStandardContextMenu();
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const FieldChoices choices = choiceSource() ? choiceSource()(command_.name, name, schema, current()) : FieldChoices{};
    const bool list = type == "array";
    const auto put = [line, list](const QString& value) { taken(line, list, value); };
    if (!choices.values.isEmpty() || choices.file || choices.folder) menu->addSeparator();
    if (choices.file || choices.folder)
        menu->addAction(list ? "Add File…" : "Browse…", this, [this, line, list, choices, name] { browse(line, name, list, choices.folder); });
    // ponytail: the first 300 values; a long list (a PDK library's cells) is typed with completion instead
    QMenu* into = choices.values.size() > 25 ? menu->addMenu(list ? "Add" : "Choose") : menu;
    for (const QString& v : choices.values.mid(0, 300)) into->addAction(v, this, [put, v] { put(v); });
    menu->popup(line->mapToGlobal(at));
}

// A parameter's name as a field's title: master_library, masterLibrary -> Master library
static QString titled(const QString& name) {
    QString out;
    for (const QChar ch : name) out += ch == '_' ? QString(' ') : ch.isUpper() && !out.isEmpty() ? QString(" ") + ch.toLower() : QString(ch);
    if (!out.isEmpty()) out[0] = out[0].toUpper();
    static const QRegularExpression letters(R"(\b(osdi|pdk|gds|dut|drc|lvs|erc|rtl|sdc|lef|def|cdl|sdf|spef|vcd|pvt|id)\b)", QRegularExpression::CaseInsensitiveOption);
    QStringList words = out.split(' ');
    for (QString& w : words) if (letters.match(w).hasMatch()) w = w.toUpper();
    static const QStringList units = {"s", "ms", "ns", "ps", "um", "pf", "ff", "v", "mhz", "ghz", "hz", "c"};
    static const QStringList written = {"s", "ms", "ns", "ps", "µm", "pF", "fF", "V", "MHz", "GHz", "Hz", "°C"};
    if (const int unit = words.size() > 1 ? (int)units.indexOf(words.last()) : -1; unit >= 0) words.last() = "(" + written[unit] + ")";
    return words.join(' ');
}

// What a command does, without what it returns to a script: its first sentence. The whole is the label's tip
static QString inShort(const QString& description) {
    static const QRegularExpression end(R"(\.\s+(?=[A-Z])|;\s+[Rr]eturns\b)");
    const auto m = end.match(description);
    return m.hasMatch() ? description.left(m.capturedStart()) + "." : description;
}

// A list whose first choice is none says so, as a text field does
static void unset(QComboBox* box, const QString& said) {
    box->setPlaceholderText(said);
    const auto none = [box] { if (box->currentText().isEmpty() && box->currentIndex() >= 0) box->setCurrentIndex(-1); };
    QObject::connect(box, &QComboBox::currentIndexChanged, box, none);
    none();
}

CommandForm::CommandForm(const cmd::Command& c, const QJsonObject& prefill, QWidget* parent) : QDialog(parent), command_(c) {
    setWindowTitle(titled(c.name));
    setProperty("command", c.name);
    layout_ = new QVBoxLayout(this);
    auto* about = new QLabel(inShort(c.description), this);
    about->setToolTip(c.description);
    about->setWordWrap(true);
    about->setProperty("role", "muted");
    layout_->addWidget(about);
    auto* held = new QWidget;  // the fields, which scroll when there are more than fit
    auto* form = new QFormLayout(held);
    form->setContentsMargins(0, 0, 0, 0);
    const QJsonObject props = c.params.value("properties").toObject();
    const QJsonArray required = c.params.value("required").toArray();
    QStringList names = props.keys();
    names.removeAll("wait");  // the window never waits: what takes long goes to the background
    static const QStringList first = {"library", "cell", "view", "design", "name"};
    const auto place = [&](const QString& n) { return (required.contains(n) || n == "view" ? 0 : 100) + (first.contains(n) ? (int)first.indexOf(n) : 50); };
    std::stable_sort(names.begin(), names.end(), [&](const QString& a, const QString& b) { return place(a) < place(b); });
    for (const QString& name : names) {
        const QJsonObject schema = props.value(name).toObject();
        const QString type = schema.value("type").toString();
        QWidget* w;
        QStringList pick;
        for (const auto& v : schema.value("enum").toArray()) pick << v.toString();
        QStringList offers;
        for (const auto& v : schema.value("x-offers").toArray()) offers << v.toString();
        QPushButton* beside = nullptr;
        if (schema.value("x-choices").toBool() && choiceSource()) pick = choiceSource()(c.name, name, schema, prefill).values;
        if (!pick.isEmpty()) {
            auto* box = new QComboBox(this);
            if (!required.contains(name)) box->addItem(QString());
            box->addItems(pick);
            if (prefill.contains(name)) box->setCurrentText(prefill.value(name).toString());
            w = box;
            if (!required.contains(name)) unset(box, "optional");
        } else if (!offers.isEmpty()) {  // the usual ones, and any other typed
            auto* box = new QComboBox(this);
            box->setEditable(true);
            box->addItems(offers);
            box->setCurrentText(prefill.contains(name) ? prefill.value(name).toString() : required.contains(name) ? offers[0] : QString());
            if (!required.contains(name)) box->lineEdit()->setPlaceholderText("optional");
            w = box;
        } else if (type == "boolean") {
            // Blank: the command's own default (a box that sends nothing unchecked could never say false to a default of true)
            auto* box = new QComboBox(this);
            box->addItems({QString(), "true", "false"});
            if (prefill.value(name).isBool()) box->setCurrentText(prefill.value(name).toBool() ? "true" : "false");
            box->setProperty("boolean", true);
            unset(box, "default");
            w = box;
        } else {
            auto* line = new QLineEdit(this);
            const QJsonValue pre = prefill.value(name);
            if (pre.isString()) line->setText(pre.toString());
            else if (pre.isDouble()) line->setText(QString::number(pre.toDouble()));
            else if (pre.isArray()) line->setText(QString::fromUtf8(QJsonDocument(pre.toArray()).toJson(QJsonDocument::Compact)));
            else if (pre.isObject()) line->setText(QString::fromUtf8(QJsonDocument(pre.toObject()).toJson(QJsonDocument::Compact)));
            line->setPlaceholderText(required.contains(name) ? QString() : "optional");
            // Its choices on a right click, and as completion while typing
            line->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(line, &QWidget::customContextMenuRequested, this, [this, line, name, type, schema](const QPoint& at) { offer(line, name, type, schema, at); });
            auto* complete = new QCompleter(this);
            complete->setCaseSensitivity(Qt::CaseInsensitive);
            complete->setFilterMode(Qt::MatchContains);
            line->setCompleter(complete);
            connect(line, &QLineEdit::textEdited, this, [this, complete, name, type, schema] {
                if (type == "array" || type == "object" || !choiceSource()) return;
                const QStringList values = choiceSource()(command_.name, name, schema, current()).values;
                if (auto* m = qobject_cast<QStringListModel*>(complete->model())) m->setStringList(values);
                else complete->setModel(new QStringListModel(values, complete));
            });
            const FieldChoices known = choiceSource() ? choiceSource()(c.name, name, schema, prefill) : FieldChoices{};
            if (known.file || known.folder || !known.values.isEmpty()) {
                beside = new QPushButton(known.values.isEmpty() ? (type == "array" ? "Add File…" : "Browse…") : "Choose…", this);
                beside->setAccessibleName(beside->text() + " " + name);
                beside->setAutoDefault(false);
                connect(beside, &QPushButton::clicked, this, [this, line, name, type, schema] {
                    const FieldChoices now = choiceSource()(command_.name, name, schema, current());
                    if (now.values.isEmpty() && (now.file || now.folder)) browse(line, name, type == "array", now.folder);
                    else offer(line, name, type, schema, QPoint(0, line->height()));
                });
            }
            w = line;
        }
        w->setToolTip(schema.value("description").toString());
        w->setAccessibleName(name);  // a form's field is found by its parameter's name (ui_locate field)
        w->setMinimumWidth(320);
        if (beside) {
            auto* row = new QHBoxLayout;
            row->addWidget(w, 1);
            row->addWidget(beside);
            form->addRow(titled(name), row);
        } else {
            form->addRow(titled(name), w);
        }
        if (const QString d = schema.value("description").toString(); !d.isEmpty()) {
            auto* hint = new QLabel(d, this);
            hint->setWordWrap(true);
            hint->setProperty("role", "muted");
            form->addRow(QString(), hint);
        }
        fields_.push_back({name, type, w});
        if (auto* combo = qobject_cast<QComboBox*>(w)) {
            connect(combo, &QComboBox::currentTextChanged, this, &CommandForm::fieldsChanged);
            connect(combo, &QComboBox::currentIndexChanged, this, &CommandForm::fieldsChanged);
        } else if (auto* line = qobject_cast<QLineEdit*>(w)) {
            connect(line, &QLineEdit::textChanged, this, &CommandForm::fieldsChanged);
        }
    }
    auto* room = new QScrollArea(this);
    room->setFrameShape(QFrame::NoFrame);
    room->setWidgetResizable(true);
    room->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    room->viewport()->setAutoFillBackground(false);
    held->setAutoFillBackground(false);
    room->setWidget(held);
    const int wide = std::max(460, held->sizeHint().width()), tall = form->totalHeightForWidth(wide);
    room->setMinimumSize(wide + room->verticalScrollBar()->sizeHint().width(), std::min(tall, screen()->availableGeometry().height() * 6 / 10));
    layout_->addWidget(room, 1);
    about->setMinimumHeight(about->heightForWidth(room->minimumWidth()));
    problem_ = new QLabel(this);
    problem_->setWordWrap(true);
    problem_->setProperty("role", "error");
    problem_->setAccessibleName("What is wrong");
    problem_->hide();
    layout_->addWidget(problem_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText("Run");
    layout_->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
        QJsonObject args;
        QString error;
        if (arguments(&args, &error) && run_) error = run_(args);
        if (error.isEmpty()) return accept();
        problem_->setText(error);
        problem_->show();
    });
}

void CommandForm::setFooterWidget(QWidget* footer) {
    if (footer_ == footer) return;
    if (footer_) {
        layout_->removeWidget(footer_);
        footer_->deleteLater();
        footer_ = nullptr;
    }
    if (!footer) return;
    footer_ = footer;
    footer_->setParent(this);
    layout_->insertWidget(layout_->indexOf(buttons_), footer_);
}

QWidget* CommandForm::field(const QString& name) const {
    for (const auto& f : fields_) if (f.name == name) return f.widget;
    return nullptr;
}

QJsonObject CommandForm::previewArguments() const {
    QJsonObject args;
    for (const auto& f : fields_) {
        if (auto* combo = qobject_cast<QComboBox*>(f.widget)) {
            const QString text = combo->currentText();
            if (text.isEmpty()) continue;
            if (combo->property("boolean").toBool()) args[f.name] = text == "true";
            else args[f.name] = text;
            continue;
        }
        const QString text = static_cast<QLineEdit*>(f.widget)->text().trimmed();
        if (text.isEmpty()) continue;
        if (f.type == "integer" || f.type == "number") {
            bool ok = false;
            const double v = text.toDouble(&ok);
            args[f.name] = ok ? QJsonValue(v) : QJsonValue(text);
        } else if (f.type == "array" || f.type == "object") {
            QJsonParseError e;
            const QJsonDocument d = QJsonDocument::fromJson(text.toUtf8(), &e);
            if (e.error == QJsonParseError::NoError && (d.isArray() || d.isObject()))
                args[f.name] = d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
            else
                args[f.name] = text;
        } else if (f.type.isEmpty()) {
            const QJsonDocument d = QJsonDocument::fromJson("[" + text.toUtf8() + "]");
            args[f.name] = d.isArray() && d.array().size() == 1 ? QJsonValue(d.array().at(0)) : QJsonValue(text);
        } else {
            args[f.name] = text;
        }
    }
    return args;
}

bool CommandForm::arguments(QJsonObject* out, QString* error) const {
    QJsonObject args;
    for (const auto& f : fields_) {
        if (auto* combo = qobject_cast<QComboBox*>(f.widget)) {
            if (combo->property("boolean").toBool()) {
                if (!combo->currentText().isEmpty()) args[f.name] = combo->currentText() == "true";
            } else if (!combo->currentText().isEmpty()) {
                args[f.name] = combo->currentText();
            }
            continue;
        }
        const QString text = static_cast<QLineEdit*>(f.widget)->text().trimmed();
        if (text.isEmpty()) continue;
        if (f.type == "integer" || f.type == "number") {
            bool ok = false;
            const double v = text.toDouble(&ok);
            if (!ok) { *error = f.name + ": \"" + text + "\" is not a number"; return false; }
            args[f.name] = v;
        } else if (f.type == "array" || f.type == "object") {
            QJsonParseError e;
            const QJsonDocument d = QJsonDocument::fromJson(text.toUtf8(), &e);
            if (e.error != QJsonParseError::NoError) { *error = f.name + ": not JSON: " + e.errorString(); return false; }
            if (d.isArray()) args[f.name] = d.array(); else args[f.name] = d.object();
        } else if (f.type.isEmpty()) {  // any kind of value: JSON where it is, else the text itself
            const QJsonDocument d = QJsonDocument::fromJson("[" + text.toUtf8() + "]");
            args[f.name] = d.isArray() && d.array().size() == 1 ? QJsonValue(d.array().at(0)) : QJsonValue(text);
        } else {
            args[f.name] = text;
        }
    }
    const QString bad = cmd::validate(command_.params, args);
    if (!bad.isEmpty()) { *error = bad; return false; }
    *out = args;
    return true;
}

CommandPalette::Category CommandPalette::resolveCategory(const Entry& entry) {
    if (entry.category != Category::Auto) return entry.category;
    static const QStringList viewIcons = {"schematic", "symbol", "maestro", "layout", "verifier", "config", "extracted",
                                          "veriloga", "view", "waveform", "rtl", "implement", "verify", "test"};
    static const QStringList objectIcons = {"library", "cell", "object"};
    static const QStringList docIcons = {"doc", "docs", "help", "lesson"};
    static const QStringList settingIcons = {"setting", "settings", "theme", "options"};
    if (viewIcons.contains(entry.icon)) return Category::View;
    if (objectIcons.contains(entry.icon)) return Category::Object;
    if (docIcons.contains(entry.icon)) return Category::Doc;
    if (settingIcons.contains(entry.icon)) return Category::Setting;
    return Category::Command;
}

QString CommandPalette::categoryName(Category category) {
    switch (category) {
    case Category::View: return "view";
    case Category::Object: return "object";
    case Category::Doc: return "doc";
    case Category::Setting: return "setting";
    case Category::Auto:
    case Category::Command:
    default: return "command";
    }
}

QString CommandPalette::categoryLabel(Category category) {
    switch (category) {
    case Category::View: return "View";
    case Category::Object: return "Object";
    case Category::Doc: return "Doc";
    case Category::Setting: return "Setting";
    case Category::Auto:
    case Category::Command:
    default: return "Command";
    }
}

CommandPalette::CommandPalette(std::vector<Entry> entries, QWidget* parent)
    : QDialog(parent, Qt::Popup | Qt::FramelessWindowHint), entries_(std::move(entries)) {
    setAttribute(Qt::WA_TranslucentBackground);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* frame = new QFrame(this);
    frame->setObjectName("palette");
    outer->addWidget(frame);
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(1, 1, 1, 6);
    layout->setSpacing(0);
    query_ = new QLineEdit(frame);
    query_->setPlaceholderText("Find a command, view, object, doc, or setting (> @ ? #)");
    list_ = new QListWidget(frame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setIconSize({16, 16});
    list_->setUniformItemSizes(true);
    list_->setMouseTracking(true);
    list_->setItemDelegate(new PaletteRowDelegate(list_));
    hint_ = new QLabel(frame);
    hint_->setProperty("role", "muted");
    hint_->setContentsMargins(12, 4, 12, 0);
    QFont hintFont = hint_->font();
    hintFont.setPointSizeF(std::max(9.0, hintFont.pointSizeF() > 0 ? hintFont.pointSizeF() - 2.0 : 10.0));
    hint_->setFont(hintFont);
    layout->addWidget(query_);
    layout->addWidget(list_, 1);
    layout->addWidget(hint_);
    resize(640, 420);
    query_->installEventFilter(this);
    connect(query_, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(list_, &QListWidget::itemActivated, this, [this] { activateCurrent(); });
    connect(list_, &QListWidget::itemClicked, this, [this] { activateCurrent(); });
    filter();
}

bool CommandPalette::eventFilter(QObject* o, QEvent* e) {
    if (o == query_ && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Down || key == Qt::Key_Up) {
            const int row = std::clamp(list_->currentRow() + (key == Qt::Key_Down ? 1 : -1), 0, std::max(0, list_->count() - 1));
            list_->setCurrentRow(row);
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            activateCurrent();
            return true;
        }
        if (key == Qt::Key_Escape) {
            reject();
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}

void CommandPalette::setQuery(const QString& q) { query_->setText(q); }

QString CommandPalette::query() const { return query_->text(); }

void CommandPalette::filter() {
    const ParsedQuery pq = parseQuery(query_->text());
    FilterStats stats;
    stats.total = (int)entries_.size();
    stats.prefix = pq.prefix;
    stats.text = pq.text;

    std::vector<Rank> hits;
    for (size_t k = 0; k < entries_.size(); ++k) {
        const Category cat = resolveCategory(entries_[k]);
        if (!categoryMatchesPrefix(cat, pq.prefix)) continue;
        Rank r = scoreEntry(pq.text, entries_[k], cat);
        if (r.matchKind < 0) continue;
        r.index = k;
        hits.push_back(r);
        ++stats.matched;
        switch (cat) {
        case Category::View: ++stats.views; break;
        case Category::Object: ++stats.objects; break;
        case Category::Doc: ++stats.docs; break;
        case Category::Setting: ++stats.settings; break;
        case Category::Auto:
        case Category::Command:
        default: ++stats.commands; break;
        }
    }
    if (pq.text.isEmpty())  // nothing typed yet: the commands, then what the workspace holds
        std::stable_partition(hits.begin(), hits.end(), [this](const Rank& r) { return resolveCategory(entries_[r.index]) == Category::Command; });
    else {
        std::stable_sort(hits.begin(), hits.end(), [](const Rank& a, const Rank& b) {
            return std::tie(a.matchKind, a.score) != std::tie(b.matchKind, b.score)
                       ? std::tie(a.matchKind, a.score) > std::tie(b.matchKind, b.score)
                       : a.titleLen < b.titleLen;
        });
    }

    stats_ = stats;
    list_->clear();
    for (const Rank& rank : hits) {
        const Entry& entry = entries_[rank.index];
        const Category cat = resolveCategory(entry);
        auto* item = new QListWidgetItem(icons::get(entry.icon), entry.title, list_);
        item->setToolTip(entry.detail);
        item->setData(Qt::UserRole, (qulonglong)rank.index);
        item->setData(kBadgeRole, categoryLabel(cat));
        item->setData(kDetailRole, entry.detail);
        item->setData(kCategoryRole, categoryName(cat));
    }
    if (list_->count()) list_->setCurrentRow(0);
    hint_->setText(QString("> commands  @ views/objects  ? docs  # settings  |  %1 of %2").arg(stats_.matched).arg(stats_.total));
}

QStringList CommandPalette::shown() const {
    QStringList out;
    for (int i = 0; i < list_->count(); ++i) out << list_->item(i)->text();
    return out;
}

int CommandPalette::rowCount() const { return list_->count(); }

const CommandPalette::Entry* CommandPalette::itemAt(int row) const {
    if (row < 0 || row >= list_->count()) return nullptr;
    const size_t k = (size_t)list_->item(row)->data(Qt::UserRole).toULongLong();
    return k < entries_.size() ? &entries_[k] : nullptr;
}

void CommandPalette::activateCurrent() {
    if (!list_->currentItem()) return;
    const auto run = entries_[list_->currentItem()->data(Qt::UserRole).toULongLong()].run;
    accept();
    if (run) run();
}

}  // namespace app
