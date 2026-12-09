#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_ACCESSIBILITY_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_ACCESSIBILITY_HPP

class QAbstractItemView;

namespace fim::qt {
	/// \brief Makes a view's rows readable by assistive technology.
	///
	/// Expose bounded model rows through stable persistent indices and public Qt APIs.
	void enable_row_accessibility(QAbstractItemView* aView);
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_ACCESSIBILITY_HPP
