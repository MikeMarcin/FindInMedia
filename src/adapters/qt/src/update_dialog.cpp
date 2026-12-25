#include "fim/update_dialog.hpp"
#include "fim/ui_kit.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace fim::qt {

	namespace {

		constexpr int kProgressSteps = 1000;

		QString text_of(const std::string& aText)
		{
			return QString::fromStdString(aText);
		}

	} // namespace

	update_dialog::update_dialog(update_service& aService, std::function<void(const std::string&)> aOpenPage, QWidget* aParent)
		: QDialog(aParent)
		, Service(aService)
		, OpenPage(std::move(aOpenPage))
	{
		setObjectName(QStringLiteral("UpdateDialog"));
		setWindowTitle(tr("Software Update"));
		setMinimumWidth(520);

		auto* page = new QVBoxLayout(this);
		page->setContentsMargins(kPaneMargin, kPaneMargin, kPaneMargin, kPaneMargin);
		page->setSpacing(8);

		const auto label = [this, page](const char* aName) {
			auto* out = new QLabel(this);
			out->setObjectName(QLatin1String(aName));
			out->setTextFormat(Qt::PlainText);
			out->setWordWrap(true);
			page->addWidget(out);
			return out;
		};
		Heading = label("UpdateHeading");
		style_display(Heading);
		Installed = label("UpdateInstalled");
		style_muted(Installed);
		Detail = label("UpdateDetail");
		Detail->setTextInteractionFlags(Qt::TextSelectableByMouse);

		Progress = new QProgressBar(this);
		Progress->setObjectName(QStringLiteral("UpdateProgress"));
		Progress->setAccessibleName(tr("Download progress"));
		Progress->setTextVisible(false);
		Progress->setFixedHeight(10);
		page->addWidget(Progress);

		NotesHead = label("UpdateNotesHeading");
		NotesHead->setText(tr("What's new"));
		style_heading(NotesHead);
		Notes = new QPlainTextEdit(this);
		Notes->setObjectName(QStringLiteral("UpdateNotes"));
		Notes->setAccessibleName(tr("Release notes"));
		Notes->setReadOnly(true);
		Notes->setMinimumHeight(180);
		Notes->document()->setDocumentMargin(kRowInset);
		style_paper(Notes);
		page->addWidget(Notes, 1);

		Automatic = new QCheckBox(tr("Check for updates automatically"), this);
		Automatic->setObjectName(QStringLiteral("UpdateAutomatic"));
		Automatic->setAccessibleName(Automatic->text());
		page->addSpacing(4);
		page->addWidget(Automatic);

		auto* row = new QHBoxLayout();
		row->setSpacing(8);
		Page = new quiet_button(tr("View on GitHub"), this);
		Page->setObjectName(QStringLiteral("UpdatePage"));
		Skip = new quiet_button(tr("Skip This Version"), this);
		Skip->setObjectName(QStringLiteral("UpdateSkip"));
		Next = new quiet_button(tr("Check Again"), this);
		Next->setObjectName(QStringLiteral("UpdateNext"));
		for (auto* button : { Page, Skip, Next }) {
			button->setAccessibleName(button->text());
		}
		row->addWidget(Page);
		row->addStretch(1);
		row->addWidget(Skip);
		row->addWidget(Next);
		page->addSpacing(4);
		page->addLayout(row);

		connect(Automatic, &QCheckBox::toggled, this, [this](bool aOn) { Service.set_automatic(aOn); });
		connect(Skip, &QPushButton::clicked, this, [this]() {
			Service.skip();
			close();
		});
		connect(Page, &QPushButton::clicked, this, [this]() {
			if (OpenPage) {
				OpenPage(PageUrl);
			}
		});
		connect(Next, &QPushButton::clicked, this, &update_dialog::act);
		present(Service.view());
	}

	void update_dialog::act()
	{
		const auto& view = Service.view();
		switch (view.Phase) {
		case update_phase::available:
			if (view.CanInstall) {
				Service.download();
			} else {
				Service.check(true);
			}
			break;
		case update_phase::checking:
		case update_phase::downloading:
		case update_phase::pausing:
			Service.cancel();
			break;
		case update_phase::ready:
			Service.install();
			break;
		case update_phase::failed:
		case update_phase::idle:
		case update_phase::up_to_date:
			Service.check(true);
			break;
		case update_phase::restarting:
			break;
		}
	}

	void update_dialog::present(const update_view& aView)
	{
		const auto version = text_of(aView.Running);
		Heading->setText(aView.Heading.empty() ? tr("FindInMedia %1").arg(version) : text_of(aView.Heading));
		Installed->setText(tr("You have version %1.").arg(version));
		Detail->setText(text_of(aView.Detail));
		Detail->setAccessibleName(Detail->text());
		Detail->setVisible(!aView.Detail.empty());

		const bool offered = aView.Release.has_value() && aView.Phase != update_phase::up_to_date && aView.Phase != update_phase::checking;
		const auto notes   = offered ? text_of(aView.Release->Notes) : QString();
		if (Notes->toPlainText() != notes) {
			Notes->setPlainText(notes);
		}
		NotesHead->setVisible(!notes.isEmpty());
		Notes->setVisible(!notes.isEmpty());

		const bool downloading = aView.Phase == update_phase::downloading;
		const auto total       = downloading && aView.Release.has_value() ? aView.Release->PackageBytes : 0;
		Progress->setVisible(downloading || aView.Phase == update_phase::checking || aView.Phase == update_phase::pausing || aView.Phase == update_phase::restarting);
		if (total > 0 && aView.Received > 0 && aView.Received < total) {
			Progress->setRange(0, kProgressSteps);
			Progress->setValue(static_cast<int>(aView.Received * kProgressSteps / total));
			Progress->setToolTip(tr("%1 of %2").arg(QLocale().formattedDataSize(aView.Received), QLocale().formattedDataSize(total)));
		} else {
			Progress->setRange(0, 0);
		}

		{
			const QSignalBlocker quiet(Automatic);
			Automatic->setChecked(aView.Automatic && aView.CanCheckItself);
		}
		// The text above already says why such a copy can't check by itself.
		Automatic->setVisible(aView.CanCheckItself);

		const bool available = aView.Phase == update_phase::available;
		PageUrl              = offered ? aView.Release->PageUrl : std::string{ };
		Page->setVisible(offered);
		// A copy that can't replace itself has the release page as its way forward.
		const bool byHand = available && !aView.CanInstall;
		Page->set_emphasized(byHand);
		Page->setDefault(byHand);
		Skip->setVisible(available && aView.CanInstall && !aView.Skipped);
		QString next  = tr("Check Again");
		bool    first = false;
		if (available && aView.CanInstall) {
			next  = tr("Download");
			first = true;
		} else if (downloading || aView.Phase == update_phase::checking || aView.Phase == update_phase::pausing) {
			next = tr("Cancel");
		} else if (aView.Phase == update_phase::ready) {
			next  = tr("Install and Restart");
			first = true;
		}
		Next->setText(next);
		Next->setAccessibleName(next);
		Next->set_emphasized(first);
		Next->setDefault(first);
		Next->setEnabled(aView.Phase != update_phase::restarting);
		// Without notes the window is only as tall as its text. With them it grows when more is shown.
		layout()->activate();
		const int needed = std::max(layout()->totalHeightForWidth(width()), minimumSizeHint().height());
		resize(width(), notes.isEmpty() ? needed : std::max(height(), needed));
	}

	update_notice::update_notice(std::function<void()> aOpen, std::function<void()> aDismiss, QWidget* aParent)
		: QWidget(aParent)
	{
		setObjectName(QStringLiteral("UpdateNotice"));
		setAutoFillBackground(true);
		setBackgroundRole(QPalette::AlternateBase);
		auto* row = new QHBoxLayout(this);
		row->setContentsMargins(kPaneMargin, 8, kPaneMargin, 8);
		row->setSpacing(8);
		Text = new QLabel(this);
		Text->setObjectName(QStringLiteral("UpdateNoticeText"));
		Text->setTextFormat(Qt::PlainText);
		row->addWidget(Text, 1);
		auto* open = new quiet_button(tr("Details…"), this);
		open->setObjectName(QStringLiteral("UpdateNoticeOpen"));
		open->setAccessibleName(tr("Show software update"));
		row->addWidget(open);
		auto* dismiss = new quiet_button(tr("Dismiss"), this);
		dismiss->setObjectName(QStringLiteral("UpdateNoticeDismiss"));
		dismiss->setAccessibleName(tr("Dismiss update notice"));
		row->addWidget(dismiss);
		connect(open, &QPushButton::clicked, this, std::move(aOpen));
		connect(dismiss, &QPushButton::clicked, this, std::move(aDismiss));
		hide();
	}

	void update_notice::present(const QString& aText)
	{
		Text->setText(aText);
		setVisible(!aText.isEmpty());
	}

} // namespace fim::qt
