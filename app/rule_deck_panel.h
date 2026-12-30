#pragma once
// Rule-deck parser & migration check panel (P2 gap C11):
// parses structured DRC rule definitions (layer/op/value/comment) and compares equivalence vs imported deck.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QPlainTextEdit;

namespace app {

struct RuleDeckEntry {
    QString ruleId;
    QString op;      // "min_width" | "min_space" | "enclosure" | "density"
    QString layers;
    double value = 0.0;
};

QList<RuleDeckEntry> parseRuleDeck(const QString& text, QStringList* errors = nullptr);
QStringList diffRuleDecks(const QList<RuleDeckEntry>& a, const QList<RuleDeckEntry>& b);

class RuleDeckPanel : public QWidget {
    Q_OBJECT
public:
    explicit RuleDeckPanel(QWidget* parent = nullptr);
    void loadDeck(const QString& text);
    bool loadDeckFile(const QString& path);
    // Exports parsed rules to a generic KLayout .lydrc / .drc Ruby script using caller-supplied layerMap (no hardcoded PDK layers).
    bool exportKLayoutDrc(const QString& outPath, const QJsonObject& layerMap = {}) const;
    int ruleCount() const { return rules_.size(); }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {680, 360}; }

private:
    QList<RuleDeckEntry> rules_;
    QStringList errors_;
    QLabel* status_ = nullptr;
    QPlainTextEdit* editor_ = nullptr;
};

}  // namespace app
