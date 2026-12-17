#include "layout.hpp"

#include <algorithm>
#include <cstdint>

namespace keyturn {
namespace {
// Index single UTF-16 units only: unrecognized sequences (including surrogate
// pairs) pass through. A target key may produce more than one character.
class ReverseMap {
    struct Entry {
        char16_t unit;
        std::uint16_t position;
    };
    std::array<Entry, 512> entries;
    std::size_t count = 0;

public:
    explicit ReverseMap(const Layout& layout) {
        for (std::uint16_t i = 0; i < layout.keys.size(); ++i) {
            const auto& key = layout.keys[i];
            if (key.size() == 1 && key[0] > u' ' && !(key[0] >= 0xd800 && key[0] <= 0xdfff))
                entries[count++] = {key[0], i};
        }
        std::sort(entries.begin(), entries.begin() + count, [](Entry a, Entry b) {
            return a.unit == b.unit ? a.position < b.position : a.unit < b.unit;
        });
    }

    int find(char16_t c) const {
        const auto end = entries.begin() + count;
        const auto it = std::lower_bound(entries.begin(), end, c,
            [](Entry entry, char16_t value) { return entry.unit < value; });
        return it != end && it->unit == c ? it->position : -1;
    }
};
// Some editors capitalize the first Latin letter automatically. On Persian
// keyboards that Shift can produce a vowel mark with no letter to attach to.
bool arabicLetterOrMark(char16_t c) {
    return (c >= 0x0620 && c <= 0x065f) || (c >= 0x066e && c <= 0x06d3) ||
           (c >= 0x0750 && c <= 0x077f);
}

bool vowelMark(std::u16string_view key) {
    return key.size() == 1 && key.front() >= 0x064b && key.front() <= 0x0652;
}
} // namespace

Conversion convert(std::u16string_view text, const std::vector<Layout>& layouts, std::size_t active) {
    if (layouts.size() < 2 || active >= layouts.size())
        return {std::u16string(text), active, active};

    // Users may have already switched the input language before noticing the mistake.
    std::size_t source = active, best = 0;
    for (std::size_t n = 0; n < layouts.size(); ++n) {
        const auto index = (active + n) % layouts.size();
        const ReverseMap map(layouts[index]);
        std::size_t score = 0;
        for (char16_t c : text) {
            const int pos = map.find(c);
            if (pos >= 0) score += pos < 256 ? 2 : 1;
        }
        if (score > best) {
            source = index;
            best = score;
        }
        if (score == 2 * text.size()) break;
    }

    Conversion result{{}, source, (source + 1) % layouts.size()};
    const ReverseMap map(layouts[source]);
    const auto& target = layouts[result.target].keys;
    result.text.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char16_t c = text[i];
        int pos = map.find(c);
        if (pos >= 128 && pos < 256 && vowelMark(target[pos]) &&
            c >= u'A' && c <= u'Z' && i + 1 < text.size() &&
            text[i + 1] >= u'a' && text[i + 1] <= u'z' &&
            (result.text.empty() || !arabicLetterOrMark(result.text.back()))) {
            const auto& base = layouts[source].keys[pos - 128];
            const auto& letter = target[pos - 128];
            if (base.size() == 1 && base.front() == c + (u'a' - u'A') &&
                letter.size() == 1 && arabicLetterOrMark(letter.front()) && !vowelMark(letter))
                pos -= 128;
        }
        if (pos >= 0 && !target[pos].empty()) result.text += target[pos];
        else result.text += c;
    }
    return result;
}
} // namespace keyturn
