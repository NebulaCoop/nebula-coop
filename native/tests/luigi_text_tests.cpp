// NebulaLuigiText::dropPagesNaming: the pages of a talk that name Luigi left out, the others kept whole.
#include "Game/System/NebulaLuigiText.hpp"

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

    // A text in runs built piece by piece: plain text, the next page, a picture or a colour tag.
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
        Text& page() {
            return tag(MessageTagGroup_Display, cMessageTagNextPage);
        }
        Text& picture() {
            return tag(MessageTagGroup_Picture, 28);
        }
        Text& color() {
            return tag(MessageTagGroup_System, 3);
        }
        TextRuns view() const {
            return TextRuns{runs.data(), static_cast< u32 >(runs.size()), codes.data(), tags.data(), nullptr, nullptr};
        }
    };

    // What the kept runs say: text as it is, a page as '|', another tag as '#'; "<none>" when nothing is kept.
    std::u32string read(const TextRuns& rText, const MessageRun* pRuns, s32 num) {
        if (num < 0) {
            return U"<none>";
        }
        std::u32string out;
        for (s32 i = 0; i < num; i++) {
            if (pRuns[i].mKind == MessageRunKind_Text) {
                out.append(rText.getText(pRuns[i]), pRuns[i].mCount);
            } else {
                out += NebulaLuigiText::isPageRun(rText, pRuns[i]) ? U'|' : U'#';
            }
        }
        return out;
    }

    std::u32string dropped(const Text& rText, u32 capacity = 64, const char32_t* pName = U"Luigi") {
        MessageRun dst[64];
        const TextRuns text = rText.view();
        return read(text, dst, NebulaLuigiText::dropPagesNaming(dst, capacity, text, pName));
    }
}  // namespace

int main() {
    // Captain Toad's talk: the middle page goes, the pages either side stay with the page break between them.
    Text talk;
    talk.say(U"Oh, wow! We escaped too!").page();
    talk.say(U"\nBut then we got lost with\n").picture().say(U" ").color().say(U"Luigi").color().say(U"...").page();
    talk.say(U"\n...Oh! We found a ").color().picture().say(U" Power Star").color().say(U"!");
    check(dropped(talk) == U"Oh, wow! We escaped too!|\n...Oh! We found a ## Power Star#!", "the middle page");

    // A last page that names him takes the page break before it.
    Text lastNames;
    lastNames.say(U"Oh, wow! We escaped too!").page().say(U"\nwith Luigi...");
    check(dropped(lastNames) == U"Oh, wow! We escaped too!", "the last page");
    Text firstNames;
    firstNames.say(U"with Luigi").page().say(U"\nfound it");
    check(dropped(firstNames) == U"\nfound it", "the first page");

    // A name over two text runs counts; one cut by a tag does not.
    Text split;
    split.say(U"Lu").say(U"igi").page().say(U"kept");
    check(dropped(split) == U"kept", "a name over two runs");
    Text cut;
    cut.say(U"Lu").color().say(U"igi");
    check(dropped(cut) == U"Lu#igi", "a tag inside the name");

    // Pages that don't name him stay; every page naming him leaves the line whole.
    Text nothing;
    nothing.say(U"Oh, wow!").page().say(U"\nfound it");
    check(dropped(nothing) == U"Oh, wow!|\nfound it", "nothing to drop");
    Text longer;
    longer.say(U"Luig and Luigis");
    check(dropped(longer) == U"<none>", "a longer word naming him still counts");
    Text part;
    part.say(U"Luig");
    check(dropped(part) == U"Luig", "part of the name is not the name");
    Text only;
    only.say(U"Luigi");
    check(dropped(only) == U"<none>", "every page naming him");
    check(dropped(Text()) == U"<none>", "empty");

    // Runs that would not fit are refused, not cut.
    check(dropped(talk, 7) == U"<none>", "too long");
    check(dropped(talk, 8) == U"Oh, wow! We escaped too!|\n...Oh! We found a ## Power Star#!", "just fits");
    check(dropped(talk, 64, U"") == U"<none>", "no name");

    if (sFailures == 0) {
        printf("luigi text tests passed\n");
    }
    return sFailures == 0 ? 0 : 1;
}
