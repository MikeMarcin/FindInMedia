#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_YOUTUBE_DIALOG_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_YOUTUBE_DIALOG_HPP
#include "fim/host.hpp"
#include <QDialog>
#include <memory>
namespace fim::qt {
	/// \brief Dialog that resolves a YouTube source and imports selected captions.
	class you_tube_dialog final : public QDialog
	{
	public:
		you_tube_dialog(host& aHost, std::string aLanguage, QWidget* aParent = nullptr);
		~you_tube_dialog() override;

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_YOUTUBE_DIALOG_HPP
