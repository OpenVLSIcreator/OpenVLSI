#pragma once
// Equivalence debug loop (P1 gap V1): pure model for Golden vs Revised logic cones,
// counterexample patterns, deterministic root-cause candidate scoring, self-contained Verilog
// testbench export, strict JSON round-trip (schema version 1), and the EquivDebugPanel widget.
#include "app/theme.h"

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace app {

inline constexpr int kEquivDebugSchemaVersion = 1;

enum class EquivStatus {
    Equivalent,
    NonEquivalent,
    Aborted,
    Unmapped,
    Error,
};

// Canonical serialized names: "equivalent", "non_equivalent", "aborted", "unmapped", "error".
QString equivStatusName(EquivStatus status);
// Plain-word UI labels: "Equivalent", "Non-Equivalent", "Aborted", "Unmapped", "Error".
QString equivStatusLabel(EquivStatus status);
// Parses exact canonical names; fails closed with an explanation on anything else.
bool parseEquivStatus(const QString& text, EquivStatus* out, QString* error = nullptr);
// Theme color for a status (falls back to readable Qt colors if Theme::apply has not run yet).
QColor equivStatusColor(EquivStatus status, const Theme& theme = Theme::current());

struct LogicNode {
    QString id;              // unique identifier within its side (Golden or Revised)
    QString name;            // display/netlist name
    QString kind;            // "input", "output", "register", "gate", "cut", "blackbox"
    QString cellType;        // optional gate/cell type, e.g. "AND2", "DFF"
    QString pairedId;        // optional counterpart node id in the opposite cone
    bool isSupportPoint = false;
    bool isCutPoint = false;
    QStringList faninIds;    // node ids feeding this node on the same side
    QStringList fanoutIds;   // node ids driven by this node on the same side
    QString sourceFile;      // optional source file path
    int sourceLine = 0;      // 0 = unspecified, >= 1 when specified
    QString cellRef;         // optional cell/instance reference

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, LogicNode* out, QString* error = nullptr);
};

struct CounterExample {
    QString id;                // unique non-empty pattern identifier, e.g. "cex_0"
    QStringList supportNames;  // ordered support-point signal names (unique, non-empty)
    QList<int> inputBits;      // 0 or 1 per support point; length must equal supportNames.size()
    int goldenBit = 0;         // 0 or 1
    int revisedBit = 1;        // 0 or 1
    int cycle = 0;             // >= 0

    bool isMismatch() const { return goldenBit != revisedBit; }
    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, CounterExample* out, QString* error = nullptr);
};

struct SuspectNode {
    QString nodeId;                  // unique non-empty node identifier
    QString signalName;              // display/netlist signal name
    QList<bool> observedMismatches;  // length must equal patterns.size(); true = node mismatched on that pattern
    QString sourceFile;              // optional source file path
    int sourceLine = 0;              // 0 = unspecified, >= 1 when specified
    QString cellRef;                 // optional cell/instance reference

    bool validate(QString* error = nullptr) const;
};

struct ErrorCandidate {
    QString nodeId;          // non-empty node identifier
    QString signalName;      // non-empty signal/node name
    double score = 0.0;      // finite, in [0.0, 1.0]
    int hitCount = 0;        // failing patterns explained (TP)
    int missCount = 0;       // failing patterns not explained (FN)
    int falseAlarmCount = 0; // passing patterns where node mismatched (FP)
    QString reason;          // plain-word explanation
    QString sourceFile;      // optional source file path
    int sourceLine = 0;      // 0 = unspecified, >= 1 when specified
    QString cellRef;         // optional cell/instance reference

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, ErrorCandidate* out, QString* error = nullptr);
};

struct EquivSummary {
    int equivalent = 0;
    int nonEquivalent = 0;
    int aborted = 0;
    int unmapped = 0;
    int error = 0;

    int total() const { return equivalent + nonEquivalent + aborted + unmapped + error; }
    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, EquivSummary* out, QString* error = nullptr);
};

struct EquivCone {
    int schemaVersion = kEquivDebugSchemaVersion;
    QString comparePoint;               // e.g. "out_valid" or "u_ctrl/state.d"
    QString goldenName;                 // e.g. "rtl_top"
    QString revisedName;                // e.g. "netlist_top"
    EquivStatus status = EquivStatus::NonEquivalent;
    QString message;                    // optional plain-word note
    EquivSummary summary;               // paired run compare-point counts
    QList<LogicNode> goldenNodes;
    QList<LogicNode> revisedNodes;
    QStringList supportPoints;          // node ids in goldenNodes or revisedNodes
    QStringList cutPoints;              // node ids in goldenNodes or revisedNodes
    QList<CounterExample> counterExamples;
    QList<ErrorCandidate> candidates;

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, EquivCone* out, QString* error = nullptr);
};

// Finds the paired counterpart node id on the opposite side (supports either one-sided or symmetric pairedId links).
QString pairedNodeId(const EquivCone& cone, bool fromGolden, const QString& nodeId);

// Deterministically scores and ranks suspect nodes across counterexample patterns using Jaccard similarity:
// score = TP / (TP + FN + FP), where TP = failing & mismatch, FN = failing & !mismatch, FP = !failing & mismatch.
// Exact rational comparisons order candidates by score descending, then signalName ascending, then nodeId ascending.
// Fails closed if patterns is empty, any input fails validation, duplicate nodeIds exist, or vector lengths disagree.
bool scoreErrorCandidates(const QList<CounterExample>& patterns,
                          const QList<SuspectNode>& suspects,
                          QList<ErrorCandidate>* out,
                          QString* error = nullptr);

// Formats a plain identifier or IEEE 1364 escaped identifier (\name ). Fails closed on empty, whitespace, or non-printable chars.
bool formatVerilogIdentifier(const QString& name, QString* out, QString* error = nullptr);

// Emits a deterministic, self-contained Verilog testbench reproducing one CounterExample ($display pass/fail + $finish).
// ponytail: emits a standalone stimulus/response check without instantiating external RTL/netlist modules; pass DUT files when integrating simulation runs.
bool formatEquivTestbench(const EquivCone& cone,
                          const CounterExample& cex,
                          QString* verilogOut,
                          QString* error = nullptr);

// Writes formatEquivTestbench output atomically (UTF-8) to filePath. Fails closed on invalid inputs or write errors.
bool exportEquivTestbench(const EquivCone& cone,
                          const CounterExample& cex,
                          const QString& filePath,
                          QString* error = nullptr);

// Equivalence debug panel: paired summary bar, side-by-side Golden/Revised cone trees with linked
// keypoint highlighting, support/counterexample pattern table, ranked error candidates with score bars,
// and Open Source / Export Testbench actions.
class EquivDebugPanel : public QWidget {
    Q_OBJECT
public:
    explicit EquivDebugPanel(QWidget* parent = nullptr);

    // Validates and loads a cone. Fails closed: on error leaves previous state unchanged and returns false.
    bool setCone(const EquivCone& cone, QString* error = nullptr);
    const EquivCone& cone() const { return cone_; }
    bool hasCone() const { return hasCone_; }
    void clear();

    // Loads and validates an EquivCone JSON file (UTF-8). Fails closed on missing, unreadable, or malformed JSON.
    bool loadJsonFile(const QString& path, QString* error = nullptr);

    // Selects a node on the given side and highlights its paired counterpart on the opposite side.
    bool selectNode(bool goldenSide, const QString& nodeId);
    QString selectedGoldenNodeId() const;
    QString selectedRevisedNodeId() const;

    void selectCounterExample(int index);
    int selectedCounterExample() const;

    void selectCandidate(int index);
    int selectedCandidate() const;

    // Emits jumpRequested for the selected candidate (or selected cone node) if source file and line >= 1 are recorded.
    bool openSelectedSource();

    // Exports the selected counterexample (row 0 if none selected). Opens a save dialog if filePath is empty.
    bool exportSelectedTestbench(const QString& filePath = {});

    QLabel* summaryLabel() const { return summaryLabel_; }
    QLabel* statusLabel() const { return statusLabel_; }
    QTreeWidget* goldenTree() const { return goldenTree_; }
    QTreeWidget* revisedTree() const { return revisedTree_; }
    QTableWidget* patternTable() const { return patternTable_; }
    QTableWidget* candidateTable() const { return candidateTable_; }
    QPushButton* openSourceButton() const { return openSourceBtn_; }
    QPushButton* exportTestbenchButton() const { return exportTbBtn_; }

signals:
    void jumpRequested(const QString& file, int line, const QString& cell);
    void testbenchExported(const QString& path);
    void pairSelected(const QString& goldenNodeId, const QString& revisedNodeId);

private:
    void rebuildSummary();
    void rebuildTrees();
    void rebuildPatternTable();
    void rebuildCandidateTable();
    void applyThemeColors();
    void onTreeItemActivated(bool goldenSide, QTreeWidgetItem* item);
    void highlightPair(const QString& goldenId, const QString& revisedId);
    void applyTreeHighlight(QTreeWidget* tree, const QString& targetId, bool isCounterpart);
    void updateActionButtons();
    bool currentSourceTarget(QString* file, int* line, QString* cell) const;

    EquivCone cone_;
    bool hasCone_ = false;
    bool syncingSelection_ = false;
    QString selectedGoldenId_;
    QString selectedRevisedId_;

    QLabel* headerLabel_ = nullptr;
    QLabel* statusBadge_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    QLabel* equivCountLabel_ = nullptr;
    QLabel* nonEquivCountLabel_ = nullptr;
    QLabel* abortedCountLabel_ = nullptr;
    QLabel* unmappedCountLabel_ = nullptr;
    QLabel* errorCountLabel_ = nullptr;
    QLabel* goldenTitle_ = nullptr;
    QLabel* revisedTitle_ = nullptr;
    QTreeWidget* goldenTree_ = nullptr;
    QTreeWidget* revisedTree_ = nullptr;
    QTableWidget* patternTable_ = nullptr;
    QTableWidget* candidateTable_ = nullptr;
    QPushButton* openSourceBtn_ = nullptr;
    QPushButton* exportTbBtn_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace app
