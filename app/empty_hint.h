#pragma once
// A list with nothing in it says what goes there, and how it comes to be there.
#include <QAbstractItemView>
#include <QEvent>
#include <QLabel>

namespace app {

class EmptyHint : public QLabel {
public:
    EmptyHint(QAbstractItemView* view, const QString& text) : QLabel(text, view->viewport()), view_(view) {
        setWordWrap(true);
        setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        setContentsMargins(16, 6, 16, 6);
        setProperty("role", "muted");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        view->viewport()->installEventFilter(this);
        const auto* m = view->model();
        for (const auto signal : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved}) connect(m, signal, this, [this] { look(); });
        connect(m, &QAbstractItemModel::modelReset, this, [this] { look(); });
        look();
    }

protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) resize(view_->viewport()->size());
        return false;
    }

private:
    void look() {
        resize(view_->viewport()->size());
        setVisible(view_->model()->rowCount() == 0);
    }
    QAbstractItemView* view_;
};

}  // namespace app
