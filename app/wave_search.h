#pragma once
// Waveform search, snap to transition, fixed-delta stepping, hit overlay painting, and the search toolbar widget.
// Pure analog/digital search engines fail closed on malformed queries or mismatched/empty traces and never depend on Plot internals.
#include "flow/vcd.h"

#include <QColor>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPainter;
class QPushButton;

namespace app {

enum class SearchMode {
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    RisingEdge,
    FallingEdge,
    AnyEdge,
    LocalMin,
    LocalMax,
    XState,
    ZState,
};

enum class TieBreak {
    Earlier,
    Later,
};

struct WaveHit {
    double x = 0.0;        // analog x coordinate, or digital timestamp cast to double
    double y = 0.0;        // analog value at the hit (0/1 for 1-bit digital, NaN for bus/x/z/real)
    int64_t time = 0;      // exact VCD timestamp for digital hits
    QString kind;          // "value", "rising", "falling", "edge", "local_min", "local_max", "x", "z"
    QString text;          // formatted digital value (hex or real) or empty for analog
};

struct WaveSearchResult {
    std::vector<WaveHit> hits;
    int count() const { return static_cast<int>(hits.size()); }
    bool empty() const { return hits.empty(); }
};

struct AnalogSearchQuery {
    SearchMode mode = SearchMode::RisingEdge;
    double threshold = 0.0;
    double tolerance = 0.0;  // used for Equal / NotEqual; must be finite and >= 0
};

struct DigitalSearchQuery {
    SearchMode mode = SearchMode::RisingEdge;
    QString value;  // bit/hex target for Equal / NotEqual (e.g. "1", "0x0a", "0b1010", "4'hA", "x", "z")
};

// Canonical name ("==", "!=", "<", "<=", ">", ">=", "rising_edge", "falling_edge", "any_edge", "local_min", "local_max", "x_state", "z_state")
QString searchModeName(SearchMode mode);
// Parses a canonical mode name (case-insensitive, trimmed). Throws std::runtime_error on unknown text.
SearchMode parseSearchMode(const QString& text);

// Analog search over (xs, ys). Returns hits sorted ascending by x and deduplicated by x.
// Fails closed on empty/mismatched traces, digital-only modes, non-finite threshold (when used), or negative/non-finite tolerance.
// Non-finite samples are skipped without interpolating across them; flat/duplicate-x/non-monotonic traces are handled safely.
WaveSearchResult searchAnalog(const std::vector<double>& xs, const std::vector<double>& ys, const AnalogSearchQuery& query);

// Digital search over a named signal or bus in a VCD dump. Returns hits sorted ascending by exact timestamp and deduplicated by timestamp.
// Fails closed on unknown signal, analog-only modes, rising/falling edge on a multi-bit bus, or malformed value literal.
WaveSearchResult searchDigital(const flow::Vcd& vcd, const std::string& signalName, const DigitalSearchQuery& query);

// Returns the transition nearest to cursor within maxWindow (inclusive), or std::nullopt if none lies in range.
// Exact distance ties break toward Earlier (default) or Later. Fails closed on non-finite cursor or negative/NaN maxWindow.
std::optional<double> snapToNearestTransition(double cursor, const std::vector<double>& transitions, double maxWindow,
                                              TieBreak tieBreak = TieBreak::Earlier);

// Moves cursor by direction * delta (direction < 0 backward, direction > 0 forward), clamped cleanly to [xMin, xMax].
// Fails closed on non-finite inputs, delta <= 0, xMin > xMax, or direction == 0.
double stepFixedDelta(double cursor, double delta, double xMin, double xMax, int direction);

// Navigates sorted hits relative to cursor. Returns the hit index, or -1 if hits is empty.
// With wrap true, wraps around past the end/start; with wrap false, clamps to the last/first hit.
// Fails closed on non-finite cursor.
int nextHit(const std::vector<WaveHit>& hits, double cursor, bool wrap = true);
int prevHit(const std::vector<WaveHit>& hits, double cursor, bool wrap = true);

// Draws subtle vertical hit ticks and dots inside stripRect for hits within [x0, x1].
// activeIndex highlights one hit (-1 for none). An invalid color uses the theme's warning color (or amber before Theme::apply).
void paintHits(QPainter& p, const QRectF& stripRect, double x0, double x1, bool logX,
               const std::vector<WaveHit>& hits, int activeIndex = -1, const QColor& color = {});

// Compact search, snap, and fixed-delta stepping toolbar for analog or digital waveform views.
// Interactive controls carry property("api", ...) as "waveform_search", "waveform_snap", or "waveform_step".
class WaveSearchBar : public QWidget {
    Q_OBJECT
public:
    explicit WaveSearchBar(QWidget* parent = nullptr);

    SearchMode mode() const;
    void setMode(SearchMode mode);

    QString queryText() const;
    void setQueryText(const QString& text);

    QString toleranceText() const;
    void setToleranceText(const QString& text);

    QString deltaText() const;
    void setDeltaText(const QString& text);

    bool snapEnabled() const;
    void setSnapEnabled(bool on);

    // Displays "No hits" when totalHits <= 0, or "N of M hits" (1-based) when activeIndex is in range.
    void setHitStatus(int activeIndex, int totalHits);
    void setError(const QString& message);
    QString statusText() const;

    // Parsed numeric inputs using SPICE SI suffixes (sim::siNumber). Each throws std::runtime_error on invalid values.
    double parseThreshold() const;
    double parseTolerance() const;
    double parseDelta() const;

    QComboBox* modeCombo() const { return modeCombo_; }
    QLineEdit* queryEdit() const { return queryEdit_; }
    QLineEdit* toleranceEdit() const { return tolEdit_; }
    QPushButton* prevButton() const { return prevButton_; }
    QPushButton* nextButton() const { return nextButton_; }
    QPushButton* markAllButton() const { return markAllButton_; }
    QPushButton* snapButton() const { return snapButton_; }
    QLineEdit* deltaEdit() const { return deltaEdit_; }
    QPushButton* stepBackButton() const { return stepBackButton_; }
    QPushButton* stepForwardButton() const { return stepFwdButton_; }
    QLabel* statusLabel() const { return countLabel_; }

signals:
    void searchRequested();
    void prevRequested();
    void nextRequested();
    void markAllRequested();
    void snapToggled(bool enabled);
    void stepRequested(int direction);

private:
    void syncFieldStates();

    QComboBox* modeCombo_;
    QLineEdit* queryEdit_;
    QLineEdit* tolEdit_;
    QPushButton* prevButton_;
    QPushButton* nextButton_;
    QPushButton* markAllButton_;
    QLabel* countLabel_;
    QPushButton* snapButton_;
    QLineEdit* deltaEdit_;
    QPushButton* stepBackButton_;
    QPushButton* stepFwdButton_;
};

}  // namespace app
