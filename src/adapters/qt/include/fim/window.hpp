#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP

#include "fim/host.hpp"
#include <QByteArray>
#include <QMainWindow>
#include <functional>
#include <memory>

namespace fim {
	class update_service;
}

namespace fim::qt {
	/// \brief Where the window sits and how its panes divide it, as opaque Qt state.
	struct window_layout
	{
		QByteArray Geometry;
		QByteArray Panes;
	};

	/// \brief The main search window.
	class window final : public QMainWindow
	{
	public:
		explicit window(host& aHost, QWidget* aParent = nullptr);
		~window() override;

		/// \brief The current size, position and pane widths.
		[[nodiscard]] window_layout layout_state() const;
		/// \brief Returns to an earlier layout; anything unreadable in it is left at the default.
		void restore_layout(const window_layout& aLayout);
		/// \brief Registers the callback that keeps the layout when the window closes.
		void set_on_close(std::function<void(const window_layout&)> aSave);
		/// \brief Adds Check for Updates, its window and its notice line. aOpenPage opens a release page in the browser.
		///
		/// The service must outlive the window or stop calling back before it goes.
		void offer_updates(update_service& aService, std::function<void(const std::string&)> aOpenPage);

	protected:
		void closeEvent(QCloseEvent* aEvent) override;
		bool eventFilter(QObject* aWatched, QEvent* aEvent) override;

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP
