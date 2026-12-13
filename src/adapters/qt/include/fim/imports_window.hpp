#ifndef FIM_IMPORTS_WINDOW_HPP
#define FIM_IMPORTS_WINDOW_HPP

#include "fim/host.hpp"
#include <QDialog>
#include <memory>

class QAction;
namespace fim::qt {
	/// \brief Explain the scope of index cleanup. Only the destructive choice removes evidence.
	bool request_chess_cleanup(QWidget* aParent, host& aHost, const std::string& aRetry = { });
	/// \brief Modeless, selection-preserving view of desktop imports and recovery actions.
	class imports_window final : public QDialog
	{
	public:
		imports_window(host& aHost, QAction* aFiles, QAction* aYouTube, QAction* aStorage = nullptr, QWidget* aParent = nullptr);
		~imports_window() override;
		/// \brief Present the latest queue without moving focus to a different source.
		void present(const import_queue& aQueue);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
}
#endif
