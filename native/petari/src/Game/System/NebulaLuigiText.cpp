#include "Game/System/NebulaLuigiText.hpp"
#include "Game/System/MessageHolder.hpp"
#include "Game/Util/EventUtil.hpp"

namespace {
    // The lines, each with room for its runs (the US lines are far under it; one that does not fit stays whole).
    const char* const cLines[] = {
        // Captain Toad when you find him in the Honeyhive Galaxy: its second page, "But then we thought Bowser would get
        // us, and then we got lost with Luigi...". The Toad Brigade's lines about the lost Luigi elsewhere belong to his
        // mission and stay as they are.
        "ForestHomeZone_Kinopio001",
        "ForestHomeZone_Kinopio002",
        "ForestHomeZone_Kinopio009",
        "ForestHomeZone_Kinopio010",
    };
    const s32 cLineCount = sizeof(cLines) / sizeof(cLines[0]);
    const u32 cLineRoom = 128;
    MessageRun sCopies[cLineCount][cLineRoom];

    // The lines' numbers in the message data last asked about (the game's or the system's, read when it changes).
    const MessageData* sIndexedData = nullptr;
    u32 sIndexedNum = 0;
    s32 sIndices[cLineCount];
}  // namespace

namespace NebulaLuigiText {
    TextRuns fit(const MessageData& rData, u32 index, const TextRuns& rText) {
        if (rText.isNone()) {
            return rText;
        }
        if (sIndexedData != &rData || sIndexedNum != rData.getMessageNum()) {
            sIndexedData = &rData;
            sIndexedNum = rData.getMessageNum();
            for (s32 i = 0; i < cLineCount; i++) {
                sIndices[i] = rData.findMessageIndex(cLines[i]);
            }
        }
        for (s32 i = 0; i < cLineCount; i++) {
            if (sIndices[i] < 0 || static_cast< u32 >(sIndices[i]) != index) {
                continue;
            }
            if (!MR::isPlayerLuigi()) {
                return rText;
            }
            const s32 luigi = rData.findMessageIndex("System_PlayerName100");
            if (luigi < 0 || static_cast< u32 >(luigi) >= rData.getMessageNum()) {
                return rText;
            }
            const MessageFile& rFile = rData.getFile();
            const s32 num = dropPagesNaming(sCopies[i], cLineRoom, rText, rFile.getPlainText(rFile.getRecord(static_cast< u32 >(luigi))));
            if (num < 0) {
                return rText;
            }
            TextRuns copy = rText;
            copy.mRuns = sCopies[i];
            copy.mRunNum = static_cast< u32 >(num);
            return copy;
        }
        return rText;
    }
};  // namespace NebulaLuigiText
