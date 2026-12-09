#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP

#include "fim/host.hpp"
#include <QMainWindow>
#include <memory>

namespace fim::qt {
	/// \brief The main search window.
	class window final : public QMainWindow
	{
	public:
		explicit window(host& aHost, QWidget* aParent = nullptr);
		~window() override;

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_WINDOW_HPP
