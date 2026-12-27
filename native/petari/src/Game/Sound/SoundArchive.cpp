#include "Game/Sound/SoundArchive.hpp"
#include "Game/Sound/SoundDataCheck.hpp"
#include "Game/Sound/SoundEngine.hpp"
#include "Game/Sound/SoundTable.hpp"
#include "Game/Sound/StdSoundInfo.hpp"
#include "Game/System/AssetFolder.hpp"
#include "Game/System/GameAssets.hpp"
#include "Game/System/NebulaArena.hpp"
#include <nebula_module.h>

namespace {
    const u8* part(const SoundArchiveFile* pFile, u32 offset) {
        return reinterpret_cast< const u8* >(pFile) + offset;
    }

    // A program as this version cooks it, whole within its bytes (SoundDataCheck::program).
    const SeqFile* checkedProgram(const void* pData, u32 bytes) {
        const SeqFile* pFile = static_cast< const SeqFile* >(pData);
        if (const char* pWhy = SoundDataCheck::program(pFile, bytes)) {
            NEBULA_PANIC("%s (%u bytes)", pWhy, bytes);
        }
        return pFile;
    }
}  // namespace

SoundArchive::SoundArchive(NebulaArena* pArena) : mArena(pArena) {
}

void SoundArchive::load(const char* pPath) {
    GameAssets::File file;
    if (!GameAssets::open(pPath, &file)) {
        return;
    }
    const SoundArchiveFile* pFile = static_cast< const SoundArchiveFile* >(GameAssets::map(file.mEntry));
    if (pFile == nullptr) {
        NEBULA_PANIC("a sound archive of %u bytes cannot be mapped", file.mLength);
    }
    if (const char* pWhy = SoundDataCheck::archive(pFile, file.mLength)) {
        NEBULA_PANIC("%s (%u bytes)", pWhy, file.mLength);
    }
    mFile = pFile;

    if ((pFile->mFlags & SoundArchiveFile::cHasTable) != 0) {
        mSoundTable = new (mArena, 0) SoundTable(true);
        mSoundTable->init(pFile);
    }
    if ((pFile->mFlags & SoundArchiveFile::cHasNames) != 0) {
        mSoundNameTable = new (mArena, 0) SoundNameTable(true);
        mSoundNameTable->init(pFile);
    }

    const u8* at = part(pFile, sizeof(SoundArchiveFile) + pFile->mSectionCount * sizeof(SoundSection) + pFile->mGroupCount * sizeof(SoundGroup) +
                                   pFile->mItemCount * sizeof(SoundItem));
    mStatics = reinterpret_cast< const SoundStatic* >(at);
    const SoundPart* banks = reinterpret_cast< const SoundPart* >(mStatics + pFile->mStaticCount);
    const SoundPart* waveBanks = banks + pFile->mBankCount;
    for (u32 i = 0; i < pFile->mStaticCount; i++) {
        checkedProgram(part(pFile, mStatics[i].mFile), mStatics[i].mBytes);
    }
    mStaticMap.build(mStatics, pFile->mStaticCount, new (mArena, 0) u32[SoundStaticMap::slotCount(pFile->mStaticCount)]);
    if (pFile->mEffects != 0) {
        mEffects.mFile = checkedProgram(part(pFile, pFile->mEffects), pFile->mEffectBytes);
    }

    SoundEngine* engine = SoundEngine::get();
    const WaveBankFile** ppWaveBanks = new (mArena, 0) const WaveBankFile*[pFile->mWaveBankCount + 1];
    engine->setupWaveBanks(pFile->mWaveBankCount, mArena);
    for (u32 i = 0; i < pFile->mWaveBankCount; i++) {
        ppWaveBanks[i] = nullptr;
        if (waveBanks[i].mFile != 0) {
            ppWaveBanks[i] = reinterpret_cast< const WaveBankFile* >(part(pFile, waveBanks[i].mFile));
            engine->setupWaveBank(i, ppWaveBanks[i], waveBanks[i].mBytes, mArena);
        }
    }
    mWaveBanks = ppWaveBanks;
    for (u32 i = 0; i < pFile->mBankCount; i++) {
        if (banks[i].mFile != 0) {
            engine->setupBank(reinterpret_cast< const BankFile* >(part(pFile, banks[i].mFile)), banks[i].mBytes, mArena);
        }
    }
}

SoundArchive::WaveCopy* SoundArchive::waveCopy(u32 waveBank, u32 group) {
    const WaveBankFile* pBank = mFile != nullptr && waveBank < mFile->mWaveBankCount ? mWaveBanks[waveBank] : nullptr;
    if (pBank == nullptr || group >= pBank->mGroupCount) {
        return nullptr;
    }
    if (mWaveCopies == nullptr) {
        mWaveCopies = new (mArena, 0) WaveCopy*[mFile->mWaveBankCount + 1];
        for (u32 i = 0; i <= mFile->mWaveBankCount; i++) {
            mWaveCopies[i] = nullptr;
        }
    }
    if (mWaveCopies[waveBank] == nullptr) {
        WaveCopy* copies = new (mArena, 0) WaveCopy[pBank->mGroupCount + 1];
        for (u32 i = 0; i <= pBank->mGroupCount; i++) {
            copies[i] = WaveCopy{nullptr, 0, -1, NEBULA_READ_FAILED, false};
        }
        mWaveCopies[waveBank] = copies;
    }
    return &mWaveCopies[waveBank][group];
}

void SoundArchive::sendWaveGroup(u32 waveBank, u32 group, const u8* pData, u32 bytes, bool live) {
    WaveGroupCommand command = {};
    command.mWaveBank = waveBank;
    command.mGroup = group;
    command.mLive = live;
    command.mData = pData;
    command.mBytes = bytes;
    SoundRing& rRing = SoundEngine::get()->ring();
    rRing.next(SOUND_WAVE_GROUP, nullptr).payload< WaveGroupCommand >() = command;
    rRing.send();
}

// A group whose read is done: its copy, or (the drive failed it) the mapped store as before, which may wait for the drive.
void SoundArchive::sendReadGroup(u32 waveBank, u32 group, const WaveCopy& rCopy, s32 status) {
    if (status == static_cast< s32 >(rCopy.mBytes)) {
        sendWaveGroup(waveBank, group, rCopy.mData, rCopy.mBytes, true);
        return;
    }
    nebula_log("audio: wave group %u of bank %u could not be read (%d): played from the store\n", group, waveBank, status);
    sendWaveGroup(waveBank, group, static_cast< const u8* >(GameAssets::map(rCopy.mEntry)), rCopy.mBytes, true);
}

void SoundArchive::setWaveGroup(u32 waveBank, u32 group, bool live) {
    WaveCopy* pCopy = waveCopy(waveBank, group);
    if (pCopy == nullptr) {
        return;
    }
    if (!live) {
        pCopy->mWanted = false;  // a read still under way is kept for the next time the group is asked for
        sendWaveGroup(waveBank, group, nullptr, 0, false);
        return;
    }
    if (pCopy->mData != nullptr) {
        // Read before: the engine has it at once. Still under way: when updateWaveReads sees the read done.
        const s32 status = __atomic_load_n(&pCopy->mStatus, __ATOMIC_ACQUIRE);
        if (status == NEBULA_READ_PENDING || status == NEBULA_READ_BUSY) {
            pCopy->mWanted = true;
        } else {
            pCopy->mWanted = false;
            sendReadGroup(waveBank, group, *pCopy, status);
        }
        return;
    }
    const WaveBankFile* pBank = mWaveBanks[waveBank];
    const WaveGroup* groups = reinterpret_cast< const WaveGroup* >(pBank + 1);
    const char* names = reinterpret_cast< const char* >(reinterpret_cast< const WaveEntry* >(groups + pBank->mGroupCount) + pBank->mWaveCount);
    GameAssets::File file;
    if (!GameAssets::open(names + groups[group].mName, &file)) {
        return;
    }
    pCopy->mData = static_cast< u8* >(mArena->alloc(file.mLength != 0 ? file.mLength : 1, 32));
    pCopy->mBytes = file.mLength;
    pCopy->mEntry = file.mEntry;
    pCopy->mWanted = true;
    const NebulaHostServices* const host = nebula_host();
    if (mWaveReadsWaiting++ == 0) {
        mWaveReadsBegan = host->clock_ns(host->user);
    }
    host->asset_read_async(host->user, file.mEntry, 0, file.mLength, pCopy->mData, &pCopy->mStatus);
}

void SoundArchive::updateWaveReads() {
    if (mWaveReadsWaiting == 0 || mWaveCopies == nullptr) {
        return;
    }
    const NebulaHostServices* const host = nebula_host();
    u32 waiting = 0;
    u64 bytes = 0;
    u32 groupsRead = 0;
    for (u32 bank = 0; bank < mFile->mWaveBankCount; bank++) {
        WaveCopy* copies = mWaveCopies[bank];
        const WaveBankFile* pBank = mWaveBanks[bank];
        for (u32 group = 0; copies != nullptr && pBank != nullptr && group < pBank->mGroupCount; group++) {
            WaveCopy& rCopy = copies[group];
            if (rCopy.mData == nullptr) {
                continue;
            }
            s32 status = __atomic_load_n(&rCopy.mStatus, __ATOMIC_ACQUIRE);
            if (status == NEBULA_READ_BUSY) {
                status = host->asset_read_async(host->user, rCopy.mEntry, 0, rCopy.mBytes, rCopy.mData, &rCopy.mStatus);
            }
            if (status == NEBULA_READ_PENDING || status == NEBULA_READ_BUSY) {
                waiting++;
                continue;
            }
            groupsRead++;
            bytes += rCopy.mBytes;
            if (!rCopy.mWanted) {
                continue;
            }
            rCopy.mWanted = false;
            sendReadGroup(bank, group, rCopy, status);
        }
    }
    if (waiting == 0) {
        const u64 took = host->clock_ns(host->user) - mWaveReadsBegan;
        nebula_log("audio: wave data in memory: %u groups, %llu KB, read in %llu ms\n", groupsRead,
                   static_cast< unsigned long long >(bytes / 1024u), static_cast< unsigned long long >(took / 1000000u));
    }
    mWaveReadsWaiting = waiting;
}

void SoundArchive::setAllWaves(u32 exceptWaveBank) {
    for (u32 bank = 0; mFile != nullptr && bank < mFile->mWaveBankCount; bank++) {
        const WaveBankFile* pBank = bank != exceptWaveBank ? mWaveBanks[bank] : nullptr;
        for (u32 group = 0; pBank != nullptr && group < pBank->mGroupCount; group++) {
            setWaveGroup(bank, group, true);
        }
    }
}

bool SoundArchive::getSeqData(SoundID id, SeqData* pOut) {
    if (const SoundStatic* pStatic = mStaticMap.find(id.disc())) {
        pOut->set(reinterpret_cast< const SeqFile* >(part(mFile, pStatic->mFile)), 0);
        return true;
    }
    AssetFolder::Item item;
    if (mSeqArchive != nullptr && mSeqArchive->getItem(mSeqArchive->getEntry(), StdSoundInfo::getInstance()->getBgmSeqResourceID(id), &item)) {
        pOut->set(checkedProgram(item.mData, item.mSize), 0);
        return true;
    }
    return false;
}

bool SoundArchive::EffectSource::getSeqData(SoundID id, SeqData* pOut) {
    const u32* groupFirst = reinterpret_cast< const u32* >(mFile + 1);
    const u32* entries = groupFirst + mFile->mGroupCount + 1;
    const u32 group = id.getGroupID();
    if (group >= mFile->mGroupCount) {
        return false;
    }
    const u32 wave = id.getWaveID();
    if (wave >= groupFirst[group + 1] - groupFirst[group]) {
        return false;
    }
    pOut->set(mFile, entries[groupFirst[group] + wave]);
    return true;
}
