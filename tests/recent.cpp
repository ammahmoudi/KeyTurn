#include "recent.hpp"

#include <iostream>
#include <string>

int main() {
    using keyturn::Mode;
    using View = std::u16string_view;
    int failures = 0;
    auto check = [&](View before, Mode mode, View wanted, int line, int words = keyturn::defaultPhraseWords) {
        const auto start = keyturn::recentStart(before, mode, words);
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
    check(u"a b c d", Mode::Phrase, u"d", __LINE__, 1);
    check(u"a b c d ", Mode::Phrase, u"c d ", __LINE__, 2);
    check(u"a b c d. e f", Mode::Phrase, u"e f", __LINE__, 3);
    check(u"a b c d e f g h i", Mode::Phrase, u"a b c d e f g h i", __LINE__, 9);
    std::u16string many;
    for (int i = 0; i < keyturn::maxPhraseWords; ++i) many += u"a ";
    check(u"old " + many, Mode::Phrase, many, __LINE__, keyturn::maxPhraseWords);
    check(u"old. " + many + u"more", Mode::Sentence, many + u"more", __LINE__, 1);
    check(u"old.  sghl  o,fd ", Mode::Sentence, u"sghl  o,fd ", __LINE__);
    check(u"old.sghl o,fd", Mode::Sentence, u"sghl o,fd", __LINE__);
    check(u"old\r\nsghl o,fd", Mode::Sentence, u"sghl o,fd", __LINE__);
    check(u"old\nsghl\to,fd", Mode::Sentence, u"o,fd", __LINE__);
    check(u"old. one, 2 three", Mode::Sentence, u"one, 2 three", __LINE__);
    check(u"old سلام دنیا", Mode::Sentence, u"سلام دنیا", __LINE__);
    check(u"یک؟دو سه", Mode::Sentence, u"دو سه", __LINE__);
    check(u"old!one?two", Mode::Sentence, u"two", __LINE__);
    check(u"done. ", Mode::Sentence, u"", __LINE__);
    check(u"done\r\n", Mode::Sentence, u"", __LINE__);
    check(u"old\r\n  sghl.  o,fd! sghl", Mode::Line, u"sghl.  o,fd! sghl", __LINE__, 1);
    check(u"old\nsghl.", Mode::Line, u"sghl.", __LINE__);
    check(u"old\tnew. one? two", Mode::Line, u"new. one? two", __LINE__);
    check(u"old\n  ", Mode::Line, u"", __LINE__);
    check(u"قدیمی sghl. sghl", Mode::Line, u"sghl. sghl", __LINE__);
    check(u"before\U0001D11Esghl", Mode::Word, u"sghl", __LINE__);
    check(u"before\n  ", Mode::Phrase, u"", __LINE__);
    check(u"", Mode::Word, u"", __LINE__);
    check(u"12345", Mode::Word, u"", __LINE__);
    check(u"sghl", Mode::Selection, u"", __LINE__);
    check(u"sghl", Mode::Clipboard, u"", __LINE__);
    std::u16string longWord(keyturn::contextLimit, u'a');
    check(longWord, Mode::Word, u"", __LINE__);
    check(longWord + u" sghl", Mode::Phrase, u"sghl", __LINE__);
    check(longWord + u" sghl o,fd", Mode::Sentence, u"sghl o,fd", __LINE__);
    return failures != 0;
}
