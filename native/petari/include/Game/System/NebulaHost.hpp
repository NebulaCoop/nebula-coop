#pragma once

// Nebula's services, asked directly by the game (nebula_game_api.h): the host's options,
// its settings menu and button icons, achievements and play stats, presence, the galaxy select's
// names, scene and light signals for the renderer, art export, test requests.


#include <nebula_game_api.h>

extern "C" const NebulaHostServices* nebula_host(void);

namespace NebulaHost {
    inline u32 option(u32 what) {
        return nebula_host()->option(nebula_host()->user, what);
    }

    inline void gameContext(u32 what, s32 value) {
        nebula_host()->game_context(nebula_host()->user, what, value);
    }

    // The players the host's input serves, fixed for the session (a host without the service: one).
    inline u32 inputPlayers() {
        const NebulaHostServices* const host = nebula_host();
        return host->input_players != nullptr ? host->input_players(host->user) : 1;
    }

    inline int galaxyTravel(char* pStage, u32 capacity, s32* pStar) {
        return nebula_host()->galaxy_travel(nebula_host()->user, pStage, capacity, pStar);
    }

    // A pass of independent items on the host's worker threads and this one (nebula_game_api.h parallel_for, P-040):
    // work(context, first, last) over [0, count), each item once, all done on return. work writes only its own items'
    // results; the caller applies them in its own order. A host without the service runs it here, and so does a build
    // made to measure the passes on one thread (NEBULA_STEP_WORKERS_OFF).
    inline void parallelFor(u32 count, u32 grain, void (*work)(void* context, u32 first, u32 last), void* context) {
#if defined(NEBULA_STEP_WORKERS_OFF)
        static_cast< void >(grain);
        if (count != 0) {
            work(context, 0, count);
        }
#else
        const NebulaHostServices* const host = nebula_host();
        if (host->parallel_for != nullptr) {
            host->parallel_for(host->user, count, grain, work, context);
        } else if (count != 0) {
            work(context, 0, count);
        }
#endif
    }

    // Nanoseconds on a steady clock: durations a person feels (a hold, a press), the same at any frame rate.
    inline u64 clockNs() {
        return nebula_host()->clock_ns(nebula_host()->user);
    }

    // How often the display takes a picture, in nanoseconds; 0 with no slot clock (nebula_game_api.h).
    inline u64 pictureIntervalNs() {
        return nebula_host()->picture_interval_ns(nebula_host()->user);
    }


    // An object as the host names it (markers, lights, names): its address.
    inline u64 objectId(const void* pObject) {
        return static_cast< u64 >(reinterpret_cast< uintptr_t >(pObject));
    }

    inline void gameStage(const char* pName) {
        nebula_host()->game_stage(nebula_host()->user, pName);
    }

    inline void presence(const u16* pGalaxy, const u16* pStar, s32 powerStars) {
        nebula_host()->presence(nebula_host()->user, pGalaxy, pStar, powerStars);
    }

    inline s32 achievement(const char* pId, u16* pName, u32 capacity) {
        return nebula_host()->achievement(nebula_host()->user, pId, pName, capacity);
    }

    inline s32 achievementDate(const char* pId) {
        return nebula_host()->achievement_date(nebula_host()->user, pId);
    }

    inline s32 modAchievementCount() {
        return nebula_host()->mod_achievement_count(nebula_host()->user);
    }

    inline bool modAchievement(s32 index, const char** ppKey, const char** ppName, const char** ppDescription, bool* pHidden) {
        s32 hidden = 0;
        const bool found = nebula_host()->mod_achievement(nebula_host()->user, index, ppKey, ppName, ppDescription, nullptr, &hidden) != 0;
        if (pHidden != nullptr) {
            *pHidden = hidden != 0;
        }
        return found;
    }

    inline s32 modAchievementUnlocked() {
        return nebula_host()->mod_achievement_unlocked(nebula_host()->user);
    }

    // RetroAchievements (off unless the player turns it on): whether the host wants each step's state, the state, and
    // an unlock's title not yet shown.
    inline bool retroWanted() {
        return nebula_host()->retro_wanted(nebula_host()->user) != 0;
    }

    inline void retroFrame(const NebulaRetroState* pState) {
        nebula_host()->retro_frame(nebula_host()->user, pState);
    }

    inline bool retroUnlocked(char* pTitle, u32 capacity) {
        return nebula_host()->retro_unlocked(nebula_host()->user, pTitle, capacity) != 0;
    }

    inline void statAdd(const char* pName, u64 delta) {
        nebula_host()->stat_add(nebula_host()->user, pName, delta);
    }

    inline u64 statGet(const char* pName) {
        return nebula_host()->stat_get(nebula_host()->user, pName);
    }

    inline void settingsView(NebulaSettingsView* pView) {
        nebula_host()->settings_view(nebula_host()->user, pView);
    }

    inline void settingsInput(u32 action, s32 arg) {
        nebula_host()->settings_input(nebula_host()->user, action, arg);
    }

    inline void sharp2D(u32 on) {
        nebula_host()->sharp_2d(nebula_host()->user, on);
    }

    inline void buttonIcons(NebulaButtonIcons* pIcons) {
        nebula_host()->button_icons(nebula_host()->user, pIcons);
    }

    // A mod's input action as the player presses it now ("F5", "Minus+Plus"): its length, 0 for none.
    inline u32 modActionKeys(const char* pModId, const char* pAction, char* pText, u32 capacity) {
        const NebulaHostServices* const host = nebula_host();
        return host->mod_action_keys != nullptr ? host->mod_action_keys(host->user, pModId, pAction, pText, capacity) : 0;
    }

    inline u32 layer2DLines() {
        return nebula_host()->layer_2d_lines(nebula_host()->user);
    }

    inline s32 pointerWheel() {
        return nebula_host()->pointer_wheel(nebula_host()->user);
    }

    // The finger on a touch screen while it is the pointer (NebulaMenuFinger): true and `pFinger` filled.
    inline bool menuFinger(NebulaMenuFinger* pFinger) {
        return nebula_host()->menu_finger(nebula_host()->user, pFinger) != 0;
    }

    inline int galaxySelectStage(u32 index, char* pId, u32 capacity, u32* pStars) {
        return nebula_host()->galaxy_select_stage(nebula_host()->user, index, pId, capacity, pStars);
    }

    inline int galaxySelectNamesWanted() {
        return nebula_host()->galaxy_select_names_wanted(nebula_host()->user);
    }

    inline void galaxySelectName(u32 index, u32 star, const u16* pName) {
        nebula_host()->galaxy_select_name(nebula_host()->user, index, star, pName);
    }
    // Online co-op (docs/COOP_PLAN.md): the local player once per game scene frame, the main menu
    // (NEBULA_COOP_MENU_*), the chat, the room's players and the other players in this instance, the shared world's
    // events, the local player's Power Stars in the room, the room's collision rules, the achievements other
    // players unlocked in the room's save and the shared objects' states.
    inline void coopPlayer(const NebulaCoopPlayer* pPlayer) {
        nebula_host()->coop_player(nebula_host()->user, pPlayer);
    }

    inline s32 coopMenu(u32 what) {
        return nebula_host()->coop_menu(nebula_host()->user, what);
    }

    inline void coopChat(NebulaCoopChatView* pView) {
        nebula_host()->coop_chat(nebula_host()->user, pView);
    }

    inline u32 coopList(NebulaCoopListPlayer* pPlayers, u32 capacity, u32* pRoomSize) {
        return nebula_host()->coop_list(nebula_host()->user, pPlayers, capacity, pRoomSize);
    }

    inline u32 coopRemote(NebulaCoopRemotePlayer* pPlayers, u32 capacity) {
        return nebula_host()->coop_remote(nebula_host()->user, pPlayers, capacity);
    }

    inline void coopWorldReport(const NebulaCoopWorldEvent* pEvent) {
        nebula_host()->coop_world_report(nebula_host()->user, pEvent);
    }

    inline u32 coopWorldTake(NebulaCoopWorldEvent* pEvents, u32 capacity) {
        return nebula_host()->coop_world_take(nebula_host()->user, pEvents, capacity);
    }

    inline void coopRules(NebulaCoopRules* pRules) {
        nebula_host()->coop_rules(nebula_host()->user, pRules);
    }

    inline s32 coopAchievementTake(char* pId, u32 capacity) {
        return nebula_host()->coop_achievement_take(nebula_host()->user, pId, capacity);
    }

    // Online co-op's pop-ups: 1 with the oldest waiting, 0 when none waits.
    inline s32 coopPopupTake(NebulaCoopPopup* pPopup) {
        return nebula_host()->coop_popup_take(nebula_host()->user, pPopup);
    }

    // The id of the character the player wants (NEBULA_COOP_MENU_CHARACTER's, as a mod's character names it).
    inline void coopCharacterWanted(char* pId, u32 capacity) {
        if (capacity > 0) {
            pId[0] = '\0';
        }
        nebula_host()->coop_character_wanted(nebula_host()->user, pId, capacity);
        if (capacity > 0) {
            pId[capacity - 1] = '\0';
        }
    }

    // A mod's chat command on the chat (options: its words split by spaces): true when added.
    inline bool coopCommandAdd(const char* pName, const char* pDescription, const char* pOptions) {
        const NebulaHostServices* pHost = nebula_host();
        return pHost->coop_command_add != nullptr && pHost->coop_command_add(pHost->user, pName, pDescription, pOptions) != 0;
    }

    // A mod's chat command this player typed: 1 with its name and its word's place, 0 when none waits.
    inline s32 coopCommandTake(char* pCommand, u32 capacity, s32* pWord) {
        if (capacity > 0) {
            pCommand[0] = '\0';
        }
        *pWord = 0;
        const s32 got = nebula_host()->coop_command_take(nebula_host()->user, pCommand, capacity, pWord);
        if (capacity > 0) {
            pCommand[capacity - 1] = '\0';
        }
        return got;
    }

    // A mod's line in the chat for this player alone.
    inline void coopChatSay(const char* pUtf8) {
        nebula_host()->coop_chat_say(nebula_host()->user, pUtf8);
    }

    // The colours the player wants (24 bytes into `pPalette`): true with the Options page's, false for their character's
    // own.
    inline bool coopPaletteWanted(u8* pPalette) {
        const NebulaHostServices* pHost = nebula_host();
        return pHost->coop_palette_wanted != nullptr && pHost->coop_palette_wanted(pHost->user, pPalette) != 0;
    }

    // Shared objects (docs/COOP_PLAN.md "Shared objects"): the states of the enemies this game moves, and the ones
    // the other players' games move.
    inline void coopObjectsReport(const NebulaCoopObjectState* pStates, u32 count) {
        nebula_host()->coop_objects_report(nebula_host()->user, pStates, count);
    }

    inline u32 coopObjectsTake(NebulaCoopObjectState* pStates, u32 capacity) {
        return nebula_host()->coop_objects_take(nebula_host()->user, pStates, capacity);
    }

    // 1 once when the window lost focus and the player chose to pause then (the game opens its pause menu as the button does).
    inline int takePauseRequest() {
        return nebula_host()->take_pause_request(nebula_host()->user);
    }
}  // namespace NebulaHost
