#pragma once

#include <cstddef>
#include <string_view>

namespace keyturn {
// Persisted values, independent of the order in the settings menu.
enum class Mode { Selection = 0, Clipboard = 1, Word = 2, Phrase = 3, Sentence = 4, Line = 5 };
inline constexpr int defaultPhraseWords = 8;
inline constexpr int maxPhraseWords = 32;
inline constexpr std::size_t contextLimit = 256;

// Returns the first UTF-16 unit of the suffix ending at the caret, or npos.
std::size_t recentStart(std::u16string_view beforeCaret, Mode mode, int phraseWords);
} // namespace keyturn
