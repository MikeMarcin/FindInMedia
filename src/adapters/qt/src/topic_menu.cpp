#include "fim/topic_menu.hpp"
#include "fim/models.hpp"

#include <QAction>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QUuid>
#include <QVBoxLayout>

namespace fim::qt {
	namespace {
		/// Menus read & as a mnemonic; a name means it literally.
		QString literal(QString aText)
		{
			return aText.replace('&', "&&");
		}
		QString counted(std::size_t aCount, const char* aOne)
		{
			return QString::number(aCount) + " " + aOne + (aCount == 1 ? "" : "s");
		}
		QString long_time(milliseconds aTime)
		{
			const auto minutes = std::max<milliseconds>(1, (aTime + 30'000) / 60'000);
			const auto hours   = static_cast<std::size_t>(minutes / 60);
			const auto rest    = static_cast<std::size_t>(minutes % 60);
			if (!hours) {
				return counted(rest, "minute");
			}
			return counted(hours, "hour") + (rest ? " " + counted(rest, "minute") : QString{ });
		}
		QLabel* paragraph(const char* aName, QDialog& aDialog)
		{
			auto* label = new QLabel(&aDialog);
			label->setObjectName(aName);
			label->setTextFormat(Qt::PlainText);
			label->setWordWrap(true);
			return label;
		}
	} // namespace

	bool confirm_topics(host& aHost, QWidget* aParent, const QString& aTitle, topic_request& aRequest, bool aStanding, const std::function<void()>& aSettings)
	{
		const auto  agent = aHost.settings().Values.Agent;
		const auto  name  = q(agent_name(agent));
		QDialog     dialog(aParent);
		const auto* go = aStanding ? "Read this shelf" : "Find topics";
		dialog.setObjectName("findTopics");
		dialog.setWindowTitle("Find topics");
		dialog.setMinimumWidth(480);
		auto* layout = new QVBoxLayout(&dialog);
		layout->setContentsMargins(kPaneMargin, kPaneMargin, kPaneMargin, kPaneMargin);
		layout->setSpacing(kCardGap);
		auto* title = paragraph("topicTitle", dialog);
		title->setText(aTitle);
		style_page_title(title);
		layout->addWidget(title);
		auto* plan = paragraph("topicPlan", dialog);
		layout->addWidget(plan);
		auto* about = paragraph("topicAbout", dialog);
		about->setText(name + " notes what each part is about, so you can search by subject. The titles and words of the transcripts go to " + QString(agent == "codex" ? "OpenAI" : "Anthropic")
					   + " through your own " + name + " sign-in and count toward its usage. Video, audio and everything else stay on this computer.");
		style_muted(about);
		layout->addWidget(about);
		auto* again = new QCheckBox("Read again what was read before", &dialog);
		again->setObjectName("topicsAgain");
		again->hide();
		layout->addWidget(again);
		auto* state = paragraph("agentState", dialog);
		layout->addWidget(state);
		auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
		auto* start   = buttons->button(QDialogButtonBox::Ok);
		start->setText(go);
		start->setEnabled(false);
		start->setDefault(true);
		auto* cancel = buttons->button(QDialogButtonBox::Cancel);
		cancel->setAutoDefault(false);
		cancel->setFocus();
		bool settings{ };
		if (aSettings) {
			auto* change = buttons->addButton("Agent settings…", QDialogButtonBox::ResetRole);
			change->setObjectName("topicAgentSettings");
			change->setAutoDefault(false);
			QObject::connect(change, &QPushButton::clicked, &dialog, [&] {
				settings = true;
				dialog.reject();
			});
		}
		layout->addWidget(buttons);

		bool       planned{ }, able{ true };
		const auto update = [&] {
			const bool ready = planned && able;
			if (ready && !start->isEnabled() && dialog.focusWidget() == cancel) {
				start->setEnabled(true);
				start->setFocus();
			}
			start->setEnabled(ready);
		};
		QObject::connect(&aHost, &host::topics_planned, &dialog, [&](const topic_plan_projection& aP) {
			planned = false;
			if (aP.Busy) {
				plan->setText("Checking the transcripts…");
			} else if (!aP.Error.empty()) {
				plan->setText("The transcripts could not be checked. " + q(aP.Error));
			} else {
				// A shelf set to never leaves out everything on it, until this answer changes that.
				const auto count = aP.Plan.Transcripts.size() + (aStanding ? aP.Plan.Refused : 0);
				QString    text  = count ? name + " will read " + counted(count, "transcript") : aStanding ? "There is nothing new to read here yet"
																										   : "There is nothing new to read";
				if (count && !aP.Plan.Refused) {
					text += ", " + long_time(aP.Plan.DurationMs) + (count == 1 ? " long" : " in all");
				}
				text += aStanding ? (count ? " now, and everything that is added to this shelf later." : ". " + name + " will read everything that is added to this shelf later.") : QStringLiteral(".");
				if (aP.Plan.AlreadyRead) {
					text += " " + counted(aP.Plan.AlreadyRead, "transcript") + (aP.Plan.AlreadyRead == 1 ? " was" : " were") + " read before.";
				}
				if (aP.Plan.Refused && !aStanding) {
					text += " " + counted(aP.Plan.Refused, "transcript") + (aP.Plan.Refused == 1 ? " is" : " are") + " on a shelf that is never read.";
				}
				plan->setText(text);
				again->setVisible(!aStanding && (aP.Plan.AlreadyRead || again->isChecked()));
				planned = count || aStanding;
			}
			update();
		});
		QObject::connect(&aHost, &host::agent_checked, &dialog, [&](const agent_projection& aP) {
			if (aP.Agent != agent) {
				return;
			}
			using enum agent_status::state;
			const auto known = aP.Status.State;
			able             = known != missing && known != signed_out;
			state->setText(aP.Busy ? "Checking " + name + "…" : known == missing ? name + " was not found. Install it, or choose another agent in Settings."
							   : known == signed_out                             ? name + " is not signed in. Sign in from a terminal, then try again."
							   : known == ready                                  ? name + " " + q(aP.Status.Version) + " is ready."
																				 : "Could not tell whether " + name + " is signed in.");
			state->setVisible(true);
			update();
		});
		const auto ask = [&] {
			aRequest.Again = again->isChecked() ? QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString() : std::string{ };
			aHost.plan_topics(aRequest);
		};
		QObject::connect(again, &QCheckBox::toggled, &dialog, ask);
		QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
		QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
		aHost.check_agent(agent);
		ask();
		const bool agreed = dialog.exec() == QDialog::Accepted;
		if (settings) {
			aSettings();
		}
		return agreed;
	}

	topic_menu::topic_menu(host& aHost, QWidget* aWindow, std::function<shelf_selection()> aSelect, std::function<void()> aSettings)
		: QObject(aWindow)
		, Host(aHost)
		, Window(aWindow)
		, Select(std::move(aSelect))
		, Settings(std::move(aSettings))
		, Find(new QAction(this))
		, FindHere(new QAction(this))
		, Remove(new QAction(this))
		, Agent(new QAction("&Agent settings…", this))
	{
		Find->setObjectName("findTopicsAction");
		Find->setShortcut(QKeySequence("Ctrl+Shift+T"));
		FindHere->setObjectName("findShelfTopicsAction");
		Remove->setObjectName("removeTopicsAction");
		Agent->setObjectName("agentSettingsAction");
		connect(Find, &QAction::triggered, this, &topic_menu::find);
		connect(FindHere, &QAction::triggered, this, &topic_menu::find_here);
		connect(Remove, &QAction::triggered, this, &topic_menu::remove);
		connect(Agent, &QAction::triggered, this, [this] { Settings(); });
		prepare();
		Find->setEnabled(true); // With nothing chosen, the shortcut asks about the whole shelf.
	}
	void topic_menu::add_to(QMenuBar& aBar)
	{
		auto* menu = aBar.addMenu("&Topics");
		menu->addActions({ Find, FindHere, Remove });
		menu->addSeparator();
		menu->addAction(Agent);
		connect(menu, &QMenu::aboutToShow, this, &topic_menu::prepare);
		// The shortcut must work again once the menu, opened with nothing selected, has closed.
		connect(menu, &QMenu::aboutToHide, this, [this] { Find->setEnabled(true); });
	}
	void topic_menu::offer(QMenu& aMenu)
	{
		prepare();
		aMenu.addActions({ Find, Remove });
		connect(&aMenu, &QMenu::aboutToHide, this, [this] { Find->setEnabled(true); });
	}
	void topic_menu::prepare()
	{
		const auto  selection = Select();
		const auto  count     = selection.Recordings.size();
		const auto  name      = count == 1 ? "“" + literal(QFontMetrics(Window->font()).elidedText(selection.Name, Qt::ElideRight, 220)) + "”" : counted(count, "recording");
		const auto& shelves   = Host.shelves();
		const auto* shelf     = shelves.current();
		Find->setText(count ? "&Find topics in " + name + "…" : QStringLiteral("&Find topics in a recording…"));
		Find->setEnabled(count > 0);
		FindHere->setText(shelves.Shelves.size() > 1 && shelf ? "Find topics on “" + literal(q(shelf->Name)) + "”…" : QStringLiteral("Find topics in every recording…"));
		FindHere->setEnabled(!shelf || shelf->Topics != topic_policy::never);
		Remove->setText(count ? "&Remove topics from " + name + "…" : QStringLiteral("&Remove topics…"));
		Remove->setEnabled(count && Host.topics().Any);
	}
	void topic_menu::ask(const QString& aTitle, topic_request aRequest, const QString& aJob)
	{
		if (confirm_topics(Host, Window, aTitle, aRequest, false, Settings)) {
			Host.find_topics(std::move(aRequest), aJob.toStdString());
		}
	}
	void topic_menu::find()
	{
		const auto selection = Select();
		if (selection.Recordings.empty()) {
			find_here();
			return;
		}
		topic_request request;
		request.Sources = selection.Recordings;
		const auto what = selection.Recordings.size() == 1 ? selection.Name : counted(selection.Recordings.size(), "recording");
		ask("Find topics in " + what, std::move(request), "Topics in " + what);
	}
	void topic_menu::find_here()
	{
		const auto&   shelves = Host.shelves();
		const auto*   shelf   = shelves.Shelves.size() > 1 ? shelves.current() : nullptr;
		topic_request request;
		request.Shelf   = shelf ? shelf->Id : all_shelves;
		const auto what = shelf ? "on " + q(shelf->Name) : QStringLiteral("in every recording");
		ask("Find topics " + what, std::move(request), "Topics " + what);
	}
	void topic_menu::remove()
	{
		const auto selection = Select();
		if (selection.Recordings.empty()) {
			return;
		}
		const auto  what = selection.Recordings.size() == 1 ? "“" + selection.Name + "”" : counted(selection.Recordings.size(), "recording");
		QMessageBox sure(QMessageBox::Question, "Remove topics", "Remove the topics found in " + what + "?", QMessageBox::Cancel, Window);
		sure.setObjectName("removeTopics");
		const auto* shelf = Host.shelves().current();
		sure.setInformativeText("Transcripts and everything else stay. To have topics again, an agent has to read "
								+ QString(selection.Recordings.size() == 1 ? "it" : "them") + " again."
								+ (shelf && shelf->Topics == topic_policy::always ? " This shelf reads everything on it, so that happens with the next import." : ""));
		auto* confirm = sure.addButton("Remove topics", QMessageBox::DestructiveRole);
		sure.setDefaultButton(QMessageBox::Cancel);
		sure.exec();
		if (sure.clickedButton() == confirm) {
			Host.remove_topics(selection.Recordings);
		}
	}
} // namespace fim::qt
