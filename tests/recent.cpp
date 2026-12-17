#include "recent.hpp"

#include <iostream>
#include <string>

int main() {
    using keyturn::Mode;
    using View = std::u16string_view;
    int failures = 0;
    auto check = [&](View before, Mode mode, View wanted, int line) {
        const auto start = keyturn::recentStart(before, mode);
        if (wanted.empty() ? start != View::npos : start == View::npos || before.substr(start) != wanted) {
            std::cerr << "Wrong text span at test line " << line << '\n';
            ++failures;
        }
    };
    check(u"correct sghl", Mode::Word, u"sghl", __LINE__);
    check(u"correct sghl  ", Mode::Word, u"sghl  ", __LINE__);
    check(u"سلام o,fd", Mode::Phrase, u"o,fd", __LINE__);
    check(u"helloسلام", Mode::Word, u"سلام", __LINE__);
    check(u"سلام دنیا sghl o,fd", Mode::Phrase, u"sghl o,fd", __LINE__);
    check(u"before. sghl o,fd ", Mode::Phrase, u"sghl o,fd ", __LINE__);
    check(u"before  sghl o,fd", Mode::Phrase, u"sghl o,fd", __LINE__);
    check(u"before\r\nsghl o,fd", Mode::Phrase, u"sghl o,fd", __LINE__);
    check(u"before\tsghl o,fd", Mode::Phrase, u"sghl o,fd", __LINE__);
    check(u"a b c d e f g h i", Mode::Phrase, u"b c d e f g h i", __LINE__);
    check(u"before\U0001D11Esghl", Mode::Word, u"sghl", __LINE__);
    check(u"before\n  ", Mode::Phrase, u"", __LINE__);
    check(u"", Mode::Word, u"", __LINE__);
    check(u"12345", Mode::Word, u"", __LINE__);
    check(u"sghl", Mode::Selection, u"", __LINE__);
    check(u"sghl", Mode::Clipboard, u"", __LINE__);
    std::u16string longWord(keyturn::contextLimit, u'a');
    check(longWord, Mode::Word, u"", __LINE__);
    check(longWord + u" sghl", Mode::Phrase, u"sghl", __LINE__);
    return failures != 0;
}
