#include "fim/accessibility.hpp"

#include <QAbstractItemView>
#include <QAccessibleWidget>
#include <QComboBox>
#include <QItemSelectionModel>
#include <QPersistentModelIndex>
#include <QPointer>
#include <algorithm>
#include <vector>

namespace fim::qt {
namespace {
class AccessibleRow final : public QAccessibleInterface, public QAccessibleActionInterface {
  public:
    AccessibleRow(QAbstractItemView *view, const QModelIndex &index) : view_(view), index_(index) {}
    bool isValid() const override {
        return view_ && index_.isValid();
    }
    QObject *object() const override {
        return nullptr;
    }
    QWindow *window() const override {
        return view_ ? view_->window()->windowHandle() : nullptr;
    }
    QAccessibleInterface *parent() const override {
        return view_ ? QAccessible::queryAccessibleInterface(view_) : nullptr;
    }
    QAccessibleInterface *child(int) const override {
        return nullptr;
    }
    QAccessibleInterface *childAt(int, int) const override {
        return nullptr;
    }
    int childCount() const override {
        return 0;
    }
    int indexOfChild(const QAccessibleInterface *) const override {
        return -1;
    }
    QString text(QAccessible::Text type) const override {
        if (!isValid() || (type != QAccessible::Name && type != QAccessible::Value))
            return {};
        QStringList columns;
        const auto *model = index_.model();
        for (int column = 0; column < std::min(8, model->columnCount(index_.parent())); ++column)
            columns.push_back(
                model->data(model->index(index_.row(), column, index_.parent()), Qt::DisplayRole)
                    .toString());
        return columns.join(" ");
    }
    void setText(QAccessible::Text, const QString &) override {}
    QRect rect() const override {
        if (!isValid())
            return {};
        auto rectangle = view_->visualRect(index_);
        rectangle.setWidth(view_->viewport()->width());
        rectangle.moveTopLeft(view_->viewport()->mapToGlobal(rectangle.topLeft()));
        return rectangle;
    }
    QAccessible::Role role() const override {
        return QAccessible::ListItem;
    }
    QAccessible::State state() const override {
        QAccessible::State state;
        if (!isValid()) {
            state.invalid = true;
            return state;
        }
        state.focusable = state.selectable = true;
        state.checkable = (index_.flags().testFlag(Qt::ItemIsUserCheckable) &&
                           index_.data(Qt::CheckStateRole).isValid());
        state.readOnly = !state.checkable;
        if (state.checkable) {
            const auto checked = index_.data(Qt::CheckStateRole).toInt();
            state.checked = checked == Qt::Checked;
            state.checkStateMixed = checked == Qt::PartiallyChecked;
        }
        state.selected = view_->selectionModel()->isSelected(index_);
        state.focused = view_->hasFocus() && view_->currentIndex().row() == index_.row();
        state.invisible = !view_->isVisible();
        state.disabled = !view_->isEnabled();
        return state;
    }
    void *interface_cast(QAccessible::InterfaceType type) override {
        return type == QAccessible::ActionInterface
                   ? static_cast<QAccessibleActionInterface *>(this)
                   : nullptr;
    }
    QStringList actionNames() const override {
        if (isValid() && (index_.flags().testFlag(Qt::ItemIsUserCheckable) &&
                          index_.data(Qt::CheckStateRole).isValid()))
            return {pressAction(), setFocusAction(), toggleAction()};
        return {pressAction(), setFocusAction()};
    }
    void doAction(const QString &action) override {
        if (!isValid() || !view_->isEnabled())
            return;
        if (action == toggleAction() && (index_.flags().testFlag(Qt::ItemIsUserCheckable) &&
                                         index_.data(Qt::CheckStateRole).isValid())) {
            auto *model = view_->model();
            model->setData(index_,
                           index_.data(Qt::CheckStateRole).toInt() == Qt::Checked ? Qt::Unchecked
                                                                                  : Qt::Checked,
                           Qt::CheckStateRole);
            QAccessible::State changed;
            changed.checked = true;
            QAccessibleStateChangeEvent event(this, changed);
            QAccessible::updateAccessibility(&event);
            return;
        }
        if (action == pressAction() || action == setFocusAction()) {
            view_->setFocus();
            view_->setCurrentIndex(index_);
            view_->scrollTo(index_);
            if (action == pressAction()) {
                for (auto *parent = view_->parent(); parent; parent = parent->parent()) {
                    if (auto *combo = qobject_cast<QComboBox *>(parent)) {
                        combo->setCurrentIndex(index_.row());
                        combo->hidePopup();
                        emit combo->activated(index_.row());
                        return;
                    }
                }
                emit view_->clicked(index_);
            }
        }
    }
    QStringList keyBindingsForAction(const QString &) const override {
        return {};
    }
    const QPersistentModelIndex &index() const {
        return index_;
    }
    QAbstractItemView *view() const {
        return view_;
    }

  private:
    QPointer<QAbstractItemView> view_;
    QPersistentModelIndex index_;
};

class AccessibleRows final : public QAccessibleWidget, public QAccessibleSelectionInterface {
  public:
    explicit AccessibleRows(QAbstractItemView *view)
        : QAccessibleWidget(view, QAccessible::List), view_(view) {
        observer_ = new QObject(view);
        auto changed = [this] {
            prune();
            QAccessibleEvent event(view_, QAccessible::ObjectReorder);
            QAccessible::updateAccessibility(&event);
        };
        QObject::connect(view->model(), &QAbstractItemModel::rowsRemoved, observer_, changed);
        QObject::connect(view->model(), &QAbstractItemModel::rowsInserted, observer_, changed);
        QObject::connect(view->model(), &QAbstractItemModel::rowsMoved, observer_, changed);
        QObject::connect(view->model(), &QAbstractItemModel::modelReset, observer_, changed);
    }
    ~AccessibleRows() override {
        delete observer_.data();
        for (const auto &entry : rows_)
            QAccessible::deleteAccessibleInterface(entry.id);
    }
    int childCount() const override {
        return view_ && view_->model() ? std::min(200, view_->model()->rowCount(view_->rootIndex()))
                                       : 0;
    }
    QAccessibleInterface *child(int row) const override {
        if (row < 0 || row >= childCount())
            return nullptr;
        prune();
        const QPersistentModelIndex index(view_->model()->index(row, 0, view_->rootIndex()));
        for (const auto &entry : rows_)
            if (entry.index == index)
                return QAccessible::accessibleInterface(entry.id);
        const auto id = QAccessible::registerAccessibleInterface(new AccessibleRow(view_, index));
        rows_.push_back({index, id});
        return QAccessible::accessibleInterface(id);
    }
    int indexOfChild(const QAccessibleInterface *child) const override {
        const auto *row = dynamic_cast<const AccessibleRow *>(child);
        return row && row->view() == view_ && row->isValid() ? row->index().row() : -1;
    }
    QAccessibleInterface *childAt(int x, int y) const override {
        if (!view_)
            return nullptr;
        const auto index = view_->indexAt(view_->viewport()->mapFromGlobal(QPoint(x, y)));
        return index.isValid() ? child(index.row()) : nullptr;
    }
    QAccessibleInterface *focusChild() const override {
        return view_ && view_->hasFocus() ? child(view_->currentIndex().row()) : nullptr;
    }
    void *interface_cast(QAccessible::InterfaceType type) override {
        if (type == QAccessible::SelectionInterface)
            return static_cast<QAccessibleSelectionInterface *>(this);
        return QAccessibleWidget::interface_cast(type);
    }
    QList<QAccessibleInterface *> selectedItems() const override {
        QList<QAccessibleInterface *> selected;
        for (int row = 0; row < childCount(); ++row) {
            const auto index = view_->model()->index(row, 0, view_->rootIndex());
            if (view_->selectionModel()->isSelected(index))
                selected.push_back(child(row));
        }
        return selected;
    }
    int selectedItemCount() const override {
        return selectedItems().size();
    }
    bool select(QAccessibleInterface *item) override {
        const auto row = indexOfChild(item);
        if (row < 0)
            return false;
        view_->setCurrentIndex(view_->model()->index(row, 0, view_->rootIndex()));
        return true;
    }
    bool unselect(QAccessibleInterface *item) override {
        const auto row = indexOfChild(item);
        if (row < 0)
            return false;
        view_->selectionModel()->select(view_->model()->index(row, 0, view_->rootIndex()),
                                        QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
        return true;
    }
    bool selectAll() override {
        return false;
    } // These views have single selection.
    bool clear() override {
        if (!view_)
            return false;
        view_->clearSelection();
        return true;
    }

  private:
    struct Entry {
        QPersistentModelIndex index;
        QAccessible::Id id;
    };
    void prune() const {
        std::erase_if(rows_, [](const Entry &entry) {
            if (entry.index.isValid())
                return false;
            QAccessible::deleteAccessibleInterface(entry.id);
            return true;
        });
    }
    QPointer<QAbstractItemView> view_;
    QPointer<QObject> observer_;
    mutable std::vector<Entry> rows_;
};

QAccessibleInterface *row_factory(const QString &, QObject *object) {
    auto *view = qobject_cast<QAbstractItemView *>(object);
    if (view && view->property("fimAccessibleRows").toBool() && view->model())
        return new AccessibleRows(view);
    return nullptr;
}
} // namespace

void enable_row_accessibility(QAbstractItemView *view) {
    // Cocoa's synthesized table children have lifetime failures during model
    // updates on this host. Flat rows retain full text, selection and actions
    // without private Qt APIs or removing screen-reader access.
    static const bool installed = [] {
        QAccessible::installFactory(row_factory);
        return true;
    }();
    (void)installed;
    view->setProperty("fimAccessibleRows", true);
    // setModel can populate Qt's interface cache before this opt-in is set.
    if (auto *existing = QAccessible::queryAccessibleInterface(view);
        existing && !dynamic_cast<AccessibleRows *>(existing)) {
        QAccessible::deleteAccessibleInterface(QAccessible::uniqueId(existing));
        QAccessible::queryAccessibleInterface(view);
    }
}
} // namespace fim::qt
