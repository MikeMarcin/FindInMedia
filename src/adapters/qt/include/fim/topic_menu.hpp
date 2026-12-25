#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_TOPIC_MENU_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_TOPIC_MENU_HPP

#include "fim/host.hpp"
#include "fim/shelf_menu.hpp"
#include <QObject>
#include <functional>

class QAction;
class QMenu;
class QMenuBar;

namespace fim::qt {
	/// \brief Says which agent would read how many transcripts and what is sent, and asks whether to go ahead.
	///
	/// aRequest comes back with what was chosen. aStanding asks on behalf of a shelf that would read everything on it.
	/// aSettings opens the agent's settings; without it that is not offered.
	bool confirm_topics(host& aHost, QWidget* aParent, const QString& aTitle, topic_request& aRequest, bool aStanding = false,
						const std::function<void()>& aSettings = { });

	/// \brief The commands that find and remove topics, for the menu bar and the library's own menu.
	class topic_menu final : public QObject
	{
	public:
		/// \brief aSelect is asked what the commands apply to each time a menu opens.
		topic_menu(host& aHost, QWidget* aWindow, std::function<shelf_selection()> aSelect, std::function<void()> aSettings);
		/// \brief Adds the commands to the menu bar, where their shortcuts live.
		void add_to(QMenuBar& aBar);
		/// \brief Adds the commands for the current selection to a menu about to be shown.
		void offer(QMenu& aMenu);
		/// \brief Asks about the current selection, or about everything being shown when nothing is selected, then queues it.
		void find();

	private:
		void prepare();
		void ask(const QString& aTitle, topic_request aRequest, const QString& aJob);
		void find_here();
		void remove();

		host&                            Host;
		QWidget*                         Window;
		std::function<shelf_selection()> Select;
		std::function<void()>            Settings;
		QAction*                         Find;
		QAction*                         FindHere;
		QAction*                         Remove;
		QAction*                         Agent;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_TOPIC_MENU_HPP
