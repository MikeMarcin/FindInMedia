#include "fim/shelf_menu.hpp"
#include "fim/accessibility.hpp"
#include "fim/models.hpp"
#include "fim/topic_menu.hpp"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QVBoxLayout>
#include <algorithm>
#include <numeric>

namespace fim::qt {
	namespace {
		constexpr int kHeadingName = 130; ///< Room for the shelf's name beside Import…, in pixels.

		/// Menus and buttons read & as a mnemonic; a name means it literally.
		QString literal(QString aText)
		{
			return aText.replace('&', "&&");
		}
		QString counted(std::size_t aCount)
		{
			return aCount == 1 ? QStringLiteral("1 recording") : QString::number(aCount) + " recordings";
		}
	} // namespace

	void edit_shelf(host& aHost, QWidget* aParent, const shelf& aShelf, const std::vector<std::string>& aRecordings)
	{
		QDialog dialog(aParent);
		dialog.setObjectName("shelfEditor");
		dialog.setWindowTitle(aShelf.Id ? "Shelf settings" : "New shelf");
		dialog.setMinimumWidth(440);
		auto* layout = new QVBoxLayout(&dialog);
		layout->setContentsMargins(kPaneMargin, kPaneMargin, kPaneMargin, kPaneMargin);
		layout->setSpacing(kCardGap);
		auto* about = new QLabel(&dialog);
		about->setTextFormat(Qt::PlainText);
		about->setWordWrap(true);
		about->setText(aShelf.Id                 ? QStringLiteral("What you import on this shelf starts from these choices.")
						   : aRecordings.empty() ? QStringLiteral("A shelf keeps one subject apart. What you import while you are on it lands there.")
												 : counted(aRecordings.size()) + (aRecordings.size() == 1 ? " moves" : " move") + " to this shelf.");
		style_muted(about);
		layout->addWidget(about);
		auto* form = new QFormLayout;
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		auto* name = new quiet_field(q(aShelf.Name), &dialog);
		name->setObjectName("shelfName");
		name->setAccessibleName("Shelf name");
		name->setPlaceholderText("Chess, Golf, Programming…");
		form->addRow("&Name", name);
		auto* language = new quiet_field(q(aShelf.CaptionLanguage), &dialog);
		language->setObjectName("shelfLanguage");
		language->setAccessibleName("Caption language for this shelf");
		language->setPlaceholderText("Same as Settings (" + q(aHost.settings().Values.CaptionLanguage) + ")");
		form->addRow("Caption &language", language);
		layout->addLayout(form);
		auto* chess = new QCheckBox("Start with chess analysis &ticked", &dialog);
		chess->setObjectName("shelfChess");
		chess->setChecked(aShelf.Chess);
		layout->addWidget(chess);
		auto* reading = new QFormLayout;
		reading->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		auto* topics = new quiet_combo(&dialog);
		topics->setObjectName("shelfTopics");
		topics->setAccessibleName("When an agent may find topics on this shelf");
		topics->addItem("When I ask", static_cast<int>(topic_policy::ask));
		topics->addItem("In everything here, now and later", static_cast<int>(topic_policy::always));
		topics->addItem("Never read this shelf", static_cast<int>(topic_policy::never));
		topics->setCurrentIndex(topics->findData(static_cast<int>(aShelf.Topics)));
		enable_row_accessibility(topics->view());
		reading->addRow("Find &topics", topics);
		auto* note = new quiet_field(q(aShelf.TopicNote), &dialog);
		note->setObjectName("shelfTopicNote");
		note->setAccessibleName("What to look for on this shelf");
		note->setPlaceholderText("Optional, such as: name every opening");
		note->setEnabled(aShelf.Topics != topic_policy::never);
		reading->addRow("Look &for", note);
		QObject::connect(topics, &QComboBox::currentIndexChanged, &dialog, [topics, note] { note->setEnabled(topics->currentData().toInt() != static_cast<int>(topic_policy::never)); });
		reading->labelForField(topics)->setMinimumWidth(form->labelForField(language)->sizeHint().width()); // Both forms line up.
		layout->addLayout(reading);
		auto* problem = new QLabel(&dialog);
		problem->setObjectName("shelfProblem");
		problem->setTextFormat(Qt::PlainText);
		problem->setWordWrap(true);
		problem->hide();
		layout->addWidget(problem);
		auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
		buttons->button(QDialogButtonBox::Ok)->setText(aShelf.Id ? "Save" : "Make shelf");
		layout->addWidget(buttons);
		QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
		QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
			auto edited            = aShelf;
			edited.Name            = name->text().toStdString();
			edited.CaptionLanguage = language->text().toStdString();
			edited.Chess           = chess->isChecked();
			edited.Topics          = static_cast<topic_policy>(topics->currentData().toInt());
			edited.TopicNote       = note->text().toStdString();
			std::string refusal;
			try {
				edited = plan_shelf(std::move(edited), aHost.shelves().Shelves);
			} catch (const error& wrong) {
				refusal = wrong.what();
			}
			if (refusal.empty() && edited.Topics == topic_policy::always && aShelf.Topics != topic_policy::always) {
				topic_request request;
				request.Sources = aRecordings;
				request.Shelf   = aShelf.Id;
				if (!aShelf.Id && aRecordings.empty()) {
					request.Sources.emplace_back(); // An empty new shelf: nothing to read yet.
				}
				if (!confirm_topics(aHost, &dialog, "Find topics in everything on " + q(edited.Name), request, true)) {
					return;
				}
			}
			if (refusal.empty()) {
				refusal = aHost.save_shelf(std::move(edited), aRecordings);
			}
			if (refusal.empty()) {
				dialog.accept();
				return;
			}
			problem->setText(q(refusal) + ".");
			problem->show();
			name->setFocus();
		});
		name->selectAll();
		dialog.exec();
	}
	void fill_move_menu(QMenu& aMenu, host& aHost, QWidget* aParent, const std::vector<std::string>& aRecordings, shelf_id aFrom,
						const std::function<void(shelf_id)>& aMoved)
	{
		aMenu.clear();
		const auto& shelves = aHost.shelves();
		for (const auto& shelf : shelves.Shelves) {
			if (shelves.Shelves.size() > 1 && shelf.Id != aFrom) {
				QObject::connect(aMenu.addAction(literal(q(shelf.Name))), &QAction::triggered, aParent, [&aHost, aRecordings, aMoved, id = shelf.Id] {
					aHost.move_recordings(aRecordings, id);
					aMoved(id);
				});
			}
		}
		aMenu.addSeparator();
		QObject::connect(aMenu.addAction("New shelf…"), &QAction::triggered, aParent, [&aHost, aParent, aRecordings] { edit_shelf(aHost, aParent, { }, aRecordings); });
	}

	shelf_menu::shelf_menu(host& aHost, QWidget* aWindow, std::function<shelf_selection()> aSelect, std::function<void(shelf_id)> aMoved)
		: quiet_button({ }, aWindow)
		, Host(aHost)
		, Window(aWindow)
		, Select(std::move(aSelect))
		, Moved(std::move(aMoved))
		, Choices(new QActionGroup(this))
		, BeforeNew(new QAction(this))
		, New(new QAction("&New shelf…", this))
		, Edit(new QAction("Shelf &settings…", this))
		, Delete(new QAction("&Delete shelf…", this))
		, Move(new QMenu("&Move to", this))
		, MoveSource(new QMenu("Move this so&urce to", this))
	{
		setObjectName("shelfMenu");
		auto title = font();
		title.setPointSizeF(title.pointSizeF() * 1.25);
		title.setWeight(QFont::DemiBold);
		setFont(title);
		BeforeNew->setSeparator(true);
		New->setObjectName("newShelfAction");
		New->setShortcut(QKeySequence("Ctrl+Shift+N"));
		Edit->setObjectName("shelfSettingsAction");
		Delete->setObjectName("deleteShelfAction");
		Move->setObjectName("moveToShelf");
		MoveSource->setObjectName("moveSourceToShelf");
		connect(New, &QAction::triggered, Window, [this] { edit_shelf(Host, Window, { }); });
		connect(Edit, &QAction::triggered, Window, [this] {
			if (const auto* shelf = Host.shelves().current()) {
				edit_shelf(Host, Window, *shelf);
			}
		});
		connect(Delete, &QAction::triggered, Window, [this] {
			const auto* current = Host.shelves().current();
			if (!current || current->Id == library_shelf) {
				return;
			}
			const auto  shelf = *current;
			QMessageBox sure(QMessageBox::Question, "Delete shelf", "Delete the shelf “" + q(shelf.Name) + "”?", QMessageBox::Cancel, Window);
			sure.setObjectName("deleteShelf");
			sure.setInformativeText("Its recordings go to " + q(Host.shelves().Shelves.front().Name) + ". Nothing you imported is deleted.");
			auto* confirm = sure.addButton("Delete shelf", QMessageBox::DestructiveRole);
			sure.setDefaultButton(QMessageBox::Cancel);
			sure.exec();
			if (sure.clickedButton() == confirm) {
				Host.delete_shelf(shelf.Id);
			}
		});
		auto* menu = new QMenu(this);
		fill(*menu);
		setMenu(menu);
		present(Host.shelves());
	}
	void shelf_menu::add_to(QMenuBar& aBar)
	{
		fill(*aBar.addMenu("&Shelf"));
		Listed.clear();
		present(Host.shelves());
	}
	void shelf_menu::fill(QMenu& aMenu)
	{
		aMenu.addActions({ BeforeNew, New, Edit, Delete });
		aMenu.addSeparator();
		aMenu.addActions({ Move->menuAction(), MoveSource->menuAction() });
		connect(&aMenu, &QMenu::aboutToShow, this, [this] { prepare(); });
		Menus.push_back(&aMenu);
	}
	void shelf_menu::prepare()
	{
		const auto selection = Select();
		const auto usable    = Host.shelves().Error.empty();
		Move->setTitle(selection.Recordings.size() == 1   ? "&Move “" + literal(fontMetrics().elidedText(selection.Name, Qt::ElideRight, 220)) + "” to"
						   : selection.Recordings.empty() ? QStringLiteral("&Move to")
														  : "&Move " + counted(selection.Recordings.size()) + " to");
		Move->menuAction()->setEnabled(usable && !selection.Recordings.empty());
		fill_move_menu(*Move, Host, Window, selection.Recordings, Host.shelves().Current, Moved);

		const auto& shelves = Host.shelves();
		MoveSource->clear();
		MoveSource->setTitle("Move everything from “" + literal(fontMetrics().elidedText(selection.SourceName, Qt::ElideRight, 220)) + "” to");
		MoveSource->menuAction()->setVisible(usable && shelves.Shelves.size() > 1 && !selection.SourceUrl.empty());
		for (const auto& shelf : shelves.Shelves) {
			if (shelf.Id != shelves.Current) {
				connect(MoveSource->addAction(literal(q(shelf.Name))), &QAction::triggered, Window, [this, url = selection.SourceUrl, id = shelf.Id] {
					Host.move_source(url, id);
					Moved(id);
				});
			}
		}
	}
	void shelf_menu::offer_move(QMenu& aMenu)
	{
		prepare();
		aMenu.addAction(Move->menuAction());
	}
	void shelf_menu::present(const shelves_projection& aShelves)
	{
		const auto* current = aShelves.current();
		const bool  several = aShelves.Shelves.size() > 1;
		const bool  usable  = aShelves.Error.empty();
		const auto  name    = !usable ? QStringLiteral("All recordings") : current ? q(current->Name)
																				   : QStringLiteral("All shelves");
		const auto  items   = current ? current->Items : std::accumulate(aShelves.Shelves.begin(), aShelves.Shelves.end(), std::int64_t{ }, [](auto aSum, const auto& aShelf) { return aSum + aShelf.Items; });
		const auto  count   = items ? " (" + QString::number(items) + ")" : QString{ };
		setText(literal(fontMetrics().elidedText(name, Qt::ElideRight, kHeadingName)) + count);
		setAccessibleName("Shelf: " + name + (items == 1 ? ", 1 transcript" : ", " + QString::number(items) + " transcripts"));
		setAccessibleDescription("Switch, make or change shelves, and move recordings");
		setToolTip(usable ? name + "\nSwitch, make or change shelves, and move recordings" : q(aShelves.Error));
		updateGeometry();

		New->setEnabled(usable);
		Edit->setEnabled(usable && current);
		Delete->setEnabled(usable && current && current->Id != library_shelf);
		// Counts change with every import; the choices only when a shelf does.
		const auto same = [](const auto& aA, const auto& aB) { return aA.Id == aB.Id && aA.Name == aB.Name; };
		if (!std::ranges::equal(Listed, aShelves.Shelves, same)) {
			Listed = aShelves.Shelves;
			qDeleteAll(Choices->actions());
			const auto offer = [this](const QString& aName, shelf_id aId, int aKey) {
				auto* choice = new QAction(literal(aName), Choices);
				choice->setCheckable(true);
				choice->setData(QVariant::fromValue<qlonglong>(aId));
				if (aKey < 10) {
					choice->setShortcut(QKeySequence("Ctrl+" + QString::number(aKey)));
				}
				connect(choice, &QAction::triggered, Window, [this, aId] { Host.choose_shelf(aId); });
				for (auto* menu : Menus) {
					menu->insertAction(BeforeNew, choice);
				}
			};
			if (several) {
				int key = 0;
				for (const auto& shelf : Listed) {
					offer(q(shelf.Name), shelf.Id, ++key);
				}
				offer("All shelves", all_shelves, 0);
			}
		}
		for (auto* choice : Choices->actions()) {
			choice->setChecked(choice->data().toLongLong() == aShelves.Current);
		}
	}
} // namespace fim::qt
