// Finding topics from the desktop, with agents that follow a script instead of a model.
#include "fim/host.hpp"
#include "fim/library.hpp"
#include "fim/models.hpp"
#include "fim/shelf_store.hpp"
#include "fim/window.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

namespace {
	/// One topic line as an agent writes it.
	QString topic(int aStart, const char* aText, const char* aQuote)
	{
		return QString::fromUtf8(QJsonDocument(QJsonObject{ { "start", QString::fromStdString(fim::timecode(aStart * 1000)) }, { "end", QString::fromStdString(fim::timecode((aStart + 30) * 1000)) }, { "topic", aText }, { "quote", aQuote } }).toJson(QJsonDocument::Compact));
	}
	QJsonObject reply(const QString& aText, bool aHold = false)
	{
		return { { "reply", aText }, { "hold", aHold } };
	}

	/// A disposable library and both agents, found first on PATH.
	class scene
	{
		QTemporaryDir Folder;
		QByteArray    OldPath{ qgetenv("PATH") };

		bool write(const QString& aName, const QJsonArray& aContents) const
		{
			QFile file(tool(aName));
			return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(aContents).toJson()) > 0;
		}

	public:
		std::string Data{ Folder.filePath("data").toStdString() };

		scene()
		{
			for (const auto* agent : { "claude", "codex" }) {
				if (!QFile::copy(FIM_AGENT_FIXTURE, tool(agent)) || !QFile::setPermissions(tool(agent), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
					qFatal("No agent to test with");
				}
			}
			qputenv("PATH", Folder.path().toUtf8() + ":" + OldPath);
			std::filesystem::create_directories(Data);
			fim::library library(Data + "/library.sqlite3");
			library.import_track({ "/ending.vtt", "Pawn ending", "https://www.youtube.com/watch?v=abcdefghijk" },
								 { { { 0, 0, 4000, "just push it" }, { 1, 65'000, 69'000, "and he runs out of moves" }, { 2, 200'000, 204'000, "that is the trick" } }, { } });
			library.import_track({ "/swing.vtt", "Swing", "" }, { { { 0, 0, 4000, "keep the head still" } }, { } });
		}
		~scene() { qputenv("PATH", OldPath); }
		scene(const scene&)            = delete;
		scene& operator=(const scene&) = delete;

		QString tool(const QString& aName) const { return Folder.filePath(aName); }
		/// Replies in turn, whatever is asked.
		bool steps(const QJsonArray& aSteps) const { return write("steps.json", aSteps); }
		/// Replies to a prompt with these words in it.
		bool rules(const std::vector<std::pair<QString, QJsonObject>>& aRules) const
		{
			QJsonArray all;
			for (const auto& [words, step] : aRules) {
				all.append(QJsonArray{ words, step });
			}
			return write("rules.json", all);
		}
		bool make(const char* aName) const { return QFile(tool(aName)).open(QIODevice::WriteOnly); }
		/// Everything that was sent so far.
		std::vector<QJsonObject> calls() const
		{
			std::vector<QJsonObject> sent;
			QFile                    file(tool("calls.jsonl"));
			if (file.open(QIODevice::ReadOnly)) {
				while (!file.atEnd()) {
					sent.push_back(QJsonDocument::fromJson(file.readLine()).object());
				}
			}
			return sent;
		}
		std::size_t asked() const { return calls().size(); }
		std::size_t asked_with(const char* aWords) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(calls(), [aWords](const auto& aCall) { return aCall.value("prompt").toString().contains(aWords); }));
		}
		/// Two sections long, so a run can stop between them.
		void add_lecture() const
		{
			fim::track track;
			for (int n = 0; n < 700; ++n) {
				track.Cues.push_back({ n, n * 5000, n * 5000 + 4000, "sentence number " + std::to_string(n) + " of a long lecture about nothing much" });
			}
			fim::library(Data + "/library.sqlite3").import_track({ "/lecture.vtt", "Lecture", "" }, track);
		}
		QString caption(const char* aName, const char* aText) const
		{
			QFile file(tool(aName));
			if (!file.open(QIODevice::WriteOnly) || file.write(QByteArray("WEBVTT\n\n00:00:00.000 --> 00:00:04.000\n") + aText + "\n") <= 0) {
				qFatal("No captions to test with");
			}
			return file.fileName();
		}
	};

	/// The app's window and what these tests use in it.
	class desk
	{
	public:
		fim::host       Host;
		fim::qt::window Window{ Host };
		QLineEdit*      Query{ Window.findChild<QLineEdit*>("search") };
		QListView*      Library{ Window.findChild<QListView*>("library") };
		QListView*      Results{ Window.findChild<QListView*>("results") };
		QComboBox*      Kinds{ Window.findChild<QComboBox*>("resultKinds") };
		QLabel*         Count{ Window.findChild<QLabel*>("resultCount") };
		QWidget*        Strip{ Window.findChild<QWidget*>("matchTimeline") };
		QPushButton*    Play{ Window.findChild<QPushButton*>("openAtTime") };
		QPushButton*    Idle{ Window.findChild<QPushButton*>("idleFindTopics") };

		explicit desk(const scene& aScene)
			: Host(aScene.Data)
		{
			Window.resize(1240, 800);
			Window.show();
			Window.activateWindow();
		}
		bool ready() const { return Host.settings().Ready && Host.shelves().Ready && Host.imports().Ready && Library->model()->rowCount() > 0; }
		void trigger(const char* aAction) const { Window.findChild<QAction*>(aAction)->trigger(); }
		/// Opens the menu first, as its commands follow what is chosen by then.
		void pick(const char* aAction) const
		{
			auto* action = Window.findChild<QAction*>(aAction);
			for (auto* object : action->associatedObjects()) {
				if (auto* menu = qobject_cast<QMenu*>(object)) {
					menu->popup({ });
					QVERIFY(action->isEnabled());
					menu->close();
				}
			}
			action->trigger();
		}
		void choose(const char* aTitle) const
		{
			for (int row = 0; row < Library->model()->rowCount(); ++row) {
				if (Library->model()->index(row, 0).data().toString().contains(aTitle)) {
					Library->setCurrentIndex(Library->model()->index(row, 0));
				}
			}
		}
		void search(const char* aText) const
		{
			Query->setText(aText);
			QTest::keyClick(Query, Qt::Key_Return);
		}
		int     rows() const { return Results->model()->rowCount(); }
		QString spoken_row(int aRow) const { return Results->model()->index(aRow, 0).data(Qt::AccessibleTextRole).toString(); }
		/// The state of the newest job that finds topics.
		fim::import_job job() const
		{
			const auto& jobs  = Host.imports().Jobs;
			const auto  found = std::ranges::find_if(jobs.rbegin(), jobs.rend(), [](const auto& aJob) { return aJob.Topics.has_value(); });
			return found == jobs.rend() ? fim::import_job{ } : *found;
		}
		std::ptrdiff_t jobs() const
		{
			return std::ranges::count_if(Host.imports().Jobs, [](const auto& aJob) { return aJob.Topics.has_value(); });
		}
		/// Acts once the named dialog is up, since showing it does not return until it closes.
		template <class act>
		void in_dialog(const char* aName, act aAct)
		{
			auto* poll = new QTimer(&Window);
			QObject::connect(poll, &QTimer::timeout, &Window, [this, poll, aName, aAct] {
				if (auto* dialog = Window.findChild<QDialog*>(aName); dialog && dialog->isVisible()) {
					poll->stop();
					poll->deleteLater();
					const auto done = qScopeGuard([guard = QPointer<QDialog>(dialog)] {
						if (guard && guard->isVisible()) {
							guard->reject(); // A failed check must not leave the test waiting.
						}
					});
					aAct(*dialog);
				}
			});
			poll->start(10);
		}
		/// Answers the question about sending as soon as it can be answered; returns what it said.
		QString* agree()
		{
			auto* said = new QString;
			in_dialog("findTopics", [said](QDialog& aDialog) {
				auto* start = aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
				QTRY_VERIFY(start->isEnabled());
				*said = aDialog.findChild<QLabel*>("topicPlan")->text();
				start->click();
			});
			return said;
		}
	};
} // namespace

class topic_window_tests final : public QObject
{
	Q_OBJECT
	QUrl Opened;

public:
	topic_window_tests()
	{
		// Drive the standard message boxes the same way everywhere.
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	}
public slots:
	void capture(const QUrl& aUrl)
	{
		Opened = aUrl;
	}
private slots:
	void found_on_request()
	{
		const scene scene;
		QVERIFY(scene.steps({ reply(topic(64, "Zugzwang in a pawn ending", "he runs out of moves") + "\n" + topic(200, "The trick explained", "that is the trick")) }));
		desk desk(scene);
		QTRY_VERIFY(desk.ready());

		// Nothing about topics gets in the way before there are any, and nothing was asked.
		QVERIFY(!desk.Kinds->isVisible());
		QTRY_VERIFY(desk.Idle->isVisible());
		desk.choose("Pawn ending");
		QTRY_COMPARE(desk.Idle->text(), QString("Find topics in this recording…"));

		// The question names the agent, what goes to it and how much. Declining sends nothing.
		bool asked{ };
		desk.in_dialog("findTopics", [&asked](QDialog& aDialog) {
			auto* start = aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
			QTRY_VERIFY(start->isEnabled());
			QCOMPARE(aDialog.findChild<QLabel*>("topicTitle")->text(), QString("Find topics in Pawn ending"));
			QCOMPARE(aDialog.findChild<QLabel*>("topicPlan")->text(), QString("Claude Code will read 1 transcript, 3 minutes long."));
			QVERIFY(aDialog.findChild<QLabel*>("topicAbout")->text().contains("Anthropic"));
			QTRY_COMPARE(aDialog.findChild<QLabel*>("agentState")->text(), QString("Claude Code 2.1.0 is ready."));
			QVERIFY(!aDialog.findChild<QCheckBox*>("topicsAgain")->isVisible());
			QVERIFY(start->isDefault() && start->hasFocus());
			asked = true;
		});
		desk.trigger("findTopicsAction");
		QVERIFY(asked);
		QTest::qWait(50);
		QCOMPARE(desk.jobs(), 0);
		QCOMPARE(scene.asked(), 0U);

		// Agreeing does, and the recording then lists what it is about, in its order.
		const QScopedPointer said(desk.agree());
		desk.Idle->click();
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(desk.job().Title, std::string("Topics in Pawn ending"));
		QCOMPARE(desk.job().Message, std::string("Found 2 topics in 1 transcript."));
		QCOMPARE(scene.asked(), 1U);
		QCOMPARE(scene.asked_with("keep the head still"), 0U);
		QTRY_COMPARE(desk.rows(), 2);
		QCOMPARE(desk.Count->text(), QString("2 topics"));
		QCOMPARE(desk.spoken_row(0), QString("00:01:05, Pawn ending\nTopic: Zugzwang in a pawn ending\nSaid: “he runs out of moves”"));
		QTRY_VERIFY(desk.Strip->accessibleDescription().startsWith("2 topics"));
		QVERIFY(!desk.Results->currentIndex().isValid());

		// It plays from there.
		QDesktopServices::setUrlHandler("https", this, "capture");
		const auto handler = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
		desk.Results->setCurrentIndex(desk.Results->model()->index(0, 0));
		QTRY_COMPARE(desk.Play->text(), QString("Play from 00:01:05"));
		QTest::keyClick(desk.Results, Qt::Key_Return);
		QTRY_VERIFY(Opened.toString().contains("abcdefghijk"));
		QVERIFY2(Opened.toString().contains("65"), qPrintable(Opened.toString()));

		// From everywhere: a word nobody said, a word that was said, and both at once.
		desk.Window.findChild<QPushButton*>("allMedia")->click();
		desk.search("zugzwang");
		QTRY_COMPARE(desk.rows(), 1);
		QVERIFY(desk.spoken_row(0).contains("Topic: Zugzwang"));
		QVERIFY(desk.Kinds->isVisible());
		QCOMPARE(desk.Query->placeholderText(), QString("Search the words spoken and the topics in your media…"));
		desk.search("trick");
		QTRY_COMPARE(desk.rows(), 2);
		QVERIFY(desk.spoken_row(0).contains("Topic: The trick") && !desk.spoken_row(1).contains("Topic:"));
		QTRY_COMPARE(desk.Strip->accessibleDescription().section('.', 0, 0), QString("1 topic, 1 match"));
		desk.Kinds->setCurrentIndex(1);
		QTRY_COMPARE(desk.rows(), 1);
		QVERIFY(!desk.spoken_row(0).contains("Topic:"));
		QTRY_COMPARE(desk.Strip->accessibleDescription().section('.', 0, 0), QString("1 match"));
		desk.Kinds->setCurrentIndex(2);
		QTRY_VERIFY(desk.rows() == 1 && desk.spoken_row(0).contains("Topic:"));
		QTRY_COMPARE(desk.Count->text(), QString("1 topic"));

		// Finding nothing because of the choice says how to undo it.
		desk.search("head");
		auto* widen = desk.Window.findChild<QPushButton*>("widenAllKinds");
		QTRY_VERIFY(widen->isVisible());
		widen->click();
		QCOMPARE(desk.Kinds->currentIndex(), 0);
		QTRY_COMPARE(desk.rows(), 1);

		// Removing asks first and takes only the topics.
		desk.Query->clear();
		desk.choose("Pawn ending");
		QTRY_COMPARE(desk.rows(), 2);
		const auto answer = [&desk](QMessageBox::ButtonRole aRole) {
			desk.in_dialog("removeTopics", [aRole](QDialog& aDialog) {
				auto& box = dynamic_cast<QMessageBox&>(aDialog);
				QCOMPARE(box.defaultButton(), box.button(QMessageBox::Cancel));
				for (auto* button : box.buttons()) {
					if (box.buttonRole(button) == aRole) {
						button->click();
						return;
					}
				}
			});
			desk.pick("removeTopicsAction");
		};
		answer(QMessageBox::RejectRole);
		QTest::qWait(50);
		QCOMPARE(desk.rows(), 2);
		answer(QMessageBox::DestructiveRole);
		QTRY_COMPARE(desk.rows(), 0);
		QTRY_VERIFY(!desk.Kinds->isVisible());
		desk.search("moves");
		QTRY_COMPARE(desk.rows(), 1);
		QCOMPARE(scene.asked(), 1U);
	}
	void read_before_and_again()
	{
		const scene scene;
		QVERIFY(scene.steps({ reply(topic(64, "Zugzwang", "he runs out of moves")), reply(topic(0, "Pushing", "just push it")) }));
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		desk.choose("Pawn ending");
		const QScopedPointer first(desk.agree());
		desk.trigger("findTopicsAction");
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QTRY_COMPARE(desk.rows(), 1);
		bool asked{ };
		desk.in_dialog("findTopics", [&asked](QDialog& aDialog) {
			auto* start = aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
			auto* again = aDialog.findChild<QCheckBox*>("topicsAgain");
			auto* plan  = aDialog.findChild<QLabel*>("topicPlan");
			QTRY_VERIFY(again->isVisible());
			QCOMPARE(plan->text(), QString("There is nothing new to read. 1 transcript was read before."));
			QVERIFY(!start->isEnabled());
			again->click();
			QTRY_VERIFY(start->isEnabled());
			QVERIFY(plan->text().startsWith("Claude Code will read 1 transcript"));
			start->click();
			asked = true;
		});
		desk.trigger("findTopicsAction");
		QVERIFY(asked);
		QTRY_VERIFY(desk.rows() == 1 && desk.spoken_row(0).contains("Topic: Pushing"));
		QCOMPARE(scene.asked(), 2U);
	}
	void pausing_keeps_what_was_found()
	{
		const scene scene;
		scene.add_lecture();
		QVERIFY(scene.steps({ reply(topic(0, "Opening words", "sentence number 0 of")), reply("", true), reply(topic(3400, "Closing words", "sentence number 680 of")) }));
		std::string id;
		QJsonObject second;
		{
			desk desk(scene);
			QTRY_VERIFY(desk.ready());
			desk.choose("Lecture");
			const QScopedPointer said(desk.agree());
			desk.trigger("findTopicsAction");
			QTRY_COMPARE(scene.asked(), 2U);
			// The first part can be used while the second is read, and importing goes on beside it.
			QTRY_COMPARE(desk.rows(), 1);
			desk.Host.import_files({ scene.caption("beside.vtt", "words from beside").toStdString() });
			QTRY_COMPARE(desk.Host.imports().Jobs.back().State, fim::import_state::complete);
			QCOMPARE(desk.job().State, fim::import_state::running);

			desk.trigger("showImportsAction");
			auto* imports = desk.Window.findChild<QDialog*>("importsWindow");
			auto* list    = imports->findChild<QListView*>("importQueue");
			for (int row = 0; row < list->model()->rowCount(); ++row) {
				if (list->model()->index(row, 0).data().toString().contains("Topics in Lecture")) {
					list->setCurrentIndex(list->model()->index(row, 0));
				}
			}
			auto* pause = imports->findChild<QPushButton*>("pauseImport");
			QTRY_COMPARE(pause->text(), QString("Pause"));
			pause->click();
			QTRY_COMPARE(desk.job().State, fim::import_state::paused);
			QCOMPARE(desk.job().Message, std::string("Paused. Found 1 topic. Read 0 of 1 transcript to the end."));
			QCOMPARE(imports->findChild<QPushButton*>("resumeImport")->text(), QString("Read the rest"));
			if (const auto capture = qEnvironmentVariable("FIM_CAPTURE_TOPICS"); !capture.isEmpty()) {
				QVERIFY(imports->grab().save(capture + "-imports.png"));
			}
			QCOMPARE(scene.asked(), 2U);
			id     = desk.job().Id;
			second = scene.calls().back();
		}
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		QTest::qWait(100);
		QCOMPARE(desk.job().Id, id);
		QCOMPARE(desk.job().State, fim::import_state::paused);
		QCOMPARE(scene.asked(), 2U);
		QTRY_VERIFY(desk.Kinds->isVisible());
		desk.Host.resume_import(id);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(scene.asked(), 3U);
		QCOMPARE(scene.calls().back().value("prompt"), second.value("prompt"));
		desk.choose("Lecture");
		QTRY_COMPARE(desk.rows(), 2);
	}
	void an_update_waits_for_the_agent()
	{
		const scene scene;
		scene.add_lecture();
		QVERIFY(scene.steps({ reply(topic(0, "Opening words", "sentence number 0 of")), reply("", true), reply("", true), reply(topic(3400, "Closing words", "sentence number 680 of")) }));
		{
			desk desk(scene);
			QTRY_VERIFY(desk.ready());
			desk.choose("Lecture");
			const QScopedPointer said(desk.agree());
			desk.trigger("findTopicsAction");
			QTRY_COMPARE(scene.asked(), 2U);
			QVERIFY(!desk.Host.at_rest());
			desk.Host.hold_work(true);
			QTRY_VERIFY(desk.Host.at_rest());
			QCOMPARE(desk.job().State, fim::import_state::queued);
			QCOMPARE(scene.asked(), 2U);
			// Without the update it goes on by itself, and only with what is left.
			desk.Host.hold_work(false);
			QTRY_COMPARE(scene.asked(), 3U);
			QCOMPARE(scene.calls()[2].value("prompt"), scene.calls()[1].value("prompt"));
			desk.Host.hold_work(true);
			QTRY_VERIFY(desk.Host.at_rest());
		}
		// After it, the agent is not started unasked.
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		QTest::qWait(100);
		QCOMPARE(desk.job().State, fim::import_state::paused);
		QCOMPARE(scene.asked(), 3U);
		desk.Host.resume_import(desk.job().Id);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(scene.asked(), 4U);
	}
	void never_means_never()
	{
		const scene scene;
		scene.add_lecture();
		QVERIFY(scene.steps({ reply("{\"none\":true}", true) }));
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		QVERIFY(desk.Host.save_shelf({ 0, "Private", "", false, 0, fim::topic_policy::never }).empty());
		QTRY_COMPARE(desk.Host.shelves().Shelves.size(), 2U);
		const auto secret = desk.Host.shelves().Current;
		QTRY_VERIFY(!desk.Idle->isVisible());
		desk.Host.choose_shelf(fim::library_shelf);

		// Both are agreed to. While the lecture is read, the other moves to the shelf that is never read.
		fim::topic_request lecture, swing;
		lecture.Sources = { "/lecture.vtt" };
		swing.Sources   = { "/swing.vtt" };
		QVERIFY(desk.Host.find_topics(lecture, "Lecture"));
		QVERIFY(desk.Host.find_topics(swing, "Swing"));
		QTRY_COMPARE(scene.asked(), 1U);
		desk.Host.move_recordings({ "/swing.vtt" }, secret);
		QTRY_COMPARE(fim::shelf_store(fim::shelves_path(scene.Data)).placements().size(), 1U);
		QVERIFY(scene.make("go"));
		QTRY_VERIFY(desk.job().State != fim::import_state::queued && desk.job().State != fim::import_state::running);
		QVERIFY2(desk.job().Message.find("Left out 1 because of a shelf's setting.") != std::string::npos, desk.job().Message.c_str());
		QCOMPARE(scene.asked(), 2U);
		QCOMPARE(scene.asked_with("keep the head still"), 0U);

		// Asking there says so, and offers nothing to agree to.
		desk.Host.choose_shelf(secret);
		QTRY_COMPARE(desk.Library->model()->rowCount(), 1);
		desk.choose("Swing");
		bool asked{ };
		desk.in_dialog("findTopics", [&asked](QDialog& aDialog) {
			auto* plan = aDialog.findChild<QLabel*>("topicPlan");
			QTRY_COMPARE(plan->text(), QString("There is nothing new to read. 1 transcript is on a shelf that is never read."));
			QVERIFY(!aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled());
			asked = true;
		});
		desk.trigger("findTopicsAction");
		QVERIFY(asked);
	}
	void a_shelf_can_read_everything()
	{
		const scene scene;
		QVERIFY(scene.rules({ { "just push it", reply(topic(0, "Pushing", "just push it")) },
							  { "keep the head still", reply(topic(0, "Posture", "keep the head still")) },
							  { "words from beside", reply(topic(0, "Beside", "words from beside")) },
							  { "words that come later", reply(topic(0, "Later", "words that come later"), true) },
							  { "words that come last", reply(topic(0, "Last", "words that come last")) } }));
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		const auto edit = [&desk](const char* aAction, auto aFill, bool aAgree) {
			desk.in_dialog("shelfEditor", [&desk, aFill, aAgree](QDialog& aDialog) {
				aFill(aDialog);
				const QScopedPointer said(aAgree ? desk.agree() : nullptr);
				if (!aAgree) {
					desk.in_dialog("findTopics", [](QDialog& aQuestion) { aQuestion.reject(); });
				}
				aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
				if (aAgree) {
					QVERIFY2(said->startsWith("Claude Code will read 2 transcripts") && said->contains("everything that is added to this shelf later"), qPrintable(*said));
				}
			});
			desk.trigger(aAction);
		};
		const auto everything = [](QDialog& aDialog) {
			auto* topics = aDialog.findChild<QComboBox*>("shelfTopics");
			topics->setCurrentIndex(topics->findData(static_cast<int>(fim::topic_policy::always)));
			aDialog.findChild<QLineEdit*>("shelfTopicNote")->setText("name every drill");
		};
		const auto policy = [&desk] { return fim::find_shelf(desk.Host.shelves().Shelves, fim::library_shelf)->Topics; };

		// Turning it on asks first. Declining leaves the shelf as it was.
		edit("shelfSettingsAction", everything, false);
		QTest::qWait(50);
		QVERIFY(policy() == fim::topic_policy::ask);
		QCOMPARE(scene.asked(), 0U);
		edit("shelfSettingsAction", everything, true);
		QTRY_VERIFY(policy() == fim::topic_policy::always);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(scene.asked(), 2U);
		QCOMPARE(scene.asked_with("also look for: name every drill"), 2U);

		// What is imported later is read without asking, and only that.
		desk.Host.import_files({ scene.caption("beside.vtt", "words from beside").toStdString() });
		QTRY_COMPARE(scene.asked_with("words from beside"), 1U);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(scene.asked(), 3U);
		QCOMPARE(desk.jobs(), 1);
		desk.search("beside");
		QTRY_COMPARE(desk.rows(), 2);

		// Paused, it waits for its owner however much is imported.
		desk.Host.import_files({ scene.caption("later.vtt", "words that come later").toStdString() });
		QTRY_COMPARE(scene.asked(), 4U);
		desk.Host.pause_import(desk.job().Id);
		QTRY_COMPARE(desk.job().State, fim::import_state::paused);
		desk.Host.import_files({ scene.caption("last.vtt", "words that come last").toStdString() });
		QTRY_COMPARE(desk.Host.imports().Jobs.back().State, fim::import_state::complete);
		QTest::qWait(200);
		QCOMPARE(desk.jobs(), 1);
		QCOMPARE(desk.job().State, fim::import_state::paused);
		QCOMPARE(scene.asked(), 4U);
		QVERIFY(scene.make("go"));
		desk.Host.resume_import(desk.job().Id);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QCOMPARE(scene.asked(), 6U);
		QCOMPARE(desk.job().Message, std::string("Found 2 topics in 2 transcripts."));

		// Imported while the shelf is being read, a recording gets its turn.
		QVERIFY(QFile::remove(scene.tool("go")));
		QVERIFY(scene.rules({ { "words of the first", reply(topic(0, "First", "words of the first"), true) }, { "words of the second", reply(topic(0, "Second", "words of the second")) } }));
		desk.Host.import_files({ scene.caption("first.vtt", "words of the first").toStdString() });
		QTRY_COMPARE(scene.asked(), 7U);
		desk.Host.import_files({ scene.caption("second.vtt", "words of the second").toStdString() });
		QTRY_COMPARE(desk.Host.imports().Jobs.back().State, fim::import_state::complete);
		QTest::qWait(200);
		QVERIFY(scene.make("go"));
		QTRY_COMPARE(scene.asked_with("words of the second"), 1U);
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);

		// Back to asking, nothing more is read.
		edit("shelfSettingsAction", [](QDialog& aDialog) { aDialog.findChild<QComboBox*>("shelfTopics")->setCurrentIndex(0); }, false);
		QTRY_VERIFY(policy() == fim::topic_policy::ask);
		desk.Host.import_files({ scene.caption("quiet.vtt", "words nobody reads").toStdString() });
		QTRY_COMPARE(desk.Host.imports().Jobs.back().State, fim::import_state::complete);
		QTest::qWait(200);
		QCOMPARE(scene.asked(), 8U);
	}
	void agent_settings()
	{
		const scene scene;
		QVERIFY(scene.steps({ reply("{\"none\":true}") }));
		QVERIFY(scene.make("signed-out"));
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		desk.choose("Pawn ending");

		// An agent that is not signed in cannot be agreed to. The way to change it is right there.
		bool asked{ };
		desk.in_dialog("findTopics", [&asked](QDialog& aDialog) {
			QTRY_VERIFY(aDialog.findChild<QLabel*>("agentState")->text().contains("is not signed in"));
			QTRY_VERIFY(aDialog.findChild<QLabel*>("topicPlan")->text().contains("1 transcript"));
			QVERIFY(!aDialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled());
			asked = true;
			aDialog.findChild<QPushButton*>("topicAgentSettings")->click();
		});
		desk.trigger("findTopicsAction");
		QVERIFY(asked);
		auto* settings = desk.Window.findChild<QDialog*>("settingsWindow");
		QVERIFY(settings && settings->isVisible());
		auto* agent        = settings->findChild<QComboBox*>("agent");
		auto* model        = settings->findChild<QLineEdit*>("agentModel");
		auto* status       = settings->findChild<QLabel*>("agentStatus");
		auto* instructions = settings->findChild<QPlainTextEdit*>("topicInstructions");
		auto* save         = settings->findChild<QDialogButtonBox*>("settingsButtons")->button(QDialogButtonBox::Apply);
		QVERIFY(agent->isVisible() && instructions->isVisible());
		QTRY_COMPARE(status->text(), QString("Version 2.1.0, not signed in"));
		QVERIFY(QFile::remove(scene.tool("signed-out")));
		settings->findChild<QPushButton*>("checkAgent")->click();
		QTRY_COMPARE(status->text(), QString("Version 2.1.0, signed in"));

		// The other agent, a model and other instructions, used by the next run.
		const auto builtin = instructions->toPlainText();
		QVERIFY(builtin.size() > 100);
		agent->setCurrentIndex(agent->findData("codex"));
		model->setText("some-model");
		instructions->setPlainText("Only list the jokes.");
		save->click();
		QTRY_COMPARE(desk.Host.settings().Values.TopicInstructions, std::string("Only list the jokes."));
		const QScopedPointer said(desk.agree());
		desk.trigger("findTopicsAction");
		QTRY_COMPARE(desk.job().State, fim::import_state::complete);
		QVERIFY(said->startsWith("Codex will read"));
		const auto sent = scene.calls().front();
		QCOMPARE(sent.value("name").toString(), QString("codex"));
		QVERIFY(sent.value("args").toArray().contains("some-model"));
		QVERIFY(sent.value("prompt").toString().startsWith("Only list the jokes."));

		// Reset returns to the built-in ones, which are not kept as an edit.
		settings->findChild<QPushButton*>("resetInstructions")->click();
		QCOMPARE(instructions->toPlainText(), builtin);
		agent->setCurrentIndex(agent->findData("claude"));
		QVERIFY(model->text().isEmpty());
		save->click();
		QTRY_VERIFY(desk.Host.settings().Values.TopicInstructions.empty() && desk.Host.settings().Values.Agent == "claude");
		settings->reject();
	}
	void unreadable_topics_stop_nothing()
	{
		const scene      scene;
		const auto       path = QString::fromStdString(scene.Data) + "/topics.sqlite";
		const QByteArray foreign(8192, 'x');
		QFile            file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(foreign), foreign.size());
		file.close();
		desk desk(scene);
		QTRY_VERIFY(desk.ready());
		QTRY_VERIFY(!desk.Host.topics().Error.empty());
		QVERIFY(desk.Window.findChild<QLabel*>("status")->text().contains("Topics are unavailable"));
		QVERIFY(!desk.Idle->isVisible());
		desk.search("moves");
		QTRY_COMPARE(desk.rows(), 1);
		QTRY_VERIFY(desk.Strip->accessibleDescription().startsWith("1 match"));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), foreign);
	}
};
QTEST_MAIN(topic_window_tests)
#include "topic_window_tests.moc"
