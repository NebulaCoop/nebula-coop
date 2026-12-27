#include "Game/System/NebulaControlText.hpp"
#include "Game/Screen/NebulaIcons.hpp"
#include "Game/System/Language.hpp"
#include "Game/System/MessageHolder.hpp"
#include "Game/Util/TextRunBuffer.hpp"

namespace {
    // The lines that name the remote for something else and keep its picture (F-001): the remote itself (the co-op tip,
    // which French holds under another number, and the connection errors), pointing it at the screen, and tilting or
    // twisting it (the Star Ball and the Ray). Ids, not words: a mod's words for one of these lines keep its id.
    const char* const cRemoteKept[] = {
        "2PGuidance001", "2PGuidance002", "2PGuidance003", "2PGuidance004", "2PGuidance005",                    // the co-op tip
        "CONT_01", "CONT_10", "CONT_10_2",                                                                      // the remote
        "AstroDome_Butler012", "Common_SurfingTutorial001", "DiskGardenZone_Tico001", "Layout_PointerGuidanceFrame1",
        "Layout_PointerGuidanceFrame2", "PeachCastleGardenGalaxy_Kinopio013",                                   // point it
        "Common_SurfingTutorial003", "Common_SurfingTutorial005", "Common_TamakoroTutorial004", "Common_TamakoroTutorial006",
        "HellBallZone_SignBoard001", "HellBallZone_SignBoard002", "SurfingLv2Galaxy_Penguin007", "TamakoroExBZone_SignBoard001",
        "TamakoroExBZone_SignBoard002",                                                                         // tilt it
    };

    // The kept lines' copies: their runs and tag records (the remote's pictures ours), over the text's own code points
    // and parameters. Made once a text and kept for the session (a talk holds its text from the scene's start); a text
    // that no longer fits keeps the game's pictures.
    const u32 cCopyRoom = 64;
    const u32 cRunRoom = 2048;
    const u32 cTagRoom = 1024;
    struct Copy {
        const MessageRun* mFrom;
        u32 mRunNum;
        u32 mRun;
        u32 mTag;
    };
    Copy sCopies[cCopyRoom];
    u32 sCopyNum = 0;
    MessageRun sRuns[cRunRoom];
    u32 sRunNum = 0;
    MessageTagRecord sTags[cTagRoom];
    u32 sTagNum = 0;

    bool hasRemote(const TextRuns& rText) {
        for (u32 r = 0; r < rText.mRunNum; r++) {
            const MessageRun& rRun = rText.mRuns[r];
            if (rRun.mKind != MessageRunKind_Text) {
                const MessageTagRecord& rTag = rText.getTag(rRun);
                if (rTag.mGroup == MessageTagGroup_Picture && rTag.mTag == NebulaControlText::cRemotePicture) {
                    return true;
                }
            }
        }
        return false;
    }

    bool isKept(const MessageData& rData, s32 index) {
        for (const char* pId : cRemoteKept) {
            if (rData.findMessageIndex(pId) == index) {
                return true;
            }
        }
        return false;
    }

    TextRuns viewOf(const Copy& rCopy, const TextRuns& rText) {
        return TextRuns{&sRuns[rCopy.mRun], rCopy.mRunNum, rText.mCodes, &sTags[rCopy.mTag], rText.mParams, rText.mArgRuns};
    }

    // English, French and Spanish: the words before the remote's picture ("Shake [remote]", "secoue la [remote]",
    // "agita [remote]"). The other languages keep their words; their pictures still show the spin's input.
    const NebulaControlText::Phrase cEnglish[] = {
        {{U"shake", nullptr}, {U"press", nullptr}},
    };
    const NebulaControlText::Phrase cFrench[] = {
        {{U"secoue", U"la"}, {U"appuie", U"sur"}},
        {{U"secouez", U"la"}, {U"appuyez", U"sur"}},
        {{U"secouant", U"la"}, {U"appuyant", U"sur"}},
        {{U"secouer", U"la"}, {U"appuyer", U"sur"}},
    };
    const NebulaControlText::Phrase cSpanishUs[] = {
        {{U"agita", nullptr}, {U"oprime", nullptr}},
        {{U"agitas", nullptr}, {U"oprimes", nullptr}},
    };
    const NebulaControlText::Phrase cSpanishEu[] = {
        {{U"agita", nullptr}, {U"pulsa", nullptr}},
        {{U"agitas", nullptr}, {U"pulsas", nullptr}},
    };

    const NebulaControlText::Phrase* phrasesOf(u32 language, u32* pNum) {
        switch (language) {
        case LanguageId_UsEnglish:
        case LanguageId_EuEnglish:
            *pNum = ARRAY_SIZEU(cEnglish);
            return cEnglish;
        case LanguageId_UsFrench:
        case LanguageId_EuFrench:
            *pNum = ARRAY_SIZEU(cFrench);
            return cFrench;
        case LanguageId_UsSpanish:
            *pNum = ARRAY_SIZEU(cSpanishUs);
            return cSpanishUs;
        case LanguageId_EuSpanish:
            *pNum = ARRAY_SIZEU(cSpanishEu);
            return cSpanishEu;
        default:
            *pNum = 0;
            return nullptr;
        }
    }
}  // namespace

namespace NebulaControlText {
    TextRuns keepRemote(const MessageData& rData, s32 index, const TextRuns& rText) {
        // A text with argument runs is none of the game's (its tags' strings are code points).
        if (rText.isNone() || index < 0 || rText.mArgRuns != nullptr || !::hasRemote(rText)) {
            return rText;
        }
        for (u32 i = 0; i < sCopyNum; i++) {
            if (sCopies[i].mFrom == rText.mRuns && sCopies[i].mRunNum == rText.mRunNum) {
                return ::viewOf(sCopies[i], rText);
            }
        }
        if (!::isKept(rData, index)) {
            return rText;
        }
        u32 tagNum = 0;
        for (u32 r = 0; r < rText.mRunNum; r++) {
            tagNum += rText.mRuns[r].mKind != MessageRunKind_Text ? 1 : 0;
        }
        if (sCopyNum >= cCopyRoom || sRunNum + rText.mRunNum > cRunRoom || sTagNum + tagNum > cTagRoom) {
            return rText;
        }
        Copy& rCopy = sCopies[sCopyNum++];
        rCopy = Copy{rText.mRuns, rText.mRunNum, sRunNum, sTagNum};
        for (u32 r = 0; r < rText.mRunNum; r++) {
            MessageRun run = rText.mRuns[r];
            if (run.mKind != MessageRunKind_Text) {
                MessageTagRecord tag = rText.getTag(run);
                if (tag.mGroup == MessageTagGroup_Picture && tag.mTag == cRemotePicture) {
                    tag.mTag = cRemoteKeptPicture;
                }
                run.mFirst = sTagNum - rCopy.mTag;
                sTags[sTagNum++] = tag;
            }
            sRuns[sRunNum++] = run;
        }
        return ::viewOf(rCopy, rText);
    }

    void pressForShake(TextRunBuffer* pText) {
        if (NebulaIcons::spinCode() == 0) {
            return;
        }
        u32 phraseNum = 0;
        const Phrase* pPhrases = ::phrasesOf(MR::getLanguage(), &phraseNum);
        if (pPhrases == nullptr) {
            return;
        }
        const TextRuns text = pText->view();
        WordEdit edits[16];
        const u32 editNum = findPressEdits(text, pPhrases, phraseNum, edits, ARRAY_SIZEU(edits));
        if (editNum == 0) {
            return;
        }
        TextRunBuffer edited;
        writeEdited(&edited, text, edits, editNum);
        pText->assign(edited);
    }
};  // namespace NebulaControlText
