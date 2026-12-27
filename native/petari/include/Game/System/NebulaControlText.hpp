#pragma once

#include "Game/Util/MessageTag.hpp"

class MessageData;
class TextRunBuffer;

// The game's lines that teach a shake of the Wii Remote ("Shake [remote] to spin!") as the player plays without one: the
// remote's picture shows the spin's key or button (CustomTagProcessor::exePictureGroup, NebulaIcons::spinCode) and the
// line says to press it ("Press [button] to spin!"), as a controller's prompt does. The lines that name the remote for
// something else (the remote itself, pointing it, tilting it) keep its picture and their words.
namespace NebulaControlText {
    // The picture tag of the Wii Remote (the picture font's 0x33).
    const u16 cRemotePicture = 3;
    // Ours: the remote's picture in a line that names it for something else (keepRemote); it always shows the remote.
    const u16 cRemoteKeptPicture = 0xFF03;
    const char32_t cRemoteCode = 0x33;

    // rText (the text of the message `index` of rData, or a mod's words for it; -1 for a line the file lacks), or for a
    // line that names the remote for something else, the same text with its remote pictures cRemoteKeptPicture.
    TextRuns keepRemote(const MessageData& rData, s32 index, const TextRuns& rText);
    // A box's text as it is set (ReplaceTagProcessor::ReplaceRuns): while a spin's key or button shows for the remote, the
    // words before each remote picture that say to shake it say to press it, in the played language.
    void pressForShake(TextRunBuffer* pText);

    // The words that say to shake the remote and the words that say to press a button in their place, one or two words
    // each (the second null for one), in reading order and in small letters. A match keeps its first letter's case.
    struct Phrase {
        const char32_t* mFrom[2];
        const char32_t* mTo[2];
    };

    // Some of a text run's code points (mCount from mFirst of run mRun) written as mTo.
    struct WordEdit {
        u32 mRun;
        u32 mFirst;
        u32 mCount;
        const char32_t* mTo;
    };

    inline bool isSpace(char32_t code) {
        return code == U' ' || code == U'\n' || code == U'\t' || code == 0xA0 || code == 0x3000;
    }

    // A Latin letter: ASCII's and Latin-1's and Latin Extended-A's (é, ñ, ç).
    inline bool isLetter(char32_t code) {
        return (code >= U'a' && code <= U'z') || (code >= U'A' && code <= U'Z') ||
               (code >= 0xC0 && code <= 0x17F && code != 0xD7 && code != 0xF7);
    }

    inline char32_t toSmall(char32_t code) {
        if ((code >= U'A' && code <= U'Z') || (code >= 0xC0 && code <= 0xDE && code != 0xD7)) {
            return code + 0x20;
        }
        return code;
    }

    inline char32_t toCapital(char32_t code) {
        if ((code >= U'a' && code <= U'z') || (code >= 0xE0 && code <= 0xFE && code != 0xF7)) {
            return code - 0x20;
        }
        return code;
    }

    // A colour tag (the game's words to shake are often coloured): passed over between the words and the picture.
    inline bool isPassedTag(const MessageTagRecord& rTag) {
        return rTag.mGroup == MessageTagGroup_System;
    }

    // The word before the place (run *pRun, before its code point *pCode) as an edit of nothing yet, the spaces and
    // colour tags between passed over; the place moves to the word's start. False when something else comes first (a
    // mark, another tag, the text's start).
    inline bool wordBefore(const TextRuns& rText, u32* pRun, u32* pCode, WordEdit* pWord) {
        u32 run = *pRun;
        u32 code = *pCode;
        for (;;) {
            if (code == 0) {
                if (run == 0) {
                    return false;
                }
                run--;
                const MessageRun& rRun = rText.mRuns[run];
                if (rRun.mKind == MessageRunKind_Text) {
                    code = rRun.mCount;
                } else if (!isPassedTag(rText.getTag(rRun))) {
                    return false;
                }
                continue;
            }
            if (!isSpace(rText.getText(rText.mRuns[run])[code - 1])) {
                break;
            }
            code--;
        }
        const u32 end = code;
        while (code > 0 && isLetter(rText.getText(rText.mRuns[run])[code - 1])) {
            code--;
        }
        if (code == end) {
            return false;
        }
        *pWord = WordEdit{run, code, end - code, nullptr};
        *pRun = run;
        *pCode = code;
        return true;
    }

    inline bool isWord(const TextRuns& rText, const WordEdit& rWord, const char32_t* pWord) {
        const char32_t* pCodes = rText.getText(rText.mRuns[rWord.mRun]) + rWord.mFirst;
        for (u32 i = 0; i < rWord.mCount; i++) {
            if (pWord[i] == 0 || toSmall(pCodes[i]) != pWord[i]) {
                return false;
            }
        }
        return pWord[rWord.mCount] == 0;
    }

    // The edits that make rText's words before each remote picture say to press instead of shake: the first of the
    // phrases whose words come right before it (spaces, line feeds and colour tags between them). At most `room`, in the
    // text's order; their number.
    inline u32 findPressEdits(const TextRuns& rText, const Phrase* pPhrases, u32 phraseNum, WordEdit* pEdits, u32 room) {
        u32 num = 0;
        for (u32 r = 0; r < rText.mRunNum; r++) {
            const MessageRun& rRun = rText.mRuns[r];
            if (rRun.mKind == MessageRunKind_Text) {
                continue;
            }
            const MessageTagRecord& rTag = rText.getTag(rRun);
            if (rTag.mGroup != MessageTagGroup_Picture || rTag.mTag != cRemotePicture) {
                continue;
            }
            // The two words before it, the nearer first.
            WordEdit words[2];
            u32 wordNum = 0;
            u32 run = r;
            u32 code = 0;
            while (wordNum < 2 && wordBefore(rText, &run, &code, &words[wordNum])) {
                wordNum++;
            }
            for (u32 p = 0; p < phraseNum; p++) {
                const Phrase& rPhrase = pPhrases[p];
                const u32 length = rPhrase.mFrom[1] != nullptr ? 2 : 1;
                bool same = length <= wordNum && num + length <= room;
                for (u32 i = 0; i < length && same; i++) {
                    same = isWord(rText, words[length - 1 - i], rPhrase.mFrom[i]);
                }
                if (!same) {
                    continue;
                }
                for (u32 i = 0; i < length; i++) {
                    pEdits[num] = words[length - 1 - i];
                    pEdits[num].mTo = rPhrase.mTo[i];
                    num++;
                }
                break;
            }
        }
        return num;
    }

    // rText into pDst (addCode, addRecord: a TextRunBuffer) with the edits (in the text's order) made: each edited word
    // its new words, its first letter's case kept.
    template < class Sink >
    void writeEdited(Sink* pDst, const TextRuns& rText, const WordEdit* pEdits, u32 editNum) {
        u32 edit = 0;
        for (u32 r = 0; r < rText.mRunNum; r++) {
            const MessageRun& rRun = rText.mRuns[r];
            if (rRun.mKind != MessageRunKind_Text) {
                pDst->addRecord(rText, rText.getTag(rRun));
                continue;
            }
            const char32_t* pCodes = rText.getText(rRun);
            for (u32 c = 0; c < rRun.mCount;) {
                if (edit < editNum && pEdits[edit].mRun == r && pEdits[edit].mFirst == c) {
                    const bool capital = toSmall(pCodes[c]) != pCodes[c];
                    for (u32 i = 0; pEdits[edit].mTo[i] != 0; i++) {
                        pDst->addCode(i == 0 && capital ? toCapital(pEdits[edit].mTo[i]) : pEdits[edit].mTo[i]);
                    }
                    c += pEdits[edit].mCount;
                    edit++;
                    continue;
                }
                pDst->addCode(pCodes[c]);
                c++;
            }
        }
    }
};  // namespace NebulaControlText
