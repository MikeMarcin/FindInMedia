#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SETTINGS_WINDOW_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SETTINGS_WINDOW_HPP

#include "fim/host.hpp"
#include <QDialog>
#include <memory>

namespace fim::qt {
	/// \brief The preferences dialog.
	class settings_window final : public QDialog
	{
	public:
		explicit settings_window(host& aHost, QWidget* aParent = nullptr);
		~settings_window() override;
		/// \brief Take the user directly to the library storage preference.
		void focus_chess_limit();
		/// \brief Take the user directly to the choice of agent.
		void focus_agent();

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_SETTINGS_WINDOW_HPP
