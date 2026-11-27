// The shader packs and OptiFine-like video settings in the game's settings: Settings > Video, below "Show Advanced
// Video Settings":
//   - "Shaders": a radio button for "OFF" (no shader pack) and for each .zip file in <data>/shaders, then the shader
//     settings of OptiFine's "Shaders..." screen (Antialiasing .. Old Lighting) and "Shader Options..." (the pack's own
//     options, its screens and profiles);
//   - "Video Settings": OptiFine's (Smooth Lighting .. Dynamic FOV; Brightness and View Bobbing are the game's own,
//     moved there) and the buttons of its "Details...", "Animations...", "Quality...", "Performance...", "Other..."
//     screens.
// The "..." screens are drawn as OptiFine draws them: a dirt background (the game's loading screens' one), the title,
// two columns of the game's classic buttons ("Name: Value"; a click: the next value) and "Done".
//
// The settings screen is the game's JSON UI: its layouts (ui/settings_sections/general_section.json for the video
// section, settings_common.json for the screens' frame, where the "..." screens are added) are changed while the game
// reads them (Json::Reader::parse); the controls' state, labels and clicks are registered in the screen's controller
// (GeneralSettingsScreenController::_registerControllerCallbacks). The labels are English or Japanese, as the game's
// language. The values are kept by the emulator (<data>/optionsof.txt, emu_opt_*), which applies most of them (the
// shader packs are drawn by it: shaderpack.cpp); Smooth Lighting (the game's ambient occlusion) is applied here.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <functional>
#include <string>
#include <vector>

extern "C" {
void emu_log(const char* message);
int emu_hook(uint64_t target, uint64_t replacement, uint64_t* original);
int emu_shaders_count(void);
int emu_shaders_name(int i, char* out, uint64_t n);
int emu_shaders_selected(void);
void emu_shaders_select(int i);
int emu_opt_get(const char* key);
int emu_opt_count(const char* key);
void emu_opt_set(const char* key, int v);
void emu_opt_reset(void);
int emu_opt_language(char* out, uint64_t n);
int emu_sho_begin(void);
int emu_sho_open(const char* screen);
int emu_sho_title(char* out, uint64_t n);
int emu_sho_entry(int i, char* out, uint64_t n);
int emu_sho_click(int i, char* out, uint64_t n);
void emu_sho_reset(void);
void emu_sho_close(void);
int emu_zoom_active(void);
}

namespace {

// MCPE 0.16.2 (iOS) - located by comparing with the Android build (which has symbols)
constexpr uint64_t kJsonReaderParse = 0x100048840;          // Json::Reader::parse(std::string const&, Json::Value&, bool)
constexpr uint64_t kGeneralSettingsRegister = 0x1001C44EC;  // GeneralSettingsScreenController::_registerControllerCallbacks()
constexpr uint64_t kGetNameId = 0x1001DE37C;                // MinecraftScreenController::_getNameId(std::string const&)
constexpr uint64_t kBindBool = 0x1001600B4;                 // ScreenController::bindBool(StringHash const&, function<bool()>, function<bool()>)
constexpr uint64_t kBindString = 0x10015FBC4;               // ScreenController::bindString(StringHash const&, function<string()>, function<bool()>)
constexpr uint64_t kRegisterToggleChange = 0x10015EDF0;     // ScreenController::registerToggleChangeEventHandler(short, function<ui::ViewRequest(ToggleChangeEventData&)>)
constexpr uint64_t kRegisterButtonClick = 0x10015DB94;      // ScreenController::registerButtonClickHandler(short, function<ui::ViewRequest(UIPropertyBag*)>)
constexpr uint64_t kAoCalculate = 0x100381418;              // AmbientOcclusionCalculator::calculate(signed char face, bool)
constexpr int kRefresh = 1;                                 // ui::ViewRequest::Refresh

template <class F>
F fn(uint64_t a) {
    return reinterpret_cast<F>(a);
}

void logf(const char* fmt, const char* a = "", int b = 0) {
    char buf[512];
    snprintf(buf, sizeof buf, fmt, a, b);
    emu_log(buf);
}

// ============================================================================ the language
// The game's current language: I18n::mCurrentLanguage (the Localization chosen; another object for another language),
// checked by every label (a pointer read); when it changed, its "language.code" string (I18n::get). The emulator gets
// it too (the pack's names for its options, "ON" / "OFF").
constexpr uint64_t kI18nGet = 0x10049816C;              // I18n::get(std::string const&) -> std::string
constexpr uint64_t kI18nCurrentLanguage = 0x10126BAC0;  // Localization* I18n::mCurrentLanguage
extern "C" void emu_opt_set_language(const char* code);
bool g_ja_value = false;
void* g_lang_seen = reinterpret_cast<void*>(1);
void update_language() {
    void* cur = *reinterpret_cast<void* const*>(kI18nCurrentLanguage);
    if (cur == g_lang_seen) return;
    g_lang_seen = cur;
    if (!cur) return;
    std::string key = "language.code";
    std::string code = fn<std::string (*)(const std::string&)>(kI18nGet)(key);
    size_t e = code.find_first_of(" \t#");  // (ja_JP.lang: "ja_JP<tab>#")
    if (e != std::string::npos) code.resize(e);
    g_ja_value = code == "ja_JP";
    emu_opt_set_language(code.c_str());
    logf("shaders: the game's language is %s", code.c_str());
}
inline bool ja() {
    update_language();
    return g_ja_value;
}
#define g_ja ja()
struct Txt {
    const char* en;
    const char* ja;
};
const char* T(const Txt& t) { return g_ja ? t.ja : t.en; }

// ============================================================================ the options
struct Opt {
    const char* key;
    Txt name;
    std::vector<Txt> vals;
    bool works;  // applied in MCPE (else shown disabled, as OptiFine shows what is not available)
};
const std::vector<Txt> kOffOn = {{"OFF", "オフ"}, {"ON", "オン"}};
const Txt kDefault = {"Default", "デフォルト"}, kFast = {"Fast", "処理優先"}, kFancy = {"Fancy", "描画優先"}, kOff = {"OFF", "オフ"},
          kOn = {"ON", "オン"};
std::vector<Txt> percents() {
    std::vector<Txt> v = {kOff};
    static char buf[10][8];
    for (int i = 1; i <= 10; i++) {
        snprintf(buf[i - 1], 8, "%d%%%%", i * 10);  // (the game's labels read "%%" as "%")
        v.push_back({buf[i - 1], buf[i - 1]});
    }
    return v;
}
const std::vector<Opt>& opts() {
    static const std::vector<Opt> o = {
        // Shaders
        {"ofAaLevel", {"Antialiasing", "アンチエイリアス"}, {kOff, {"FXAA 2x", "FXAA 2x"}, {"FXAA 4x", "FXAA 4x"}}, true},
        {"ofNormalMap", {"Normal Map", "法線マップ"}, kOffOn, false},
        {"ofSpecularMap", {"Specular Map", "鏡面反射マップ"}, kOffOn, false},
        {"ofRenderQuality", {"Render Quality", "描画の品質"}, {{"0.5x", "0.5x"}, {"0.7x", "0.7x"}, {"1x", "1x"}, {"1.5x", "1.5x"}, {"2x", "2x"}}, true},
        {"ofShadowQuality", {"Shadow Quality", "陰影の品質"}, {{"0.5x", "0.5x"}, {"0.7x", "0.7x"}, {"1x", "1x"}, {"1.5x", "1.5x"}, {"2x", "2x"}}, true},
        {"ofHandDepth", {"Hand Depth", "手部被写界深度"}, {{"0.5x", "0.5x"}, {"1x", "1x"}, {"2x", "2x"}}, true},
        {"ofOldHandLight", {"Old Hand Light", "古い手持ち光源"}, {kDefault, kOn, kOff}, false},
        {"ofOldLighting", {"Old Lighting", "古い照明効果"}, {kDefault, kOn, kOff}, true},
        // Video
        {"ofSmoothLighting", {"Smooth Lighting", "スムースライティング"}, {kOff, {"Minimum", "最小"}, {"Maximum", "最大"}}, true},
        {"ofAoLevel", {"Smooth Lighting Level", "スムースライティングの程度"}, percents(), true},
        {"ofDynamicLights", {"Dynamic Lights", "臨場感ある光源"}, {kOff, kFast, kFancy}, true},
        {"ofMaxFps", {"Max Framerate", "最大フレームレート"},
         {{"VSync", "垂直同期"}, {"30 fps", "30 fps"}, {"60 fps", "60 fps"}, {"75 fps", "75 fps"}, {"90 fps", "90 fps"}, {"120 fps", "120 fps"},
          {"144 fps", "144 fps"}, {"165 fps", "165 fps"}, {"240 fps", "240 fps"}, {"Unlimited", "無制限"}},
         true},
        {"ofUseVbo", {"Use VBOs", "VBO の使用"}, kOffOn, false},
        {"ofAttackIndicator", {"Attack Indicator", "攻撃力変動の表示"}, {{"Crosshair", "クロスヘア"}, {"Hotbar", "ホットバー"}, kOff}, false},
        {"ofDynamicFov", {"Dynamic FOV", "臨場感ある視野角"}, kOffOn, true},
        // Details
        {"ofClouds", {"Clouds", "雲"}, {kDefault, kFast, kFancy, kOff}, true},
        {"ofCloudHeight", {"Cloud Height", "雲の高さ"}, percents(), true},
        {"ofTrees", {"Trees", "樹"}, {kDefault, kFast, kFancy, {"Smart", "スマート"}}, true},
        {"ofRain", {"Rain & Snow", "雨と雪"}, {kDefault, kFast, kFancy, kOff}, true},
        {"ofSky", {"Sky", "空"}, kOffOn, true},
        {"ofStars", {"Stars", "星"}, kOffOn, true},
        {"ofSunMoon", {"Sun & Moon", "太陽と月"}, kOffOn, true},
        {"ofShowCapes", {"Show Capes", "マントの表示"}, kOffOn, false},
        {"ofFogFancy", {"Fog", "霧の種類"}, {kFast, kFancy, kOff}, true},
        {"ofFogStart", {"Fog Start", "霧の距離"}, {{"0.2", "0.2"}, {"0.4", "0.4"}, {"0.6", "0.6"}, {"0.8", "0.8"}}, true},
        {"ofTranslucentBlocks", {"Translucent Blocks", "半透明のブロック"}, {kDefault, kFast, kFancy}, false},
        {"ofHeldItemTooltips", {"Held Item Tooltips", "持ち替え時アイテム名表示"}, kOffOn, false},
        {"ofDroppedItems", {"Dropped Items", "落ちているアイテムの表示"}, {kDefault, kFast, kFancy}, false},
        {"ofEntityShadows", {"Entity Shadows", "エンティティの影"}, kOffOn, true},
        {"ofVignette", {"Vignette", "視界端の影"}, {kDefault, kFast, kFancy}, false},
        {"ofAlternateBlocks", {"Alternate Blocks", "代替ブロック"}, kOffOn, false},
        {"ofSwampColors", {"Swamp Colors", "湿地帯色"}, kOffOn, false},
        {"ofBiomeBlend", {"Biome Blend", "バイオームの重なり度合"}, {{"5x5", "5x5"}, {"15x15", "15x15"}, kOff}, false},
        // Animations
        {"ofAnimatedWater", {"Water Animated", "水"}, kOffOn, true},
        {"ofAnimatedLava", {"Lava Animated", "溶岩"}, kOffOn, true},
        {"ofAnimatedFire", {"Fire Animated", "炎"}, kOffOn, true},
        {"ofAnimatedPortal", {"Portal Animated", "ネザーゲート"}, kOffOn, true},
        {"ofAnimatedRedstone", {"Redstone Animated", "レッドストーン"}, kOffOn, true},
        {"ofAnimatedExplosion", {"Explosion Animated", "爆発"}, kOffOn, true},
        {"ofAnimatedFlame", {"Flame Animated", "松明やかまど"}, kOffOn, true},
        {"ofAnimatedSmoke", {"Smoke Animated", "煙"}, kOffOn, true},
        {"ofVoidParticles", {"Void Particles", "奈落のパーティクル"}, kOffOn, true},
        {"ofWaterParticles", {"Water Particles", "水中のパーティクル"}, kOffOn, true},
        {"ofRainSplash", {"Rain Splash", "雨の水しぶき"}, kOffOn, true},
        {"ofPortalParticles", {"Portal Particles", "ポータルのパーティクル"}, kOffOn, true},
        {"ofPotionParticles", {"Potion Particles", "ポーションのパーティクル"}, kOffOn, true},
        {"ofDrippingWaterLava", {"Dripping Water/Lava", "水/溶岩の滴り"}, kOffOn, true},
        {"ofAnimatedTerrain", {"Terrain Animated", "地形アニメーション"}, kOffOn, true},
        {"ofAnimatedTextures", {"Textures Animated", "テクスチャアニメーション"}, kOffOn, false},
        {"ofFireworkParticles", {"Firework Particles", "花火のパーティクル"}, kOffOn, false},
        {"ofParticles", {"Particles", "パーティクルの表示"}, {{"All", "すべて"}, {"Decreased", "少し"}, {"Minimal", "最小"}}, true},
        // Quality
        {"ofMipmapLevels", {"Mipmap Levels", "ミップマップレベル"}, {kOff, {"1", "1"}, {"2", "2"}, {"3", "3"}, {"Max", "最大限"}}, true},
        {"ofMipmapType", {"Mipmap Type", "ミップマップの種類"},
         {{"Nearest", "ニアレストネイバー"}, {"Linear", "線形"}, {"Bilinear", "バイリニア"}, {"Trilinear", "トライリニア"}}, true},
        {"ofAfLevel", {"Anisotropic Filtering", "異方性フィルタリング"}, {kOff, {"2", "2"}, {"4", "4"}, {"8", "8"}, {"16", "16"}}, true},
        {"ofAaQuality", {"Antialiasing", "アンチエイリアス"}, {kOff, {"2", "2"}, {"4", "4"}, {"6", "6"}, {"8", "8"}, {"16", "16"}}, false},
        {"ofEmissiveTextures", {"Emissive Textures", "発光効果テクスチャ"}, kOffOn, false},
        {"ofRandomEntities", {"Random Entities", "ランダムエンティティ"}, kOffOn, false},
        {"ofBetterGrass", {"Better Grass", "より良い芝生"}, {kOff, kFast, kFancy}, false},
        {"ofBetterSnow", {"Better Snow", "より良い雪"}, kOffOn, false},
        {"ofCustomFonts", {"Custom Fonts", "カスタムフォント"}, kOffOn, false},
        {"ofCustomColors", {"Custom Colors", "カスタムカラー"}, kOffOn, false},
        {"ofConnectedTextures", {"Connected Textures", "継ぎ目ないテクスチャ"}, {kOff, kFast, kFancy}, false},
        {"ofNaturalTextures", {"Natural Textures", "自然なテクスチャ"}, kOffOn, false},
        {"ofCustomSky", {"Custom Sky", "カスタムスカイ"}, kOffOn, false},
        {"ofCustomItems", {"Custom Items", "カスタムアイテム"}, kOffOn, false},
        {"ofCustomEntityModels", {"Custom Entity Models", "カスタムエンティティモデル"}, kOffOn, false},
        {"ofCustomGuis", {"Custom GUIs", "カスタムGUI"}, kOffOn, false},
        // Performance
        {"ofSmoothFps", {"Smooth FPS", "FPS安定化処理"}, kOffOn, false},
        {"ofSmoothWorld", {"Smooth World", "サーバー負荷を分散"}, kOffOn, false},
        {"ofFastRender", {"Fast Render", "描画の最適化"}, kOffOn, false},
        {"ofFastMath", {"Fast Math", "計算の最適化"}, kOffOn, false},
        {"ofChunkUpdates", {"Chunk Updates", "チャンク読込方法"}, {{"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}, {"5", "5"}}, false},
        {"ofChunkUpdatesDynamic", {"Dynamic Updates", "動的な読み込み"}, kOffOn, false},
        {"ofRenderRegions", {"Render Regions", "領域描画"}, kOffOn, false},
        {"ofLazyChunkLoading", {"Lazy Chunk Loading", "チャンク読み込みの遅延"}, kOffOn, false},
        {"ofSmartAnimations", {"Smart Animations", "スマートアニメーション"}, kOffOn, false},
        // Other
        {"ofLagometer", {"Lagometer", "ラグメーター"}, kOffOn, false},
        {"ofProfiler", {"Debug Profiler", "デバッグプロファイラ"}, kOffOn, false},
        {"ofShowFps", {"Show FPS", "FPSを表示"}, kOffOn, true},
        {"ofAdvancedTooltips", {"Advanced Tooltips", "高度なツールチップ"}, kOffOn, false},
        {"ofWeather", {"Weather", "天候"}, kOffOn, true},
        {"ofTime", {"Time", "クリエイティブの時刻"}, {kDefault, {"Day Only", "昼のみ"}, {"Night Only", "夜のみ"}}, true},
        {"ofFullscreen", {"Fullscreen", "フルスクリーン"}, kOffOn, true},
        {"ofFullscreenMode", {"Fullscreen Mode", "Fullscreen Mode"}, {{"Current", "現在の設定"}}, false},
        {"ofAutoSaveTicks", {"Autosave", "オートセーブ"},
         {{"45s", "45秒"}, {"90s", "90秒"}, {"3min", "3分"}, {"6min", "6分"}, {"12min", "12分"}, {"24min", "24分"}}, false},
        {"ofScreenshotSize", {"Screenshot Size", "スクリーンショットのサイズ"}, {{"1x", "1x"}, {"2x", "2x"}, {"3x", "3x"}, {"4x", "4x"}}, false},
        {"ofShowGlErrors", {"Show GL Errors", "OpenGLエラーの表示"}, kOffOn, false},
    };
    return o;
}
const Opt* opt(const std::string& key) {
    for (auto& o : opts())
        if (key == o.key) return &o;
    return nullptr;
}
int value_of(const Opt& o) {
    int v = emu_opt_get(o.key);
    return v >= 0 && v < (int)o.vals.size() ? v : 0;
}
std::string value_text(const Opt& o) { return T(o.vals[value_of(o)]); }
bool is_bool(const Opt& o) { return o.vals.size() == 2 && !strcmp(o.vals[0].en, "OFF") && !strcmp(o.vals[1].en, "ON"); }

// ---- Smooth Lighting (the game's ambient occlusion: AmbientOcclusionCalculator::calculate) ----
// The calculator's output: the four corners' colours (base colour x face shading x occlusion) and light (block, sky).
// Level: the corners' darkening scaled (towards the brightest corner); Minimum: half of it; OFF: none, and the face's
// light is the same at the four corners (flat lighting). The chunks built after the change have it.
volatile int g_smooth = 2, g_ao_level = 10;
void update_ao() {
    g_smooth = emu_opt_get("ofSmoothLighting");
    g_ao_level = emu_opt_get("ofAoLevel");
}
using AoCalcFn = void (*)(void*, int, bool);
uint64_t o_ao_calc;
void h_ao_calc(void* self, int face, bool b) {
    reinterpret_cast<AoCalcFn>(o_ao_calc)(self, face, b);
    int smooth = g_smooth, level = g_ao_level;
    if (smooth == 2 && level >= 10) return;
    float k = smooth == 0 ? 0.0f : level / 10.0f * (smooth == 1 ? 0.5f : 1.0f);
    uint8_t* light = *reinterpret_cast<uint8_t**>((char*)self + 0x48);
    float* col = *reinterpret_cast<float**>((char*)self + 0x50);
    if (col) {
        for (int c = 0; c < 3; c++) {
            float ref = col[c];
            for (int i = 1; i < 4; i++) ref = col[i * 4 + c] > ref ? col[i * 4 + c] : ref;
            for (int i = 0; i < 4; i++) col[i * 4 + c] = ref + (col[i * 4 + c] - ref) * k;
        }
    }
    if (smooth == 0 && light) {
        for (int c = 0; c < 2; c++) {
            uint8_t m = light[c];
            for (int i = 1; i < 4; i++) m = light[i * 2 + c] > m ? light[i * 2 + c] : m;
            for (int i = 0; i < 4; i++) light[i * 2 + c] = m;
        }
    }
}

// ---- the other settings applied in the game ----
constexpr uint64_t kFovModifier = 0x100359D5C;      // LocalPlayer::getFieldOfViewModifier() (inlined LevelRenderer::tickFov's call)
constexpr uint64_t kRenderShadows = 0x1003FF7E8;    // LevelRenderer::renderShadows(entities, block entities, float)
constexpr uint64_t kLevelAddParticle = 0x1007A7BEC;  // Level::addParticle(ParticleType, Vec3 const&, Vec3 const&, int) -> Particle*
constexpr uint64_t kLevelRendererTick = 0x1003F9F90;  // LevelRenderer::tick()
constexpr uint64_t kAllChanged = 0x1003F8BFC;       // LevelRenderer::allChanged(): the blocks' graphics mode, all the chunks built again
constexpr uint64_t kClientGetOptions = 0x100078A60;  // MinecraftClient::getOptions()
constexpr int kLevelRendererClient = 0x18E8;         // MinecraftClient* LevelRenderer::mClient
constexpr int kOptionsTransparentLeaves = 0xCC;      // bool (Options::getTransparentLeaves; allChanged passes it to the leaves)

// the values used on the game's threads (read again when one changes: emu_opt_generation)
struct GameSettings {
    int gen = -1;
    bool dynamic_fov = true, entity_shadows = true;
    int trees = 0, particles = 0;
    bool redstone = true, explosion = true, flame = true, smoke = true, void_ = true, water = true, rain_splash = true, portal = true,
         potion = true, dripping = true;
} g_gs;
extern "C" int emu_opt_generation(void);
void refresh_game_settings() {
    int gen = emu_opt_generation();
    if (gen == g_gs.gen) return;
    g_gs.gen = gen;
    g_gs.dynamic_fov = emu_opt_get("ofDynamicFov") != 0;
    g_gs.entity_shadows = emu_opt_get("ofEntityShadows") != 0;
    g_gs.trees = emu_opt_get("ofTrees");
    g_gs.particles = emu_opt_get("ofParticles");
    g_gs.redstone = emu_opt_get("ofAnimatedRedstone") != 0;
    g_gs.explosion = emu_opt_get("ofAnimatedExplosion") != 0;
    g_gs.flame = emu_opt_get("ofAnimatedFlame") != 0;
    g_gs.smoke = emu_opt_get("ofAnimatedSmoke") != 0;
    g_gs.void_ = emu_opt_get("ofVoidParticles") != 0;
    g_gs.water = emu_opt_get("ofWaterParticles") != 0;
    g_gs.rain_splash = emu_opt_get("ofRainSplash") != 0;
    g_gs.portal = emu_opt_get("ofPortalParticles") != 0;
    g_gs.potion = emu_opt_get("ofPotionParticles") != 0;
    g_gs.dripping = emu_opt_get("ofDrippingWaterLava") != 0;
}

// Dynamic FOV OFF: no change of the field of view (sprinting, flying, the bow)
using FovFn = float (*)(void*);
uint64_t o_fov;
float h_fov(void* player) {
    refresh_game_settings();
    return g_gs.dynamic_fov ? reinterpret_cast<FovFn>(o_fov)(player) : 1.0f;
}

// OptiFine's zoom (PC: C held): the field of view a quarter of it, as OptiFine (the world's; not the hand's, which the
// game asks for without the FOV setting)
constexpr uint64_t kGetFov = 0x100406E50;  // LevelRenderer::getFov(float, bool applyFovSetting)
using GetFovFn = float (*)(void*, float, bool);
uint64_t o_get_fov;
float h_get_fov(void* lr, float a, bool setting) {
    float f = reinterpret_cast<GetFovFn>(o_get_fov)(lr, a, setting);
    return setting && emu_zoom_active() ? f / 4.0f : f;
}

// Entity Shadows OFF: the round shadows under the entities are not drawn
using ShadowsFn = void (*)(void*, void*, void*, float);
uint64_t o_shadows;
void h_shadows(void* lr, void* entities, void* block_entities, float a) {
    refresh_game_settings();
    if (g_gs.entity_shadows) reinterpret_cast<ShadowsFn>(o_shadows)(lr, entities, block_entities, a);
}

// the particles (ParticleType, MCPE 0.16: ParticleEngine::_create's cases + 1)
bool particle_allowed(int type) {
    switch (type) {
    case 10: return g_gs.redstone;                                   // reddust
    case 5: case 14: case 15: return g_gs.explosion;                 // explode, largeexplode, hugeexplosion
    case 7: case 16: return g_gs.flame;                              // flame, mobflame
    case 4: case 9: return g_gs.smoke;                               // smoke, largesmoke
    case 19: return g_gs.void_;                                      // townaura (suspended)
    case 1: case 21: case 22: return g_gs.water;                     // bubble, watersplash, waterwake
    case 31: return g_gs.rain_splash;                                // rainsplash
    case 20: return g_gs.portal;                                     // portal
    case 26: case 27: case 28: case 37: return g_gs.potion;          // mobspell(ambient, instantaneous), witchspell
    case 23: case 24: return g_gs.dripping;                          // dripwater, driplava
    default: return true;
    }
}
using AddParticleFn = void* (*)(void*, int, const void*, const void*, int);
uint64_t o_add_particle;
void* h_add_particle(void* level, int type, const void* pos, const void* dir, int data) {
    refresh_game_settings();
    if (!particle_allowed(type)) return nullptr;
    // Particles: Decreased (every other one), Minimal (only the blocks' pieces: breaking, walking)
    if (g_gs.particles && type != 18) {
        static unsigned n = 0;
        if (g_gs.particles == 2 || (n++ & 1)) return nullptr;
    }
    return reinterpret_cast<AddParticleFn>(o_add_particle)(level, type, pos, dir, data);
}

// Trees (the game's transparent leaves: Fast = opaque, Fancy / Smart = transparent; Default = as the game has it) and the
// changes that need the chunks built again (Smooth Lighting): applied on the next LevelRenderer::tick (the game's thread)
volatile bool g_rebuild = true;  // (at the start: the trees' setting)
int g_leaves_orig = -1;          // the game's value (before the trees' setting changed it)
using TickFn = void (*)(void*);
uint64_t o_lr_tick;
void h_lr_tick(void* lr) {
    reinterpret_cast<TickFn>(o_lr_tick)(lr);
    if (!g_rebuild) return;
    g_rebuild = false;
    refresh_game_settings();
    void* client = *reinterpret_cast<void**>((char*)lr + kLevelRendererClient);
    uint8_t* options = client ? fn<uint8_t* (*)(void*)>(kClientGetOptions)(client) : nullptr;
    bool changed_leaves = false;
    if (options) {
        uint8_t* leaves = options + kOptionsTransparentLeaves;
        if (g_gs.trees != 0 && g_leaves_orig < 0) g_leaves_orig = *leaves;
        int want = g_gs.trees == 0 ? g_leaves_orig : g_gs.trees == 1 ? 0 : 1;
        if (want >= 0 && *leaves != want) *leaves = (uint8_t)want, changed_leaves = true;
        if (g_gs.trees == 0) g_leaves_orig = -1;
    }
    static bool first = true;
    if (!first || changed_leaves) fn<void (*)(void*)>(kAllChanged)(lr);  // (at the start: only when the leaves changed)
    first = false;
}

// ============================================================================ the screens
enum Page { kNoPage, kDetails, kAnimations, kQuality, kPerformance, kOther, kShaderOptions, kResetConfirm };
struct Slot {
    int kind = 0;  // 0 empty, 1 option, 2 action, 3 the pack's entry
    std::string key;
    int index = 0;
    std::string label;  // (3: from the emulator)
    int sh_kind = 0;
};
constexpr int kSlots = 96;
Page g_page = kNoPage;
std::vector<Slot> g_slots;
std::vector<std::string> g_sh_stack;  // the pack's screens open ("" its main screen)
std::string g_sh_title;

const char* const kDetailsKeys[] = {"ofClouds", "ofCloudHeight", "ofTrees", "ofRain", "ofSky", "ofStars", "ofSunMoon", "ofShowCapes",
                                    "ofFogFancy", "ofFogStart", "ofTranslucentBlocks", "ofHeldItemTooltips", "ofDroppedItems",
                                    "ofEntityShadows", "ofVignette", "ofAlternateBlocks", "ofSwampColors", "ofBiomeBlend"};
const char* const kAnimationKeys[] = {"ofAnimatedWater", "ofAnimatedLava", "ofAnimatedFire", "ofAnimatedPortal", "ofAnimatedRedstone",
                                      "ofAnimatedExplosion", "ofAnimatedFlame", "ofAnimatedSmoke", "ofVoidParticles", "ofWaterParticles",
                                      "ofRainSplash", "ofPortalParticles", "ofPotionParticles", "ofDrippingWaterLava", "ofAnimatedTerrain",
                                      "ofAnimatedTextures", "ofFireworkParticles", "ofParticles"};
const char* const kQualityKeys[] = {"ofMipmapLevels", "ofMipmapType", "ofAfLevel", "ofAaQuality", "ofEmissiveTextures", "ofRandomEntities",
                                    "ofBetterGrass", "ofBetterSnow", "ofCustomFonts", "ofCustomColors", "ofConnectedTextures",
                                    "ofNaturalTextures", "ofCustomSky", "ofCustomItems", "ofCustomEntityModels", "ofCustomGuis"};
const char* const kPerformanceKeys[] = {"ofSmoothFps", "ofSmoothWorld", "ofFastRender", "ofFastMath", "ofChunkUpdates",
                                        "ofChunkUpdatesDynamic", "ofRenderRegions", "ofLazyChunkLoading", "ofSmartAnimations"};
const char* const kOtherKeys[] = {"ofLagometer", "ofProfiler", "ofShowFps", "ofAdvancedTooltips", "ofWeather", "ofTime",
                                  "ofFullscreen", "ofFullscreenMode", "ofAutoSaveTicks", "ofScreenshotSize", "ofShowGlErrors"};

Slot opt_slot(const char* k) {
    Slot s;
    s.kind = 1;
    s.key = k;
    return s;
}
Slot action_slot(const char* id) {
    Slot s;
    s.kind = 2;
    s.key = id;
    return s;
}

void load_shader_screen() {
    g_slots.clear();
    int n = emu_sho_open(g_sh_stack.empty() ? "" : g_sh_stack.back().c_str());
    char buf[512];
    emu_sho_title(buf, sizeof buf);
    g_sh_title = buf;
    for (int i = 0; i < n && i < kSlots; i++) {
        Slot s;
        s.kind = 3;
        s.index = i;
        s.sh_kind = emu_sho_entry(i, buf, sizeof buf);
        s.label = buf;
        if (s.sh_kind <= 0) s.kind = 0;
        g_slots.push_back(s);
    }
}
void refresh_shader_labels() {
    char buf[512];
    for (auto& s : g_slots)
        if (s.kind == 3) emu_sho_entry(s.index, buf, sizeof buf), s.label = buf;
}

void open_page(Page p) {
    update_language();
    g_page = p;
    g_slots.clear();
    auto add = [](const char* const* keys, size_t n) {
        for (size_t i = 0; i < n; i++) g_slots.push_back(opt_slot(keys[i]));
    };
    switch (p) {
    case kDetails: add(kDetailsKeys, sizeof kDetailsKeys / sizeof *kDetailsKeys); break;
    case kAnimations:
        add(kAnimationKeys, sizeof kAnimationKeys / sizeof *kAnimationKeys);
        g_slots.push_back(action_slot("allon"));
        g_slots.push_back(action_slot("alloff"));
        break;
    case kQuality: add(kQualityKeys, sizeof kQualityKeys / sizeof *kQualityKeys); break;
    case kPerformance: add(kPerformanceKeys, sizeof kPerformanceKeys / sizeof *kPerformanceKeys); break;
    case kOther:
        add(kOtherKeys, sizeof kOtherKeys / sizeof *kOtherKeys);
        g_slots.push_back(Slot{});
        g_slots.push_back(action_slot("reset"));
        break;
    case kShaderOptions: load_shader_screen(); break;
    case kResetConfirm:
        g_slots.push_back(action_slot("reset_yes"));
        g_slots.push_back(action_slot("reset_no"));
        break;
    default: break;
    }
}

std::string page_title() {
    switch (g_page) {
    case kDetails: return g_ja ? "細部の設定" : "Details Settings";
    case kAnimations: return g_ja ? "アニメーションの設定" : "Animation Settings";
    case kQuality: return g_ja ? "品質の設定" : "Quality Settings";
    case kPerformance: return g_ja ? "パフォーマンスの設定" : "Performance Settings";
    case kOther: return g_ja ? "その他の設定" : "Other Settings";
    case kShaderOptions: return g_sh_title;
    case kResetConfirm: return g_ja ? "すべてのビデオ設定を初期値に戻しますか？" : "Reset all video settings to their default values?";
    default: return "";
    }
}

std::string action_text(const std::string& id) {
    if (id == "allon") return g_ja ? "すべてオン" : "All ON";
    if (id == "alloff") return g_ja ? "すべてオフ" : "All OFF";
    if (id == "reset") return g_ja ? "ビデオ設定を初期化する..." : "Reset Video Settings...";
    if (id == "reset_yes") return g_ja ? "はい" : "Yes";
    if (id == "reset_no") return g_ja ? "いいえ" : "No";
    if (id == "shader") return g_ja ? "シェーダーのオプション設定..." : "Shader Options...";
    if (id == "details") return g_ja ? "細部の設定..." : "Details...";
    if (id == "animations") return g_ja ? "アニメーションの設定..." : "Animations...";
    if (id == "quality") return g_ja ? "品質の設定..." : "Quality...";
    if (id == "performance") return g_ja ? "パフォーマンスの設定..." : "Performance...";
    if (id == "other") return g_ja ? "その他の設定..." : "Other...";
    return id;
}

std::string slot_text(int i) {
    if (i >= (int)g_slots.size()) return "";
    const Slot& s = g_slots[i];
    if (s.kind == 1) {
        const Opt* o = opt(s.key);
        return o ? std::string(T(o->name)) + ": " + value_text(*o) : s.key;
    }
    if (s.kind == 2) return action_text(s.key);
    if (s.kind == 3) return s.label;
    return "";
}
bool slot_visible(int i) { return i < (int)g_slots.size() && g_slots[i].kind != 0; }
bool slot_enabled(int i) {
    if (i >= (int)g_slots.size()) return false;
    const Slot& s = g_slots[i];
    if (s.kind == 1) {
        const Opt* o = opt(s.key);
        return o && o->works;
    }
    return true;
}

void set_option(const Opt& o, int v) {
    emu_opt_set(o.key, v);
    if (!strcmp(o.key, "ofSmoothLighting") || !strcmp(o.key, "ofAoLevel")) update_ao(), g_rebuild = true;
    if (!strcmp(o.key, "ofTrees")) g_rebuild = true;
}
void cycle_option(const Opt& o) { set_option(o, (value_of(o) + 1) % (int)o.vals.size()); }

void close_page() {
    if (g_page == kShaderOptions) {
        if (g_sh_stack.size() > 1) {  // back to the screen it was opened from
            g_sh_stack.pop_back();
            load_shader_screen();
            return;
        }
        emu_sho_close();
        g_sh_stack.clear();
    }
    if (g_page == kResetConfirm) {
        open_page(kOther);
        return;
    }
    g_page = kNoPage;
    g_slots.clear();
}

void do_action(const std::string& id) {
    if (id == "shader") {
        if (!emu_sho_begin()) return;
        g_sh_stack = {""};
        open_page(kShaderOptions);
    } else if (id == "details") open_page(kDetails);
    else if (id == "animations") open_page(kAnimations);
    else if (id == "quality") open_page(kQuality);
    else if (id == "performance") open_page(kPerformance);
    else if (id == "other") open_page(kOther);
    else if (id == "allon" || id == "alloff") {
        for (const char* k : kAnimationKeys) {
            const Opt* o = opt(k);
            if (o && is_bool(*o)) set_option(*o, id == "allon" ? 1 : 0);
        }
    } else if (id == "reset") open_page(kResetConfirm);
    else if (id == "reset_yes") {
        emu_opt_reset();
        update_ao();
        g_rebuild = true;
        open_page(kOther);
    } else if (id == "reset_no") open_page(kOther);
}

void click_slot(int i) {
    if (i >= (int)g_slots.size()) return;
    Slot s = g_slots[i];
    if (s.kind == 1) {
        const Opt* o = opt(s.key);
        if (o && o->works) cycle_option(*o);
    } else if (s.kind == 2) {
        do_action(s.key);
    } else if (s.kind == 3) {
        char buf[512] = {};
        int k = emu_sho_click(s.index, buf, sizeof buf);
        if (k == 2) {
            g_sh_stack.push_back(buf);
            load_shader_screen();
        } else {
            refresh_shader_labels();
        }
    }
}

// ============================================================================ the layouts
std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

int g_count = 0;  // the packs in the layout (radio buttons 1..g_count; 0 = OFF)

// the video section's entries: a title, a pack's radio button, an option (a toggle for OFF / ON, else a button showing
// its value: a click, the next one), a "..." button, or one of the game's (moved)
struct Entry {
    int kind;  // 0 title, 1 option, 2 action, 3 the game's control (its JSON)
    const char* id;
};
const Entry kVideoEntries[] = {
    {1, "ofAaLevel"}, {1, "ofNormalMap"}, {1, "ofSpecularMap"}, {1, "ofRenderQuality"}, {1, "ofShadowQuality"}, {1, "ofHandDepth"},
    {1, "ofOldHandLight"}, {1, "ofOldLighting"}, {2, "shader"},
    {0, "video"},
    {1, "ofSmoothLighting"}, {1, "ofAoLevel"}, {3, "gamma"}, {1, "ofDynamicLights"}, {2, "details"}, {2, "animations"},
    {1, "ofMaxFps"}, {3, "view_bobbing"}, {1, "ofUseVbo"}, {1, "ofAttackIndicator"}, {1, "ofDynamicFov"},
    {2, "quality"}, {2, "performance"}, {2, "other"},
};

std::string title_json(const char* id) {
    std::string b = std::string("#emu_of_g_") + id;
    return ",\n      { \"emu_of_title_" + std::string(id) +
           "\": { \"type\": \"panel\", \"size\": [ \"100%\", \"100%c + 9px\" ], \"controls\": [ { \"text\": { \"type\": \"label\", \"text\": \"" + b +
           "\", \"bindings\": [ { \"binding_name\": \"" + b +
           "\" } ], \"anchor_from\": \"top_left\", \"anchor_to\": \"top_left\", \"max_size\": [ \"100%\", \"default\" ], \"offset\": [ 0, 4 ], "
           "\"locked_alpha\": 0.5 } } ] } }";
}

std::string radio(int i) {
    char b[64];
    snprintf(b, sizeof b, "emu_shader_%d", i);
    std::string id = b;
    // independent toggles (not a toggle group): the binding shows the choice, a click on the chosen one leaves it chosen
    return ",\n      { \"" + id + "@settings_common.radio_with_label\": { \"$toggle_state_binding_name\": \"#" + id +
           "\", \"$toggle_name\": \"" + id + "\", \"$radio_toggle_group\": false, \"$radio_label_text\": \"#" + id +
           "_label\", \"$radio_label_bindings\": [ { \"binding_name\": \"#" + id + "_label\" } ] } }";
}

std::string option_json(const Opt& o) {
    std::string k = o.key;
    if (is_bool(o))
        return ",\n      { \"emu_of_" + k + "@settings_common.option_toggle\": { \"$option_label\": \"#emu_of_n_" + k +
               "\", \"$label_bindings\": [ { \"binding_name\": \"#emu_of_n_" + k + "\" } ], \"$option_binding_name\": \"#emu_of_v_" + k +
               "\", \"$option_enabled_binding_name\": \"#emu_of_e_" + k + "\", \"$toggle_name\": \"emu_of_t_" + k +
               "\", \"$binding_condition\": \"always\" } }";
    return ",\n      { \"emu_of_" + k + "@settings_common.option_generic\": { \"$option_label\": \"#emu_of_n_" + k +
           "\", \"$label_bindings\": [ { \"binding_name\": \"#emu_of_n_" + k +
           "\" } ], \"$control_name\": \"general_section.emu_value_button\", \"$pressed_button_name\": \"button.emu_of_c_" + k +
           "\", \"$value_binding\": \"#emu_of_s_" + k + "\", \"$option_enabled_binding_name\": \"#emu_of_e_" + k + "\" } }";
}

std::string action_json(const char* id) {
    std::string k = id;
    return ",\n      { \"emu_of_a_" + k +
           "@settings_common.option_generic\": { \"$show_option_label\": false, \"$control_name\": \"general_section.emu_value_button\", "
           "\"$pressed_button_name\": \"button.emu_of_open_" + k + "\", \"$value_binding\": \"#emu_of_a_" + k +
           "\", \"$option_enabled_binding_name\": \"#emu_of_ae_" + k + "\" } }";
}

// the general_section namespace's own controls: the value / "..." button (the game's newer button look)
const char* const kGeneralDefs = R"JSON(
  "emu_value_state": {
    "type": "image", "layer": 2, "nineslice_size": 2, "uv": [ 0, 0 ], "uv_size": [ 6, 6 ], "texture": "$emu_tex",
    "$emu_alpha|default": 1.0, "alpha": "$emu_alpha",
    "controls": [ { "label": { "type": "label", "layer": 1, "color": "$emu_color", "alpha": "$emu_alpha", "shadow": false,
      "text": "$value_binding", "bindings": [ { "binding_name": "$value_binding" } ],
      "anchor_from": "center", "anchor_to": "center", "max_size": [ "100% - 4px", "100% - 4px" ] } } ]
  },
  "emu_value_button@common.button": {
    "size": [ "100%", 30 ], "anchor_from": "top_left", "anchor_to": "top_left", "locked_control": "locked",
    "controls": [
      { "default@general_section.emu_value_state": { "$emu_tex": "textures/gui/newgui/ButtonWithBorder", "$emu_color": [ 0.3, 0.3, 0.3 ] } },
      { "hover@general_section.emu_value_state": { "$emu_tex": "textures/gui/newgui/ButtonWithBorderHover", "$emu_color": [ 1, 1, 1 ] } },
      { "pressed@general_section.emu_value_state": { "$emu_tex": "textures/gui/newgui/ButtonWithBorderPressed", "$emu_color": [ 1, 1, 1 ] } },
      { "locked@general_section.emu_value_state": { "$emu_tex": "textures/gui/newgui/ButtonWithBorder", "$emu_color": [ 0.3, 0.3, 0.3 ], "$emu_alpha": 0.5 } }
    ]
  },
)JSON";

// the element of a "controls" array ({ "name@...": { ... } }) holding the text at k: its start and end (after '}')
// the '{' that encloses position k (npos: none)
size_t enclosing(const std::string& doc, size_t k) {
    int depth = 0;
    while (k > 0) {
        k--;
        if (doc[k] == '}') depth++;
        else if (doc[k] == '{' && depth-- == 0) return k;
    }
    return std::string::npos;
}
bool element_at(const std::string& doc, size_t k, size_t& b, size_t& e) {
    size_t i = enclosing(doc, k);                         // the properties
    size_t j = i == std::string::npos ? i : enclosing(doc, i);  // the element
    if (j == std::string::npos) return false;
    int depth = 0;
    depth = 0;
    for (size_t p = j; p < doc.size(); p++) {
        if (doc[p] == '{') depth++;
        else if (doc[p] == '}' && --depth == 0) {
            b = j, e = p + 1;
            return true;
        }
    }
    return false;
}

// cuts the element holding the marker out of the document (with its comma) and returns it
std::string cut_element(std::string& doc, const std::string& marker) {
    size_t k = doc.find(marker);
    size_t b, e;
    if (k == std::string::npos || !element_at(doc, k, b, e)) return "";
    std::string el = doc.substr(b, e - b);
    size_t c = doc.find_first_not_of(" \t\r\n", e);
    if (c != std::string::npos && doc[c] == ',') doc.erase(b, c + 1 - b);
    else {
        size_t pc = doc.find_last_not_of(" \t\r\n", b - 1);
        if (pc != std::string::npos && doc[pc] == ',') doc.erase(pc, e - pc);
        else doc.erase(b, e - b);
    }
    return el;
}

std::string patch_general(const std::string& in) {
    std::string doc = in;
    // the game's Brightness and View Bobbing, moved into the video settings below
    std::string gamma = cut_element(doc, "\"$slider_name\": \"gamma\"");
    std::string bobbing = cut_element(doc, "\"$toggle_name\": \"view_bobbing\"");
    const std::string key = "\"$control_name\": \"general_section.advanced_video_options_toggle\"";
    size_t k = doc.find(key);
    if (k == std::string::npos) return "";
    size_t e1 = doc.find('}', k);                                      // end of the toggle's properties
    size_t e2 = e1 == std::string::npos ? e1 : doc.find('}', e1 + 1);  // end of its entry
    if (e2 == std::string::npos) return "";
    g_count = emu_shaders_count();
    std::string add = title_json("shaders");
    for (int i = 0; i <= g_count; i++) add += radio(i);
    add += title_json("shader_settings");
    for (auto& en : kVideoEntries) {
        if (en.kind == 0) add += title_json(en.id);
        else if (en.kind == 1) {
            if (const Opt* o = opt(en.id)) add += option_json(*o);
        } else if (en.kind == 2) add += action_json(en.id);
        else {
            const std::string& el = !strcmp(en.id, "gamma") ? gamma : bobbing;
            if (!el.empty()) add += ",\n      " + el;
        }
    }
    doc.insert(e2 + 1, add);
    // the controls' definitions (at the start of the namespace)
    size_t ns = doc.find("\"namespace\"");
    size_t comma = ns == std::string::npos ? ns : doc.find(',', ns);
    if (comma == std::string::npos) return "";
    doc.insert(comma + 1, kGeneralDefs);
    return doc;
}

// the "..." screens: added to the settings screens' frame (settings_common.settings_content), over the dialog (hidden
// while one is shown); only in the screens with the general sections (where the controller has their bindings)
std::string grid_json() {
    std::string rows;
    for (int r = 0; r < kSlots / 2; r++) {
        char b[2048];
        snprintf(b, sizeof b,
                 "%s{ \"row_%d\": { \"type\": \"panel\", \"size\": [ 310, 21 ], \"bindings\": [ { \"binding_name\": \"#emu_of_row_%d\", \"binding_name_override\": \"#visible\" } ], "
                 "\"controls\": [ "
                 "{ \"a@settings_common.emu_of_button\": { \"offset\": [ 0, 0 ], \"$pressed_button_name\": \"button.emu_of_slot_%d\", \"$label_binding\": \"#emu_of_txt_%d\", "
                 "\"bindings\": [ { \"binding_name\": \"#emu_of_vis_%d\", \"binding_name_override\": \"#visible\" }, { \"binding_name\": \"#emu_of_en_%d\", \"binding_name_override\": \"#enabled\" } ] } }, "
                 "{ \"b@settings_common.emu_of_button\": { \"offset\": [ 160, 0 ], \"$pressed_button_name\": \"button.emu_of_slot_%d\", \"$label_binding\": \"#emu_of_txt_%d\", "
                 "\"bindings\": [ { \"binding_name\": \"#emu_of_vis_%d\", \"binding_name_override\": \"#visible\" }, { \"binding_name\": \"#emu_of_en_%d\", \"binding_name_override\": \"#enabled\" } ] } } "
                 "] } }",
                 r ? ",\n" : "", r, r, 2 * r, 2 * r, 2 * r, 2 * r, 2 * r + 1, 2 * r + 1, 2 * r + 1, 2 * r + 1);
        rows += b;
    }
    return rows;
}

std::string common_defs() {
    std::string s = R"JSON(
  "emu_of_button_state": {
    "type": "image", "texture": "textures/gui/gui", "layer": 2, "nineslice_size": 3.0, "uv_size": [ 200, 20 ], "uv": "$emu_uv",
    "size": [ "100%", "100%" ],
    "controls": [ { "label": { "type": "label", "layer": 1, "color": "$emu_color", "shadow": true, "text": "$label_binding",
      "bindings": [ { "binding_name": "$label_binding" } ], "anchor_from": "center", "anchor_to": "center", "offset": [ 0, 0.5 ],
      "max_size": [ "100% - 4px", "100%" ] } } ]
  },
  "emu_of_button@common.button": {
    "size": [ 150, 20 ], "anchor_from": "top_left", "anchor_to": "top_left", "locked_control": "locked",
    "controls": [
      { "default@settings_common.emu_of_button_state": { "$emu_uv": [ 0, 66 ], "$emu_color": [ 0.878, 0.878, 0.878 ] } },
      { "hover@settings_common.emu_of_button_state": { "$emu_uv": [ 0, 86 ], "$emu_color": [ 1.0, 1.0, 0.627 ] } },
      { "pressed@settings_common.emu_of_button_state": { "$emu_uv": [ 0, 86 ], "$emu_color": [ 1.0, 1.0, 0.627 ] } },
      { "locked@settings_common.emu_of_button_state": { "$emu_uv": [ 0, 46 ], "$emu_color": [ 0.627, 0.627, 0.627 ] } }
    ]
  },
  "emu_of_grid": {
    "type": "panel", "size": [ "100%", "100%c" ],
    "controls": [ { "rows": { "type": "stack_panel", "orientation": "vertical", "size": [ 310, "100%c" ],
      "anchor_from": "top_middle", "anchor_to": "top_middle", "controls": [
)JSON";
    s += grid_json();
    s += R"JSON(
    ] } } ]
  },
  "emu_of_page": {
    "type": "panel", "size": [ "100%", "100%" ], "layer": 30, "visible": false,
    "bindings": [ { "binding_name": "#emu_of_open", "binding_name_override": "#visible" } ],
    "controls": [
      { "background@common.dirt_background": { "size": [ "100%", "100%" ] } },
      { "title": { "type": "label", "layer": 5, "anchor_from": "top_middle", "anchor_to": "top_middle", "offset": [ 0, 8 ],
        "color": [ 1, 1, 1 ], "shadow": true, "text": "#emu_of_title", "bindings": [ { "binding_name": "#emu_of_title" } ] } },
      { "grid_area": { "type": "panel", "layer": 5, "anchor_from": "top_middle", "anchor_to": "top_middle", "offset": [ 0, 22 ],
        "size": [ 330, "100% - 52px" ], "controls": [ { "@common.scrolling_panel": { "$scrolling_content": "settings_common.emu_of_grid",
        "$show_background": false, "$scroll_size": [ "5px", "100% - 4px" ], "$scroll_bar_left_padding_size": [ 0, 0 ] } } ] } },
      { "left@settings_common.emu_of_button": { "layer": 5, "anchor_from": "bottom_middle", "anchor_to": "bottom_middle",
        "offset": [ -80, -5 ], "$pressed_button_name": "button.emu_of_left", "$label_binding": "#emu_of_left_text",
        "bindings": [ { "binding_name": "#emu_of_two", "binding_name_override": "#visible" } ] } },
      { "done_right@settings_common.emu_of_button": { "layer": 5, "anchor_from": "bottom_middle", "anchor_to": "bottom_middle",
        "offset": [ 80, -5 ], "$pressed_button_name": "button.emu_of_done", "$label_binding": "#emu_of_done_text",
        "bindings": [ { "binding_name": "#emu_of_two", "binding_name_override": "#visible" } ] } },
      { "done@settings_common.emu_of_button": { "layer": 5, "size": [ 200, 20 ], "anchor_from": "bottom_middle", "anchor_to": "bottom_middle",
        "offset": [ 0, -5 ], "$pressed_button_name": "button.emu_of_done", "$label_binding": "#emu_of_done_text",
        "bindings": [ { "binding_name": "#emu_of_one", "binding_name_override": "#visible" } ] } }
    ]
  },
)JSON";
    return s;
}

std::string patch_common(const std::string& in) {
    std::string doc = in;
    size_t sc = doc.find("\"settings_content\": {");
    if (sc == std::string::npos) return "";
    // hidden while a "..." screen is shown (in the screens with the general sections)
    const char* const hide =
        "\"$emu_of_hide|default\": [ ], \"variables\": [ { \"requires\": \"$include_controls_and_settings_sections\", \"$emu_of_hide\": [ { "
        "\"binding_name\": \"#emu_of_closed\", \"binding_name_override\": \"#visible\" } ] } ], \"bindings\": \"$emu_of_hide\", ";
    size_t cp = doc.find("\"@common.common_panel\": {", sc);
    size_t ct = doc.find("\"container\": {", sc);
    size_t pf = doc.find("\"popup_dialog_factory\"", sc);
    if (cp == std::string::npos || ct == std::string::npos || pf == std::string::npos) return "";
    // (from the end: the positions before stay valid)
    size_t pe = doc.rfind('{', pf);  // the factory's element
    if (pe == std::string::npos) return "";
    doc.insert(pe, "{ \"emu_of_page@settings_common.emu_of_page\": { \"ignored\": \"(not $include_controls_and_settings_sections)\" } },\n      ");
    doc.insert(ct + strlen("\"container\": {"), hide);
    doc.insert(cp + strlen("\"@common.common_panel\": {"), hide);
    // (the realms settings screen does not set it)
    doc.insert(sc + strlen("\"settings_content\": {"), " \"$include_controls_and_settings_sections|default\": false, ");
    size_t ns = doc.find("\"namespace\"");
    size_t comma = ns == std::string::npos ? ns : doc.find(',', ns);
    if (comma == std::string::npos) return "";
    doc.insert(comma + 1, common_defs());
    return doc;
}

using ParseFn = bool (*)(void*, const std::string*, void*, bool);
uint64_t o_parse;
bool h_parse(void* reader, const std::string* doc, void* root, bool comments) {
    auto orig = reinterpret_cast<ParseFn>(o_parse);
    if (doc && doc->find("\"namespace\": \"general_section\"") != std::string::npos &&
        doc->find("advanced_video_options_toggle") != std::string::npos) {
        std::string patched = patch_general(*doc);
        if (!patched.empty()) {
            bool ok = orig(reader, &patched, root, comments);
            logf("shaders: the video settings added to the video section (%s%d packs)", ok ? "" : "PARSE FAILED; ", g_count);
            if (ok) return true;
        }
        emu_log("shaders: the video settings' layout is not the expected one: no Shaders choice");
    } else if (doc && doc->find("\"namespace\": \"settings_common\"") != std::string::npos &&
               doc->find("\"settings_content\"") != std::string::npos) {
        std::string patched = patch_common(*doc);
        if (!patched.empty()) {
            bool ok = orig(reader, &patched, root, comments);
            logf("shaders: the video settings' screens added to the settings screens%s", ok ? "" : " (PARSE FAILED)");
            if (ok) return true;
        }
        emu_log("shaders: the settings screens' layout is not the expected one: no video settings' screens");
    }
    return orig(reader, doc, root, comments);
}

// ============================================================================ the controller
uint32_t string_hash(const char* s) {  // StringHash (FNV-1a, 32 bits)
    uint32_t h = 0x811C9DC5u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

uint32_t name_id(void* controller, const std::string& name) {
    return fn<uint32_t (*)(void*, const std::string*)>(kGetNameId)(controller, &name);
}

void bind_bool(void* controller, const std::string& name, std::function<bool()> get) {
    uint32_t h = string_hash(name.c_str());
    std::function<bool()> always = [] { return true; };
    fn<void (*)(void*, const uint32_t*, const std::function<bool()>*, const std::function<bool()>*)>(kBindBool)(controller, &h, &get, &always);
}

void bind_string(void* controller, const std::string& name, std::function<std::string()> get) {
    uint32_t h = string_hash(name.c_str());
    std::function<bool()> always = [] { return true; };
    fn<void (*)(void*, const uint32_t*, const std::function<std::string()>*, const std::function<bool()>*)>(kBindString)(controller, &h, &get,
                                                                                                                       &always);
}

void on_toggle(void* controller, const std::string& toggle, std::function<void()> f) {
    std::function<int(void*)> h = [f](void*) {
        f();
        return kRefresh;
    };
    fn<void (*)(void*, uint32_t, void*)>(kRegisterToggleChange)(controller, name_id(controller, toggle), &h);
}

void on_click(void* controller, const std::string& button, std::function<void()> f) {
    std::function<int(void*)> h = [f](void*) {
        f();
        return kRefresh;
    };
    fn<void (*)(void*, uint32_t, void*)>(kRegisterButtonClick)(controller, name_id(controller, button), &h);
}

std::string group_title(const std::string& id) {
    if (id == "shaders") return g_ja ? "シェーダー" : "Shaders";
    if (id == "shader_settings") return g_ja ? "シェーダーの詳細設定" : "Shader Settings";
    if (id == "video") return g_ja ? "ビデオ設定" : "Video Settings";
    return id;
}

using RegisterFn = void (*)(void*);
uint64_t o_register;
void h_register(void* c) {
    reinterpret_cast<RegisterFn>(o_register)(c);
    update_language();
    g_page = kNoPage;
    g_slots.clear();
    g_sh_stack.clear();
    for (const char* t : {"shaders", "shader_settings", "video"}) {
        std::string id = t;
        bind_string(c, "#emu_of_g_" + id, [id] { return group_title(id); });
    }
    // the packs
    for (int i = 0; i <= g_count; i++) {
        char id[64];
        snprintf(id, sizeof id, "emu_shader_%d", i);
        std::string n = id;
        int pack = i - 1;  // -1: OFF
        bind_bool(c, "#" + n, [pack] { return emu_shaders_selected() == pack; });
        std::string label;
        if (pack >= 0) {
            char name[512];
            emu_shaders_name(pack, name, sizeof name);
            label = name;
        }
        bind_string(c, "#" + n + "_label", [label, pack] { return pack < 0 ? std::string(g_ja ? "オフ" : "OFF") : label; });
        // (a click on the chosen one only unchecks it on the screen: Refresh shows it again)
        on_toggle(c, n, [pack] {
            if (emu_shaders_selected() != pack) emu_shaders_select(pack);
        });
    }
    // the options in the video section
    for (auto& en : kVideoEntries) {
        if (en.kind == 1) {
            const Opt* o = opt(en.id);
            if (!o) continue;
            std::string k = o->key;
            bind_string(c, "#emu_of_n_" + k, [o] { return std::string(T(o->name)); });
            bind_bool(c, "#emu_of_e_" + k, [o] { return o->works; });
            if (is_bool(*o)) {
                bind_bool(c, "#emu_of_v_" + k, [o] { return value_of(*o) != 0; });
                on_toggle(c, "emu_of_t_" + k, [o] { set_option(*o, value_of(*o) ? 0 : 1); });
            } else {
                bind_string(c, "#emu_of_s_" + k, [o] { return value_text(*o); });
                on_click(c, "button.emu_of_c_" + k, [o] {
                    if (o->works) cycle_option(*o);
                });
            }
        } else if (en.kind == 2) {
            std::string id = en.id;
            bind_string(c, "#emu_of_a_" + id, [id] { return action_text(id); });
            bind_bool(c, "#emu_of_ae_" + id, [id] { return id != "shader" || emu_shaders_selected() >= 0; });
            on_click(c, "button.emu_of_open_" + id, [id] { do_action(id); });
        }
    }
    // the "..." screens
    bind_bool(c, "#emu_of_open", [] { return g_page != kNoPage; });
    bind_bool(c, "#emu_of_closed", [] { return g_page == kNoPage; });
    bind_string(c, "#emu_of_title", [] { return page_title(); });
    bind_bool(c, "#emu_of_two", [] { return g_page == kShaderOptions; });
    bind_bool(c, "#emu_of_one", [] { return g_page != kShaderOptions; });
    bind_string(c, "#emu_of_left_text", [] { return std::string(g_ja ? "リセット" : "Reset"); });
    bind_string(c, "#emu_of_done_text", [] { return std::string(g_ja ? "完了" : "Done"); });
    on_click(c, "button.emu_of_done", [] { close_page(); });
    on_click(c, "button.emu_of_left", [] {
        if (g_page == kShaderOptions) emu_sho_reset(), refresh_shader_labels();
    });
    for (int i = 0; i < kSlots; i++) {
        char b[64];
        snprintf(b, sizeof b, "%d", i);
        std::string n = b;
        bind_string(c, "#emu_of_txt_" + n, [i] { return slot_text(i); });
        bind_bool(c, "#emu_of_vis_" + n, [i] { return slot_visible(i); });
        bind_bool(c, "#emu_of_en_" + n, [i] { return slot_enabled(i); });
        on_click(c, "button.emu_of_slot_" + n, [i] { click_slot(i); });
    }
    for (int r = 0; r < kSlots / 2; r++) {
        char b[64];
        snprintf(b, sizeof b, "#emu_of_row_%d", r);
        bind_bool(c, b, [r] { return 2 * r < (int)g_slots.size(); });  // (empty entries keep their place)
    }
}

__attribute__((constructor)) void init() {
    update_ao();
    if (emu_hook(kJsonReaderParse, (uint64_t)&h_parse, &o_parse) != 0 ||
        emu_hook(kGeneralSettingsRegister, (uint64_t)&h_register, &o_register) != 0)
        emu_log("shaders: the settings screen could not be hooked: no Shaders choice");
    if (emu_hook(kAoCalculate, (uint64_t)&h_ao_calc, &o_ao_calc) != 0) emu_log("shaders: no Smooth Lighting settings (not hooked)");
    if (emu_hook(kFovModifier, (uint64_t)&h_fov, &o_fov) != 0) emu_log("shaders: no Dynamic FOV setting (not hooked)");
    if (emu_hook(kGetFov, (uint64_t)&h_get_fov, &o_get_fov) != 0) emu_log("shaders: no zoom (not hooked)");
    if (emu_hook(kRenderShadows, (uint64_t)&h_shadows, &o_shadows) != 0) emu_log("shaders: no Entity Shadows setting (not hooked)");
    if (emu_hook(kLevelAddParticle, (uint64_t)&h_add_particle, &o_add_particle) != 0) emu_log("shaders: no particle settings (not hooked)");
    if (emu_hook(kLevelRendererTick, (uint64_t)&h_lr_tick, &o_lr_tick) != 0) emu_log("shaders: no Trees setting (not hooked)");
}

}  // namespace
