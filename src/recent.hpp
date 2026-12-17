#pragma once

#include <cstddef>
#include <string_view>

namespace keyturn {
// Values 0 and 1 retain the original Windows settings representation.
enum class Mode { Selection = 0, Clipboard = 1, Word = 2, Phrase = 3 };
inline constexpr std::size_t contextLimit = 256;

// Returns the first UTF-16 unit of the suffix ending at the caret, or npos.
std::size_t recentStart(std::u16string_view beforeCaret, Mode mode);
} // namespace keyturn
