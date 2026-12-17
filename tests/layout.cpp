#include "layout.hpp"

#include <iostream>

int main() {
    std::vector<keyturn::Layout> layouts(3);
    const std::u16string rows[] = {u"sghl", u"سلام", u"ыпрд"};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) layouts[i].keys[j] = rows[i][j];
    layouts[0].keys[128] = u"S";
    layouts[1].keys[128] = u"ئ";
    layouts[0].keys[256] = u"€";
    layouts[1].keys[256] = u"ریال";
    layouts[0].keys[257] = u"s"; // A duplicate must not shadow the base key.
    layouts[0].keys[25] = u"z";
    layouts[1].keys[25] = u"z";
    layouts[0].keys[26] = u"x";
    int failures = 0;
    auto check = [&](std::u16string_view input, std::size_t active, std::u16string_view expected,
                     std::size_t source, std::size_t target) {
        const auto result = keyturn::convert(input, layouts, active);
        if (result.text != expected || result.source != source || result.target != target) {
            std::cerr << "Conversion mismatch for active=" << active << ", expected " << source
                      << " -> " << target << ", got " << result.source << " -> " << result.target << '\n';
            ++failures;
        }
    };
    check(u"sghl", 0, u"سلام", 0, 1);
    check(u"سلام", 1, u"ыпрд", 1, 2);
    check(u"ыпрд", 2, u"sghl", 2, 0);
    check(u"sghl", 1, u"سلام", 0, 1);
    check(u"S\r\n\ts € x \U0001D11E", 0, u"ئ\r\n\tس ریال x \U0001D11E", 0, 1);
    check(u"z", 1, u"z", 1, 2);
    check(u"", 2, u"", 2, 0);

    // Windows Persian (as distinct from Persian Standard) maps Shift+S to damma.
    layouts[1].keys[128] = u"\u064f";
    layouts[0].keys[129] = u"G";
    layouts[1].keys[129] = u"ۀ";
    layouts[0].keys[130] = u"H";
    layouts[1].keys[130] = u"آ";
    check(u"sghl  ", 0, u"سلام  ", 0, 1);
    check(u"Sghl", 0, u"سلام", 0, 1);
    check(u"Sghl  ", 1, u"سلام  ", 0, 1);
    check(u"sghl Sghl\nSghl", 0, u"سلام سلام\nسلام", 0, 1);
    check(u"sSghl", 0, u"س\u064fلام", 0, 1);
    check(u"S", 0, u"\u064f", 0, 1);
    check(u"Hghl", 0, u"آلام", 0, 1);
    check(u"Gghl", 0, u"ۀلام", 0, 1);
    layouts.resize(1);
    check(u"sghl", 0, u"sghl", 0, 0);
    layouts.clear();
    check(u"sghl", 0, u"sghl", 0, 0);
    return failures != 0;
}
