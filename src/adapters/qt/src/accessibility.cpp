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
		class accessible_row final : public QAccessibleInterface, public QAccessibleActionInterface
		{
		public:
			accessible_row(QAbstractItemView* aView, const QModelIndex& aIndex)
				: View(aView)
				, Index(aIndex)
			{ }
			bool isValid() const override
			{
				return View && Index.isValid();
			}
			QObject* object() const override
			{
				return nullptr;
			}
			QWindow* window() const override
			{
				return View ? View->window()->windowHandle() : nullptr;
			}
			QAccessibleInterface* parent() const override
			{
				return View ? QAccessible::queryAccessibleInterface(View) : nullptr;
			}
			QAccessibleInterface* child(int) const override
			{
				return nullptr;
			}
			QAccessibleInterface* childAt(int, int) const override
			{
				return nullptr;
			}
			int childCount() const override
			{
				return 0;
			}
			int indexOfChild(const QAccessibleInterface*) const override
			{
				return -1;
			}
			QString text(QAccessible::Text aType) const override
			{
				if (!isValid() || (aType != QAccessible::Name && aType != QAccessible::Value)) {
					return { };
				}
				QStringList columns;
				const auto* model = Index.model();
				for (int column = 0; column < std::min(8, model->columnCount(Index.parent())); ++column) {
					columns.push_back(
						model->data(model->index(Index.row(), column, Index.parent()), Qt::DisplayRole)
							.toString());
				}
				return columns.join(" ");
			}
			void  setText(QAccessible::Text, const QString&) override { }
			QRect rect() const override
			{
				if (!isValid()) {
					return { };
				}
				auto rectangle = View->visualRect(Index);
				rectangle.setWidth(View->viewport()->width());
				rectangle.moveTopLeft(View->viewport()->mapToGlobal(rectangle.topLeft()));
				return rectangle;
			}
			QAccessible::Role role() const override
			{
				return QAccessible::ListItem;
			}
			QAccessible::State state() const override
			{
				QAccessible::State state;
				if (!isValid()) {
					state.invalid = true;
					return state;
				}
				state.focusable = state.selectable = true;
				state.checkable                    = (Index.flags().testFlag(Qt::ItemIsUserCheckable) && Index.data(Qt::CheckStateRole).isValid());
				state.readOnly                     = !state.checkable;
				if (state.checkable) {
					const auto checked    = Index.data(Qt::CheckStateRole).toInt();
					state.checked         = checked == Qt::Checked;
					state.checkStateMixed = checked == Qt::PartiallyChecked;
				}
				state.selected  = View->selectionModel()->isSelected(Index);
				state.focused   = View->hasFocus() && View->currentIndex().row() == Index.row();
				state.invisible = !View->isVisible();
				state.disabled  = !View->isEnabled();
				return state;
			}
			void* interface_cast(QAccessible::InterfaceType aType) override
			{
				return aType == QAccessible::ActionInterface
					? static_cast<QAccessibleActionInterface*>(this)
					: nullptr;
			}
			QStringList actionNames() const override
			{
				if (isValid() && (Index.flags().testFlag(Qt::ItemIsUserCheckable) && Index.data(Qt::CheckStateRole).isValid())) {
					return { pressAction(), setFocusAction(), toggleAction() };
				}
				return { pressAction(), setFocusAction() };
			}
			void doAction(const QString& aAction) override
			{
				if (!isValid() || !View->isEnabled()) {
					return;
				}
				if (aAction == toggleAction() && (Index.flags().testFlag(Qt::ItemIsUserCheckable) && Index.data(Qt::CheckStateRole).isValid())) {
					auto* model = View->model();
					model->setData(Index,
								   Index.data(Qt::CheckStateRole).toInt() == Qt::Checked ? Qt::Unchecked
																						 : Qt::Checked,
								   Qt::CheckStateRole);
					QAccessible::State changed;
					changed.checked = true;
					QAccessibleStateChangeEvent event(this, changed);
					QAccessible::updateAccessibility(&event);
					return;
				}
				if (aAction == pressAction() || aAction == setFocusAction()) {
					View->setFocus();
					View->setCurrentIndex(Index);
					View->scrollTo(Index);
					if (aAction == pressAction()) {
						for (auto* parent = View->parent(); parent; parent = parent->parent()) {
							if (auto* combo = qobject_cast<QComboBox*>(parent)) {
								combo->setCurrentIndex(Index.row());
								combo->hidePopup();
								emit combo->activated(Index.row());
								return;
							}
						}
						emit View->clicked(Index);
					}
				}
			}
			QStringList keyBindingsForAction(const QString&) const override
			{
				return { };
			}
			const QPersistentModelIndex& index() const
			{
				return Index;
			}
			QAbstractItemView* view() const
			{
				return View;
			}

		private:
			QPointer<QAbstractItemView> View;
			QPersistentModelIndex       Index;
		};

		class accessible_rows final : public QAccessibleWidget, public QAccessibleSelectionInterface
		{
		public:
			explicit accessible_rows(QAbstractItemView* aView)
				: QAccessibleWidget(aView, QAccessible::List)
				, View(aView)
			{
				Observer     = new QObject(aView);
				auto changed = [this] {
					prune();
					QAccessibleEvent event(View, QAccessible::ObjectReorder);
					QAccessible::updateAccessibility(&event);
				};
				QObject::connect(aView->model(), &QAbstractItemModel::rowsRemoved, Observer, changed);
				QObject::connect(aView->model(), &QAbstractItemModel::rowsInserted, Observer, changed);
				QObject::connect(aView->model(), &QAbstractItemModel::rowsMoved, Observer, changed);
				QObject::connect(aView->model(), &QAbstractItemModel::modelReset, Observer, changed);
			}
			~accessible_rows() override
			{
				delete Observer.data();
				for (const auto& entry : Rows) {
					QAccessible::deleteAccessibleInterface(entry.Id);
				}
			}
			int childCount() const override
			{
				return View && View->model() ? std::min(200, View->model()->rowCount(View->rootIndex()))
											 : 0;
			}
			QAccessibleInterface* child(int aRow) const override
			{
				if (aRow < 0 || aRow >= childCount()) {
					return nullptr;
				}
				prune();
				const QPersistentModelIndex index(View->model()->index(aRow, 0, View->rootIndex()));
				for (const auto& entry : Rows) {
					if (entry.Index == index) {
						return QAccessible::accessibleInterface(entry.Id);
					}
				}
				const auto id = QAccessible::registerAccessibleInterface(new accessible_row(View, index));
				Rows.push_back({ index, id });
				return QAccessible::accessibleInterface(id);
			}
			int indexOfChild(const QAccessibleInterface* aChild) const override
			{
				const auto* row = dynamic_cast<const accessible_row*>(aChild);
				return row && row->view() == View && row->isValid() ? row->index().row() : -1;
			}
			QAccessibleInterface* childAt(int aX, int aY) const override
			{
				if (!View) {
					return nullptr;
				}
				const auto index = View->indexAt(View->viewport()->mapFromGlobal(QPoint(aX, aY)));
				return index.isValid() ? child(index.row()) : nullptr;
			}
			QAccessibleInterface* focusChild() const override
			{
				return View && View->hasFocus() ? child(View->currentIndex().row()) : nullptr;
			}
			void* interface_cast(QAccessible::InterfaceType aType) override
			{
				if (aType == QAccessible::SelectionInterface) {
					return static_cast<QAccessibleSelectionInterface*>(this);
				}
				return QAccessibleWidget::interface_cast(aType);
			}
			QList<QAccessibleInterface*> selectedItems() const override
			{
				QList<QAccessibleInterface*> selected;
				for (int row = 0; row < childCount(); ++row) {
					const auto index = View->model()->index(row, 0, View->rootIndex());
					if (View->selectionModel()->isSelected(index)) {
						selected.push_back(child(row));
					}
				}
				return selected;
			}
			int selectedItemCount() const override
			{
				return static_cast<int>(selectedItems().size());
			}
			bool select(QAccessibleInterface* aItem) override
			{
				const auto row = indexOfChild(aItem);
				if (row < 0) {
					return false;
				}
				View->setCurrentIndex(View->model()->index(row, 0, View->rootIndex()));
				return true;
			}
			bool unselect(QAccessibleInterface* aItem) override
			{
				const auto row = indexOfChild(aItem);
				if (row < 0) {
					return false;
				}
				View->selectionModel()->select(View->model()->index(row, 0, View->rootIndex()),
											   QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
				return true;
			}
			bool selectAll() override
			{
				return false;
			} // These views have single selection.
			bool clear() override
			{
				if (!View) {
					return false;
				}
				View->clearSelection();
				return true;
			}

		private:
			struct entry
			{
				QPersistentModelIndex Index;
				QAccessible::Id       Id;
			};
			void prune() const
			{
				std::erase_if(Rows, [](const entry& aEntry) {
					if (aEntry.Index.isValid()) {
						return false;
					}
					QAccessible::deleteAccessibleInterface(aEntry.Id);
					return true;
				});
			}
			QPointer<QAbstractItemView> View;
			QPointer<QObject>           Observer;
			mutable std::vector<entry>  Rows;
		};

		QAccessibleInterface* row_factory(const QString&, QObject* aObject)
		{
			auto* view = qobject_cast<QAbstractItemView*>(aObject);
			if (view && view->property("fimAccessibleRows").toBool() && view->model()) {
				return new accessible_rows(view);
			}
			return nullptr;
		}
	} // namespace

	void enable_row_accessibility(QAbstractItemView* aView)
	{
		// Cocoa's synthesized table children have lifetime failures during model
		// updates on this host. Flat rows retain full text, selection and actions
		// without private Qt APIs or removing screen-reader access.
		static const bool installed = [] {
			QAccessible::installFactory(row_factory);
			return true;
		}();
		(void)installed;
		aView->setProperty("fimAccessibleRows", true);
		// setModel can populate Qt's interface cache before this opt-in is set.
		if (auto* existing = QAccessible::queryAccessibleInterface(aView);
			existing && !dynamic_cast<accessible_rows*>(existing)) {
			QAccessible::deleteAccessibleInterface(QAccessible::uniqueId(existing));
			QAccessible::queryAccessibleInterface(aView);
		}
	}
} // namespace fim::qt
