// Java Edition's debug screen (F3, as Java 1.8.9 shows it) and, in the touch controls, the F1 / F3 / F5 / C buttons
// to the right of the pause button.
//
// The debug screen is drawn in the HUD by the game's HudDebugOverlayRenderer (an empty renderer of the hud screen,
// drawn every frame; hidden with the HUD by F1), with the game's font: the left column (the game's version, the frame
// rate, the position, the facing, the biome, the light, the local difficulty, the block looked at) and the right one
// (the emulator, the memory, the CPU, the display and the OpenGL renderer: from the emulator, emu_dbg_info; the block
// looked at), each line on Java's grey background. F3 (PC) is seen by the emulator (emu_dbg_shown); the touch button
// toggles the same switch.
//
// The touch buttons are the game's own kind of touch buttons (TouchGlyphButtonBinding: the pause and chat buttons are
// of it), added to the gameplay's touch controls next to the pause button: the same size, the same gap as between the
// chat and pause buttons, the same transparency; their picture is gui.png's plain button (236, 64), with the key
// written on it with the game's font (the touch controls' text, MinecraftInputRenderContext::drawText). F1 and F5 send
// the buttons of the PC keys (button.hide_gui, button.third_person_view); F3 toggles the debug screen; C zooms while
// held (as the PC's C: emu_touch_zoom).
//
// MCPE 0.16.2 (iOS) - located by comparing with the Android build (which has symbols)
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <functional>
#include <string>
#include <vector>

extern "C" {
void emu_log(const char* message);
int emu_hook(uint64_t target, uint64_t replacement, uint64_t* original);
int emu_dbg_shown(void);
void emu_dbg_toggle(void);
int emu_dbg_fps(void);
int emu_dbg_info(char* out, uint64_t n);
void emu_touch_zoom(int on);
void emu_dbg_screen(int* w, int* h);
double emu_time(void);
int emu_mod_count(void);
}

namespace {

template <class F>
F fn(uint64_t a) {
    return reinterpret_cast<F>(a);
}
template <class T>
T& at(const void* p, int off) {
    return *reinterpret_cast<T*>((char*)p + off);
}

struct Rect {  // RectangleArea
    float x0, x1, y0, y1;
};
struct Color {
    float r, g, b, a;
};

// ============================================================================ the debug screen
constexpr uint64_t kHudDebugRender = 0x1000F06B4;   // HudDebugOverlayRenderer::render(MinecraftClient&, shared_ptr<UIControl>&, int, RectangleArea&)
constexpr uint64_t kClientGetFont = 0x1000855A8;    // MinecraftClient::getFont()
constexpr uint64_t kClientLocalPlayer = 0x10007AE74;  // MinecraftClient::getLocalPlayer()
constexpr uint64_t kMinecraftGetLevel = 0x100613478;  // Minecraft::getLevel() (MinecraftClient + 216: the Minecraft)
constexpr uint64_t kFontDraw = 0x1000F918C;          // Font::draw(std::string const&, float x, float y, Color const&, bool shadow, MaterialPtr*, int)
constexpr uint64_t kFontLineLength = 0x1000F8EA0;    // Font::getLineLength(std::string const&, float scale, bool)
constexpr uint64_t kFill = 0x1001100CC;
constexpr uint64_t kGuiScale = 0x1001095A4;         // GuiData::getGuiScale() (static)              // ScreenRenderer::fill(float, float, float, float, Color const&) const
constexpr uint64_t kEntityGetRegion = 0x100658034;   // Entity::getRegion()
constexpr uint64_t kRegionGetBlock = 0x10079971C;    // BlockSource::getBlock(BlockPos const&) -> Block&
constexpr uint64_t kRegionGetData = 0x10079A0FC;     // BlockSource::getData(BlockPos const&)
constexpr uint64_t kRegionGetBiome = 0x10079F2CC;    // BlockSource::getBiome(BlockPos const&) -> Biome&
constexpr uint64_t kSourceGetAvailable = 0x10084438C;  // ChunkSource::getAvailableChunk(ChunkPos const&)
constexpr uint64_t kSourceGetGenerated = 0x100843D60;  // ChunkSource::getGeneratedChunk(ChunkPos const&)
constexpr int kClientMinecraft = 216;
constexpr int kEntityPos = 96;        // Vec3 (the eyes of a player)
constexpr int kEntityPitch = 144;     // float Entity::mRot.x
constexpr int kEntityYaw = 148;       // float Entity::mRot.y
constexpr int kEntityAABB = 296;      // AABB (min, max): the feet at min.y
constexpr int kRegionGenerated = 16;  // bool: BlockSource reads the generated chunks (else the available ones)
constexpr int kRegionSource = 32;     // ChunkSource*
constexpr int kChunkSkyLight = 51848;    // LevelChunk: the sky light (16 x 16 x 128 nibbles)
constexpr int kChunkBlockLight = 68232;  // LevelChunk: the block light
constexpr int kLevelData = 160;          // Level: LevelData
constexpr int kLevelHitResult = 688;     // Level::getHitResult(): type (0 block), facing, BlockPos (+8)
constexpr int kLevelDataTime = 116;      // LevelData::getTime() (the time of day: 24000 a day, not wrapped)
constexpr int kLevelDataDifficulty = 268;  // LevelData::getGameDifficulty() (0 peaceful .. 3 hard)
constexpr int kBlockName = 0x28;         // std::string Block::mRawNameId ("stone")
constexpr int kBiomeName = 112;          // std::string Biome::mName ("Plains")

struct BlockPos {
    int x, y, z;
};

int floor_i(float v) { return (int)floorf(v); }

// the sky / block light of a block (as the chunk keeps them; -1: not loaded)
bool chunk_light(void* region, const BlockPos& p, int& sky, int& block) {
    if (p.y >= 128) {
        sky = 15, block = 0;
        return true;
    }
    if (p.y < 0) return false;
    int cp[2] = {p.x >> 4, p.z >> 4};
    void* source = at<void*>(region, kRegionSource);
    if (!source) return false;
    using GetChunk = void* (*)(void*, const int*);
    void* chunk = fn<GetChunk>(at<uint8_t>(region, kRegionGenerated) ? kSourceGetGenerated : kSourceGetAvailable)(source, cp);
    if (!chunk) return false;
    int i = p.y + (((p.x & 15) * 16 + (p.z & 15)) << 7);
    auto nibble = [&](int base) {
        uint8_t b = at<uint8_t>(chunk, base + (i >> 1));
        return (i & 1) ? b >> 4 : b & 15;
    };
    sky = nibble(kChunkSkyLight);
    block = nibble(kChunkBlockLight);
    return true;
}

// Java's DifficultyInstance (1.8.9), with the chunk's inhabited time 0 (MCPE does not count it)
float local_difficulty(int difficulty, long long day_time) {
    if (difficulty <= 0) return 0.0f;
    static const float kMoon[8] = {1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.25f, 0.5f, 0.75f};
    auto clamp01 = [](float v) { return v < 0 ? 0.0f : v > 1 ? 1.0f : v; };
    float f = 0.75f;
    float f1 = clamp01(((float)day_time - 72000.0f) / 1440000.0f) * 0.25f;
    f += f1;
    float moon = kMoon[(int)((day_time / 24000) % 8 + 8) % 8];
    float f2 = moon * 0.25f;
    f2 = f2 < 0 ? 0 : f2 > f1 ? f1 : f2;
    if (difficulty == 1) f2 *= 0.5f;
    f += f2;
    return (float)difficulty * f;
}

float wrap180(float a) {
    a = fmodf(a, 360.0f);
    if (a >= 180.0f) a -= 360.0f;
    if (a < -180.0f) a += 360.0f;
    return a;
}

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char b[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

// the chunk updates (Java's "N chunk updates": the render chunks built in the last second), counted in
// RenderChunk::endRebuild(Vec3 const&) (the game's thread that draws)
constexpr uint64_t kRenderChunkEndRebuild = 0x1003B1C98;
using EndRebuildFn = void* (*)(void*, const float*);
uint64_t o_end_rebuild;
int g_chunk_builds = 0, g_chunk_updates = 0;
double g_chunk_second = 0;
void* h_end_rebuild(void* chunk, const float* camera) {
    g_chunk_builds++;
    return fn<EndRebuildFn>(o_end_rebuild)(chunk, camera);
}
int chunk_updates() {
    double now = emu_time();
    if (now - g_chunk_second >= 1.0) {
        g_chunk_updates = g_chunk_builds;
        g_chunk_builds = 0;
        g_chunk_second = now;
    }
    return g_chunk_updates;
}

void collect(void* client, std::vector<std::string>& left, std::vector<std::string>& right) {
    // Java: "Minecraft 1.8.9 (1.8.9/vanilla)", the client's brand ("vanilla" unless modded): here the mods loaded
    int mods = emu_mod_count();
    left.push_back(mods > 0 ? fmt("Minecraft PE 0.16.2 (0.16.2/%d mod%s)", mods, mods == 1 ? "" : "s")
                            : std::string("Minecraft PE 0.16.2 (0.16.2/vanilla)"));
    left.push_back(fmt("%d fps (%d chunk updates)", emu_dbg_fps(), chunk_updates()));
    char info[2048] = {};
    emu_dbg_info(info, sizeof info);
    for (char* s = info;;) {
        char* e = strchr(s, '\n');
        if (e) *e = 0;
        right.push_back(s);
        if (!e) break;
        s = e + 1;
    }
    void* player = fn<void* (*)(void*)>(kClientLocalPlayer)(client);
    if (!player) return;
    void* minecraft = at<void*>(client, kClientMinecraft);
    void* level = minecraft ? fn<void* (*)(void*)>(kMinecraftGetLevel)(minecraft) : nullptr;
    void* region = fn<void* (*)(void*)>(kEntityGetRegion)(player);
    const float* pos = &at<float>(player, kEntityPos);
    float feet = at<float>(player, kEntityAABB + 4);
    float yaw = at<float>(player, kEntityYaw), pitch = at<float>(player, kEntityPitch);
    BlockPos bp{floor_i(pos[0]), floor_i(feet), floor_i(pos[2])};
    left.push_back("");
    left.push_back(fmt("XYZ: %.3f / %.5f / %.3f", pos[0], feet, pos[2]));
    left.push_back(fmt("Block: %d %d %d", bp.x, bp.y, bp.z));
    left.push_back(fmt("Chunk: %d %d %d in %d %d %d", bp.x & 15, bp.y & 15, bp.z & 15, bp.x >> 4, bp.y >> 4, bp.z >> 4));
    // Entity::getHorizontalFacing: south (+Z), west (-X), north (-Z), east (+X)
    static const char* const kFacing[4][2] = {{"south", "Towards positive Z"}, {"west", "Towards negative X"},
                                              {"north", "Towards negative Z"}, {"east", "Towards positive X"}};
    int f = floor_i(yaw * 4.0f / 360.0f + 0.5f) & 3;
    left.push_back(fmt("Facing: %s (%s) (%.1f / %.1f)", kFacing[f][0], kFacing[f][1], wrap180(yaw), wrap180(pitch)));
    int sky = 0, block = 0;
    if (region && chunk_light(region, bp, sky, block)) {
        if (void* biome = fn<void* (*)(void*, const BlockPos*)>(kRegionGetBiome)(region, &bp))
            left.push_back("Biome: " + at<std::string>(biome, kBiomeName));
        left.push_back(fmt("Light: %d (%d sky, %d block)", sky > block ? sky : block, sky, block));
        if (level) {
            void* data = (char*)level + kLevelData;
            long long day_time = at<int>(data, kLevelDataTime);
            int difficulty = at<int>(data, kLevelDataDifficulty);
            left.push_back(fmt("Local Difficulty: %.2f (Day %lld)", local_difficulty(difficulty, day_time), day_time / 24000));
        }
    }
    if (level && region) {
        const uint8_t* hit = (const uint8_t*)level + kLevelHitResult;
        if (at<int>(hit, 0) == 0) {
            BlockPos hp = at<BlockPos>(hit, 8);
            left.push_back(fmt("Looking at: %d %d %d", hp.x, hp.y, hp.z));
            void* b = &fn<char& (*)(void*, const BlockPos*)>(kRegionGetBlock)(region, &hp);
            int d = fn<uint8_t (*)(void*, const BlockPos*)>(kRegionGetData)(region, &hp);
            if (b) {
                right.push_back("");
                right.push_back("minecraft:" + at<std::string>(b, kBlockName));
                right.push_back(fmt("data: %d", d));
            }
        }
    }
}

using HudRenderFn = void (*)(void*, void*, void*, int, Rect*);
uint64_t o_hud_debug;
void h_hud_debug(void* self, void* client, void* control, int pass, Rect* area) {
    fn<HudRenderFn>(o_hud_debug)(self, client, control, pass, area);
    if (!emu_dbg_shown() || !client || !area) return;
    void* font = fn<void* (*)(void*)>(kClientGetFont)(client);
    if (!font) return;
    std::vector<std::string> left, right;
    collect(client, left, right);
    // as Java's GuiOverlayDebug: 9 pixels a line from y = 2, the text 0xE0E0E0 on a 0x90505050 rectangle
    const Color bg{80 / 255.0f, 80 / 255.0f, 80 / 255.0f, 144 / 255.0f}, text{224 / 255.0f, 224 / 255.0f, 224 / 255.0f, 1.0f};
    // the HUD's width in the GUI's units: the render width / GuiData::GuiScale
    int px_w = 0, px_h = 0;
    emu_dbg_screen(&px_w, &px_h);
    float scale = fn<float (*)()>(kGuiScale)();
    const float h = 9.0f, screen_w = scale > 0 ? (float)px_w / scale : area->x1 - area->x0;
    using LenFn = int (*)(void*, const std::string*, bool, float);
    using FillFn = void (*)(void*, const Color*, float, float, float, float);
    using DrawFn = void (*)(void*, const std::string*, const Color*, bool, void*, int, float, float);
    struct Item {
        const std::string* s;
        float x, y;
    };
    std::vector<Item> items;
    auto width = [&](const std::string& t) { return (float)fn<LenFn>(kFontLineLength)(font, &t, false, 1.0f); };
    auto put = [&](const std::string& t, float x, float w, int row) {
        float top = 2.0f + h * (float)row;
        fn<FillFn>(kFill)(nullptr, &bg, x - 1.0f, top - 1.0f, x + w + 1.0f, top + h - 1.0f);
        items.push_back({&t, x, top});
    };
    // the left column as Java draws it; its lines' right ends
    std::vector<float> left_end(left.size(), -1.0f);
    for (size_t i = 0; i < left.size(); i++) {
        if (left[i].empty()) continue;
        float w = width(left[i]);
        put(left[i], 2.0f, w, (int)i);
        left_end[i] = 2.0f + w + 1.0f;
    }
    // the right column: a line that would cover a line of the left one (a narrow screen: a large GUI scale) goes down
    // a row, and the lines after it with it (Java draws the two columns over each other there)
    const float gap = 4.0f;
    int row = 0;
    for (auto& t : right) {
        if (t.empty()) {
            row++;
            continue;
        }
        float w = width(t), x = screen_w - 2.0f - w;
        while (row < (int)left_end.size() && left_end[row] >= 0 && left_end[row] + gap > x - 1.0f) row++;
        put(t, x, w, row);
        row++;
    }
    for (auto& it : items) fn<DrawFn>(kFontDraw)(font, it.s, &text, false, nullptr, -1, it.x, it.y);
}

// ============================================================================ the touch buttons
// TouchGlyphButtonBinding (136 bytes): the button, its area binding, its condition binding, then the colours, the
// picture's place in gui.png (u, v, width, height) and the rest (copied from the pause button)
struct Glyph {
    std::string name, area, cond;
    uint8_t rest[64];
};
static_assert(sizeof(Glyph) == 136, "TouchGlyphButtonBinding");
constexpr int kGlyphU = 104 - 72, kGlyphV = 108 - 72;
// when the button counts as pressed (TouchGlyphButtonControl::tick): 2 the first frame of a touch only (a press and a
// release at once: the pause button's), 3 as long as it is touched (held)
constexpr int kGlyphTrigger = 124 - 72;
constexpr int kTriggerHeld = 3;
constexpr int kPlainU = 236, kPlainV = 64;  // gui.png: the plain button two to the right of the pause button

struct Button {
    const char* button;
    const char* area;
    const char* label;
    bool held;  // pressed as long as it is touched (else as the pause button: once per touch)
};
const Button kButtons[] = {
    {"button.hide_gui", "binding.area.emu_touch_1", "F1", false},
    {"button.emu_debug", "binding.area.emu_touch_2", "F3", false},
    {"button.third_person_view", "binding.area.emu_touch_3", "F5", false},
    {"button.emu_zoom", "binding.area.emu_touch_4", "C", true},
};

// the gameplay's touch controls (MinecraftInputMappingFactory): the pause and chat buttons are added to each mapping
// by _addInvariantGamePlayTouchControls(TouchInputMapping&) (walking, flying, riding, in a minecart), and by the
// boat's mapping itself (_createBoatTouchMapping, a TouchInputMapping returned in x8, where it is inlined); the
// buttons are added after them
constexpr uint64_t kAddInvariantTouchControls = 0x100300238;
constexpr uint64_t kBoatTouchMapping = 0x1002F39F8;
constexpr int kMappingGlyphs = 24;  // std::vector<TouchGlyphButtonBinding>
}  // namespace

extern "C" {
uint64_t g_emu_o_touch_mapping;
void emu_after_touch_mapping(uint8_t* mapping) {
    auto& glyphs = *reinterpret_cast<std::vector<Glyph>*>(mapping + kMappingGlyphs);
    const Glyph* pause = nullptr;
    for (auto& g : glyphs)
        if (g.name == "button.pause") pause = &g;
    if (!pause) {
        emu_log("touch buttons: no pause button in the touch controls; F1 / F3 / F5 / C not added");
        return;
    }
    for (auto& g : glyphs)
        if (g.area == kButtons[0].area) return;  // (already there)
    Glyph base = *pause;
    for (auto& b : kButtons) {
        Glyph g = base;
        g.name = b.button;
        g.area = b.area;
        memcpy(g.rest + kGlyphU, &kPlainU, 4);
        memcpy(g.rest + kGlyphV, &kPlainV, 4);
        if (b.held) memcpy(g.rest + kGlyphTrigger, &kTriggerHeld, 4);
        glyphs.push_back(g);
    }
    static int logged = 0;
    if (!logged++) emu_log("touch buttons: F1 / F3 / F5 / C added next to the pause button");
}
// the boat's mapping (the original keeps x8, the mapping)
__attribute__((naked)) void emu_hook_touch_mapping() {
    asm volatile(
        "stp x29, x30, [sp, #-32]!\n"
        "mov x29, sp\n"
        "str x8, [sp, #16]\n"
        "adrp x16, _g_emu_o_touch_mapping@PAGE\n"
        "ldr x16, [x16, _g_emu_o_touch_mapping@PAGEOFF]\n"
        "blr x16\n"
        "ldr x0, [sp, #16]\n"
        "bl _emu_after_touch_mapping\n"
        "ldp x29, x30, [sp], #32\n"
        "ret\n");
}
}

namespace {

// the other mappings: MinecraftInputMappingFactory::_addInvariantGamePlayTouchControls(TouchInputMapping&) const
uint64_t o_add_invariant;
void h_add_invariant(void* factory, uint8_t* mapping) {
    fn<void (*)(void*, uint8_t*)>(o_add_invariant)(factory, mapping);
    emu_after_touch_mapping(mapping);
}

// MinecraftBindingFactory::getAreaBinding(std::string const&) -> std::function<RectangleArea()>: the buttons' places,
// from the pause button's (+0x100) and the chat button's (+0x110, to its left): each one step further right
constexpr uint64_t kGetAreaBinding = 0x1002EC684;
constexpr int kFactoryPause = 0x100, kFactoryChat = 0x110;
using AreaFn = std::function<Rect()>;
using GetAreaFn = AreaFn (*)(void*, const std::string&);
uint64_t o_area;
AreaFn h_area(void* factory, const std::string& name) {
    static const std::string prefix = "binding.area.emu_touch_";
    if (name.size() == prefix.size() + 1 && name.compare(0, prefix.size(), prefix) == 0) {
        int k = name.back() - '0';
        char* f = (char*)factory;
        return [f, k]() -> Rect {
            Rect p = at<Rect>(f, kFactoryPause), c = at<Rect>(f, kFactoryChat);
            float step = p.x0 - c.x0;
            if (!(step > 0)) step = (p.x1 - p.x0) + 4.0f;
            return Rect{p.x0 + step * k, p.x1 + step * k, p.y0, p.y1};
        };
    }
    return fn<GetAreaFn>(o_area)(factory, name);
}

// MinecraftInputHandler::_registerInputHandlers(): the buttons' handlers (InputHandler at +64)
constexpr uint64_t kRegisterInputHandlers = 0x1002D6128;
constexpr uint64_t kRegisterButtonDown = 0x10001946C;  // InputHandler::registerButtonDownHandler(std::string, std::function<void(FocusImpact)>, bool)
constexpr uint64_t kRegisterButtonUp = 0x100019590;    // InputHandler::registerButtonUpHandler(...)
using RegisterFn = void (*)(void*, std::string*, std::function<void(int)>*, bool);
void on_button(void* input, uint64_t reg, const char* name, void (*f)()) {
    std::string n = name;
    std::function<void(int)> h = [f](int) { f(); };
    fn<RegisterFn>(reg)(input, &n, &h, false);
}
uint64_t o_register_handlers;
void h_register_handlers(void* mih) {
    fn<void (*)(void*)>(o_register_handlers)(mih);
    void* input = at<void*>(mih, 64);
    if (!input) return;
    on_button(input, kRegisterButtonDown, "button.emu_debug", [] { emu_dbg_toggle(); });
    on_button(input, kRegisterButtonDown, "button.emu_zoom", [] { emu_touch_zoom(1); });
    on_button(input, kRegisterButtonUp, "button.emu_zoom", [] { emu_touch_zoom(0); });
}

// TouchGlyphButtonControl::render(InputRenderContext&): after the picture, the key's name on our buttons, with the
// colour the picture was drawn with (the context's: the button's transparency); the text is drawn by the context
// with the game's font, centred in the button
constexpr uint64_t kGlyphRender = 0x100023EE0;
constexpr uint64_t kRectScale = 0x1000233B8;  // RectangleArea::scale(float) (around its centre)
constexpr int kCtlArea = 8, kCtlVisible = 72, kCtlU = 140, kCtlV = 144, kCtlW = 148, kCtlName = 176, kCtlScale = 200;
uint64_t o_glyph_render;
void h_glyph_render(char* ctl, void* ctx) {
    fn<void (*)(char*, void*)>(o_glyph_render)(ctl, ctx);
    if (at<int>(ctl, kCtlU) != kPlainU || at<int>(ctl, kCtlV) != kPlainV || at<int>(ctl, kCtlW) == 0) return;
    const std::string& name = at<std::string>(ctl, kCtlName);
    const char* label = nullptr;
    for (auto& b : kButtons)
        if (name == b.button) label = b.label;
    if (!label) return;
    auto& visible = at<std::function<bool()>>(ctl, kCtlVisible);
    auto& area = at<std::function<Rect()>>(ctl, kCtlArea);
    if (!visible || !visible() || !area) return;
    Rect r = area();
    if ((r.x1 - r.x0) * (r.y1 - r.y0) <= 0) return;
    r = fn<Rect (*)(const Rect*, float)>(kRectScale)(&r, at<float>(ctl, kCtlScale));
    std::string text = label;
    using DrawTextFn = void (*)(void*, const Rect*, const std::string*);
    fn<DrawTextFn>((*reinterpret_cast<uint64_t**>(ctx))[5])(ctx, &r, &text);  // InputRenderContext::drawText
}

__attribute__((constructor)) void init() {
    if (emu_hook(kHudDebugRender, (uint64_t)&h_hud_debug, &o_hud_debug) != 0) emu_log("debug screen: not hooked (no F3 screen)");
    if (emu_hook(kRenderChunkEndRebuild, (uint64_t)&h_end_rebuild, &o_end_rebuild) != 0) emu_log("debug screen: no chunk updates (not hooked)");
    if (emu_hook(kAddInvariantTouchControls, (uint64_t)&h_add_invariant, &o_add_invariant) != 0 ||
        emu_hook(kBoatTouchMapping, (uint64_t)&emu_hook_touch_mapping, &g_emu_o_touch_mapping) != 0 ||
        emu_hook(kGetAreaBinding, (uint64_t)&h_area, &o_area) != 0 ||
        emu_hook(kRegisterInputHandlers, (uint64_t)&h_register_handlers, &o_register_handlers) != 0 ||
        emu_hook(kGlyphRender, (uint64_t)&h_glyph_render, &o_glyph_render) != 0)
        emu_log("touch buttons: not hooked (no F1 / F3 / F5 / C buttons)");
}

}  // namespace
