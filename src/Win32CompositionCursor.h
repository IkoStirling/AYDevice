#pragma once

#include <string_view>

namespace ayt::device::detail {

// Translate an IMM cursor in UTF-16 code units to a UTF-8 byte boundary.
int win32CompositionCursor(std::wstring_view composition, int cursor);

} // namespace ayt::device::detail
