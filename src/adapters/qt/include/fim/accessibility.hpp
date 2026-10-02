#pragma once

class QAbstractItemView;

namespace fim::qt {
// Expose bounded model rows through stable persistent indices and public Qt APIs.
void enable_row_accessibility(QAbstractItemView *view);
} // namespace fim::qt
