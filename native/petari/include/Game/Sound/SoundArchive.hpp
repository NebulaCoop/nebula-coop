#pragma once

#include "Game/Sound/SeqSource.hpp"
#include "Game/Sound/SoundData.hpp"
#include "Game/Sound/SoundStaticMap.hpp"

class AssetFolder;
class NebulaArena;
class SoundNameTable;
class SoundTable;

// What the sound system plays from: the cooked sound archive (tables, effect programs, banks, wave banks) mapped from the
// store for the process's life (the wave groups' bytes read into memory: WaveCopy), and the music programs of the sequence archive. Its own lookups give the archive's static
// sequences and the music; the effect programs answer for the effect manager.
class SoundArchive : public SeqSource {
public:
    explicit SoundArchive(NebulaArena* pArena);

    NebulaArena* getArena() const {
        return mArena;
    }

    // The archive at pPath (none: no tables, no banks). Sets the engine's banks up: before its clock starts.
    void load(const char* pPath);

    void setSeqArchive(AssetFolder* pArchive) {
        mSeqArchive = pArchive;
    }

    // Every wave group of every wave bank but one, whose groups hold the same waves and are chosen (setWaveGroups).
    void setAllWaves(u32 exceptWaveBank);
    // The groups `groups` names, a bit each, of a wave bank: playable or not.
    // A wave group of a wave bank, by its number, loaded (live) or let go (P-192: once a 32-bit mask of the first 32).
    void setWaveGroup(u32 waveBank, u32 group, bool live);
    // Game thread, each frame: the wave groups whose bytes have come in from the drive are given to the engine.
    void updateWaveReads();

    SeqSource* getEffectSource() {
        return mEffects.mFile != nullptr ? &mEffects : nullptr;
    }
    // The effect programs' groups (each a category of the effect manager), 0 with none.
    u32 getEffectGroupCount() const {
        return mEffects.mFile != nullptr ? mEffects.mFile->mGroupCount : 0;
    }

    SoundTable* getSoundTable() const {
        return mSoundTable;
    }

    virtual bool getSeqData(SoundID id, SeqData* pOut);

private:
    // The effect programs: one program, an entry for each effect, the sound id's group and wave numbering them.
    struct EffectSource : public SeqSource {
        virtual bool getSeqData(SoundID id, SeqData* pOut);
        virtual const SeqFile* program() const {
            return mFile;
        }
        const SeqFile* mFile = nullptr;
    };

    // A wave group's bytes in the game's memory, read once by the host's reader and kept for the process's life. The
    // mixer reads waves on the audio device's thread: a mapped view's page that is not in memory then (first played, or
    // dropped by the system while the game sat in the background) made that thread wait for the drive, every sound with
    // it (18 s on a hard drive after a death, Dec 2026). A group goes to the engine once its read is done.
    struct WaveCopy {
        u8* mData;
        u32 mBytes;
        s32 mEntry;
        s32 mStatus;    // the host's read: NEBULA_READ_PENDING, NEBULA_READ_BUSY (asked again), FAILED, or the bytes read
        bool mWanted;   // live asked and not yet given to the engine
    };
    WaveCopy* waveCopy(u32 waveBank, u32 group);
    void sendWaveGroup(u32 waveBank, u32 group, const u8* pData, u32 bytes, bool live);
    void sendReadGroup(u32 waveBank, u32 group, const WaveCopy& rCopy, s32 status);

    NebulaArena* mArena;
    WaveCopy** mWaveCopies = nullptr;  // by wave bank, then group
    u32 mWaveReadsWaiting = 0;
    u64 mWaveReadsBegan = 0;
    AssetFolder* mSeqArchive = nullptr;
    const SoundArchiveFile* mFile = nullptr;
    const SoundStatic* mStatics = nullptr;
    SoundStaticMap mStaticMap;
    const WaveBankFile* const* mWaveBanks = nullptr;
    EffectSource mEffects;
    SoundTable* mSoundTable = nullptr;
    SoundNameTable* mSoundNameTable = nullptr;
};
