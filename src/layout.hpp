#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace keyturn {

struct Layout {
    // Same physical position across layouts, in base, Shift, AltGr and Shift+AltGr order.
    std::array<std::u16string, 512> keys;
};

struct Conversion {
    std::u16string text;
    std::size_t source;
    std::size_t target;
};

// The active layout breaks ties when multiple layouts can produce the same text.
Conversion convert(std::u16string_view text, const std::vector<Layout>& layouts, std::size_t active);

} // namespace keyturn
