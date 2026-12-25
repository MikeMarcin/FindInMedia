#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UPDATE_DIALOG_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UPDATE_DIALOG_HPP

#include "fim/app_update.hpp"

#include <QDialog>
#include <functional>
#include <string>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;

namespace fim::qt {
	class quiet_button;

	/// \brief The software update window: what is installed, what is available and the one next step.
	class update_dialog final : public QDialog
	{
	public:
		/// \brief aOpenPage opens a release page in the browser.
		update_dialog(update_service& aService, std::function<void(const std::string&)> aOpenPage, QWidget* aParent = nullptr);
		/// \brief Shows a state of the service.
		void present(const update_view& aView);

	private:
		void act();

		update_service&                         Service;
		std::function<void(const std::string&)> OpenPage;
		std::string                             PageUrl; ///< Of the release being shown.
		QLabel*                                 Heading{ };
		QLabel*                                 Installed{ };
		QLabel*                                 Detail{ };
		QLabel*                                 NotesHead{ };
		QPlainTextEdit*                         Notes{ };
		QProgressBar*                           Progress{ };
		QCheckBox*                              Automatic{ };
		quiet_button*                           Page{ };
		quiet_button*                           Skip{ };
		quiet_button*                           Next{ };
	};

	/// \brief The line under the search field that says there is an update. Hidden while there is nothing to say.
	class update_notice final : public QWidget
	{
	public:
		update_notice(std::function<void()> aOpen, std::function<void()> aDismiss, QWidget* aParent = nullptr);
		/// \brief Shows a line, or nothing.
		void present(const QString& aText);

	private:
		QLabel* Text{ };
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UPDATE_DIALOG_HPP
