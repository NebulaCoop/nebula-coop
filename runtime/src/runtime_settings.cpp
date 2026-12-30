#include "galaxy/portable.h"
#include "galaxy/runtime_settings.h"
#include "galaxy/render/colour_assist.h"
#include "galaxy/atomic_file.h"
#include "galaxy/benchmark.h"
#include "galaxy/input_bindings.h"
#include "galaxy/input/mod_actions.h"
#include "galaxy/launch_args.h"
#include "galaxy/platform_paths.h"
#include "galaxy/game_instance.h"
#include "galaxy/render/screenshot.h"
#include "galaxy/c_locale_number.h"
#include "galaxy/ui/settings_journal.h"
#include "galaxy/ui/settings_schema.h"
#include "galaxy/wiimote_link.h"

#include <nebula_palette.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cctype>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include "galaxy/windows_api.h"
#pragma comment(lib, "Shell32.lib")
#endif

namespace galaxy {

namespace {

RuntimeSettings s_settings{};
std::uint64_t s_input_mode_generation = 1u;
std::shared_mutex s_settings_lock;

// ---- Online co-op's keys (coop_*): NebulaCoop's own, read and written beside the schema's (apply_coop_setting,
// write_coop_settings), never in settings_keys.inc, so an upstream sync keeps that list as upstream has it.

// Printable ASCII only, with no surrounding spaces, at most `limit` bytes: the file stays one line per key and the
// game's font draws every character.
std::string sanitize_coop_text(std::string_view text, std::size_t limit = kCoopTextLimit) {
    std::string out;
    for (const char ch : text) {
        if (ch >= 0x20 && ch < 0x7F && out.size() < limit) {
            out.push_back(ch);
        }
    }
    const std::size_t begin = out.find_first_not_of(' ');
    if (begin == std::string::npos) {
        return {};
    }
    return out.substr(begin, out.find_last_not_of(' ') - begin + 1u);
}

// The most entries a kept co-op list (coop_bans, coop_moderators) holds, and an entry's longest (an IPv6 address).
constexpr std::size_t kCoopListLimit = 256u;
constexpr std::size_t kCoopListEntryLimit = 64u;

// A kept co-op list: addresses (hex digits, '.' and ':'), each once.
std::vector<std::string> sanitize_coop_list(const std::vector<std::string>& list) {
    std::vector<std::string> out;
    for (const std::string& entry : list) {
        if (out.size() >= kCoopListLimit) break;
        const bool address = !entry.empty() && entry.size() <= kCoopListEntryLimit &&
                             std::all_of(entry.begin(), entry.end(), [](char ch) {
                                 return std::isxdigit(static_cast<unsigned char>(ch)) != 0 || ch == '.' || ch == ':';
                             });
        if (address && std::find(out.begin(), out.end(), entry) == out.end()) out.push_back(entry);
    }
    return out;
}

// The co-op pop-ups' keys in runtime_settings.ini (coop_popup_<name>=0 turns one off), each with its flag.
std::array<std::pair<const char*, bool*>, 6> coop_popup_keys(RuntimeCoopPopups& popups) {
    return {{{"joins", &popups.joins},
             {"leaves", &popups.leaves},
             {"observatory", &popups.observatory},
             {"galaxies", &popups.galaxies},
             {"deaths", &popups.deaths},
             {"stars", &popups.stars}}};
}

// "a,b,c": its entries.
std::vector<std::string> split_coop_list(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t comma = text.find(',');
        std::string entry(text.substr(0, comma));
        std::erase(entry, ' ');
        out.push_back(std::move(entry));
        if (comma == std::string_view::npos) break;
        text.remove_prefix(comma + 1u);
    }
    return out;
}

// A port, 1 to 65535, in decimal digits only.
bool parse_port(std::string_view text, std::uint16_t& port) {
    if (text.empty() || text.size() > 5u) {
        return false;
    }
    unsigned value = 0u;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        value = value * 10u + static_cast<unsigned>(ch - '0');
    }
    if (value == 0u || value > 65535u) {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}

// ---- The codecs of runtime_settings.ini's own kinds of values (settings_schema.h).

using namespace galaxy::settings;

constexpr const char* kSpeakerNames[] = {"auto", "mono", "stereo", "encoded", "3.1", "5.1", "7.1"};
constexpr const char* kSoundProfileNames[] = {"authored", "native"};
constexpr const char* kSoundSpaceNames[] = {"auto", "observatory", "underwater", "cave", "open_space"};
constexpr const char* kButtonIconNames[] = {"auto", "game", "xbox", "nintendo", "playstation", "keyboard"};
constexpr const char* kFocusLossNames[] = {"keep", "pause", "mute"};
constexpr const char* kShowFpsNames[] = {"off", "fps", "fps_frame_time"};
constexpr const char* kDeviceMotionNames[] = {"auto", "1", "0"};
constexpr const char* kHudShapeNames[] = {"match", "16:9", "21:9"};
constexpr const char* kBatterySignNames[] = {"off", "low", "always"};
constexpr const char* kColourFilterNames[] = {"off", "protanopia", "deuteranopia", "tritanopia"};

// The menu's range is 0 to 2; a file may name up to 4. A gain that is no number at all is its default again.
constexpr NumberCodec Gain() noexcept { return Number(0.0f, 2.0f, 0.05f, 0.0f, 4.0f); }

// Any of the names the input modes have had. Without a link to a Wii Remote on this platform (wiimote_link.h) its modes are
// not offered and the text is no value (P-087).
bool read_input_mode(std::string_view text, RuntimeInputMode& out) {
    struct Name {
        const char* text;
        RuntimeInputMode mode;
    };
    static constexpr Name kNames[] = {
        {"auto", RuntimeInputMode::Auto},
        {"keyboard_mouse", RuntimeInputMode::KeyboardMouse}, {"keyboard-mouse", RuntimeInputMode::KeyboardMouse},
        {"keyboard", RuntimeInputMode::KeyboardMouse}, {"kbm", RuntimeInputMode::KeyboardMouse},
        {"mouse", RuntimeInputMode::KeyboardMouse},
        {"controller", RuntimeInputMode::Controller}, {"xinput", RuntimeInputMode::Controller},
        {"gamepad", RuntimeInputMode::Controller}, {"switch", RuntimeInputMode::Controller},
        {"switch_pro", RuntimeInputMode::Controller},
        {"phone", RuntimeInputMode::Phone},
        {"real_wiimote", RuntimeInputMode::RealWiimote}, {"real-wiimote", RuntimeInputMode::RealWiimote},
        {"wiimote", RuntimeInputMode::RealWiimote}, {"wii_remote", RuntimeInputMode::RealWiimote},
        {"wii-remote", RuntimeInputMode::RealWiimote},
        {"wiimote_motion", RuntimeInputMode::WiimoteMotion}, {"wiimote-motion", RuntimeInputMode::WiimoteMotion},
    };
    for (const Name& name : kNames) {
        if (!settings::detail::same_text(text, name.text)) continue;
        if (is_wii_remote_mode(name.mode) && !galaxy::host::wiimote_link::kBuilt) return false;
        return out = name.mode, true;
    }
    return false;
}
std::string write_input_mode(const RuntimeInputMode& mode) { return runtime_input_mode_name(mode); }
void clamp_input_mode(RuntimeInputMode& mode) {
    if (static_cast<std::uint32_t>(mode) > static_cast<std::uint32_t>(RuntimeInputMode::WiimoteMotion)) {
        mode = RuntimeInputMode::KeyboardMouse;
    }
}
constexpr auto InputModes() noexcept {
    return Own<RuntimeInputMode>("enum", "auto|keyboard_mouse|controller|real_wiimote|phone|wiimote_motion", read_input_mode,
                                 write_input_mode, clamp_input_mode, "auto", "keyboard_mouse", "controller", "phone");
}

// "auto", or a language's name in any case, its words apart or not ("english", "simp_chinese", "SimpChinese"), kept as
// kTextLanguages or the data's folders spell it. A name is letters only.
bool read_language(std::string_view text, GameLanguage& out) {
    if (settings::detail::same_text(text, "auto")) return out.clear(), true;
    std::string name;
    bool first = true;
    for (const char c : text) {
        if (c == '_' && !first) {
            first = true;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) == 0) return false;
        name.push_back(static_cast<char>(first ? std::toupper(static_cast<unsigned char>(c))
                                               : std::tolower(static_cast<unsigned char>(c))));
        first = false;
    }
    if (first) return false;
    for (const TextLanguage& language : kTextLanguages) {
        if (settings::detail::same_text(name, language.name)) name = language.name;
    }
    return out = std::move(name), true;
}
std::string write_language(const GameLanguage& language) { return game_language_key(language); }
void clamp_language(GameLanguage& language) {
    if (std::any_of(language.begin(), language.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)) == 0; })) {
        language.clear();
    }
}
constexpr auto Languages() noexcept {
    return Own<GameLanguage>("enum",
                             "auto|english_us|english_uk|german|french_france|french_canada|spanish_spain|spanish_latin_america|"
                             "italian|dutch|portuguese|japanese|korean|simp_chinese|trad_chinese|english|french|spanish",
                             read_language, write_language, clamp_language, "auto", "english", "french_canada", "japanese",
                             "simp_chinese");
}
constexpr auto StoryLanguages() noexcept {
    return Own<GameLanguage>("enum", "auto|<a language of the game's data>", read_language, write_language, clamp_language,
                             "auto", "english", "japanese", "portuguese");
}

// "none", or a key's name as the keyboard's bindings have it, in any case. A key no screenshot can be taken with is no value.
bool read_screenshot_key(std::string_view text, std::uint8_t& out) {
    if (settings::detail::same_text(text, "none")) return out = 0u, true;
    const std::optional<std::uint8_t> key = input::key_from_name(text);
    if (!key || !render::screenshot::key_allowed(*key)) return false;
    return out = *key, true;
}
std::string write_screenshot_key(const std::uint8_t& key) {
    return key == 0u ? std::string("none") : input::format_input_source(input::ControlScheme::Keyboard, {input::SourceKind::Key, key});
}
void clamp_screenshot_key(std::uint8_t& key) {
    if (key != 0u && !render::screenshot::key_allowed(key)) key = RuntimeSettings{}.screenshot_key;
}
constexpr auto ScreenshotKeys() noexcept {
    return Own<std::uint8_t>("enum", "none|<a key's name, as the bindings below have it>", read_screenshot_key, write_screenshot_key,
                             clamp_screenshot_key, "F2", "none", "F12", "P", "LShift", "NumAdd");
}

// ---- The settings of runtime_settings.ini, from the one list.

constexpr Descriptor kRuntimeSettings[] = {
#define SETTING_RUNTIME(id_, member_, key_, codec_, page_, row_, scope_, seen_, label_, offered_)                             \
    Descriptor{#id_, Store::Runtime, #member_, key_, Page::page_, #row_, Scope::scope_, seen_, label_, offered_,              \
               (codec_).kind(),                                                                                                \
               [](void* o, std::string_view text) { return (codec_).read(text, static_cast<RuntimeSettings*>(o)->member_); },  \
               [](const void* o) { return (codec_).write(static_cast<const RuntimeSettings*>(o)->member_); },                  \
               [](void* o) { (codec_).clamp(static_cast<RuntimeSettings*>(o)->member_); },                                     \
               [](const void* a, const void* b) {                                                                              \
                   return static_cast<const RuntimeSettings*>(a)->member_ == static_cast<const RuntimeSettings*>(b)->member_;  \
               },                                                                                                              \
               [](void* to, const void* from) {                                                                                \
                   static_cast<RuntimeSettings*>(to)->member_ = static_cast<const RuntimeSettings*>(from)->member_;            \
               },                                                                                                              \
               [] { return (codec_).values(); }, [] { return (codec_).domain(); }},
#include "galaxy/ui/settings_keys.inc"
};

constexpr auto kDescribedMembers = std::to_array<std::string_view>({
#define SETTING_RUNTIME(id_, member_, ...) #member_,
#include "galaxy/ui/settings_keys.inc"
    // NebulaCoop's: the coop_* keys, read by apply_coop_setting and written by write_coop_settings.
    "coop", "coop_bans", "coop_moderators", "coop_popups",
});
static_assert(named_members(kDescribedMembers, "") == member_count<RuntimeSettings>(),
              "RuntimeSettings has a member with no SETTING and no SETTING_EXEMPT(reason)");
static_assert(named_members(kDescribedMembers, "audio.") == member_count<RuntimeAudioSettings>(),
              "RuntimeAudioSettings has a member with no SETTING and no SETTING_EXEMPT(reason)");
static_assert(named_members(kDescribedMembers, "hud.") == member_count<HudSettings>(),
              "HudSettings has a member with no SETTING and no SETTING_EXEMPT(reason)");
static_assert(named_members(kDescribedMembers, "access.") == member_count<AccessSettings>(),
              "AccessSettings has a member with no SETTING and no SETTING_EXEMPT(reason)");

// Every value into its range; a gain that is no number is its default.
RuntimeSettings sanitize_settings(RuntimeSettings settings) {
    const RuntimeAudioSettings defaults{};
    const auto gain = [](float& value, float fallback) {
        if (!std::isfinite(value)) value = fallback;
    };
    gain(settings.audio.master, defaults.master);
    gain(settings.audio.music, defaults.music);
    gain(settings.audio.sfx, defaults.sfx);
    gain(settings.audio.voice, defaults.voice);
    gain(settings.audio.ambience, defaults.ambience);
    gain(settings.audio.cutscene, defaults.cutscene);
    gain(settings.audio.wiimote_speaker, defaults.wiimote_speaker);
    for (const Descriptor& setting : kRuntimeSettings) setting.clamp(&settings);
    if (settings.coop.port == 0u) {
        settings.coop.port = kCoopDefaultPort;
    }
    settings.coop.max_players = std::clamp(settings.coop.max_players, 2u, kCoopMaxPlayersLimit);
    if (settings.coop.player_interaction > CoopPlayerInteraction::FriendlyFire) {
        settings.coop.player_interaction = CoopPlayerInteraction::Solid;
    }
    settings.coop.knockback_strength = std::min(settings.coop.knockback_strength, 255u);
    if (settings.coop.pvp_mode > CoopPvpMode::Revamped) {
        settings.coop.pvp_mode = CoopPvpMode::Classic;
    }
    settings.coop.player_name = sanitize_coop_text(settings.coop.player_name);
    settings.coop.room_name = sanitize_coop_text(settings.coop.room_name);
    settings.coop.password = sanitize_coop_text(settings.coop.password);
    if (settings.coop.character > CoopCharacter::Luigi) {
        settings.coop.character = CoopCharacter::Mario;
    }
    for (std::string* text : {&settings.coop.palette, &settings.coop.custom_palette}) {
        if (const auto palette = parse_coop_palette(*text)) {
            *text = format_coop_palette(*palette);
        } else {
            text->clear();
        }
    }
    settings.coop.character_id = clean_character_id(settings.coop.character_id);
    if (settings.coop.character_id == "mario" || settings.coop.character_id == "luigi") settings.coop.character_id.clear();
    settings.coop.join_address = sanitize_coop_text(settings.coop.join_address, kCoopAddressLimit);
    // Only a web address: it is only ever connected to, never shown.
    std::string& server = settings.coop.nebulanet_server;
    server = sanitize_coop_text(server, kCoopAddressLimit);
    if (!server.starts_with("https://") && !server.starts_with("http://")) server.clear();
    settings.coop_bans = sanitize_coop_list(settings.coop_bans);
    settings.coop_moderators = sanitize_coop_list(settings.coop_moderators);
    return settings;
}

std::string_view trim(std::string_view text) {
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) {
        return {};
    }
    const std::size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1u);
}

// A coop_* line (NebulaCoop's); false for any other key.
bool apply_coop_setting(RuntimeSettings& settings, const char* key, const char* value) {
    if (std::strcmp(key, "coop_port") == 0) {
        std::uint16_t port = 0u;
        if (parse_port(value, port)) settings.coop.port = port;
    } else if (std::strcmp(key, "coop_max_players") == 0) {
        char* end = nullptr;
        const unsigned long count = std::strtoul(value, &end, 10);
        if (end != value && *end == '\0' && count <= kCoopMaxPlayersLimit) {
            settings.coop.max_players = static_cast<unsigned>(count);
        }
    } else if (std::strcmp(key, "coop_player_name") == 0) {
        settings.coop.player_name = value;
    } else if (std::strcmp(key, "coop_room_name") == 0) {
        settings.coop.room_name = value;
    } else if (std::strcmp(key, "coop_password") == 0) {
        settings.coop.password = value;
    } else if (std::strcmp(key, "coop_character") == 0) {
        for (const CoopCharacter character : {CoopCharacter::Mario, CoopCharacter::Luigi}) {
            if (::galaxy::text_iequal(value, coop_character_key(character))) settings.coop.character = character;
        }
    } else if (std::strcmp(key, "coop_palette") == 0) {
        settings.coop.palette = value;
    } else if (std::strcmp(key, "coop_custom_palette") == 0) {
        settings.coop.custom_palette = value;
    } else if (std::strcmp(key, "coop_character_id") == 0) {
        settings.coop.character_id = value;
    } else if (std::strcmp(key, "coop_join_address") == 0) {
        settings.coop.join_address = value;
    } else if (std::strcmp(key, "coop_network") == 0) {
        if (::galaxy::text_iequal(value, "nebulanet")) settings.coop.nebulanet = true;
        if (::galaxy::text_iequal(value, "direct")) settings.coop.nebulanet = false;
    } else if (std::strcmp(key, "coop_nebulanet") == 0) {
        settings.coop.nebulanet_server = value;
    } else if (std::strcmp(key, "coop_public") == 0) {
        settings.coop.public_room = std::strcmp(value, "1") == 0;
    } else if (std::strcmp(key, "coop_player_interaction") == 0) {
        for (const CoopPlayerInteraction interaction :
             {CoopPlayerInteraction::NonSolid, CoopPlayerInteraction::Solid, CoopPlayerInteraction::FriendlyFire}) {
            if (::galaxy::text_iequal(value, coop_player_interaction_key(interaction))) {
                settings.coop.player_interaction = interaction;
            }
        }
    } else if (std::strcmp(key, "coop_knockback_strength") == 0) {
        char* end = nullptr;
        const unsigned long strength = std::strtoul(value, &end, 10);
        if (end != value && *end == '\0' && strength <= 255u) {
            settings.coop.knockback_strength = static_cast<unsigned>(strength);
        }
    } else if (std::strcmp(key, "coop_bubble_death") == 0) {
        settings.coop.bubble_death = std::strcmp(value, "0") != 0;
    } else if (std::strcmp(key, "coop_save_lives") == 0) {
        settings.coop.save_lives = std::strcmp(value, "0") != 0;
    } else if (std::strcmp(key, "coop_cheats") == 0) {
        settings.coop.cheats = std::strcmp(value, "1") == 0;
    } else if (std::strcmp(key, "coop_pvp_mode") == 0) {
        for (const CoopPvpMode mode : {CoopPvpMode::Classic, CoopPvpMode::Revamped}) {
            if (::galaxy::text_iequal(value, coop_pvp_mode_key(mode))) settings.coop.pvp_mode = mode;
        }
    } else if (std::strncmp(key, "coop_popup_", 11) == 0) {
        for (const auto& [name, flag] : coop_popup_keys(settings.coop_popups)) {
            if (std::strcmp(key + 11, name) == 0) *flag = std::strcmp(value, "0") != 0;
        }
    } else if (std::strcmp(key, "coop_bans") == 0) {
        settings.coop_bans = split_coop_list(value);
    } else if (std::strcmp(key, "coop_moderators") == 0) {
        settings.coop_moderators = split_coop_list(value);
    } else {
        return false;
    }
    return true;
}

// Whether this build knows the setting (its value may still be refused).
bool apply_setting(RuntimeSettings& settings, std::string_view key, std::string_view value) {
    if (key.starts_with("coop_")) {
        const std::string key_text(key), value_text(value);
        return apply_coop_setting(settings, key_text.c_str(), value_text.c_str());
    }
    // The setting before Speakers, read and never written: mono stays Mono, surround (matrix-encoded on two channels) is
    // Encoded stereo; stereo, every file's default, carries no choice and is Auto.
    if (key == "audio_sound_output") {
        if (settings::detail::same_text(value, "mono")) settings.audio.speakers = SpeakerChoice::Mono;
        if (settings::detail::same_text(value, "surround")) settings.audio.speakers = SpeakerChoice::Encoded;
        if (settings::detail::same_text(value, "stereo")) settings.audio.speakers = SpeakerChoice::Auto;
        return true;
    }
    for (const Descriptor& setting : kRuntimeSettings) {
        if (key == setting.key) {
            (void)setting.read(&settings, value);
            return true;
        }
    }
    return false;
}

// The lines of the file read last that this build has no setting for: a newer one's, kept and written back, so an older
// build started once costs the player none of them. Under s_settings_lock.
std::vector<std::pair<std::string, std::string>> s_unknown_settings;
constexpr std::size_t kMostUnknownSettings = 256u;

void keep_unknown_setting(std::vector<std::pair<std::string, std::string>>& kept, const std::string& key,
                          const std::string& value) {
    const bool plain = std::all_of(key.begin(), key.end(), [](unsigned char c) { return c > 0x20u && c < 0x7fu; });
    if (!plain) return;
    const auto same = std::find_if(kept.begin(), kept.end(), [&](const auto& line) { return line.first == key; });
    if (same != kept.end()) {
        same->second = value;
    } else if (kept.size() < kMostUnknownSettings) {
        kept.emplace_back(key, value);
    }
}

std::filesystem::path settings_path() {
    const std::filesystem::path& named = launch_args().settings;
    if (const std::filesystem::path& instance = game_instance_folder(); named.empty() && !instance.empty()) {
        return instance / "runtime_settings.ini";  // a second game's own (galaxy/game_instance.h)
    }
    const std::filesystem::path folder = named.empty() ? nebula_data_directory() : named;
    if (folder.empty()) {
        return folder;
    }
    return folder / "runtime_settings.ini";
}

// A file of an older controls version carries that version's defaults: those bindings move to the
// current defaults. Choices that differ from the old defaults stay.
void migrate_settings_file(input::ControlsConfig& controls, unsigned version) {
    if (version >= input::kControlsVersion) {
        return;
    }
    const unsigned changed = input::migrate_legacy_controls(controls, version);
    std::fprintf(stderr, "[settings] controls version %u -> %u: %u defaults updated\n", version, input::kControlsVersion, changed);
}

// A settings file the game cannot read (an overlong line, a NUL byte) is renamed to "<name>.unreadable", replacing an
// older one, so the start goes on with defaults and the player's file stays on disk.
void set_aside_unreadable_settings(const std::filesystem::path& path) {
    std::filesystem::path aside = path;
    aside += ".unreadable";
    std::error_code error;
    std::filesystem::remove(aside, error);
    error.clear();
    std::filesystem::rename(path, aside, error);
    if (error) {
        std::fprintf(stderr, "[settings] the settings file is unreadable and could not be set aside (%s); using defaults\n",
                     error.message().c_str());
    } else {
        std::fprintf(stderr, "[settings] the settings file has an overlong line or a NUL byte; kept as .unreadable, using defaults\n");
    }
}

// False: the file is there and cannot be read now (galaxy/atomic_file.h); nothing was taken from it.
bool parse_settings_file(RuntimeSettings& settings, input::ControlsConfig& controls) {
    const std::filesystem::path path = settings_path();
    if (path.empty()) {
        return true;
    }
    unsigned controls_version = 0u;

    std::string content;
    std::error_code why;
    const io::ReadResult read = io::read_file(path, content, &why);
    if (read == io::ReadResult::Missing) {
        return true;
    }
    if (read != io::ReadResult::Found) {
        std::fprintf(stderr, "[settings] the settings file cannot be read now (%s): nothing is written over it until it can be\n",
                     why.message().c_str());
        return false;
    }
    std::size_t at = 0u;
    const auto next_character = [&content, &at] {
        return at < content.size() ? static_cast<int>(static_cast<unsigned char>(content[at++])) : EOF;
    };

    std::vector<std::pair<std::string, std::string>> unknown;
    std::string line;
    bool first_line = true;
    bool unreadable = false;
    for (;;) {
        line.clear();
        int character = 0;
        while ((character = next_character()) != EOF && character != '\n') {
            if (character == 0 || line.size() >= 4096u) {
                unreadable = true;
                break;
            }
            line.push_back(static_cast<char>(character));
        }
        if (unreadable) {
            break;
        }
        if (character == EOF && line.empty()) {
            break;
        }
        std::string_view record(line);
        if (first_line && record.starts_with("\xEF\xBB\xBF")) {
            record.remove_prefix(3u);
        }
        first_line = false;
        const std::size_t equals = record.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(record.substr(0u, equals));
        if (key.empty() || key.front() == '#' || key.front() == ';') {
            continue;
        }
        const std::string key_text(key);
        const std::string value_text(trim(record.substr(equals + 1u)));
        if (key_text == "controls_version") {
            controls_version = static_cast<unsigned>(std::strtoul(value_text.c_str(), nullptr, 10));
        } else if (!input::mod_actions::apply_setting(key_text, value_text) &&
                   !input::apply_controls_setting(controls, key_text, value_text) &&
                   !apply_setting(settings, key_text, value_text)) {
            keep_unknown_setting(unknown, key_text, value_text);
        }
    }
    if (unreadable) {
        set_aside_unreadable_settings(path);
        settings = RuntimeSettings{};
        controls = input::default_controls_config();
        return true;
    }
    s_settings_lock.lock();
    s_unknown_settings = std::move(unknown);
    s_settings_lock.unlock();
#if defined(__ANDROID__)
    if (controls_version < input::kControlsVersion && settings.input_mode == RuntimeInputMode::KeyboardMouse) {
        settings.input_mode = RuntimeInputMode::Auto;
    }
#endif
    migrate_settings_file(controls, controls_version);
    return true;
}

}  // namespace

std::filesystem::path runtime_settings_folder() noexcept {
    try {
        return settings_path().parent_path();
    } catch (...) {
        return {};
    }
}

namespace {
// The sound's settings as words any thread reads without waiting and without the heap (SoundSettings). One writer at a
// time (s_settings_lock); `s_sound_turn` is odd while it writes.
static_assert(std::is_trivially_copyable_v<SoundSettings> && sizeof(SoundSettings) % sizeof(std::uint32_t) == 0u);
using SoundWords = std::array<std::uint32_t, sizeof(SoundSettings) / sizeof(std::uint32_t)>;

struct PublishedSound {
    std::atomic<std::uint32_t> turn{0};
    std::array<std::atomic<std::uint32_t>, std::tuple_size_v<SoundWords>> words{};

    PublishedSound() { write(SoundSettings{}); }

    void write(const SoundSettings& sound) {
        SoundWords from{};
        std::memcpy(from.data(), &sound, sizeof(sound));
        const std::uint32_t now = turn.load(std::memory_order_relaxed);
        turn.store(now + 1u, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (std::size_t i = 0; i < from.size(); ++i) words[i].store(from[i], std::memory_order_relaxed);
        turn.store(now + 2u, std::memory_order_release);
    }

    [[nodiscard]] SoundSettings read() const {
        for (;;) {
            const std::uint32_t before = turn.load(std::memory_order_acquire);
            SoundWords to{};
            for (std::size_t i = 0; i < to.size(); ++i) to[i] = words[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if ((before & 1u) != 0u || turn.load(std::memory_order_relaxed) != before) continue;
            SoundSettings sound;
            std::memcpy(static_cast<void*>(&sound), to.data(), sizeof(sound));
            return sound;
        }
    }
};
PublishedSound s_sound;
}  // namespace

SoundSettings get_sound_settings() noexcept { return s_sound.read(); }

static void publish_sound(const RuntimeSettings& settings) { s_sound.write({settings.audio, settings.access.mono_audio}); }

RuntimeSettings get_runtime_settings() {
    s_settings_lock.lock_shared();
    const RuntimeSettings copy = s_settings;
    s_settings_lock.unlock_shared();
    return copy;
}

namespace {
// The language the game runs in this session once it asks (s_language_lock).
std::mutex s_language_lock;
bool s_running_asked = false;
GameLanguage s_running_language;
std::string s_running_column;
// The data's language folders (set_game_languages); none until set: the game's own languages then.
std::vector<std::string> s_language_folders;
bool s_language_folders_set = false;

// A language's name past a folder's release ("UsEnglish": "English").
bool same_name(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// The name of the system's locale: the first of the user's display languages ("zh-Hant-TW"), or POSIX's ("fr_CA.UTF-8").
std::string system_locale() {
#if defined(_WIN32)
    const auto plain = [](const wchar_t* text) {
        std::string out;
        for (; *text != L'\0'; ++text) out.push_back(*text < 0x80 ? static_cast<char>(*text) : '?');
        return out;
    };
    // The user's languages, or else the system's: both by name, the first the most wanted.
    for (const auto languages : {&GetUserPreferredUILanguages, &GetSystemPreferredUILanguages}) {
        ULONG count = 0;
        ULONG size = 0;
        if (!languages(MUI_LANGUAGE_NAME, &count, nullptr, &size) || size == 0) continue;
        std::wstring names(size, L'\0');
        if (languages(MUI_LANGUAGE_NAME, &count, names.data(), &size) && names[0] != L'\0') return plain(names.c_str());
    }
    return {};
#else
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (value != nullptr && value[0] != '\0') return value;
    }
    return {};
#endif
}
}  // namespace

SystemLanguage read_locale(std::string_view locale) {
    static constexpr std::pair<std::string_view, std::string_view> kCodes[] = {
        {"ja", "Japanese"}, {"en", "English"},    {"de", "German"}, {"fr", "French"},  {"es", "Spanish"}, {"it", "Italian"},
        {"nl", "Dutch"},    {"pt", "Portuguese"}, {"ko", "Korean"}, {"zh", "Chinese"}, {"yue", "Chinese"},
        {"ru", "Russian"},  {"pl", "Polish"}};
    locale = locale.substr(0, locale.find_first_of(".@"));
    SystemLanguage found;
    std::string_view script;
    bool first = true;
    while (!locale.empty()) {
        const std::size_t end = std::min(locale.find_first_of("-_"), locale.size());
        const std::string_view part = locale.substr(0, end);
        locale.remove_prefix(std::min(end + 1u, locale.size()));
        const auto all = [part](int (*is)(int)) {
            return std::all_of(part.begin(), part.end(), [is](char c) { return is(static_cast<unsigned char>(c)) != 0; });
        };
        if (first) {
            for (const auto& [code, language] : kCodes) {
                if (same_name(code, part)) found.language = language;
            }
        } else if (script.empty() && (same_name(part, "Hant") || same_name(part, "CHT"))) {
            script = "TradChinese";
        } else if (script.empty() && (same_name(part, "Hans") || same_name(part, "CHS"))) {
            script = "SimpChinese";
        } else if (found.region.empty() && ((part.size() == 2u && all(std::isalpha)) || (part.size() == 3u && all(std::isdigit)))) {
            for (const char c : part) found.region.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        }
        first = false;
    }
    if (found.language == "Chinese") {
        // The script says it; a name without one is written as its region writes.
        if (script.empty()) {
            script = found.region == "TW" || found.region == "HK" || found.region == "MO" ? "TradChinese" : "SimpChinese";
        }
        found.language = script;
    }
    return found;
}

std::string_view host_text_column(std::string_view language, std::string_view region) noexcept {
    for (const TextLanguage& own : kTextLanguages) {
        if (same_name(language, own.name)) return own.column;
    }
    const auto in = [region](std::initializer_list<std::string_view> regions) {
        return std::find(regions.begin(), regions.end(), region) != regions.end();
    };
    if (same_name(language, "English")) return in({"GB", "IE", "AU", "NZ", "ZA"}) ? "EuEnglish" : "UsEnglish";
    if (same_name(language, "French")) return in({"CA"}) ? "UsFrench" : "EuFrench";
    if (same_name(language, "Spanish")) return in({"ES"}) ? "EuSpanish" : "UsSpanish";
    if (same_name(language, "Chinese")) return in({"TW", "HK", "MO"}) ? "TwTradChinese" : "CnSimpChinese";
    return {};
}

bool text_language_drawn(const TextLanguage& language) {
    // The scripts every release's message font lacks: drawn only by the font of data that has the language.
    const bool own_script = same_name(language.game, "Korean") || same_name(language.game, "SimpChinese") ||
                            same_name(language.game, "TradChinese");
    if (!own_script) return true;
    const bool chinese = same_name(language.game, "SimpChinese") || same_name(language.game, "TradChinese");
    return game_language_available(language.game) || (chinese && game_language_available("Chinese"));
}

std::string_view text_column(std::string_view language) {
    const SystemLanguage system = read_locale(system_locale());
    const auto drawn = [](std::string_view column) {
        return !column.empty() && std::any_of(std::begin(kTextLanguages), std::end(kTextLanguages), [column](const TextLanguage& own) {
                   return own.column == column && text_language_drawn(own);
               });
    };
    std::string_view column = host_text_column(language, system.region);
    if (!drawn(column)) column = host_text_column(system.language, system.region);
    return drawn(column) ? column : std::string_view("UsEnglish");
}

std::string text_column_for_boot() {
    (void)game_language_for_boot();
    const std::lock_guard lock(s_language_lock);
    return s_running_column;
}

std::string host_text_language() {
    {
        const std::lock_guard lock(s_language_lock);
        if (s_running_asked) return s_running_column;
    }
    return std::string(text_column(get_runtime_settings().language));
}

GameLanguage folder_language(std::string_view folder) {
    if (folder.size() < 3u || !std::isupper(static_cast<unsigned char>(folder[0])) ||
        !std::islower(static_cast<unsigned char>(folder[1])) || !std::isupper(static_cast<unsigned char>(folder[2]))) {
        return {};
    }
    const std::string_view name = folder.substr(2);
    if (std::any_of(name.begin(), name.end(), [](char c) { return !std::isalpha(static_cast<unsigned char>(c)); })) return {};
    return GameLanguage(name);
}

void set_game_languages(std::span<const std::string> folders) {
    std::vector<std::string> kept;
    for (const std::string& folder : folders) {
        if (!folder_language(folder).empty() && std::find(kept.begin(), kept.end(), folder) == kept.end()) kept.push_back(folder);
    }
    const std::lock_guard lock(s_language_lock);
    s_language_folders = std::move(kept);
    s_language_folders_set = true;
}

std::vector<GameLanguage> game_languages() {
    std::vector<GameLanguage> out;
    std::vector<GameLanguage> added;
    {
        const std::lock_guard lock(s_language_lock);
        if (!s_language_folders_set) return {std::begin(kGameLanguages), std::end(kGameLanguages)};
        for (const std::string& folder : s_language_folders) {
            GameLanguage name = folder_language(folder);
            const bool own = std::any_of(std::begin(kGameLanguages), std::end(kGameLanguages),
                                         [&name](std::string_view language) { return same_name(language, name); });
            if (!own && std::none_of(added.begin(), added.end(), [&name](const GameLanguage& a) { return same_name(a, name); })) {
                added.push_back(std::move(name));
            }
        }
    }
    for (const std::string_view language : kGameLanguages) {
        if (game_language_available(language)) out.emplace_back(language);
    }
    std::sort(added.begin(), added.end());
    out.insert(out.end(), added.begin(), added.end());
    // No language folder (data with none known): English, the game's own fallback.
    if (out.empty()) out.emplace_back("English");
    return out;
}

bool game_language_available(std::string_view language) {
    if (language.empty()) return false;
    const std::lock_guard lock(s_language_lock);
    if (!s_language_folders_set) {
        return std::any_of(std::begin(kGameLanguages), std::end(kGameLanguages),
                           [language](std::string_view own) { return same_name(own, language); });
    }
    return std::any_of(s_language_folders.begin(), s_language_folders.end(),
                       [language](const std::string& folder) { return same_name(folder_language(folder), language); });
}

GameLanguage game_language_resolved(std::string_view setting) {
    const auto spelled = [](std::string_view language) {
        for (const GameLanguage& name : game_languages()) {
            if (same_name(name, language)) return name;
        }
        return GameLanguage(language);
    };
    // Each as it is, then as the game names it: a pack's "Chinese" serves both scripts.
    const auto played = [](std::string_view language) -> std::string_view {
        if (game_language_available(language)) return language;
        for (const TextLanguage& own : kTextLanguages) {
            if (same_name(own.name, language) && game_language_available(own.game)) return own.game;
        }
        const bool chinese = same_name(language, "SimpChinese") || same_name(language, "TradChinese");
        return chinese && game_language_available("Chinese") ? std::string_view("Chinese") : std::string_view();
    };
    if (const std::string_view own = played(setting); !own.empty()) return spelled(own);
    const GameLanguage system = read_locale(system_locale()).language;
    if (const std::string_view own = played(system); !own.empty()) return spelled(own);
    if (game_language_available("English")) return "English";
    const std::vector<GameLanguage> languages = game_languages();
    return languages.empty() ? GameLanguage("English") : languages.front();
}

GameLanguage story_language_resolved(std::string_view language, std::string_view story) {
    return game_language_resolved(game_language_available(story) ? story : language);
}

std::string game_language_folder(std::string_view game_id, std::string_view language) {
    // The release's own two letters: the Americas, Europe, Japan or Korea.
    const char release = game_id.size() >= 4u ? game_id[3] : 'E';
    const std::string_view own = release == 'P' ? "Eu" : release == 'J' ? "Jp" : release == 'K' ? "Kr" : "Us";
    std::vector<std::string> folders;
    {
        const std::lock_guard lock(s_language_lock);
        folders = s_language_folders;
    }
    for (const std::string_view prefix : {own, std::string_view("Us"), std::string_view("Eu"), std::string_view("Jp"),
                                          std::string_view("Kr")}) {
        for (const std::string& folder : folders) {
            if (folder.compare(0, 2, prefix) == 0 && same_name(folder_language(folder), language)) return folder;
        }
    }
    for (const std::string& folder : folders) {
        if (same_name(folder_language(folder), language)) return folder;
    }
    // No folder of it known (before the data is read): the game's own releases' folders as they ship.
    const auto is = [language](std::string_view name) { return same_name(language, name); };
    if (is("Japanese")) return "JpJapanese";
    if (is("Korean")) return "KrKorean";
    if (is("German") || is("Italian") || is("Dutch")) return "Eu" + std::string(language);
    if (release == 'J' && is("English")) return "UsEnglish";
    if (release == 'J') return "Eu" + std::string(language);
    return std::string(own) + std::string(language);
}

GameLanguage game_language_for_boot() {
    {
        const std::lock_guard lock(s_language_lock);
        if (s_running_asked) return s_running_language;
    }
    const RuntimeSettings settings = get_runtime_settings();
    GameLanguage chosen = story_language_resolved(settings.language, settings.story_language);
    const std::string_view column = text_column(settings.language);
    const std::lock_guard lock(s_language_lock);
    if (!s_running_asked) {
        s_running_language = std::move(chosen);
        s_running_column = column;
        s_running_asked = true;
    }
    return s_running_language;
}

bool running_game_language(GameLanguage& language) {
    const std::lock_guard lock(s_language_lock);
    if (!s_running_asked) return false;
    language = s_running_language;
    return true;
}

bool language_restart_pending(const RuntimeSettings& settings) {
    const GameLanguage story = story_language_resolved(settings.language, settings.story_language);
    const std::string_view column = text_column(settings.language);
    const std::lock_guard lock(s_language_lock);
    return s_running_asked && (story != s_running_language || column != s_running_column);
}

namespace {
template <std::size_t N, class T>
const char* name_at(const char* const (&names)[N], T value) noexcept {
    return names[std::min(static_cast<std::size_t>(value), N - 1u)];
}
}  // namespace

const char* speaker_choice_key(SpeakerChoice choice) noexcept { return name_at(kSpeakerNames, choice); }

const char* sound_profile_key(SoundProfile profile) noexcept { return name_at(kSoundProfileNames, profile); }

const char* sound_space_key(SoundSpace space) noexcept { return name_at(kSoundSpaceNames, space); }

const char* button_icons_key(ButtonIcons icons) noexcept { return name_at(kButtonIconNames, icons); }

const char* focus_loss_key(FocusLoss focus_loss) noexcept { return name_at(kFocusLossNames, focus_loss); }

const char* show_fps_key(ShowFps show_fps) noexcept { return name_at(kShowFpsNames, show_fps); }

namespace {
std::atomic<bool> s_background_muted{false};
}  // namespace

void set_background_muted(bool muted) noexcept {
    s_background_muted.store(muted, std::memory_order_relaxed);
}

bool background_muted() noexcept {
    return s_background_muted.load(std::memory_order_relaxed);
}

std::string game_language_key(std::string_view language) {
    if (language.empty()) return "auto";
    std::string key;
    for (const char c : language) {
        if (std::isupper(static_cast<unsigned char>(c)) != 0 && !key.empty()) key.push_back('_');
        key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return key;
}

RuntimeInputModeState get_runtime_input_mode_state() {
    s_settings_lock.lock_shared();
    const RuntimeInputModeState copy{
        s_settings.input_mode,
        s_input_mode_generation,
    };
    s_settings_lock.unlock_shared();
    return copy;
}

namespace {
void publish_runtime_settings(const RuntimeSettings& settings) {
    const RuntimeSettings sanitized = sanitize_settings(settings);
    s_settings_lock.lock();
    if (s_settings.input_mode != sanitized.input_mode) {
        if (s_input_mode_generation ==
            std::numeric_limits<std::uint64_t>::max()) {
            s_settings_lock.unlock();
            throw std::overflow_error(
                "runtime input-mode generation overflow");
        }
        ++s_input_mode_generation;
    }
    s_settings = sanitized;
    publish_sound(sanitized);
    s_settings_lock.unlock();
    render::g_colour_assist.store(render::colour_assist_word(static_cast<std::uint32_t>(sanitized.access.colour_filter),
                                                             sanitized.access.colour_strength),
                                  std::memory_order_relaxed);
}
}  // namespace

void set_runtime_settings(const RuntimeSettings& settings, const ui::CommitToken&) { publish_runtime_settings(settings); }

void set_runtime_settings(const RuntimeSettings& settings, ui::EngineCaller) { publish_runtime_settings(settings); }

std::span<const settings::Descriptor> runtime_descriptors() { return kRuntimeSettings; }

std::filesystem::path runtime_settings_file() noexcept {
    try {
        return settings_path();
    } catch (...) {
        return {};
    }
}

std::string runtime_settings_text(const RuntimeSettings& settings, const input::ControlsConfig& controls,
                                  std::string_view mod_bindings) {
    const RuntimeSettings out = sanitize_settings(settings);
    std::string text;
    for (const Descriptor& setting : kRuntimeSettings) {
        text.append(setting.key).append("=").append(setting.write(&out)).append("\n");
    }
    {
        std::ostringstream contents;
        contents.imbue(std::locale::classic());
        // The coop_* keys, each only when it differs from its default.
        const RuntimeCoopSettings defaults{};
        if (out.coop.port != defaults.port) contents << "coop_port=" << out.coop.port << '\n';
        if (out.coop.max_players != defaults.max_players) {
            contents << "coop_max_players=" << out.coop.max_players << '\n';
        }
        if (!out.coop.player_name.empty()) contents << "coop_player_name=" << out.coop.player_name << '\n';
        if (!out.coop.palette.empty()) contents << "coop_palette=" << out.coop.palette << '\n';
        if (!out.coop.custom_palette.empty()) contents << "coop_custom_palette=" << out.coop.custom_palette << '\n';
        if (!out.coop.room_name.empty()) contents << "coop_room_name=" << out.coop.room_name << '\n';
        if (!out.coop.password.empty()) contents << "coop_password=" << out.coop.password << '\n';
        if (out.coop.character != defaults.character) {
            contents << "coop_character=" << coop_character_key(out.coop.character) << '\n';
        }
        if (!out.coop.character_id.empty()) contents << "coop_character_id=" << out.coop.character_id << '\n';
        if (!out.coop.join_address.empty()) {
            contents << "coop_join_address=" << out.coop.join_address << '\n';
        }
        if (out.coop.nebulanet != defaults.nebulanet) contents << "coop_network=direct\n";
        if (!out.coop.nebulanet_server.empty()) {
            contents << "coop_nebulanet=" << out.coop.nebulanet_server << '\n';
        }
        if (out.coop.public_room != defaults.public_room) {
            contents << "coop_public=" << (out.coop.public_room ? 1 : 0) << '\n';
        }
        if (out.coop.player_interaction != defaults.player_interaction) {
            contents << "coop_player_interaction=" << coop_player_interaction_key(out.coop.player_interaction)
                     << '\n';
        }
        if (out.coop.knockback_strength != defaults.knockback_strength) {
            contents << "coop_knockback_strength=" << out.coop.knockback_strength << '\n';
        }
        if (out.coop.pvp_mode != defaults.pvp_mode) {
            contents << "coop_pvp_mode=" << coop_pvp_mode_key(out.coop.pvp_mode) << '\n';
        }
        if (out.coop.bubble_death != defaults.bubble_death) {
            contents << "coop_bubble_death=" << (out.coop.bubble_death ? 1 : 0) << '\n';
        }
        if (out.coop.save_lives != defaults.save_lives) {
            contents << "coop_save_lives=" << (out.coop.save_lives ? 1 : 0) << '\n';
        }
        if (out.coop.cheats != defaults.cheats) contents << "coop_cheats=" << (out.coop.cheats ? 1 : 0) << '\n';
        // The pop-ups this player turned off (each is on by default).
        RuntimeCoopPopups popups = out.coop_popups;
        for (const auto& [name, flag] : coop_popup_keys(popups)) {
            if (!*flag) contents << "coop_popup_" << name << "=0" << '\n';
        }
        for (const auto& [key, list] : {std::pair{"coop_bans", &out.coop_bans},
                                        std::pair{"coop_moderators", &out.coop_moderators}}) {
            if (list->empty()) continue;
            contents << key << '=';
            for (std::size_t i = 0; i < list->size(); ++i) contents << (i == 0u ? "" : ",") << (*list)[i];
            contents << '\n';
        }
        text += contents.str();
    }
    text += "controls_version=" + std::to_string(input::kControlsVersion) + '\n';
    text += input::format_controls_settings(controls);
    text += mod_bindings;
    s_settings_lock.lock_shared();
    for (const auto& [key, value] : s_unknown_settings) text.append(key).append("=").append(value).append("\n");
    s_settings_lock.unlock_shared();
    return text;
}

namespace {

// A running session never changes its input source because the file changed: a real Wii Remote, or a
// controller that is not connected, would fail it. The source the file names (Nebula Settings may have saved
// a new one) is written back by the game's saves unless the game changed its own source since the file was
// last read or written. Guarded by s_settings_lock.
RuntimeInputMode s_file_input_mode = RuntimeInputMode::KeyboardMouse;
RuntimeInputMode s_input_mode_at_sync = RuntimeInputMode::KeyboardMouse;
std::optional<RuntimeInputMode> s_held_input_mode;  // hold_unconfirmed_input_mode

void record_input_mode_sync(RuntimeInputMode file_mode, RuntimeInputMode live_mode) {
    s_settings_lock.lock();
    s_file_input_mode = file_mode;
    s_input_mode_at_sync = live_mode;
    s_settings_lock.unlock();
}

}  // namespace

void load_runtime_settings_from_file() {
    const std::filesystem::path path = settings_path();
    static_cast<void>(settings::finish_commit(path.parent_path()));
    RuntimeSettings settings{};
    input::ControlsConfig controls = input::default_controls_config();
    // A file that cannot be read now: the settings stay as they are, and nothing is written over it until it has been
    // read (read_held_runtime_settings).
    if (!parse_settings_file(settings, controls)) {
        io::hold_writes(path);
        return;
    }
    io::allow_writes(path);
    const RuntimeInputMode file_mode = sanitize_settings(settings).input_mode;
    set_runtime_settings(settings, ui::StartupLoader::token());
    input::set_controls_config(controls);
    record_input_mode_sync(file_mode, get_runtime_settings().input_mode);
}

bool read_held_runtime_settings() {
    try {
        const std::filesystem::path path = settings_path();
        if (!io::writes_held(path)) {
            return true;
        }
        load_runtime_settings_from_file();
        return !io::writes_held(path);
    } catch (...) {
        return false;
    }
}

void hold_unconfirmed_input_mode(std::optional<RuntimeInputMode> before) {
    s_settings_lock.lock();
    s_held_input_mode = before;
    s_settings_lock.unlock();
}

namespace {
RuntimeInputMode input_mode_to_write(RuntimeInputMode live) {
    s_settings_lock.lock_shared();
    const RuntimeInputMode mode = s_held_input_mode ? *s_held_input_mode : live == s_input_mode_at_sync ? s_file_input_mode : live;
    s_settings_lock.unlock_shared();
    return mode;
}
}  // namespace

std::string runtime_settings_text_to_apply(const RuntimeSettings& settings, const input::ControlsConfig& controls,
                                           std::string_view mod_bindings) {
    RuntimeSettings out = settings;
    out.input_mode = input_mode_to_write(settings.input_mode);
    return runtime_settings_text(out, controls, mod_bindings);
}

void note_runtime_settings_written(const RuntimeSettings& settings) {
    s_settings_lock.lock_shared();
    const bool held = s_held_input_mode.has_value();
    s_settings_lock.unlock_shared();
    if (held) return;  // the file got the held mode, not the one that runs: nothing to take note of
    record_input_mode_sync(input_mode_to_write(settings.input_mode), settings.input_mode);
}

bool save_runtime_settings_to_file() {
    if (galaxy::bench::running()) {
        return false;  // a benchmark's settings are its own, never the player's file
    }
    try {
        if (!read_held_runtime_settings()) {
            return false;
        }
        const RuntimeSettings settings = get_runtime_settings();
        const std::filesystem::path path = settings_path();
        if (path.empty() || !settings::finish_commit(path.parent_path())) {
            return false;
        }
        const std::string text =
            runtime_settings_text_to_apply(settings, input::get_controls_config(), input::mod_actions::format_settings());
        const std::lock_guard<std::mutex> writing(settings::files_mutex());
        if (!io::write_file_atomically(path, text)) {
            return false;
        }
        note_runtime_settings_written(settings);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_coop_endpoint(std::string_view text, std::string& host, std::uint16_t& port) {
    text = trim(text);
    std::string_view name;
    std::uint16_t number = kCoopDefaultPort;
    if (!text.empty() && text.front() == '[') {
        const std::size_t close = text.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        name = text.substr(1u, close - 1u);
        const std::string_view rest = text.substr(close + 1u);
        if (!rest.empty() && (rest.front() != ':' || !parse_port(rest.substr(1u), number))) {
            return false;
        }
    } else {
        const std::size_t colon = text.rfind(':');
        if (colon != std::string_view::npos && text.find(':') != colon) {
            name = text;  // a bare IPv6 address: the default port
        } else if (colon != std::string_view::npos) {
            name = text.substr(0u, colon);
            if (!parse_port(text.substr(colon + 1u), number)) {
                return false;
            }
        } else {
            name = text;
        }
    }
    if (name.empty() || name.find_first_of(" \t[]/") != std::string_view::npos) {
        return false;
    }
    host.assign(name);
    port = number;
    return true;
}

const char* coop_player_interaction_key(CoopPlayerInteraction interaction) noexcept {
    switch (interaction) {
    case CoopPlayerInteraction::NonSolid: return "nonsolid";
    case CoopPlayerInteraction::FriendlyFire: return "friendly_fire";
    case CoopPlayerInteraction::Solid: break;
    }
    return "solid";
}

const char* coop_pvp_mode_key(CoopPvpMode mode) noexcept {
    return mode == CoopPvpMode::Revamped ? "revamped" : "classic";
}

const char* coop_character_key(CoopCharacter character) noexcept {
    return character == CoopCharacter::Luigi ? "luigi" : "mario";
}

std::string clean_character_id(std::string_view id) {
    if (id.empty() || id.size() > 31u) return {};
    std::string out;
    out.reserve(id.size());
    for (const char c : id) {
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        if (!((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '_' || lower == '-')) return {};
        out.push_back(lower);
    }
    return out;
}

std::string coop_character_id(const RuntimeCoopSettings& coop) {
    return coop.character_id.empty() ? std::string(coop_character_key(coop.character)) : coop.character_id;
}

std::optional<CoopPalette> parse_coop_palette(std::string_view text) {
    CoopPalette palette{};
    std::size_t part = 0, start = 0;
    while (true) {
        const std::size_t comma = text.find(',', start);
        std::string piece(text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
        while (!piece.empty() && piece.front() == ' ') piece.erase(piece.begin());
        while (!piece.empty() && piece.back() == ' ') piece.pop_back();
        const std::int32_t color = nebula_palette::parseColor(piece.c_str());
        if (color < 0 || part >= nebula_palette::PartCount) return std::nullopt;
        palette[part * 3] = static_cast<std::uint8_t>(color >> 16);
        palette[part * 3 + 1] = static_cast<std::uint8_t>(color >> 8);
        palette[part * 3 + 2] = static_cast<std::uint8_t>(color);
        ++part;
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    if (part != nebula_palette::PartCount) return std::nullopt;
    return palette;
}

std::string format_coop_palette(const CoopPalette& palette) {
    std::string out;
    char piece[8];
    for (std::size_t part = 0; part < nebula_palette::PartCount; ++part) {
        std::snprintf(piece, sizeof(piece), "%02x%02x%02x", palette[part * 3], palette[part * 3 + 1], palette[part * 3 + 2]);
        if (!out.empty()) out += ',';
        out += piece;
    }
    return out;
}

namespace {
std::mutex g_playable_lock;
std::vector<PlayableCharacter> g_playable;

CoopPalette palette_bytes(const nebula_palette::Palette& palette) {
    CoopPalette out{};
    std::memcpy(out.data(), &palette, out.size());
    return out;
}

std::string upper_text(std::string text) {
    for (char& c : text) c = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    return text;
}
}  // namespace

std::vector<PlayableCharacter> playable_characters() {
    {
        const std::lock_guard<std::mutex> lock(g_playable_lock);
        if (!g_playable.empty()) return g_playable;
    }
    return {{"mario", "MARIO", CoopCharacter::Mario, palette_bytes(nebula_palette::cMario)},
            {"luigi", "LUIGI", CoopCharacter::Luigi, palette_bytes(nebula_palette::cLuigi)}};
}

std::vector<PalettePreset> palette_presets() {
    std::vector<PalettePreset> presets;
    for (const PlayableCharacter& character : playable_characters()) presets.push_back({upper_text(character.name), character.palette});
    // sm64coopdx's other presets in the game's tones, and its look with a Fire Flower; one a character already names is
    // that character's own.
    struct Extra {
        const char* name;
        std::uint32_t parts[nebula_palette::PartCount];
    };
    static constexpr Extra kExtras[] = {
        {"FIRE MARIO", {0xc80000, 0xf0f0f0, 0xffffff, 0x6e3214, 0x4a1400, 0xffaa84, 0xf0f0f0, 0xc40000}},
        {"FIRE LUIGI", {0x289418, 0xf0f0f0, 0xffffff, 0x6e3214, 0x421300, 0xffaa84, 0xf0f0f0, 0x219639}},
        {"WARIO", {0x5c1a78, 0xe8b000, 0xffffff, 0x0e6a1c, 0x5a3c00, 0xf0b080, 0xe8b000, 0x1040c0}},
        {"WALUIGI", {0x1c1c30, 0x5a22a0, 0xffffff, 0xe86a00, 0x5a3c00, 0xffaa84, 0x5a22a0, 0xf0d000}},
        {"TOAD", {0xf0f0f0, 0x3a28b0, 0xffffff, 0x68401b, 0x4a1400, 0xffcca0, 0xdc0000, 0xdc0000}},
        {"CLASSIC", {0x0000ff, 0xff0000, 0xffffff, 0x721c0e, 0x730600, 0xfec179, 0xff0000, 0xff0000}},
    };
    for (const Extra& extra : kExtras) {
        if (std::any_of(presets.begin(), presets.end(), [&](const PalettePreset& p) { return p.name == extra.name; })) continue;
        PalettePreset preset{extra.name, {}};
        for (std::size_t part = 0; part < nebula_palette::PartCount; ++part) {
            preset.palette[part * 3] = static_cast<std::uint8_t>(extra.parts[part] >> 16);
            preset.palette[part * 3 + 1] = static_cast<std::uint8_t>(extra.parts[part] >> 8);
            preset.palette[part * 3 + 2] = static_cast<std::uint8_t>(extra.parts[part]);
        }
        presets.push_back(std::move(preset));
    }
    return presets;
}

std::span<const NamedColor> named_colors() {
    static constexpr NamedColor kColors[] = {
        {"RED", 0xdc0000},       {"DARK RED", 0x800000},    {"PINK", 0xff70b0},      {"ORANGE", 0xff8000},
        {"YELLOW", 0xf0d000},    {"GOLD", 0xe8b000},        {"LIME", 0x80e020},      {"GREEN", 0x289418},
        {"DARK GREEN", 0x106010}, {"TEAL", 0x00a0a0},       {"CYAN", 0x40e0ff},      {"SKY BLUE", 0x60a0ff},
        {"BLUE", 0x1040c0},      {"NAVY", 0x083084},        {"PURPLE", 0x5a22a0},    {"VIOLET", 0x9040e0},
        {"MAGENTA", 0xe020c0},   {"WHITE", 0xffffff},       {"LIGHT GREY", 0xc0c0c0}, {"GREY", 0x808080},
        {"DARK GREY", 0x404040}, {"BLACK", 0x181818},       {"TAN", 0xd0a060},       {"BROWN", 0x6e3214},
        {"DARK BROWN", 0x4a1400}, {"PALE SKIN", 0xffd0b0},  {"SKIN", 0xffaa84},      {"DARK SKIN", 0xa06040},
    };
    return kColors;
}

CoopPalette own_palette(const RuntimeCoopSettings& coop) {
    const std::vector<PlayableCharacter> characters = playable_characters();
    const std::string wanted = coop_character_id(coop);
    for (const PlayableCharacter& character : characters) {
        if (character.id == wanted) return character.palette;
    }
    return palette_bytes(coop.character == CoopCharacter::Luigi ? nebula_palette::cLuigi : nebula_palette::cMario);
}

void set_playable_characters(std::vector<PlayableCharacter> characters) {
    const std::lock_guard<std::mutex> lock(g_playable_lock);
    g_playable = std::move(characters);
}

const char* runtime_input_mode_name(RuntimeInputMode mode) {
    switch (mode) {
    case RuntimeInputMode::KeyboardMouse:
        return "keyboard_mouse";
    case RuntimeInputMode::Controller:
        return "controller";
    case RuntimeInputMode::RealWiimote:
        return "real_wiimote";
    case RuntimeInputMode::WiimoteMotion:
        return "wiimote_motion";
    case RuntimeInputMode::Phone:
        return "phone";
    case RuntimeInputMode::Auto:
    default:
        return "auto";
    }
}

}  // namespace galaxy
