#pragma once
// Transaction / Message Analyzer spreadsheet (P2 gap V7):
// Index, BeginTime, EndTime, Label, Row, Stream columns with text filter.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLineEdit;
class QTableWidget;

namespace app {

struct TxnRecord {
    int index = 0;
    double beginTimeNs = 0.0;
    double endTimeNs = 0.0;
    QString label;
    int row = 0;
    QString stream;
};

class TxnAnalyzerWidget : public QWidget {
    Q_OBJECT
public:
    explicit TxnAnalyzerWidget(QWidget* parent = nullptr);
    void setRecords(const QList<TxnRecord>& records);
    // Loads CSV (index,beginTimeNs,endTimeNs,label,row,stream) or JSON array of TxnRecord.
    bool loadRecordsFile(const QString& path);
    bool exportCsv(const QString& path) const;
    double averageLatencyNs() const;
    double maxLatencyNs() const;
    void setFilter(const QString& text);
    int visibleCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 380}; }

private:
    void refill();
    QList<TxnRecord> records_;
    QLineEdit* filter_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
