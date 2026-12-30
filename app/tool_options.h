#pragma once
// What a tool under way can be told (a path's width, an array's columns): a strip over the canvas while it runs. The values stay from one use to the next.
#include <QFrame>
#include <QJsonArray>

#include <map>
#include <vector>

class QHBoxLayout;
class QLabel;

namespace app {

struct ToolOption {
    enum Kind { Microns, Count, Choice, Text };
    QString name, title;
    Kind kind;
    QString standard;      // what it is until told otherwise; of a blank one, `about` says what that means
    QString about;
    QStringList choices;
};

class ToolOptions : public QFrame {
    Q_OBJECT
public:
    ToolOptions(QWidget* over, std::map<QString, std::vector<ToolOption>> known);
    void show(const QString& tool);  // its options; hidden when it has none
    QString value(const QString& tool, const QString& name) const;  // "" when the tool has no such option
    QString set(const QString& tool, const QString& name, const QString& value);  // "", or why not: the old value stays
    QJsonArray listed(const QString& tool) const;
    bool has(const QString& tool) const { return known_.count(tool) > 0; }
    bool take();  // the keyboard to the first field

signals:
    void changed();
    void refused(const QString& why);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void place();
    const ToolOption* find(const QString& tool, const QString& name) const;
    std::map<QString, std::vector<ToolOption>> known_;
    std::map<QString, QString> told_;  // "tool/name"
    QString tool_;
    QHBoxLayout* row_;
    std::vector<QWidget*> fields_;
};

}  // namespace app
