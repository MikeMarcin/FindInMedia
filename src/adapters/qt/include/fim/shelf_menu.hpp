#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SHELF_MENU_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SHELF_MENU_HPP

#include "fim/host.hpp"
#include "fim/ui_kit.hpp"
#include <functional>

class QAction;
class QActionGroup;
class QMenu;
class QMenuBar;

namespace fim::qt {
	/// \brief What the shelf menus would move now, and what to call it.
	struct shelf_selection
	{
		std::vector<std::string> Recordings; ///< Source keys, media paths or video addresses.
		QString                  Name; ///< The recording, when there is one.
		std::string              SourceUrl; ///< The YouTube source being shown, if any.
		QString                  SourceName;
	};

	/// \brief Asks for a shelf's name and import habits, then saves it. A new shelf takes the given recordings with it.
	void edit_shelf(host& aHost, QWidget* aParent, const shelf& aShelf, const std::vector<std::string>& aRecordings = { });
	/// \brief Fills a menu with the shelves recordings can move to, ending with a new one. Leaves out the shelf they are known to be on.
	void fill_move_menu(QMenu& aMenu, host& aHost, QWidget* aParent, const std::vector<std::string>& aRecordings, shelf_id aFrom,
						const std::function<void(shelf_id)>& aMoved);

	/// \brief The library's heading: names the shelf being shown and opens the menu that switches, edits and moves.
	class shelf_menu final : public quiet_button
	{
	public:
		/// \brief aSelect is asked what a move would take each time a menu opens; aMoved hears where it went.
		shelf_menu(host& aHost, QWidget* aWindow, std::function<shelf_selection()> aSelect, std::function<void(shelf_id)> aMoved);
		/// \brief Adds the same commands to the menu bar, where their shortcuts live.
		void add_to(QMenuBar& aBar);
		/// \brief Adds the move choices for the current selection to a menu about to be shown.
		void offer_move(QMenu& aMenu);
		/// \brief Shows the shelves and how much the current one holds.
		void present(const shelves_projection& aShelves);

	private:
		void fill(QMenu& aMenu);
		void prepare();

		host&                            Host;
		QWidget*                         Window;
		std::function<shelf_selection()> Select;
		std::function<void(shelf_id)>    Moved;
		std::vector<QMenu*>              Menus;
		std::vector<shelf>               Listed;
		QActionGroup*                    Choices;
		QAction*                         BeforeNew;
		QAction*                         New;
		QAction*                         Edit;
		QAction*                         Delete;
		QMenu*                           Move;
		QMenu*                           MoveSource;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SHELF_MENU_HPP
