#pragma once

#include "Game/Util/MessageTag.hpp"

class MessageData;

// The game's lines that talk about Luigi as someone else, where the player playing Luigi would be told about himself:
// Captain Toad in the Honeyhive Galaxy ("...and then we got lost with Luigi..."). For a Luigi player that page of the
// talk is left out. The game's other lines already fit Luigi (the player's name tag, the talks' Luigi branches); the
// lost-Luigi mission's lines stay as the game has them. Only this game's player counts, so in co-op each player reads
// the lines for their own character.
namespace NebulaLuigiText {
    // rText (the game's text for its message `index` in rData), or for a Luigi player and a line above, the text without
    // the pages that name Luigi (System_PlayerName100, in the played language).
    TextRuns fit(const MessageData& rData, u32 index, const TextRuns& rText);

    // Whether a next-page tag (<1:1>) is the run.
    inline bool isPageRun(const TextRuns& rText, const MessageRun& rRun) {
        return rRun.mKind == MessageRunKind_Tag && rText.getTag(rRun).mGroup == MessageTagGroup_Display &&
               rText.getTag(rRun).mTag == cMessageTagNextPage;
    }

    // Whether the runs first to end of rText name pName (its code points, 0 after them) outside a tag: text runs next to
    // each other read as one, a tag ends a word.
    inline bool names(const TextRuns& rText, u32 first, u32 end, const char32_t* pName) {
        for (u32 run = first; run < end; run++) {
            if (rText.mRuns[run].mKind != MessageRunKind_Text) {
                continue;
            }
            for (u32 code = 0; code < rText.mRuns[run].mCount; code++) {
                u32 atRun = run;
                u32 atCode = code;
                u32 i = 0;
                while (pName[i] != 0) {
                    while (atRun < end && rText.mRuns[atRun].mKind == MessageRunKind_Text && atCode >= rText.mRuns[atRun].mCount) {
                        atRun++;
                        atCode = 0;
                    }
                    if (atRun >= end || rText.mRuns[atRun].mKind != MessageRunKind_Text ||
                        rText.getText(rText.mRuns[atRun])[atCode] != pName[i]) {
                        break;
                    }
                    atCode++;
                    i++;
                }
                if (pName[i] == 0) {
                    return true;
                }
            }
        }
        return false;
    }

    // rSrc's runs into pDst (`capacity` runs) without its pages (each up to and with its next-page tag) that name pName
    // outside a tag; the number of runs, or -1 when they do not fit, pName is empty or every page names it. The runs
    // still name rSrc's code points and tags, so the text is rSrc with pDst for its runs.
    inline s32 dropPagesNaming(MessageRun* pDst, u32 capacity, const TextRuns& rSrc, const char32_t* pName) {
        if (pName == nullptr || pName[0] == 0 || rSrc.isNone()) {
            return -1;
        }
        u32 length = 0;
        // Where the kept text's last next-page tag is: a dropped last page takes it with it.
        s32 lastPageTag = -1;
        bool kept = false;
        for (u32 first = 0; first < rSrc.mRunNum;) {
            // The page: up to and with its next-page tag, or to the end.
            u32 end = first;
            bool pageTag = false;
            while (end < rSrc.mRunNum) {
                pageTag = isPageRun(rSrc, rSrc.mRuns[end++]);
                if (pageTag) {
                    break;
                }
            }
            if (names(rSrc, first, end, pName)) {
                if (!pageTag && lastPageTag >= 0) {
                    length = static_cast< u32 >(lastPageTag);
                    lastPageTag = -1;
                }
            } else {
                if (length + (end - first) > capacity) {
                    return -1;
                }
                for (u32 run = first; run < end; run++) {
                    pDst[length++] = rSrc.mRuns[run];
                }
                lastPageTag = pageTag ? static_cast< s32 >(length) - 1 : -1;
                kept = true;
            }
            first = end;
        }
        return kept ? static_cast< s32 >(length) : -1;
    }
};  // namespace NebulaLuigiText
