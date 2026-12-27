// NebulaControlText::findPressEdits and writeEdited: "Shake [remote]" said as "Press [button]", the words around kept.
#include "Game/System/NebulaControlText.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {
    int sFailures;

    void check(bool ok, const char* pWhat) {
        if (!ok) {
            printf("FAIL %s\n", pWhat);
            sFailures++;
        }
    }

    // A text in runs built piece by piece: our own words (not the game's), the remote's picture, another picture, a
    // colour tag.
    struct Text {
        std::vector< MessageRun > runs;
        std::u32string codes;
        std::vector< MessageTagRecord > tags;

        Text& say(const std::u32string& rCodes) {
            runs.push_back(MessageRun{MessageRunKind_Text, static_cast< u32 >(codes.size()), static_cast< u32 >(rCodes.size())});
            codes += rCodes;
            return *this;
        }
        Text& tag(u8 group, u16 tag) {
            runs.push_back(MessageRun{MessageRunKind_Tag, static_cast< u32 >(tags.size()), 1});
            tags.push_back(MessageTagRecord{group, MessageTagString_Codes, tag, 0, 0, 0, 0});
            return *this;
        }
        Text& remote() {
            return tag(MessageTagGroup_Picture, NebulaControlText::cRemotePicture);
        }
        Text& kept() {
            return tag(MessageTagGroup_Picture, NebulaControlText::cRemoteKeptPicture);
        }
        Text& star() {
            return tag(MessageTagGroup_Picture, 8);
        }
        Text& color() {
            return tag(MessageTagGroup_System, 0);
        }
        TextRuns view() const {
            return TextRuns{runs.data(), static_cast< u32 >(runs.size()), codes.data(), tags.data(), nullptr, nullptr};
        }
    };

    // What writeEdited writes: characters as they are, the remote's picture as '@', another tag as '#'.
    struct Sink {
        std::u32string out;
        void addCode(char32_t code) {
            out += code;
        }
        void addRecord(const TextRuns&, const MessageTagRecord& rTag) {
            out += rTag.mGroup == MessageTagGroup_Picture && rTag.mTag == NebulaControlText::cRemotePicture ? U'@' : U'#';
        }
    };

    const NebulaControlText::Phrase cEnglish[] = {
        {{U"shake", nullptr}, {U"press", nullptr}},
    };
    const NebulaControlText::Phrase cFrench[] = {
        {{U"secoue", U"la"}, {U"appuie", U"sur"}},
        {{U"secouant", U"la"}, {U"appuyant", U"sur"}},
    };
    const NebulaControlText::Phrase cSpanish[] = {
        {{U"agita", nullptr}, {U"oprime", nullptr}},
        {{U"agitas", nullptr}, {U"oprimes", nullptr}},
    };

    template < u32 N >
    std::u32string pressed(const Text& rText, const NebulaControlText::Phrase (&rPhrases)[N], u32 room = 16) {
        NebulaControlText::WordEdit edits[16];
        const TextRuns text = rText.view();
        const u32 num = NebulaControlText::findPressEdits(text, rPhrases, N, edits, room);
        Sink sink;
        NebulaControlText::writeEdited(&sink, text, edits, num);
        return sink.out;
    }
}  // namespace

int main() {
    // One word, its capital kept, the rest of the line as it was.
    Text spin;
    spin.say(U"Shake ").remote().say(U" and spin!");
    check(pressed(spin, cEnglish) == U"Press @ and spin!", "a capital word");

    // Coloured: the colour tags between the word and the picture are passed over and kept.
    Text coloured;
    coloured.say(U"Then ").color().say(U"shake ").color().remote().say(U" twice.");
    check(pressed(coloured, cEnglish) == U"Then #press #@ twice.", "a coloured word");

    // A line feed between the word and the picture.
    Text broken;
    broken.say(U"You can shake\n").remote().say(U" now.");
    check(pressed(broken, cEnglish) == U"You can press\n@ now.", "a line feed");

    // Two words, each its own: the space or line feed between them stays where it was.
    Text french;
    french.say(U"Ensuite ").color().say(U"secoue\n").color().say(U"la ").remote().say(U" !");
    check(pressed(french, cFrench) == U"Ensuite #appuie\n#sur @ !", "two words over a line feed");
    Text frenchCapital;
    frenchCapital.say(U"En secouant la ").remote().say(U".");
    check(pressed(frenchCapital, cFrench) == U"En appuyant sur @.", "two words, longer");

    // A longer word that starts like a shorter one is its own phrase or none.
    Text spanish;
    spanish.say(U"Si agitas ").remote().say(U", ¡Agita ").remote().say(U"!");
    check(pressed(spanish, cSpanish) == U"Si oprimes @, ¡Oprime @!", "each picture its own words");

    // Other words before the picture, another picture, or a mark: nothing changes.
    Text point;
    point.say(U"Point ").remote().say(U" here.");
    check(pressed(point, cEnglish) == U"Point @ here.", "another verb");
    Text shaken;
    shaken.say(U"Shaken ").remote().say(U".");
    check(pressed(shaken, cEnglish) == U"Shaken @.", "a longer word");
    Text afterStar;
    afterStar.say(U"Shake ").star().remote().say(U".");
    check(pressed(afterStar, cEnglish) == U"Shake #@.", "a picture between");
    Text mark;
    mark.say(U"Shake! ").remote();
    check(pressed(mark, cEnglish) == U"Shake! @", "a mark between");
    Text first;
    first.remote().say(U" shake");
    check(pressed(first, cEnglish) == U"@ shake", "the word after the picture");

    // The kept remote (a line that names it for something else) is not the shaken one.
    Text kept;
    kept.say(U"Shake ").kept();
    check(pressed(kept, cEnglish) == U"Shake #", "a kept remote");

    // A French word alone (the second word missing) is no phrase.
    Text half;
    half.say(U"secoue ").remote();
    check(pressed(half, cFrench) == U"secoue @", "half a phrase");

    // No room for the edits: the text as it is.
    check(pressed(french, cFrench, 1) == U"Ensuite #secoue\n#la @ !", "no room");

    // Accented letters are part of a word: "réshake" is not "shake".
    Text accented;
    accented.say(U"réshake ").remote();
    check(pressed(accented, cEnglish) == U"réshake @", "an accented word");

    if (sFailures != 0) {
        printf("%d failed\n", sFailures);
        return 1;
    }
    printf("control text: all passed\n");
    return 0;
}
