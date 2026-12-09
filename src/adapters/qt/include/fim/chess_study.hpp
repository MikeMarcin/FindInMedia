#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_CHESS_STUDY_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_CHESS_STUDY_HPP

#include "fim/host.hpp"
#include <QDialog>
#include <memory>

namespace fim::qt {
	/// \brief Dialog for chess position search and review.
	class chess_study final : public QDialog
	{
	public:
		explicit chess_study(host& aHost, QWidget* aParent = nullptr);
		~chess_study() override;

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_CHESS_STUDY_HPP
