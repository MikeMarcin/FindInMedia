#include "fim/youtube_dialog.hpp"
#include "fim/accessibility.hpp"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <algorithm>
namespace fim::qt {
	namespace {
		QString q(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		QLabel* label(QString aText, QWidget* aParent)
		{
			auto* result = new QLabel(std::move(aText), aParent);
			result->setTextFormat(Qt::PlainText);
			return result;
		}
	} // namespace
	struct you_tube_dialog::impl
	{
		you_tube_dialog&                 Dialog;
		host&                            Host;
		source_page                      Page;
		std::string                      BatchId;
		bool                             Importing{ };
		std::function<void(std::size_t)> DiscoverPage;
		QFormLayout*                     Form;
		QLineEdit *                      Url, *Language;
		QCheckBox *                      Playlist, *Refresh;
		QSpinBox*                        Limit;
		QHBoxLayout*                     Navigation;
		QPushButton *                    Discover, *Previous, *Next, *Browse, *Import, *Stop, *Resume;
		QTreeWidget*                     Entries;
		QLabel*                          Explanation;
		QDialogButtonBox*                Buttons;
		impl(you_tube_dialog& aD, host& aH, std::string aLanguageValue)
			: Dialog(aD)
			, Host(aH)
		{
			Dialog.setObjectName("youtubeImport");
			Dialog.setWindowTitle("Import YouTube captions");
			Dialog.resize(850, 580);
			Form = new QFormLayout(&Dialog);
			Form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			Url = new QLineEdit(&Dialog);
			Url->setObjectName("youtubeUrl");
			Url->setPlaceholderText("YouTube video, playlist or channel URL");
			Url->setMaxLength(4096);
			Url->setAccessibleName("YouTube video, playlist or channel URL");
			Language = new QLineEdit(q(aLanguageValue), &Dialog);
			Language->setObjectName("captionLanguage");
			Language->setMaxLength(16);
			Language->setAccessibleName("Caption language");
			Playlist = new QCheckBox("Use playlist from a video URL", &Dialog);
			Refresh  = new QCheckBox("Refresh existing captions", &Dialog);
			Limit    = new QSpinBox(&Dialog);
			Limit->setObjectName("youtubeImportLimit");
			Limit->setRange(1, 50);
			Limit->setValue(5);
			Limit->setAccessibleName("Maximum videos for this import");
			Form->addRow("Source URL", Url);
			Form->addRow("Language", Language);
			Form->addRow(Playlist);
			Form->addRow(Refresh);
			Form->addRow("Import limit", Limit);
			Navigation = new QHBoxLayout;
			Discover   = new QPushButton("Discover", &Dialog);
			Discover->setObjectName("youtubeDiscover");
			Previous = new QPushButton("Previous", &Dialog);
			Next     = new QPushButton("Next", &Dialog);
			Previous->setEnabled(false);
			Next->setEnabled(false);
			Navigation->addWidget(Discover);
			Navigation->addWidget(Previous);
			Navigation->addWidget(Next);
			Browse = new QPushButton("Browse selected playlist", &Dialog);
			Browse->setObjectName("youtubeBrowsePlaylist");
			Navigation->addWidget(Browse);
			Form->addRow(Navigation);
			Entries = new QTreeWidget(&Dialog);
			Entries->setObjectName("youtubeEntries");
			Entries->setAccessibleName("Discovered videos and playlists");
			Entries->setHeaderLabels({ "Select / title", "Type", "Availability / import outcome" });
			enable_row_accessibility(Entries);
			Entries->setRootIsDecorated(false);
			Entries->setSelectionMode(QAbstractItemView::SingleSelection);
			Entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
			Form->addRow(Entries);
			Explanation = label("Discover a source, select videos, then import. Double-click a "
								"playlist to browse it. Only selected captions are retained.",
								&Dialog);
			Explanation->setWordWrap(true);
			Form->addRow(Explanation);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &Dialog);
			Import  = Buttons->button(QDialogButtonBox::Ok);
			Import->setText("Import selected");
			Import->setEnabled(false);
			Buttons->button(QDialogButtonBox::Cancel)->setText("Close");
			Stop   = new QPushButton("Cancel current job", &Dialog);
			Resume = new QPushButton("Resume unfinished", &Dialog);
			Resume->setEnabled(false);
			Buttons->addButton(Stop, QDialogButtonBox::ActionRole);
			Buttons->addButton(Resume, QDialogButtonBox::ActionRole);
			Form->addRow(Buttons);

			DiscoverPage = [this](std::size_t aOffset) {
				Import->setEnabled(false);
				Host.resolve_youtube(Url->text().toStdString(), aOffset, Playlist->isChecked());
			};
			QObject::connect(Discover, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(0); });
			QObject::connect(Previous, &QPushButton::clicked, &Dialog,
							 [this] { DiscoverPage(Page.Offset >= 50 ? Page.Offset - 50 : 0); });
			QObject::connect(Next, &QPushButton::clicked, &Dialog,
							 [this] { DiscoverPage(Page.Offset + 50); });
			QObject::connect(Url, &QLineEdit::textChanged, &Dialog, [this] {
				Page = { };
				Entries->clear();
				Import->setEnabled(false);
				Host.cancel_source_discovery();
			});
			QObject::connect(Playlist, &QCheckBox::toggled, &Dialog, [this] {
				Page = { };
				Entries->clear();
				Import->setEnabled(false);
				Host.cancel_source_discovery();
			});
			QObject::connect(&Host, &host::source_changed, &Dialog, [this](const source_projection& aP) {
				Discover->setEnabled(!aP.Busy && !Importing);
				if (aP.Busy) {
					Explanation->setText("Discovering YouTube source…");
					return;
				}
				if (!aP.Error.empty()) {
					Explanation->setText(q(aP.Error));
					return;
				}
				Page = aP.Page;
				Entries->clear();
				Previous->setEnabled(Page.Offset > 0);
				Next->setEnabled(Page.HasMore);
				Import->setEnabled(
					std::any_of(Page.Entries.begin(), Page.Entries.end(),
								[](const auto& aE) { return aE.Source.Kind == source_kind::video; }));
				for (std::size_t n = 0; n < Page.Entries.size(); ++n) {
					const auto& e   = Page.Entries[n];
					auto*       row = new QTreeWidgetItem(
						Entries, { q(e.Title), q(source_kind_name(e.Source.Kind)), q(e.Availability) });
					row->setData(0, Qt::UserRole, q(e.Source.Url));
					if (e.Source.Kind == source_kind::video) {
						row->setCheckState(0, n < static_cast<std::size_t>(Limit->value()) ? Qt::Checked : Qt::Unchecked);
					}
				}
				Explanation->setText(Page.HasMore ? "More entries are available. Select videos on "
													"this page, or browse a playlist."
												  : "Select videos to import captions. Missing "
													"captions and per-video failures will be shown.");
			});
			QObject::connect(
				Entries, &QTreeWidget::itemActivated, &Dialog, [this](QTreeWidgetItem* aRow, int) {
					auto target = aRow->data(0, Qt::UserRole).toString();
					try {
						if (plan_youtube_source(target.toStdString()).Kind != source_kind::video) {
							Url->setText(target);
							DiscoverPage(0);
						}
					} catch (const error& e) {
						Explanation->setText(q(e.what()));
					}
				});
			QObject::connect(Browse, &QPushButton::clicked, &Dialog, [this] {
				if (auto* row = Entries->currentItem()) {
					emit Entries->itemActivated(row, 0);
				}
			});
			QObject::connect(Buttons, &QDialogButtonBox::accepted, &Dialog, [this] {
				std::vector<std::string> selected;
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
					if (row->checkState(0) == Qt::Checked) {
						selected.push_back(row->data(0, Qt::UserRole).toString().toStdString());
					}
				}
				if (selected.empty() || selected.size() > static_cast<std::size_t>(Limit->value())) {
					Explanation->setText("Select at least one video, up to the import limit.");
					return;
				}
				Importing = true;
				Import->setEnabled(false);
				Discover->setEnabled(false);
				Resume->setEnabled(false);
				Host.import_collection(Page, std::move(selected), Language->text().toStdString(),
									   Refresh->isChecked());
			});
			QObject::connect(
				&Host, &host::caption_batch_changed, &Dialog, [this](const caption_batch& aB) {
					if (aB.Id.empty()) {
						return;
					}
					BatchId = aB.Id;
					bool unfinished{ };
					for (const auto& i : aB.Items) {
						unfinished |= i.State == "pending" || i.State == "failed" || i.State == "cancelled";
						for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
							auto* row = Entries->topLevelItem(n);
							if (row->data(0, Qt::UserRole).toString() == q(i.Entry.Source.Url)) {
								row->setText(2,
											 q(i.State) + (i.Error.empty() ? "" : " · " + q(i.Error)));
								row->setToolTip(2, q(i.Error));
							}
						}
					}
					Resume->setProperty("unfinished", unfinished);
					Explanation->setText(
						"Batch " + q(aB.Id) + " · completed captions remain usable. Video stays on YouTube.");
				});
			QObject::connect(
				&Host, &host::operation_changed, &Dialog, [this](const operation_projection& aP) {
					Importing = aP.Busy;
					Import->setEnabled(
						!aP.Busy && std::any_of(Page.Entries.begin(), Page.Entries.end(), [](const auto& aE) { return aE.Source.Kind == source_kind::video; }));
					Discover->setEnabled(!aP.Busy);
					Resume->setEnabled(!aP.Busy && !BatchId.empty() && Resume->property("unfinished").toBool());
					if (aP.Error) {
						Explanation->setText(q(aP.Message));
					}
				});
			QObject::connect(Stop, &QPushButton::clicked, &Dialog, [this] {
				Host.cancel_source_discovery();
				Host.cancel_operation();
			});
			QObject::connect(Resume, &QPushButton::clicked, &Dialog, [this] {
				Resume->setEnabled(false);
				Host.resume_youtube(BatchId);
			});
			QObject::connect(Buttons, &QDialogButtonBox::rejected, &Dialog, &QDialog::reject);
			QObject::connect(&Dialog, &QDialog::finished, &Dialog,
							 [this] { Host.cancel_source_discovery(); });
		}
	};
	you_tube_dialog::you_tube_dialog(host& aHost, std::string aLanguage, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(*this, aHost, std::move(aLanguage)))
	{ }
	you_tube_dialog::~you_tube_dialog() = default;
} // namespace fim::qt
