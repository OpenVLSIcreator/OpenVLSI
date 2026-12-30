#pragma once
// A test's analyses as forms, made from sim/analyses.h's table: the analyses on the left (ticked: the test runs it), the chosen one's fields on
// the right, nets and sources offered from the design by name, and the card that will run shown as it is filled in. OK writes the setup
// (ade_setup_set); a blank test name makes a new test.
#include "app/session.h"

#include <QDialog>
#include <QJsonObject>

#include <map>

class QComboBox;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTreeWidget;

namespace app {

class AnalysisDialog : public QDialog {
    Q_OBJECT
public:
    // view: {library, cell, view} of the maestro view; test: its name ("" for a new one); type: the analysis to show first
    AnalysisDialog(Session& session, const QJsonObject& view, const QString& test, const QString& type, QWidget* parent = nullptr);
    void show_(const QString& type);
    QJsonObject values(const QString& type) const;  // {type, field: value} as the form holds it

private:
    void offer();  // the design's nets and sources into the fields that take them
    void update();  // the card line
    void apply();
    Session& session_;
    QJsonObject view_;
    QString test_;
    QLineEdit* name_;
    QComboBox* design_;
    QTreeWidget* list_;
    QStackedWidget* pages_;
    QLabel *card_, *note_;
    std::map<QString, std::map<QString, QWidget*>> fields_;  // type -> field -> its widget
};

}  // namespace app
