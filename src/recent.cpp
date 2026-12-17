#include "recent.hpp"

namespace keyturn {
namespace {
using View = std::u16string_view;

enum class Script { Neutral, Latin, Greek, Cyrillic, Hebrew, Arabic, Other };

// Separate adjacent writing systems without treating punctuation keys inside a
// word as separators: e.g. the US comma key produces a Persian letter.
Script script(char16_t c) {
    if ((c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') ||
        (c >= 0x00c0 && c <= 0x02af)) return Script::Latin;
    if (c >= 0x0370 && c <= 0x03ff) return Script::Greek;
    if (c >= 0x0400 && c <= 0x052f) return Script::Cyrillic;
    if (c >= 0x05d0 && c <= 0x05f2) return Script::Hebrew;
    if ((c >= 0x0620 && c <= 0x064a) || (c >= 0x066e && c <= 0x06d3) ||
        (c >= 0x0750 && c <= 0x077f)) return Script::Arabic;
    if (c >= 0x0900 && c < 0x2000) return Script::Other;
    return Script::Neutral;
}

bool space(char16_t c) {
    return c == u' ' || c == 0xa0 || c == 0x202f || (c >= 0x2000 && c <= 0x200a);
}

bool boundary(char16_t c) {
    return c < u' ' || c == 0x2028 || c == 0x2029 || c == 0x3000 ||
           (c >= 0xd800 && c <= 0xdfff) || c == 0xfffc;
}
} // namespace

std::size_t recentStart(View prefix, Mode mode, int phraseWords) {
    if (mode == Mode::Selection || mode == Mode::Clipboard) return View::npos;
    const bool boundedByWords = mode == Mode::Word || mode == Mode::Phrase;
    const auto floor = prefix.size() > contextLimit ? prefix.size() - contextLimit : 0;
    auto cursor = prefix.size();
    while (cursor > floor && space(prefix[cursor - 1])) --cursor;
    auto start = View::npos;
    Script language = Script::Neutral;
    const int limit = mode == Mode::Word ? 1 : phraseWords;
    for (int words = 0; cursor > floor && (!boundedByWords || words < limit); ++words) {
        if (boundedByWords && words && View(u".,;:!?…،؛؟。").find(prefix[cursor - 1]) != View::npos) break;
        bool letters = false;
        while (cursor > floor) {
            const char16_t c = prefix[cursor - 1];
            if (space(c) || boundary(c)) break;
            if (mode == Mode::Sentence && View(u".!?…؟۔。！？").find(c) != View::npos) break;
            const auto group = script(c);
            if (group != Script::Neutral) {
                if (language != Script::Neutral && language != group) break;
                language = group;
                letters = true;
            }
            --cursor;
        }
        // Never take a word cut off by a bounded accessibility query.
        if (cursor == floor && prefix.size() >= contextLimit) break;
        if (letters) start = cursor;
        else if (boundedByWords) break;
        if (cursor == floor || !space(prefix[cursor - 1])) break;
        --cursor;
        if (!boundedByWords) {
            while (cursor > floor && space(prefix[cursor - 1])) --cursor;
        } else if (cursor > floor && space(prefix[cursor - 1])) break;
    }
    return start;
}
} // namespace keyturn
