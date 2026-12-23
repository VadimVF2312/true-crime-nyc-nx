// Nintendo Switch settings: the same keys and file as platform/linux/settings_linux.cpp, kept beside the NRO on the
// SD card (sdmc:/switch/TrueCrimeNYC/settings-*.toml).
#include <algorithm>
#include "core/dev_env.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#include <switch.h>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "app/settings_store.h"
#include "core/log.h"
#include "image_symbols.h"

namespace input {
extern uint32_t g_switch_button_layout;  // input_switch.cpp
}

namespace app {

namespace {

toml::table Table();
bool WriteCommented(const std::filesystem::path& path);
toml::table g_loaded_settings;
std::mutex g_save_lock;

const char* kModes[] = {"fullscreen", "borderless", "windowed"};

std::filesystem::path ConfigDir() { return ExeDir(); }

} // namespace

std::filesystem::path SettingsPath() {
    if (const char* override = DevEnv("TCNYC_SETTINGS"); override && *override) {
        std::filesystem::path p(override);
        if (p.has_filename()) return p;
        return p / SettingsFile();
    }
    return ConfigDir() / SettingsFile();
}

uint32_t AudioMode() {
    return std::atomic_ref(Get().audio_mode).load(std::memory_order_relaxed);
}

bool ForceStereoOutput() {
    return std::atomic_ref(Get().force_stereo_output).load(std::memory_order_relaxed);
}

void LogSystem() {
#ifdef TCNYC_VERSION
    const char* version = TCNYC_VERSION;
#else
    const char* version = "unknown";
#endif
    LOGR("Nintendo Switch: libnx host, %s (%s)", version, IMAGE_XBE);
    LOGR("Path: %s", ExeDir().string().c_str());
    AppletType type = appletGetAppletType();
    LOGR("Applet: %s", type == AppletType_Application || type == AppletType_SystemApplication
                           ? "application (full memory)" : "applet (limited memory: start through a game instead)");
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    LOGR("RAM: %.0f MB available to the process, %.0f MB in use", double(total) / 1048576.0, double(used) / 1048576.0);
    LOGR("Mode: %s", appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld");
}

void Load() {
    SettingsLock guard;
    Settings& s = Get();
    toml::table t;
    try {
        t = toml::parse_file(SettingsPath().u8string());
    } catch (...) {
        LOGR("Settings: no readable file at %s, writing one with the defaults", SettingsPath().string().c_str());
        g_loaded_settings = Table();
        WriteCommented(SettingsPath());
        return;
    }
    input::g_switch_button_layout =
        uint32_t(std::clamp<int64_t>(t["switch_button_layout"].value_or(int64_t(input::g_switch_button_layout)), 0, 1));
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.aspect = t["aspect_ratio"].value_or(s.aspect);
    s.renderer = std::min(t["renderer"].value_or(s.renderer), 1u);
    s.remove_cutscene_bars = t["remove_cutscene_bars"].value_or(s.remove_cutscene_bars);
    s.fmv_keep_aspect = t["fmv_keep_aspect"].value_or(s.fmv_keep_aspect);
    s.ultrawide_hud_edges = t["ultrawide_hud_edges"].value_or(s.ultrawide_hud_edges);
    s.hud_43_aspect = t["hud_43_aspect"].value_or(s.hud_43_aspect);
    if (s.width > 16384 || s.height > 16384 || !s.width || !s.height) s.width = s.height = 0;
    s.render_percent = std::clamp(s.render_percent, 25u, 200u);
    if (s.aspect && (s.aspect < 500 || s.aspect > 8000)) s.aspect = 0;
    if (uint32_t code = LanguageCode(t["language"].value_or(std::string(LanguageName(s.language))))) s.language = code;

    s.audio_mode = uint32_t(std::clamp<int64_t>(t["audio_mode"].value_or(int64_t(s.audio_mode)), 0, 2));
    s.force_stereo_output = t["force_stereo_output"].value_or(s.force_stereo_output);
    s.force_volume_mix = t["force_volume_mix"].value_or(s.force_volume_mix);
    const auto volume = [&](const char* key, uint32_t value) {
        return uint32_t(std::clamp<int64_t>(t[key].value_or(int64_t(value)), 0, 100));
    };
    s.sound_volume = volume("sound_volume", s.sound_volume);
    s.music_volume = volume("music_volume", s.music_volume);
    s.sfx_volume = volume("sfx_volume", s.sfx_volume);
    s.ambient_volume = volume("ambient_volume", s.ambient_volume);
    s.voice_volume = volume("voice_volume", s.voice_volume);
    s.cinema_volume = volume("cinema_volume", s.cinema_volume);

    SetFrameCap(t["fps_cap"].value_or(FrameCap()));
    s.vsync = t["vsync"].value_or(s.vsync);
    s.low_latency = t["low_latency"].value_or(s.low_latency);
    s.taa = t["taa"].value_or(s.taa);
    // 0 bilinear, 1 FSR 1, 2 FSR 3.1, 3 DLSS; without DLSS (3) uses FSR 3.1; FSR 4.1 (4, Windows only) is FSR 3.1 here
    s.upscaler = uint32_t(std::clamp<int64_t>(t["upscaler"].value_or(int64_t(s.upscaler)), 0, 4));
    if (s.upscaler == 4) s.upscaler = 2;
#ifndef TCNYC_HAVE_DLSS
    if (s.upscaler == 3) s.upscaler = 2;
#endif
    s.sharpening = uint32_t(std::clamp<int64_t>(t["sharpening"].value_or(int64_t(s.sharpening)), 0, 100));
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    // as settings.cpp: a file without the key keeps the built-in default (Settings::msaa); older
    // files stored msaa = true for 4x
    SetMsaaSamples(MsaaSamplesFromTable(t, Settings{}.msaa));
    s.smaa = t["smaa"].value_or(s.smaa);
    s.bloom = t["bloom"].value_or(s.bloom);
    s.bloom_strength = uint32_t(std::clamp<int64_t>(t["bloom_strength"].value_or(int64_t(s.bloom_strength)), 50, 400));
    s.shadow_resolution = uint32_t(std::clamp<int64_t>(t["shadow_resolution"].value_or(int64_t(s.shadow_resolution)), 0, 2));
    s.shadow_softness = uint32_t(std::clamp<int64_t>(t["shadow_softness"].value_or(int64_t(s.shadow_softness)), 0, 2));
    s.night_shadow_stabilizer = t["night_shadow_stabilizer"].value_or(s.night_shadow_stabilizer);
    s.dof = t["dof"].value_or(s.dof);
    LoadOcclusionSettings(s, t);
    // read by the city ring on the game thread (city_grid.cpp)
    std::atomic_ref(s.city_range).store(0, std::memory_order_relaxed);
    std::atomic_ref(s.city_inner_detail).store(
        uint32_t(std::clamp<int64_t>(t["city_inner_detail"].value_or(int64_t(s.city_inner_detail)), 1, 3)),
        std::memory_order_relaxed);
    std::atomic_ref(s.city_outer_detail).store(
        uint32_t(std::clamp<int64_t>(t["city_outer_detail"].value_or(int64_t(s.city_outer_detail)), 0, 3)),
        std::memory_order_relaxed);
    s.building_seam_fix = t["building_seam_fix"].value_or(s.building_seam_fix);
    // the LOD hooks read it on the game thread (lod.cpp)
    std::atomic_ref(s.object_detail)
        .store(uint32_t(std::clamp<int64_t>(t["object_detail"].value_or(int64_t(s.object_detail)), 0, 3)),
               std::memory_order_relaxed);
    std::atomic_ref(s.traffic_density)
        .store(uint32_t(std::clamp<int64_t>(t["traffic_density"].value_or(int64_t(s.traffic_density)), 0, 5)),
               std::memory_order_relaxed);
    std::atomic_ref(s.traffic_distance)
        .store(uint32_t(std::clamp<int64_t>(t["traffic_distance"].value_or(int64_t(s.traffic_distance)), 0, 1)),
               std::memory_order_relaxed);
    std::atomic_ref(s.ped_density)
        .store(uint32_t(std::clamp<int64_t>(t["ped_density"].value_or(int64_t(s.ped_density)), 0, 3)),
               std::memory_order_relaxed);
    std::atomic_ref(s.ped_limit)
        .store(uint32_t(std::clamp<int64_t>(t["ped_limit"].value_or(int64_t(s.ped_limit)), 0, 6)),
               std::memory_order_relaxed);
    // read on the game thread (ped_detail.cpp)
    std::atomic_ref(s.ped_detail)
        .store(uint32_t(std::clamp<int64_t>(t["ped_detail"].value_or(int64_t(s.ped_detail)), 0, 3)),
               std::memory_order_relaxed);
    s.pc_contrast = t["pc_contrast"].value_or(s.pc_contrast);
    s.gamma = uint32_t(std::clamp<int64_t>(t["gamma"].value_or(int64_t(s.gamma)), 50, 250));
    s.brightness = uint32_t(std::clamp<int64_t>(t["brightness"].value_or(int64_t(s.brightness)), 50, 150));
    s.contrast = uint32_t(std::clamp<int64_t>(t["contrast"].value_or(int64_t(s.contrast)), 50, 150));
    s.saturation = uint32_t(std::clamp<int64_t>(t["saturation"].value_or(int64_t(s.saturation)), 0, 200));
    s.custom_textures = t["custom_textures"].value_or(s.custom_textures);
    s.dump_textures = t["dump_textures"].value_or(s.dump_textures);
    s.texture_dump_format = std::min(t["texture_dump_format"].value_or(s.texture_dump_format), 1u);
    s.hdr = t["hdr"].value_or(s.hdr);
    s.hdr_paper_white = std::clamp<uint32_t>(t["hdr_paper_white"].value_or(s.hdr_paper_white), 80u, 400u);
    s.hdr_peak = std::clamp<uint32_t>(t["hdr_peak"].value_or(s.hdr_peak), 0u, 2000u);
    if (s.hdr_peak && s.hdr_peak < 400) s.hdr_peak = 400;
    s.hdr_highlights = std::min(t["hdr_highlights"].value_or(s.hdr_highlights), 100u);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    s.music_folder = t["music_folder"].value_or(s.music_folder);
    for (const Option& o : kGame.options) {
        if (o.flag) {
            auto flag = std::atomic_ref(*o.flag);
            flag.store(t[o.key].value_or(flag.load(std::memory_order_relaxed)), std::memory_order_relaxed);
        } else {
            *o.value = t[o.key].value_or(*o.value);
            if (std::strcmp(o.key, "fov_percent") == 0) *o.value = std::clamp(*o.value, 50u, 200u);
            if (std::strcmp(o.key, "controller_aim_response") == 0) *o.value = std::min(*o.value, 1u);
            if (std::strcmp(o.key, "controller_aim_sensitivity_percent") == 0)
                *o.value = std::clamp(*o.value, 100u, 400u);
        }
    }
    if (kGame.load) kGame.load(&t);
    g_loaded_settings = Table();
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"aspect_ratio", int64_t(s.aspect)},
                  {"renderer", int64_t(s.renderer)},
                  {"remove_cutscene_bars", s.remove_cutscene_bars},
                  {"fmv_keep_aspect", s.fmv_keep_aspect},
                  {"ultrawide_hud_edges", s.ultrawide_hud_edges},
                  {"hud_43_aspect", s.hud_43_aspect},
                  {"language", LanguageName(s.language)},
                  {"audio_mode", int64_t(s.audio_mode)},
                  {"force_stereo_output", s.force_stereo_output},
                  {"force_volume_mix", s.force_volume_mix},
                  {"sound_volume", int64_t(s.sound_volume)},
                  {"music_volume", int64_t(s.music_volume)},
                  {"sfx_volume", int64_t(s.sfx_volume)},
                  {"ambient_volume", int64_t(s.ambient_volume)},
                  {"voice_volume", int64_t(s.voice_volume)},
                  {"cinema_volume", int64_t(s.cinema_volume)},
                  {"fps_cap", int64_t(FrameCap())},
                  {"vsync", s.vsync},
                  {"low_latency", s.low_latency},
                  {"taa", s.taa},
                  {"upscaler", int64_t(s.upscaler)},
                  {"sharpening", int64_t(s.sharpening)},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"msaa", MsaaSamples()},
                  {"smaa", s.smaa},
                  {"bloom", s.bloom},
                  {"bloom_strength", int64_t(s.bloom_strength)},
                  {"shadow_resolution", int64_t(s.shadow_resolution)},
                  {"shadow_softness", int64_t(s.shadow_softness)},
                  {"night_shadow_stabilizer", s.night_shadow_stabilizer},
                  {"dof", s.dof},
                  {"ao", int64_t(s.ao)},
                  {"ao_method", int64_t(s.ao_method)},
                  {"ao_quality", int64_t(s.ao_quality)},
                  // written by the F10 menu while the game thread reads them: atomic, as on Windows
                  {"city_range", int64_t(std::atomic_ref(Get().city_range).load(std::memory_order_relaxed))},
                  {"city_inner_detail", int64_t(std::atomic_ref(Get().city_inner_detail).load(std::memory_order_relaxed))},
                  {"city_outer_detail", int64_t(std::atomic_ref(Get().city_outer_detail).load(std::memory_order_relaxed))},
                  {"building_seam_fix", s.building_seam_fix},
                  {"object_detail", int64_t(std::atomic_ref(Get().object_detail).load(std::memory_order_relaxed))},
                  {"ped_detail", int64_t(std::atomic_ref(Get().ped_detail).load(std::memory_order_relaxed))},
                  {"ped_limit", int64_t(std::atomic_ref(Get().ped_limit).load(std::memory_order_relaxed))},
                  {"ped_density", int64_t(std::atomic_ref(Get().ped_density).load(std::memory_order_relaxed))},
                  {"traffic_density", int64_t(std::atomic_ref(Get().traffic_density).load(std::memory_order_relaxed))},
                  {"traffic_distance", int64_t(std::atomic_ref(Get().traffic_distance).load(std::memory_order_relaxed))},
                  {"pc_contrast", s.pc_contrast},
                  {"gamma", int64_t(s.gamma)},
                  {"brightness", int64_t(s.brightness)},
                  {"contrast", int64_t(s.contrast)},
                  {"saturation", int64_t(s.saturation)},
                  {"custom_textures", s.custom_textures},
                  {"dump_textures", s.dump_textures},
                  {"texture_dump_format", int64_t(s.texture_dump_format)},
                  {"hdr", s.hdr},
                  {"hdr_paper_white", int64_t(s.hdr_paper_white)},
                  {"hdr_peak", int64_t(s.hdr_peak)},
                  {"hdr_highlights", int64_t(s.hdr_highlights)},
                  {"join_ip", s.join_ip},
                  {"music_folder", s.music_folder},
                  {"switch_button_layout", int64_t(input::g_switch_button_layout)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, std::atomic_ref(*o.flag).load(std::memory_order_relaxed));
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

// A value as TOML text: the table only holds strings, booleans and integers.
std::string Value(const toml::node& n) {
    if (auto b = n.value<bool>(); b && n.is_boolean()) return *b ? "true" : "false";
    if (n.is_integer()) return std::to_string(n.value<int64_t>().value_or(0));
    if (n.is_floating_point()) return std::to_string(n.value<double>().value_or(0.0));
    if (n.is_string()) {
        std::string out = "\"";
        for (char c : n.value<std::string>().value_or("")) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        return out + "\"";
    }
    std::ostringstream other;  // arrays or tables a game option may add
    if (auto* a = n.as_array()) other << *a;
    else if (auto* tb = n.as_table()) other << *tb;
    return other.str();
}

// The settings file is the settings screen on the Switch: every key the console build uses, with what it does and
// the values it takes. Keys without an entry here (the PC renderers' effects, game options) follow at the end, so a
// save never drops them.
struct Doc {
    const char* section;  // starts a new section when set
    const char* key;
    const char* text;     // one or more comment lines, '\n' separated
};
constexpr Doc kDocs[] = {
    {"Экран", "width",
     "Разрешение вывода по горизонтали: 1280 (720p) или 1920 (1080p). 0 = 1280.\n"
     "1080p имеет смысл в доке; в портативном режиме экран всё равно 720p."},
    {nullptr, "height", "Разрешение вывода по вертикали: 720 или 1080 (в паре с width). 0 = 720."},
    {nullptr, "renderer",
     "Рендер: 0 = OpenGL (Mesa, видеочип Switch; картинка в разрешении вывода, 720p/1080p широкоформатная),\n"
     "1 = программный (процессор, родные 640x480 Xbox, медленно). Если OpenGL не запустится, включится программный.\n"
     "Шейдеры OpenGL при первом появлении переводятся и сохраняются в cache/gl: первые минуты возможны подтормаживания."},
    {nullptr, "render_percent",
     "Масштаб рендера 3D-сцены, % от высоты вывода (25-200). Меньше = быстрее, но мыльнее.\n"
     "100 = ровно разрешение вывода (720p: кадр Xbox 640x480 рисуется как 1280x720).\n"
     "Программный рендерер (renderer = 1) рисует в родном разрешении Xbox и этот параметр не использует."},
    {nullptr, "aspect_ratio",
     "Соотношение сторон x1000: 0 = как экран (16:9), 1333 = 4:3 (как на Xbox), 1600 = 16:10, 1778 = 16:9."},
    {nullptr, "hud_43_aspect", "true: HUD и меню не растягиваются на широком экране (круглый радар)."},
    {nullptr, "remove_cutscene_bars", "true: убрать чёрные полосы в роликах на движке и показать всю картинку."},
    {nullptr, "fmv_keep_aspect", "true: видеоролики (FMV) 4:3 с полосами по бокам вместо растягивания."},
    {nullptr, "fps_cap", "Лимит кадров: 30, 60 (как на Xbox), 0 = без лимита. Игровая логика рассчитана на 60."},
    {nullptr, "vsync", "Вертикальная синхронизация. OpenGL-рендер всегда синхронизирован с экраном; программный её не использует."},
    {nullptr, "gamma", "Гамма, % (50-250). 100 = без изменений."},
    {nullptr, "brightness", "Яркость, % (50-150). 100 = без изменений."},
    {nullptr, "contrast", "Контраст, % (50-150). 100 = без изменений."},
    {nullptr, "saturation", "Насыщенность, % (0-200). 100 = без изменений."},

    {"Управление", "switch_button_layout",
     "0 = по расположению, как на геймпаде Xbox: нижняя кнопка (B) = A, правая (A) = B, левая (Y) = X, верхняя (X) = Y.\n"
     "1 = по надписям: A = A, B = B, X = X, Y = Y.\n"
     "В обоих случаях: ZL/ZR = курки, L = White, R = Black, + = Start, - = Back, нажатие стиков = LS/RS."},
    {nullptr, "prompt_style", "Значки кнопок в подсказках: 0 = авто (оригинальные Xbox), 1 = оригинальные, 2 = Xbox, 3 = PlayStation."},
    {nullptr, "controller_aim_response", "Отклик правого стика при прицеливании: 0 = улучшенный, 1 = оригинальный Xbox."},
    {nullptr, "controller_aim_sensitivity_percent", "Чувствительность правого стика, % (100-400)."},

    {"Язык и звук", "language",
     "Язык текста и субтитров (только диск Fr/Es/It): \"english\", \"french\", \"spanish\", \"italian\". Озвучка всегда английская."},
    {nullptr, "audio_mode", "Звук: 0 = моно, 1 = стерео, 2 = Dolby Pro Logic II."},
    {nullptr, "force_volume_mix", "true: громкости ниже заменяют микс из меню игры."},
    {nullptr, "sound_volume", "Общая громкость, % (0-100), при force_volume_mix = true."},
    {nullptr, "music_volume", "Музыка, %."},
    {nullptr, "sfx_volume", "Эффекты, %."},
    {nullptr, "ambient_volume", "Окружение, %."},
    {nullptr, "voice_volume", "Голоса, %."},
    {nullptr, "cinema_volume", "Ролики, %."},
    {nullptr, "music_folder",
     "Папка со своей музыкой (MP3/OGG/FLAC/WAV) для плеера в игре, например \"sdmc:/switch/TrueCrimeNYC/music\". Пусто = папка music рядом с NRO."},

    {"Город и детализация (влияют на нагрузку на процессор Switch)", "object_detail",
     "Дальность детализации объектов: 0 = как на Xbox, 1 = x2, 2 = x4, 3 = максимум. На Switch лучше 0."},
    {nullptr, "ped_limit", "Сколько пешеходов одновременно: 0 = 15 (как на Xbox), 1 = 20, 2 = 25, 3 = 30, 4 = 40, 5 = 50, 6 = 75."},
    {nullptr, "ped_density", "Плотность толпы: 0 = как на Xbox, 1 = x1.5, 2 = x2, 3 = x3 (эксперимент)."},
    {nullptr, "ped_detail", "Дистанция подмены упрощённых пешеходов полными: 0 = как на Xbox, 1 = x2, 2 = x4, 3 = максимум."},
    {nullptr, "traffic_density", "Плотность трафика: 0 = как на Xbox, 1 = x1.5, 2 = x2, 3 = x3, 4 = x4, 5 = x5."},
    {nullptr, "traffic_distance", "Дальность появления машин: 0 = как на Xbox, 1 = x1.5."},
    {nullptr, "city_inner_detail", "Дистанция объектов в ближних кварталах (1-3)."},
    {nullptr, "city_outer_detail", "Дистанция объектов в дальних кварталах (0-3), 0 = только дальние модели."},
    {nullptr, "building_seam_fix", "true: приоритет детальной геометрии зданий (убирает щели между кварталами)."},
    {nullptr, "night_shadow_stabilizer", "true: меньше мерцания ночных теней (false = как на Xbox)."},
    {nullptr, "fov_percent", "Поле зрения камеры, % (50-200). 100 = как на Xbox."},

    {"Текстуры", "custom_textures", "true: загружать замены текстур из textures/replacement рядом с NRO."},
    {nullptr, "dump_textures", "true: сохранять каждую текстуру в textures/dumps (медленно, только для моддинга)."},
    {nullptr, "texture_dump_format", "Формат дампа: 0 = PNG, 1 = DDS."},
};

bool WriteCommented(const std::filesystem::path& path) {
    const toml::table t = Table();
    std::ostringstream out;
    out << "# True Crime: New York City (NYC REEDux) - настройки для Nintendo Switch\n"
           "# Редактируйте этот файл на ПК или в файловом менеджере; изменения применяются при следующем запуске.\n"
           "# Игра перезаписывает файл при сохранении настроек из её меню, комментарии при этом сохраняются.\n"
           "# Удалите файл, чтобы вернуть все значения по умолчанию.\n";
    std::vector<std::string> written;
    for (const Doc& d : kDocs) {
        const toml::node* n = t.get(d.key);
        if (!n) continue;  // an option this build does not have
        if (d.section) out << "\n# ===== " << d.section << " =====\n";
        std::istringstream lines(d.text);
        for (std::string line; std::getline(lines, line);) out << "# " << line << "\n";
        out << d.key << " = " << Value(*n) << "\n";
        written.emplace_back(d.key);
    }
    bool header = false;
    for (const auto& [key, node] : t) {
        const std::string k(key.str());
        if (std::find(written.begin(), written.end(), k) != written.end()) continue;
        if (!header) {
            out << "\n# ===== Прочее =====\n"
                   "# Параметры ПК-версии (эффекты Direct3D 12/Vulkan, окна, HDR, сеть). Программный рендерер Switch\n"
                   "# их не использует; они хранятся, чтобы файл можно было переносить между ПК и Switch.\n";
            header = true;
        }
        out << k << " = " << Value(node) << "\n";
    }

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temp = path;
    temp += ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) {
            LOGE("Settings: cannot write %s", temp.string().c_str());
            return false;
        }
        file << out.str();
        if (!file.flush()) return false;
    }
    // FAT on the SD card will not rename over an existing file
    std::filesystem::remove(path, ec);
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        LOGE("Settings: cannot replace %s: %s", path.string().c_str(), ec.message().c_str());
        return false;
    }
    return true;
}

} // namespace

void FullSettingsTable(toml::table& out) {
    SettingsLock guard;
    out = Table();
}

bool Save() {
    try {
        const std::lock_guard save_guard(g_save_lock);
        const auto path = SettingsPath();
        SettingsLock guard;
        // the file is the settings screen on this host: rewrite it with its comments, never a bare table
        return WriteCommented(path);
    } catch (const std::exception& failure) {
        LOGE("Settings: %s", failure.what());
        return false;
    }
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings: %s", SettingsPath().string().c_str());
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

} // namespace app
