#include "Game/System/LumaDisplay.hpp"
#include "Game/System/LumaContentModel.hpp"
#include "Game/System/LumaMii.hpp"
#include "Game/Scene/GameScene.hpp"
#include "Game/Scene/ScenePools.hpp"
#include "Game/NameObj/LoadSlice.hpp"
#include "Game/System/NebulaMods.hpp"
#include "Game/System/NebulaLoadTrace.hpp"
#include <nebula_module.h>
#include "Game/Render/FrameList.hpp"
#include "Game/System/LumaDrawLight.hpp"
#include "Game/Util/GameLightSignal.hpp"
#include "Game/Util/MotionSignal.hpp"
#include "Game/System/GameDataFunction.hpp"
#include "Game/LiveActor/LiveActor.hpp"
#include "Game/Util/LiveActorUtil.hpp"
#include "Game/Util/EffectUtil.hpp"
#include "Game/LiveActor/ClippingActorHolder.hpp"
#include "Game/LiveActor/ClippingActorInfo.hpp"
#include "Game/LiveActor/ClippingDirector.hpp"
#include "Game/Util/ObjUtil.hpp"
#include "Game/System/GameDataHolder.hpp"
#include "Game/System/PlayerInputs.hpp"
#include "Game/System/GameEventFlagChecker.hpp"
#include "Game/System/GameEventFlagStorage.hpp"
#include "Game/System/GameEventFlagTable.hpp"
#include "Game/Util/PlayerUtil.hpp"
#include "Game/Util/SequenceUtil.hpp"
#include "Game/Util/StringUtil.hpp"
#include "Game/Util/TextRunBuffer.hpp"
#include <cstring>
#include "Game/Screen/NebulaSettingsMenu.hpp"
#include "Game/System/NebulaFrameGen.hpp"
#include <nebula_game_api.h>
#include "Game/AudioLib/AudSceneMgr.hpp"
#include "Game/AudioLib/AudWrap.hpp"
#include "Game/AudioLib/AudSystem.hpp"
#include "Game/System/GameSystemFunction.hpp"
#include "Game/LiveActor/AllLiveActorGroup.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/AreaObj/AreaForm.hpp"
#include "Game/AreaObj/AreaObj.hpp"
#include "Game/AreaObj/WaterArea.hpp"
#include "Game/Map/OceanBowl.hpp"
#include "Game/Map/OceanRing.hpp"
#include "Game/Map/OceanSphere.hpp"
#include "Game/Map/WaterAreaHolder.hpp"
#include "Game/Map/WaterPoint.hpp"
#include "Game/Scene/SceneObjHolder.hpp"
#include "Game/Player/MarioAccess.hpp"
#include "Game/Util/AreaObjUtil.hpp"
#include "Game/Player/MarioActor.hpp"
#include "Game/Util/AreaObjUtil.hpp"
#include "Game/Util/ActorMovementUtil.hpp"
#include "Game/Map/LightFunction.hpp"
#include "Game/Map/SleepControllerHolder.hpp"
#include "Game/MapObj/StarPieceDirector.hpp"
#include "Game/NPC/EventDirector.hpp"
#include "Game/NPC/NPCFunction.hpp"
#include "Game/NPC/TalkDirector.hpp"
#include "Game/Scene/GameSceneFunction.hpp"
#include "Game/Scene/GameScenePauseControl.hpp"
#include "Game/Scene/GameSceneScenarioOpeningCameraState.hpp"
#include "Game/Scene/SceneFunction.hpp"
#include "Game/Scene/SceneNameObjMovementController.hpp"
#include "Game/Screen/CometRetryButton.hpp"
#include "Game/Screen/GamePauseSequence.hpp"
#include "Game/Screen/GameStageClearSequence.hpp"
#include "Game/Screen/LensFlare.hpp"
#include "Game/Screen/MoviePlayingSequence.hpp"
#include "Game/System/LumaMovie.hpp"
#include "Game/System/GalaxyMapController.hpp"
#include "Game/System/GameSequenceFunction.hpp"
#include "Game/Util/CameraUtil.hpp"
#include "Game/Util/DemoUtil.hpp"
#include "Game/Util/PlayerInputUtil.hpp"
#include "Game/Util/DrawUtil.hpp"
#include "Game/Util/EventUtil.hpp"
#include "Game/Player/MarioActor.hpp"
#include "Game/Player/NebulaRemotePlayer.hpp"
#include "Game/Util/ModelUtil.hpp"
#include "Game/Animation/XanimeCore.hpp"
#include "Game/Animation/XanimePlayer.hpp"
#include "Game/Animation/XanimeResource.hpp"
#include "Game/System/ResourceHolder.hpp"
#include "Game/System/ResourceInfo.hpp"
#include "Game/Player/MarioAnimator.hpp"
#include "Game/Player/MarioHolder.hpp"
#include "Game/Util/FileUtil.hpp"
#include "Game/Util/PlacementId.hpp"
#include "Game/Util/LightUtil.hpp"
#include "Game/Util/NerveUtil.hpp"
#include "Game/Util/SceneUtil.hpp"
#include "Game/Screen/GameSceneLayoutHolder.hpp"
#include "Game/System/NebulaModCalls.hpp"
#include "Game/NPC/NebulaAchievementLuma.hpp"
#include "Game/Screen/NebulaAchievementBoard.hpp"
#include "Game/Screen/NebulaAchievementToast.hpp"
#include "Game/Screen/NebulaCoopChat.hpp"
#include "Game/Screen/NebulaCoopPopups.hpp"
#include "Game/Screen/NebulaPlayerList.hpp"
#include "Game/Screen/NebulaModLogNotice.hpp"
#include "Game/Screen/NebulaModToast.hpp"
#include "Game/Screen/NebulaModPanels.hpp"
#include "Game/System/NebulaAchievements.hpp"
#include "Game/Player/NebulaCoopBubble.hpp"
#include "Game/Player/NebulaCharacter.hpp"
#include "Game/Player/NebulaCharacters.hpp"
#include "Game/Player/NebulaPalette.hpp"
#include "Game/System/NebulaCoopDemos.hpp"
#include "Game/System/NebulaCoopWorld.hpp"
#include "Game/System/NebulaRetroAchievements.hpp"
#include "Game/Util/MessageUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#include "Game/Util/StarPointerUtil.hpp"
#include "Game/Util/SystemUtil.hpp"
#include "Game/Render/Model.hpp"
#include "Game/System/NebulaHost.hpp"
#include "Game/System/LumaDraw.hpp"
#include "Game/System/LumaDrawInst.hpp"
#include "Game/System/LumaDrawPost.hpp"
#include <luma_draw_post.h>
#include "Game/System/LumaDrawView.hpp"
#include "Game/System/LumaViewport.hpp"
#include "Game/LiveActor/MirrorCamera.hpp"
#include "Game/Camera/CameraContext.hpp"

namespace {
    CometRetryButton* getCometRetryButton() {
        return MR::getSceneObj< CometRetryButton >(SceneObj_CometRetryButton);
    }
};  // namespace

namespace NrvGameScene {
    NEW_NERVE(GameSceneScenarioOpeningCamera, GameScene, ScenarioOpeningCamera);
    NEW_NERVE(GameSceneScenarioStarter, GameScene, ScenarioStarter);
    NEW_NERVE(GameSceneAction, GameScene, SceneAction);
    NEW_NERVE(GameScenePauseMenu, GameScene, PauseMenu);
    NEW_NERVE(GameScenePowerStarGet, GameScene, PowerStarGet);
    NEW_NERVE(GameSceneGrandStarGet, GameScene, GrandStarGet);
    NEW_NERVE(GameSceneGameOver, GameScene, GameOver);
    NEW_NERVE(GameSceneCometRetryAfterMiss, GameScene, CometRetryAfterMiss);
    NEW_NERVE(GameSceneSaveAfterGameOver, GameScene, SaveAfterGameOver);
    NEW_NERVE(GameScenePlayMovie, GameScene, PlayMovie);
    NEW_NERVE(GameSceneGalaxyMap, GameScene, GalaxyMap);
    NEW_NERVE(GameSceneStaffRoll, GameScene, StaffRoll);
    NEW_NERVE(GameSceneNebulaBoard, GameScene, NebulaBoard);
};  // namespace NrvGameScene

GameScene::GameScene()
    : Scene("GameScene"), mScenarioCamera(nullptr), mPauseCtrl(nullptr), mPauseSeq(nullptr), mStageClearSeq(nullptr), mDraw3D(true) {
}

GameScene::~GameScene() {
    NebulaCharacter::endScene();
    NebulaCoopWorld::endScene();
    NebulaMods::fire(NEBULA_MOD_EVENT_STAGE_END, 0, nullptr, MR::getCurrentStageName());
    Frame::setZones(nullptr, 0, 0);  // no zone of this stage outlives it in a list
    MR::destroySceneMessage();
    NPCFunction::deleteNPCData();
    MR::onStarPointerSceneOut();
}

namespace {
    struct AskedPool {
        void* mPool;
        ScenePools::Grow mGrow;
    };

    // Room for every pool kind a scene has and the added content's; an ask past it is left to the take's own making.
    AskedPool sAskedPools[64];
    s32 sAskedPoolNum = 0;
    bool sPoolsStarted = false;
}  // namespace

void ScenePools::ask(void* pPool, Grow pGrow) {
    for (s32 i = 0; i < sAskedPoolNum; i++) {
        if (sAskedPools[i].mPool == pPool) {
            return;
        }
    }

    if (sAskedPoolNum < static_cast< s32 >(sizeof(sAskedPools) / sizeof(sAskedPools[0]))) {
        sAskedPools[sAskedPoolNum].mPool = pPool;
        sAskedPools[sAskedPoolNum].mGrow = pGrow;
        sAskedPoolNum++;
    }
}

// A pool's growing may ask again (coins short of their hosts' count): those asks are the next step's.
void ScenePools::growAsked() {
    if (!sPoolsStarted) {
        return;
    }

    AskedPool asked[sizeof(sAskedPools) / sizeof(sAskedPools[0])];
    const s32 num = sAskedPoolNum;
    for (s32 i = 0; i < num; i++) {
        asked[i] = sAskedPools[i];
    }

    sAskedPoolNum = 0;
    for (s32 i = 0; i < num; i++) {
        asked[i].mGrow(asked[i].mPool);
    }
}

void ScenePools::start() {
    sPoolsStarted = true;
}

void ScenePools::clear() {
    sAskedPoolNum = 0;
    sPoolsStarted = false;
}

void GameScene::init() {
    // The character this scene plays, before anything asks (the player's archives just below, MarioActor's model).
    NebulaCharacter::startScene();
    NebulaRemotePlayer::forgetAll();
    NebulaCoopBubble::forgetAll();
    NebulaCoopWorld::startScene();
    // The asks of the scene before were its pools'.
    ScenePools::clear();
    MR::createSceneObj(SceneObj_SceneDataInitializer);
    initNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
    SceneFunction::initForNameObj();
    SceneFunction::initForLiveActor();
    NebulaLoadTrace::measure("initEffect()", [&] { initEffect(); });
    MR::createSceneObj(SceneObj_CameraContext);
    MR::createSceneObj(SceneObj_NameObjGroup);
    MR::createSceneObj(SceneObj_PlanetGravityManager);
    MR::createSceneObj(SceneObj_MarioHolder);
    MR::createSceneObj(SceneObj_AudCameraWatcher);
    MR::createSceneObj(SceneObj_AudEffectDirector);
    MR::createSceneObj(SceneObj_AudBgmConductor);
    MR::createSceneObj(SceneObj_EventSequencer);
    MR::createSceneObj(SceneObj_ScenePlayingResult);
    MR::createSceneObj(SceneObj_FurDrawManager);
    MR::createSceneObj(SceneObj_PlacementStateChecker);
    MR::createSceneObj(SceneObj_GroupCheckManager);
    MR::createSceneObj(SceneObj_CinemaFrame);
    MR::createSceneObj(SceneObj_PlanetMapCreator);

    if (MR::isStageEpilogueDemo()) {
        MR::createSceneObj(SceneObj_StaffRoll);
    }

    // A plugin can start a movie in any scene.
    if (NebulaMods::hasCode()) {
        MR::createSceneObj(SceneObj_MoviePlayerSimple);
    }

    if (MR::isStageEpilogueDemo() || GameSequenceFunction::isNeedMoviePlayerForStorySequenceEvent()) {
        MR::createMoviePlayingSequence();
    }

    NebulaLoadTrace::measure("SceneFunction::createStageDataHolder()", [&] { SceneFunction::createStageDataHolder(); });
    MR::holdSceneInitialize();
}

// What needs the scenario: the star the player chose (MR::tryResumeSceneInitialize).
bool GameScene::initAfterScenarioChosen() {
    if (!MR::isScenarioDecided()) return true;
    // A fixed count of items each frame (P-260): the same frames on every machine, whatever its speed.
    LoadSlice slice(LoadSlice::cItemsPerFrame);
    do {
        switch (mInitializePhase) {
        case 0: {
            const NebulaHostServices* const pHost = nebula_host();
            mDirectArrival = !MR::hasRetryGalaxySequence() && pHost->benchmark_arrival != nullptr &&
                             pHost->benchmark_arrival(pHost->user, MR::getCurrentStageName(), MR::getCurrentScenarioNo()) != 0;
            SceneFunction::initAfterScenarioSelected();
            NPCFunction::createNPCData();
            MR::createSceneObj(SceneObj_EventDirector);
            MR::initSceneMessage();
            break;
        }
        case 1:
            MR::createSceneObj(SceneObj_CameraDirector);
            MR::createSceneObj(SceneObj_GameSceneLayoutHolder);
            MR::createSceneObj(SceneObj_StarPieceDirector);
            MR::createSceneObj(SceneObj_SceneWipeHolder);
            MR::createSceneObj(SceneObj_NamePosHolder);
            MR::createSceneObj(SceneObj_InformationObserver);
            if (MR::isGalaxyAnyCometAppearInCurrentStage()) MR::createSceneObj(SceneObj_CometRetryButton);
            break;
        case 2:
            LightFunction::initLightData();
            initSequences();
            break;
        case 3:
            if (!SceneFunction::startActorPlacementStep(slice)) return false;
            break;
        case 4:
            NebulaAchievementLuma::tryCreate();
            // Online co-op: copies of the other players, when in a room.
            NebulaRemotePlayer::tryCreate();
            if (NebulaRemotePlayer::getCopyNum() > 0) {
                NebulaCoopBubble::tryCreate();
            }
            break;
        case 5:
            // The complete reserve still exists before play; each actor is an indivisible load operation.
            while (mReservePiecesLeft != 0u) {
                MR::getStarPieceDirector()->createStarPieces(1);
                --mReservePiecesLeft;
                if (slice.spend()) return false;
            }
            break;
        case 6:
            MR::completeCameraParameters();
            MR::initStarPointerGameScene();
            MR::initEventSystemAfterPlacement();
            MR::endInitLiveActorSystemInfo();
            MR::setInitializeStateAfterPlacement();
            MR::callMethodAllSceneNameObj(&NameObj::initAfterPlacement);
            break;
        case 7:
            SleepControlFunc::initSyncSleepController();
            // Online co-op: the instance's record is asked for while the scene still loads.
            NebulaCoopWorld::endPlacement();
            ++mInitializePhase;
            return true;
        default:
            return true;
        }
        ++mInitializePhase;
    } while (!slice.spend());
    return false;
}

namespace {
    // The settings' galaxy select's galaxy `index` (its whole stage name in *pId): a name that fills the buffer is asked
    // for again with twice the room. 0 past the last.
    int getGalaxySelectStage(u32 index, MR::FormattedName* pId, u32* pStars) {
        for (u32 capacity = 256;; capacity *= 2) {
            char* const pText = pId->room(capacity);
            if (NebulaHost::galaxySelectStage(index, pText, capacity, pStars) == 0) {
                return 0;
            }
            if (strlen(pText) < capacity - 1) {
                return 1;
            }
        }
    }

    // The achievement board asked for by the Achievement Luma: it opens once the scene is in plain play, not paused,
    // in a demo or behind a wipe; a scene that starts drops the request.
    bool sBoardRequested = false;

    // Discord (__NebulaPresence): the galaxy and its star in the game's own words, and the Power Stars collected.
    void reportPresence() {
        const char* pStage = MR::getCurrentStageName();
        const s32 scenario = MR::getCurrentScenarioNo();
        const TextRuns galaxyName = MR::getGalaxyNameOnCurrentLanguage(pStage);
        const TextRuns starName = scenario > 0 ? MR::getScenarioNameOnCurrentLanguage(pStage, scenario) : TextRuns::none();
        // The names' characters, their tags left out, as the host takes them (P-275).
        MR::Text16 galaxy;
        MR::Text16 star;
        MR::getPlainText(galaxy, galaxyName);
        MR::getPlainText(star, starName);
        NebulaHost::presence(!galaxyName.isNone() ? reinterpret_cast< const u16* >(galaxy.c_str()) : nullptr,
                             !starName.isNone() ? reinterpret_cast< const u16* >(star.c_str()) : nullptr, MR::getPowerStarNum());
    }

    // Online co-op (__NebulaCoopPlayer): the local player each scene frame, the instance it plays in and what other
    // players' copies of it draw. Nothing while the scene has no player (its first frames).
    void reportCoopPlayer() {
        if (!MR::isExistSceneObj(SceneObj_MarioHolder)) {
            return;
        }
        const MarioActor* pActor = MR::getMarioHolder()->getMarioActor();
        if (pActor == nullptr || pActor->mMarioAnim == nullptr) {
            return;
        }
        NebulaCoopPlayer player = {};
        nebula_snprintf(player.stage, sizeof(player.stage), "%s", MR::getCurrentStageName());
        player.scenario = MR::getCurrentScenarioNo();
        const auto copy = [](f32* pOut, const Vec3f& rVec) {
            pOut[0] = rVec.x;
            pOut[1] = rVec.y;
            pOut[2] = rVec.z;
        };
        copy(player.position, pActor->mPosition);
        copy(player.rotation, pActor->mRotation);
        copy(player.gravity, pActor->getGravityVec());
        if (const Vec3f* pVelocity = MR::getPlayerVelocity()) {
            copy(player.velocity, *pVelocity);
        }
        const char* pAnimation = MR::getPlayerCurrentBckName();
        nebula_snprintf(player.animation, sizeof(player.animation), "%s", pAnimation != nullptr ? pAnimation : "");
        player.animation_frame = pActor->mMarioAnim->getFrame();
        if (XanimePlayer* pXanime = pActor->mMarioAnim->mXanimePlayer) {
            nebula_snprintf(player.group, sizeof(player.group), "%s", pXanime->getCurrentAnimationName());
            player.animation_rate = pXanime->getFrameCtrl() != nullptr ? pXanime->getRate() : 1.0f;
            for (u32 i = 0; i < 4; i++) {
                player.track_weights[i] = pXanime->mWeights[i];
            }
            // The tracks Mario's code put another bck on (standing on a slope: its wait, not the group's run), by
            // their motion resource's name. Looked up only while one is swapped, and a pointer match is cheap.
            const XanimeGroupInfo* pGroup = pXanime->mCurrentAnimation;
            const XanimeCore* pCore = pXanime->getCore();
            if (pGroup != nullptr && pCore->mTrackList != nullptr) {
                const u32 count = pGroup->mBckTableVariant < pCore->mTrackCount ? pGroup->mBckTableVariant : pCore->mTrackCount;
                for (u32 i = 0; i < count && i < 4; i++) {
                    const Clip* pBck = pCore->mTrackList[i].mClip;
                    if (pBck == nullptr || pBck == pGroup->mBcks[i]) {
                        continue;
                    }
                    const ResTable* pMotions = pXanime->mResourceTable->mResourceHolder->mMotionResTable;
                    const char* pName = nullptr;
                    for (u32 res = 0; res < pMotions->mCount && pName == nullptr; res++) {
                        if (pMotions->getRes(res) == pBck) {
                            pName = pMotions->getResName(res);
                        }
                    }
                    nebula_snprintf(player.tracks[i], sizeof(player.tracks[i]), "%s", pName != nullptr ? pName : "");
                }
            }
        }
        // The model's turn: its base matrix's Z (front) and Y (up) columns, with the turn MarioActor::calcAndSetBaseMtx
        // gives his root joint on top (Mario::createCorrectionMtx: a quick turn round, or the matrix of what holds
        // him), which the others' copies have no joint correction of their own for.
        MtxPtr pBase = MR::getModel(const_cast< MarioActor* >(pActor))->getBaseTRMtx();
        Mtx turn;
        NebulaMtxCopy(pBase, turn);
        if (XanimePlayer* pXanime = pActor->mMarioAnim->mXanimePlayer) {
            if (MtxPtr pCorrection = pXanime->getCore()->getJointTransform(0)->mBaseMtx) {
                NebulaMtxConcat(pBase, pCorrection, turn);
            }
        }
        for (u32 i = 0; i < 3; i++) {
            player.front[i] = turn[i][2];
            player.up[i] = turn[i][1];
        }
        player.health = pActor->mHealth;
        player.mode = pActor->mPlayerMode;
        player.flags = (MR::isPlayerLuigi() ? NEBULA_COOP_PLAYER_LUIGI : 0u) | (MR::isPlayerDead() ? NEBULA_COOP_PLAYER_DEAD : 0u);
        nebula_snprintf(player.character, sizeof(player.character), "%s", NebulaCharacters::id(NebulaCharacter::index()));
        // The colours they wear (NebulaPalette), sent with the character when they change.
        const nebula_palette::Palette colors = NebulaPalette::local();
        memcpy(player.palette, &colors, sizeof(player.palette));
        player.has_palette = 1;
        // What the others' games need for player collisions: the attacks, and when nothing touches this player.
        if (MR::isPlayerSwingAction()) {
            player.flags |= NEBULA_COOP_PLAYER_SPIN;
        }
        if (MR::isPlayerHipDropFalling()) {
            player.flags |= NEBULA_COOP_PLAYER_HIP_DROP;
        }
        if (MR::isPlayerHipDropLand()) {
            player.flags |= NEBULA_COOP_PLAYER_HIP_DROP_LAND;
        }
        if (NebulaRemotePlayer::isLocalIntangible()) {
            player.flags |= NEBULA_COOP_PLAYER_INTANGIBLE;
        }
        if (NebulaCoopBubble::isLocalBubbled()) {
            player.flags |= NEBULA_COOP_PLAYER_BUBBLED;
        }
        if (NebulaRemotePlayer::isLocalRacing()) {
            player.flags |= NEBULA_COOP_PLAYER_RACING;
        }
        // What the others' copies show that no animation plays: the spin's ring as it recovers (while it lasts), the
        // Luma coming back after a spin, and a Pull Star's bubble.
        if (pActor->mSpinRingOn && MR::isEffectValid(pActor, "スピンリング")) {
            player.flags |= NEBULA_COOP_PLAYER_SPIN_RING;
        }
        if (pActor->mSpinTico != nullptr && !MR::isDead(pActor->mSpinTico)) {
            player.flags |= NEBULA_COOP_PLAYER_SPIN_TICO;
        }
        if (NebulaRemotePlayer::isLocalPullStar()) {
            player.flags |= NEBULA_COOP_PLAYER_PULL_STAR;
        }
        player.area = NebulaCoopBubble::getArea();
        NebulaCoopWorld::notePlatform(&player);
        NebulaHost::coopPlayer(&player);
    }
};  // namespace

void GameScene::start() {
    ScenePools::start();
    NebulaMods::fire(NEBULA_MOD_EVENT_STAGE_START, MR::getCurrentScenarioNo(), nullptr, MR::getCurrentStageName());
    AudWrap::getSceneMgr()->startScene();
    sBoardRequested = false;
    reportPresence();
    NebulaRetroAchievements::sceneStart();
    NebulaAchievements::evaluate();

    if (!MR::hasRetryGalaxySequence()) {
        startStagePlayFirst();
    } else {
        startStagePlayRetry();
    }
}

// The settings' galaxy select (its ONLINE page's cheats) names its galaxies and stars in the game's own words, asked once. The
// names are the game's message data, not the scene's: answered by the system each frame, the scene held or not
// (GameSystem::updateSceneController), never from a draw (P-261).
void GameScene::answerGalaxySelectNames() {
    if (NebulaHost::galaxySelectNamesWanted() == 0) {
        return;
    }
    MR::FormattedName id;
    u32 stars = 0;
    // Each name's characters, its tags left out, as the host takes them (P-275).
    MR::Text16 name;
    for (u32 i = 0; ::getGalaxySelectStage(i, &id, &stars) != 0; ++i) {
        MR::getPlainText(name, MR::getGalaxyNameOnCurrentLanguage(id.c_str()));
        NebulaHost::galaxySelectName(i, 0, reinterpret_cast< const u16* >(name.c_str()));
        for (u32 star = 1; star <= stars; ++star) {
            MR::getPlainText(name, MR::getScenarioNameOnCurrentLanguage(id.c_str(), star));
            NebulaHost::galaxySelectName(i, star, reinterpret_cast< const u16* >(name.c_str()));
        }
    }
}

void GameScene::update() {
    // A travel the player asked for in the settings' galaxy select, taken at the step's start as this step's input
    // (P-261), through the game's own stage change; with the Grand Stars, the Observatory they power.
    {
        char stage[64];
        int32_t star = 0;
        const int travel = NebulaHost::galaxyTravel(stage, sizeof(stage), &star);
        if (travel == NEBULA_GALAXY_TRAVEL_STAGE) {
            NebulaModCalls::changeStage(stage, star);
        } else if (travel == NEBULA_GALAXY_TRAVEL_GRAND_STARS) {
            NebulaModCalls::setGrandStars(star, stage);
        }
    }
    NebulaMods::stageFrame();
    updateMenusLeftOpen();
    ScenePools::growAsked();
    mPauseCtrl->updateNerve();
    updateNerve();
    NebulaLoadTrace::gameScene();
    reportCoopPlayer();
    if (NebulaHost::coopMenu(NEBULA_COOP_MENU_LEAVE) == 1) {
        // The room ended under this player: as the HOME menu's Reset, the game starts again, its file select the
        // co-op main menu.
        AudWrap::getSystem()->preProcessToReset();
        GameSystemFunction::requestResetGameSystem(true);
    }
    NebulaCoopWorld::update();
    // A character switched in play (Options' PLAYER page): the player's spot reloaded as the other one.
    NebulaCharacter::update(isNerve(GET_NERVE(GameScene, GameSceneAction)));
    // Online co-op: a Grand Star another player in this instance took takes this player along (sm64coopdx's Bowser 3
    // Grand Star): its get sequence, as the star itself starts it, once play allows.
    if (isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isDemoActive() && !MR::isPlayerDead()) {
        s32 pulledStar = 0;
        if (NebulaCoopDemos::updateInPlay(&pulledStar)) {
            MR::sendStageResultSequenceParam(pulledStar);
            MR::requestGrandStarGetDemo();
        }
    }
    NebulaRemotePlayer::updateAll();
    NebulaAchievements::update();
    NebulaModCalls::update(isNerve(GET_NERVE(GameScene, GameSceneAction)));
    if (sBoardRequested && isNerve(GET_NERVE(GameScene, GameSceneAction)) && MR::isWipeOpen() && !MR::isWipeActive() &&
        !MR::isDemoActive()) {
        sBoardRequested = false;
        setNerve(GET_NERVE(GameScene, GameSceneNebulaBoard));
    }
    // Nebula's achievement pop-up shows as soon as one is earned, in play, cutscenes, menus and a star's get sequence
    // alike (the settings menu and the HOME Menu hold the whole scene, the pop-up with it).
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mAchievementToast != nullptr) {
        MR::getGameSceneLayoutHolder()->mAchievementToast->update();
    }
    // The mod log's notice runs as the pop-up does: in play, cutscenes and menus alike.
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder)) {
        NebulaModPanels::update();
        NebulaModLogNotice::update();
        NebulaModToast::update();
    }
    // Online co-op's chat, likewise everywhere in the scene (the host sends nothing outside a room's game).
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mCoopChat != nullptr) {
        MR::getGameSceneLayoutHolder()->mCoopChat->update();
    }
    // Its pop-ups, likewise.
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mCoopPopups != nullptr) {
        MR::getGameSceneLayoutHolder()->mCoopPopups->update();
    }
    // Online co-op's player list while Tab or the controller's Share is held, over whatever the scene is doing.
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mPlayerList != nullptr) {
        MR::getGameSceneLayoutHolder()->mPlayerList->update();
    }
}

void GameScene::draw() const {
    // DLSS Frame Generation while the scene shows play: its own play, its openings and star demos, and no menu,
    // map, staff roll, movie or settings over it, nor the title and file select.
    NebulaFrameGen::report(!MR::isStageFileSelect() && !MR::isActiveMoviePlayer() && !NebulaSettingsMenu::isShown() &&
                           !luma::viewport::on() &&
                           (isNerve(GET_NERVE(GameScene, GameSceneAction)) ||
                            isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera)) ||
                            isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter)) ||
                            isNerve(GET_NERVE(GameScene, GameScenePowerStarGet)) ||
                            isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet))));
    // The scene shows play, whatever is over it.
    NebulaHost::gameContext(NEBULA_CONTEXT_SCENE_PLAY,
                            !MR::isActiveMoviePlayer() && isNerve(GET_NERVE(GameScene, GameSceneAction)) ? 1 : 0);
    Frame::startLights();
    CategoryList::execute(MR::DrawType_MiiFaceIcon);
    CategoryList::execute(MR::DrawType_MiiFaceNew);
    luma::mii::prepare();  // the mods' Mii heads and faces that wait to be made
    if (!luma::viewport::on()) {
        drawMirror();  // each view draws its own (drawView)
    }
    draw3D();
    draw2D();
    MR::resetDrawState();
}

void GameScene::calcAnim() {
    if (isPlayMovie()) {
        SceneFunction::executeCalcAnimListOnPlayingMovie();
    } else {
        SceneFunction::executeCalcAnimList();
    }

    CategoryList::execute(MR::CalcAnimType_AnimParticleIgnorePause);
    luma::draw::view::mainCamera();  // a mod's main camera (draw.view main_eye) before the poses take it (one load with none)
    if (luma::draw::view::mainWatchPos() != nullptr && MR::isExistMirrorCamera()) {
        MR::getMirrorCamera()->movement();  // the mirror from the main camera as set again (M-056)
    }
    SceneFunction::executeCalcViewAndEntryList();
    luma::draw::inst::frame();  // the mods' overrides onto this frame's materials and draw poses (one load with none)
}

void GameScene::notifyEndScenarioStarter() {
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

void GameScene::requestPlayMovieDemo() {
    setNerve(GET_NERVE(GameScene, GameScenePlayMovie));
}

void GameScene::requestStartGameOverDemo() {
    NebulaCoopBubble::noticeGameOverDemo();
    if (!isNerve(GET_NERVE(GameScene, GameSceneGameOver))) {
        setNerve(GET_NERVE(GameScene, GameSceneGameOver));
    }
}

void GameScene::requestEndGameOverDemo() {
    setNerve(GET_NERVE(GameScene, GameSceneSaveAfterGameOver));
}

void GameScene::requestEndMissDemo() {
    if (MR::isExistSceneObj(SceneObj_CometRetryButton)) {
        setNerve(GET_NERVE(GameScene, GameSceneCometRetryAfterMiss));
    } else {
        MR::requestChangeStageAfterMiss();
    }
}

void GameScene::requestPowerStarGetDemo() {
    setNerve(GET_NERVE(GameScene, GameScenePowerStarGet));
}

void GameScene::requestGrandStarGetDemo() {
    NebulaAchievements::onGrandStarGet();
    setNerve(GET_NERVE(GameScene, GameSceneGrandStarGet));
}

void GameScene::setNerveAfterPauseMenu() {
    // The world may have gone on to a miss or a demo under the menu.
    if (!isNerve(GET_NERVE(GameScene, GameScenePauseMenu))) {
        return;
    }
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

bool GameScene::isExecScenarioOpeningCamera() const {
    return isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
}

bool GameScene::isExecScenarioStarter() const {
    return isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
}

bool GameScene::isExecPauseMenuOrGalaxyMap() const {
    return isNerve(GET_NERVE(GameScene, GameScenePauseMenu)) || isNerve(GET_NERVE(GameScene, GameSceneGalaxyMap));
}

bool GameScene::isExecStageClearDemo() const {
    return isNerve(GET_NERVE(GameScene, GameScenePowerStarGet)) || isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet));
}

void GameScene::exeScenarioOpeningCamera() {
    mScenarioCamera->update();
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();

    if (mScenarioCamera->isDone()) {
        if (!MR::isBeginScenarioStarter()) {
            MR::activateDefaultGameLayout();
            MR::tryFrameToScreenCinemaFrame();
            MR::stopSubBGM(0);
            MR::stopStageBGM(0);
            MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
            setNerve(GET_NERVE(GameScene, GameSceneAction));
        } else {
            setNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
        }
    }
}

void GameScene::exeCometRetryAfterMiss() {
    CometRetryButton* pCometRetryButton = ::getCometRetryButton();

    if (MR::isFirstStep(this)) {
        pCometRetryButton->appear();
        MR::forceOpenWipeCircle();
    }

    pCometRetryButton->movement();
}

void GameScene::exeSaveAfterGameOver() {
    // Online co-op: a game over doesn't end the game (back at the main menu the player would leave the room, and a
    // host would close it for everyone). As sm64coopdx's game over (four lives, back to the castle), the player gets
    // four lives and goes back to the Observatory, or plays the stage again where there is none to go back to. A
    // joiner plays the host's save, which the host's game writes: theirs isn't written (as their Quit doesn't).
    const bool inRoom = NebulaCoopWorld::isInRoom();
    if (MR::isFirstStep(this)) {
        MR::incPlayerGameOverNum();
        if (!inRoom || NebulaHost::coopMenu(NEBULA_COOP_MENU_JOINED) != 1) {
            GameSequenceFunction::startGameDataSaveSequence(true, true);
        }
        MR::startStarPointerModePauseMenu(this);
    }

    if (!GameSequenceFunction::isActiveSaveDataHandleSequence()) {
        MR::endStarPointerMode(this);
        if (!inRoom) {
            MR::requestChangeSceneAfterGameOver();
        } else {
            GameDataFunction::addPlayerLeft(4 - GameDataFunction::getPlayerLeft());
            if (MR::isOnGameEventFlagUseAstroDome() && !MR::isStageAstroLocation()) {
                MR::requestChangeStageGoBackAstroDome();
            } else {
                MR::requestChangeStageAfterMiss();
            }
        }
    }
}

void GameScene::exePlayMovie() {
    if (!MR::isActiveMoviePlayer() && !MR::isMoviePlayingOnSequence()) {
        setNerve(GET_NERVE(GameScene, GameSceneAction));
        SceneFunction::movementStopSceneController();
        SceneFunction::executeMovementList();
    } else {
        SceneFunction::executeMovementListOnPlayingMovie();
    }
}

void GameScene::exeGalaxyMap() {
    if (MR::isFirstStep(this)) {
        MR::startStarPointerModePauseMenu(this);
    }

    if (!MR::isActiveGalaxyMapLayout()) {
        MR::endStarPointerMode(this);
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    } else {
        CategoryList::execute(MR::MovementType_LayoutOnPause);
    }
}

void GameScene::initSequences() {
    GameStageClearSequence* pStageClearSeq = new GameStageClearSequence();
    pStageClearSeq->initWithoutIter();
    mStageClearSeq = pStageClearSeq;

    GamePauseSequence* pPauseSeq = new GamePauseSequence();
    pPauseSeq->initWithoutIter();
    mPauseSeq = pPauseSeq;

    mScenarioCamera = new GameSceneScenarioOpeningCameraState();
    mPauseCtrl = new GameScenePauseControl(this);
    mPauseCtrl->registerNervePauseMenu(GET_NERVE(GameScene, GameScenePauseMenu));

    mPauseSeq->initWindowMenu(MR::Functor(mPauseCtrl, &GameScenePauseControl::requestPauseMenuOff));
}

void GameScene::initEffect() {
    // The pools grow past this when a scene asks for more.
    SceneFunction::initEffectSystem(512);
}

// The mirror's view drawn into the capture's own target, the picture the mirror materials read (IndDummy), when the
// capture at the mirror's place would take it (FRAME-MODEL 2.15): the frame is neither drawn, copied nor cleared for it.
// At another capture timing nothing takes the mirror's view, so it is not drawn.
void GameScene::drawMirror() const {
    if (!isDrawMirror()) {
        return;
    }
    Frame::mirror(true);
    const bool drawn = MR::beginCaptureScreenTargetIfAllow("Indirect");
    if (drawn) {
        ModelSys::mViewRole = NEBULA_CAMERA_MIRROR;
        NebulaMtxCopy(MR::getMirrorCameraViewMtx(), ModelSys::mViewMtx);
        // A view's lens shift across is turned about for the mirrored camera, whose x is (MirrorCamera::updateModelTexMtx).
        const f32 shift = luma::viewport::lensShifted() ? CameraContext::sViewShiftX : 0.0f;
        CameraContext* pContext = nullptr;
        if (shift != 0.0f) {
            pContext = MR::getSceneObj< CameraContext >(SceneObj_CameraContext);
            CameraContext::sViewShiftX = -shift;
            pContext->updateProjectionMtx();
        }
        MR::loadProjectionMtx();
        // The mirror's plane as the view's near plane (MirrorCamera::calcClipPlaneEye, ObliqueClip.hpp): nothing behind
        // the glass shows in it, whatever its own draw decides; the eye distance (w) fog reads is unchanged.
        f32 clipPlane[4];
        MR::getMirrorCamera()->calcClipPlaneEye(clipPlane);
        Frame::View mirrorView = Frame::view();
        mirrorView.clipPlane(clipPlane);
        Frame::useView(mirrorView);
        CategoryList::entryDrawBufferMirror();
        Frame::setPassAlpha(false);
        // The mods' models and Mii heads with the game's own mirrored objects, in the scene's order: what is opaque
        // first (one load each while no mod has one).
        CategoryList::drawOpa(MR::DrawBufferType_MirrorMapObj);
        luma::content::model::drawMirror(false);
        luma::mii::drawMirror();
        CategoryList::drawXlu(MR::DrawBufferType_MirrorMapObj);
        luma::content::model::drawMirror(true);
        luma::mii::drawMirrorFaded();
        MR::endCaptureScreenTarget();
        if (pContext != nullptr) {
            CameraContext::sViewShiftX = shift;
            pContext->updateProjectionMtx();
        }
    }
    Frame::mirror(false);
    if (drawn) {
        // The scene's view, not the mirror's under the scene's role: a draw before draw3D's own load is in the scene.
        MR::loadViewMtx();
    }
}

bool GameScene::isPlayMovie() const {
    return MR::isActiveMoviePlayer() || MR::isMoviePlayingOnSequence() || isNerve(GET_NERVE(GameScene, GameScenePlayMovie));
}

void GameScene::draw3D() const {
    if (!mDraw3D) {
        return;
    }

    if (isPlayMovie()) {
        return;
    }

    luma::draw::view::render();  // the mods' views (draw.view) into their textures, before the scene (one load with none)
    if (luma::viewport::on()) {
        // svc.viewport: the scene once for each view, under its camera (one load with none).
        luma::viewport::render([](const void* pScene) { static_cast< const GameScene* >(pScene)->drawView(); }, this);
        return;
    }
    drawScene();
}

bool GameScene::drawsWorld() const {
    return mDraw3D && !isPlayMovie();
}

void GameScene::drawView() const {
    drawMirror();
    drawScene();
}

void GameScene::drawScene() const {
    f32 sceneCamera[4][4];
    MotionSignal::sceneCamera(sceneCamera);
    if (luma::display::current() < 0) {
        NebulaHost::gameStage(MR::getCurrentStageName());
    }
    // svc.display draws this again for a display's camera. That picture is the raster's: the ray-tracing record, the
    // host's stage and its lights are the main screen's and stay as its own draw left them.
    const bool display = luma::display::current() >= 0;
    Frame::sceneBegin(sceneCamera);
    Vec3f surface;
    Vec3f surfaceUp;
    bool inWater;
    if (WaterAreaFunction::findSurfaceBy(MR::getCamPos(), 200.0f, &surface, &surfaceUp, &inWater)) {
        Frame::sceneByWater(&surface.x, &surfaceUp.x, inWater);  // ray tracing's view from inside the water (its medium, Snell's window)
    }
    if (!display) {
        GameLightSignal::frame();    // the ray-tracing record opens (the game's own lamps, the sun, the landing cue's input)
        luma::draw::light::frame();  // the mods' lights (draw.light); one load while no mod has one
    }
    CategoryList::execute(MR::DrawType_AstroDomeSkyClear);
    MR::loadViewMtx();
    MR::loadProjectionMtx();
    MR::setDefaultViewportAndScissor();
    Frame::sceneView();
    Frame::setPassAlpha(true);
    luma::draw::point(LUMA_DRAW_WORLD_BEFORE);  // the mods' world.before (one load with none)
    CategoryList::drawOpa(MR::DrawBufferType_ClippedMapParts);
    CategoryList::execute(MR::DrawType_ClipArea);
    CategoryList::execute(MR::DrawType_FallOutFieldDraw);
    SceneFunction::executeDrawBufferListNormalOpaBeforeVolumeShadow();
    CategoryList::execute(MR::DrawType_ShadowVolume);
    // What is drawn after the volumes is not in their shadow.
    Frame::setPassStencil(NEBULA_STENCIL_ALWAYS, NEBULA_STENCIL_ZERO);
    SceneFunction::executeDrawBufferListNormalOpaBeforeSilhouette();
    Frame::setPassStencil(NEBULA_STENCIL_OFF, NEBULA_STENCIL_KEEP);
    CategoryList::execute(MR::DrawType_PlayerSilhouette);
    SceneFunction::executeDrawSilhouetteAndFillShadow();
    SceneFunction::executeDrawAlphaShadow();
    Frame::setPassAlpha(false);
    SceneFunction::executeDrawBufferListNormalOpa();
    SceneFunction::executeDrawListOpa();
    MR::sceneOpaqueEnd();
    luma::draw::point(LUMA_DRAW_WORLD_OPAQUE_AFTER);
    SceneFunction::executeDrawBufferListNormalXlu();
    SceneFunction::executeDrawListXlu();
    CategoryList::execute(MR::DrawType_ShadowSurface);
    CategoryList::execute(MR::DrawType_EffectDraw3D);
    CategoryList::execute(MR::DrawType_EffectDrawForBloomEffect);
    CategoryList::execute(MR::DrawType_CenterScreenBlur);
    CategoryList::execute(MR::DrawType_CaptureScreenIndirect);
    SceneFunction::executeDrawAfterIndirect();
    CategoryList::execute(MR::DrawType_PlayerSearchLight);
    SceneFunction::executeDrawImageEffect();
    MR::loadViewMtx();
    MR::loadProjectionMtx();
    CategoryList::execute(MR::DrawType_EffectDrawAfterImageEffect);
    MR::loadViewMtx();
    MR::loadProjectionMtx();
    MR::loadLightPlayer();
    CategoryList::execute(MR::DrawType_PlayerIndirect);
    luma::draw::point(LUMA_DRAW_WORLD_AFTER);
    // How much of the flare's bright object the whole scene leaves seen, while its depth stands.
    MR::drawLensFlareSight();
    Frame::sceneEnd();
    if (!display) {
        GameLightSignal::publish();  // the record is whole
    }
    luma::draw::post::stage(LUMA_DRAW_POST_WORLD);  // the mods' post programs over the scene (one load with none)
    MR::clearZBuffer();
}

void GameScene::draw2D() const {
    Frame::scene2D(true);
    luma::draw::point(LUMA_DRAW_HUD_BEFORE);  // the mods' hud.before, under the game's HUD (one load with none)
    if (isPlayMovie()) {
        SceneFunction::executeDrawList2DMovie();
        luma::movie::drawSubtitles();  // a mod's lines (<movie>.subs) over the movie
    } else {
        f32 window[4];
        const bool inView = luma::viewport::hudWindow(&window[0], &window[1], &window[2], &window[3]);
        if (inView) {
            Frame::window(window[0], window[1], window[2], window[3]);  // svc.viewport set_hud
        }
        SceneFunction::executeDrawList2DNormal();
        if (inView) {
            Frame::windowEnd();
        }
    }

    CategoryList::execute(MR::DrawType_CameraCover);
    // The mods' hud.after: over the HUD, under the mod log's notice and the pause screens.
    luma::draw::point(LUMA_DRAW_HUD_AFTER);
    luma::draw::post::stage(LUMA_DRAW_POST_FRAME);  // over the HUD, under the notice and the pause screens
    // The mod log's notice over the game and under the pause screens (and the settings menu, drawn later), so it never
    // covers a choice the player must read.
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder)) {
        NebulaModPanels::draw();  // the mods' corner panels, under the notice
        NebulaModLogNotice::draw();
        NebulaModToast::draw();
    }
    CategoryList::execute(MR::DrawType_LayoutOnPause);
    mPauseSeq->draw();
    MR::drawInitFor2DModel();
    CategoryList::execute(MR::DrawType_WipeLayout);
    // Nebula's achievement board over everything while it is open (its pop-up: drawOverlay).
    if (isNerve(GET_NERVE(GameScene, GameSceneNebulaBoard))) {
        MR::getGameSceneLayoutHolder()->mAchievementBoard->drawOnTop();
    }
    Frame::scene2D(false);
}

void GameScene::drawOverlay() const {
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mAchievementToast != nullptr) {
        MR::getGameSceneLayoutHolder()->mAchievementToast->drawOnTop();
    }
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mCoopChat != nullptr) {
        MR::getGameSceneLayoutHolder()->mCoopChat->drawOnTop();
    }
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mCoopPopups != nullptr) {
        MR::getGameSceneLayoutHolder()->mCoopPopups->drawOnTop();
    }
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mPlayerList != nullptr) {
        MR::getGameSceneLayoutHolder()->mPlayerList->drawOnTop();
    }
}

bool GameScene::isValidScenarioOpeningCamera() const {
    return MR::hasStartAnimCamera();
}

// As a stage that has neither tour nor flight starts, with no wipe of its own: the run's cover is over the picture and the
// sound, and fades them in on play. The flight's end shows the life meter and starts a comet's event; a stage whose
// tour leads straight to play (the Observatory) does neither.
void GameScene::startStagePlayDirect() {
    MR::forceOpenWipeFade();
    MR::stopSubBGM(0);
    MR::stopStageBGM(0);
    MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
    if (MR::isExistScenarioStarter() || !isValidScenarioOpeningCamera()) {
        MR::executeOnWelcomeAndRetry();
    }
    setNerve(GET_NERVE(GameScene, GameSceneAction));
    nebula_log("scene: %s starts in play for the benchmark\n", MR::getCurrentStageName());
}

void GameScene::startStagePlayFirst() {
    if (mDirectArrival) {
        startStagePlayDirect();
        return;
    }

    if (isValidScenarioOpeningCamera()) {
        setNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));

        if (!MR::isBeginScenarioStarter()) {
            MR::stopSubBGM(0);
            MR::stopStageBGM(0);
            MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
        }
    } else if (MR::isBeginScenarioStarter()) {
        MR::forceToBlankCinemaFrame();
        MR::forceOpenWipeFade();
        setNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
    } else {
        if (MR::isStageBeginFadeWipe()) {
            MR::openWipeFade(180);
        } else if (MR::isStageBeginTitleWipe()) {
            MR::openWipeFade(30);
        } else if (MR::isStageBeginWithoutWipe()) {
            MR::forceOpenWipeFade();
        } else {
            MR::openWipeCircle();
        }

        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
        MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
        MR::executeOnWelcomeAndRetry();
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    }
}

void GameScene::startStagePlayRetry() {
    MR::openWipeCircle();

    if (MR::isEqualStageName("SurfingLv1Galaxy") && MR::getPlayerRestartIdInfo()->mId == 1) {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
    } else if (MR::isEqualStageName("SurfingLv2Galaxy") && MR::getPlayerRestartIdInfo()->mId == 1) {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
    } else {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
        MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
    }

    MR::executeOnWelcomeAndRetry();
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

bool GameScene::isPermitToPauseMenu() const {
    return !MR::isStageDisablePauseMenu() && isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isDemoActive() && !MR::isWipeActive() &&
           !MR::isWipeBlank() && !MR::isPlayerDead() && !MR::isPlayerDamaging();
}

void GameScene::requestShowGalaxyMap() {
    setNerve(GET_NERVE(GameScene, GameSceneGalaxyMap));
}

void GameScene::requestShowNebulaBoard() {
    if (MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) && MR::getGameSceneLayoutHolder()->mAchievementBoard != nullptr) {
        sBoardRequested = true;
    }
}

// The pointer in its menu mode, the board's own frame each frame, and the world on under it.
void GameScene::exeNebulaBoard() {
    NebulaAchievementBoard* pBoard = MR::getGameSceneLayoutHolder()->mAchievementBoard;
    if (MR::isFirstStep(this)) {
        MR::startStarPointerModePauseMenu(this);
        pBoard->open();
    }
    pBoard->update();
    if (!pBoard->isOpen()) {
        MR::endStarPointerMode(this);
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    } else {
        CategoryList::execute(MR::MovementType_LayoutOnPause);
        updateWorldUnderMenu();
    }
}

void GameScene::updateWorldUnderMenu() {
    MR::holdPlayerInputsForMenu();
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::updateMenusLeftOpen() {
    if (mPauseSeq != nullptr && mPauseSeq->isActive() && !isNerve(GET_NERVE(GameScene, GameScenePauseMenu)) &&
        !mPauseSeq->closeForWorld()) {
        mPauseSeq->movement();
        CategoryList::execute(MR::MovementType_LayoutOnPause);
        MR::holdPlayerInputsForMenu();
    }
    NebulaAchievementBoard* pBoard =
        MR::isExistSceneObj(SceneObj_GameSceneLayoutHolder) ? MR::getGameSceneLayoutHolder()->mAchievementBoard : nullptr;
    if (pBoard != nullptr && pBoard->isOpen() && !isNerve(GET_NERVE(GameScene, GameSceneNebulaBoard))) {
        pBoard->update();
        MR::holdPlayerInputsForMenu();
        if (!pBoard->isOpen()) {
            MR::endStarPointerMode(this);
        }
    }
}

void GameScene::requestStaffRoll() {
    setNerve(GET_NERVE(GameScene, GameSceneStaffRoll));
}

bool GameScene::isDrawMirror() const {
    if (!MR::isExistMirrorCamera()) {
        return false;
    }

    if (isPlayMovie()) {
        return false;
    }

    if (!mMirrorAreasFound) {
        mMirrorAreas = MR::getAreaObjManager("MirrorArea");
        mMirrorAreasFound = true;
    }
    const MarioActor* pPlayer = MarioAccess::getPlayerActor();
    return mMirrorAreas != nullptr && pPlayer != nullptr && mMirrorAreas->find_in(pPlayer->mPosition) != nullptr;
}

void GameScene::stageClear() {
    if (MR::isFirstStep(this)) {
        // The star just collected (PowerStar sent it with the get sequence's request) unlocks what it completes now,
        // while its get sequence plays, not when the hub records it.
        NebulaAchievements::evaluate();
        NebulaAchievements::onStarGet();
        // Online co-op: the others in the instance hear of it.
        if (GameSequenceFunction::hasStageResultSequence() &&
            MR::isEqualString(GameSequenceFunction::getClearedStageName(), MR::getCurrentStageName())) {
            NebulaCoopDemos::noticeStarGot(GameSequenceFunction::getClearedPowerStarId(),
                                           isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet)));
        }
        if (isNerve(GET_NERVE(GameScene, GameScenePowerStarGet))) {
            mStageClearSeq->startPowerStarGetDemo();
        } else if (isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet))) {
            mStageClearSeq->startGrandStarGetDemo();
        }
    }

    mStageClearSeq->movement();
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeStaffRoll() {
    MR::getSceneNameObjMovementController()->movement();
    CategoryList::execute(MR::MovementType_Layout);
    CategoryList::execute(MR::DrawType_LayoutDecoration);
    CategoryList::execute(MR::MovementType_WipeLayout);
}

void GameScene::exeGameOver() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeGrandStarGet() {
    stageClear();
}

void GameScene::exePowerStarGet() {
    stageClear();
}

void GameScene::exePauseMenu() {

    mPauseSeq->movement();
    CategoryList::execute(MR::MovementType_LayoutOnPause);
    // Nebula's world plays on under the pause menu (docs/COOP_PLAN.md); a miss or a demo takes the screen back.
    if ((MR::isPlayerDead() || MR::isDemoActive()) && mPauseSeq->closeForWorld()) {
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    }
    updateWorldUnderMenu();
}

void GameScene::exeSceneAction() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeScenarioStarter() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}
