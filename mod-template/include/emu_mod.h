// API for iOS MCPE (v0.16.2) Emulator mods.
//
// A mod is an arm64 dylib in <data>/mods (%LOCALAPPDATA%\iOS-MCPE-0.16.2\mods). The
// emulator loads it together with the game; functions marked
// __attribute__((constructor)) run before the game's own initialization.
// Mods can call everything the game can: libc, libc++, Foundation / UIKit (Objective-C
// runtime: objc_getClass, class_replaceMethod, ...), the game's own code by address
// (the game is loaded at emu_game_base(), 0x100000000), and the functions below.
#pragma once
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Writes a line to emulator.log (and the console), prefixed with "[mod]".
void emu_log(const char* message);

// Load address of the game binary (addresses from a disassembler with base 0x100000000
// can be used as they are while this returns 0x100000000).
uint64_t emu_game_base(void);

// Redirects the function at `target` to `replacement`; `*original` (optional) receives a
// trampoline that calls the replaced function. Call it from a constructor. Returns 0
// on success (fails if the first 4 instructions of the target are PC-relative; a function
// that the emulator or another mod already hooked can be hooked again - the chain is kept).
int emu_hook(uint64_t target, uint64_t replacement, uint64_t* original);

// Window title.
void emu_set_title(const char* title);

// Picture picker: a Windows file dialog, or the photo / file picker of the phone connected
// to the remote screen. emu_pick_media_begin() asks for a picture (PNG / JPEG / BMP / GIF)
// and returns at once; then call emu_pick_image_poll() (from the game's thread, e.g. once a
// frame) until it is not 0: 1 = done, *len bytes ready (copy them with emu_pick_image_take),
// -1 = cancelled. The file's bytes are returned as they are (decode them yourself).
// emu_pick_image_cancel() closes a picker that is still open (its answer is dropped).
void emu_pick_media_begin(void);
int emu_pick_image_poll(size_t* len);
void emu_pick_image_take(void* out);
void emu_pick_image_cancel(void);
// MMD model picker (answered the same way, through emu_pick_image_poll / take): a ZIP archive
// of the model's folder. On the PC the player picks a .pmx / .pmd (the emulator packs every
// file of its folder, uncompressed, UTF-8 names, the picked model first) or a .zip as it is;
// a phone sends the file it picked (a .zip, or a lone .pmx / .pmd: check the first bytes).
void emu_pick_model_begin(void);

// Sound file picker (answered through emu_pick_image_poll / take): an .mp3, .ogg or .wav file.
void emu_pick_sound_begin(void);

// Several sound files at once (answered through emu_pick_image_poll / take): always a ZIP archive of the picked
// files (stored, UTF-8 names, even for one file); emu_pick_name gives the first one's name.
void emu_pick_sounds_begin(void);

// A folder of textures (answered through emu_pick_image_poll / take): a ZIP archive of the pictures in it and in its sub
// folders (stored, UTF-8 names relative to the folder); emu_pick_name gives the folder's name. PC only (on the phone it
// is cancelled at once).
void emu_pick_textures_begin(void);

// MMD motion picker (answered through emu_pick_image_poll / take): a .vmd file.
void emu_pick_motion_begin(void);
// The name of the file the last picker returned (UTF-8, without its folder) into out (n bytes
// with the terminating 0; cut at a whole character); returns the name's length (0 = unknown).
// Call it after emu_pick_image_poll returned 1.
int emu_pick_name(char* out, size_t n);

// A button among the game's touch controls (the phone connected to the remote screen), at the top
// left of the game, drawn by the game as its touch buttons (as the emulator's F1 - C buttons):
// mode 0 hidden, 1 shown, 2 transparent (still tappable). emu_overlay_taps returns how many times
// it was tapped since the last call.
void emu_overlay_button(int mode, const char* label);
int emu_overlay_taps(void);

// A text field of the mod's own, typed on the phone connected to the remote screen: emu_text_input(1) shows the
// phone's keyboard bar (as the game's text fields do; the PC's keys still go to the game as before), 0 hides it.
// While it is on, emu_text_input_poll gives the characters typed on the phone (Unicode code points; 8 = erase one,
// '\r' = Enter), up to max of them; it returns how many.
void emu_text_input(int on);
int emu_text_input_poll(uint32_t* out, int max);

// 1 while the key (a Windows virtual-key code, e.g. 'P' = 0x50) is held down, the emulator's
// window is in front and no text field takes the keys.
int emu_key_down(int vk);

// Sounds: emu_sound_load decodes an MP3, Ogg Vorbis or WAV (PCM / float) file (its bytes) and returns a sound
// id (0 = cannot decode); emu_sound_play mixes it into the game's audio output (volume 1 =
// as recorded) and returns a voice id; emu_sound_stop stops a voice (0 = every voice of
// every mod); emu_sound_playing tells whether a voice still plays; emu_sound_free forgets a
// sound (voices that play it finish first).
int emu_sound_load(const void* data, size_t len);
void emu_sound_free(int sound);
int emu_sound_play(int sound, float volume);
void emu_sound_stop(int voice);
int emu_sound_playing(int voice);
// emu_sound_play from `start` seconds into the sound at `rate` times its speed (0.25..4; the pitch changes with
// it); 0 when start is past its end. emu_sound_set_volume changes a playing voice's volume; emu_sound_length:
// the sound's length in seconds.
int emu_sound_play_ex(int sound, float volume, float start, float rate);
void emu_sound_set_volume(int voice, float volume);
float emu_sound_length(int sound);

// Skinned models (MMD and the like): work done natively, many times faster than the same loops in a
// mod's own (emulated) code. Older emulators do not have them: look them up with
// dlsym(RTLD_DEFAULT, "emu_skin") and keep a loop of your own for when it is null.
//
// emu_skin: linear blend skinning of n vertices (idx: their indices, or null for 0..n-1). A vertex
// is `stride` bytes laid out as EmuSkinVertex (more may follow). bones: 12 floats per bone, a 3x3
// rotation (row-major: r[0..2] is the first row) and then the translation. rest: the positions to
// skin instead of the vertices' own (3 floats per vertex, e.g. with morphs applied), or null.
// out_pos / out_nrm: 3 floats per vertex, written at the vertex's index. Bone indices from
// bone_count on are left out.
typedef struct EmuSkinVertex {
    float pos[3];
    float nrm[3];
    float uv[2];        // (not used)
    uint16_t bone[4];
    float weight[4];
    int32_t bones;      // the number of (bone, weight) pairs used, 0..4
} EmuSkinVertex;
void emu_skin(const void* verts, size_t stride, const uint32_t* idx, size_t n, const float* rest,
              const float* bones, size_t bone_count, float* out_pos, float* out_nrm);

// emu_cull_triangles: the triangles of an indexed mesh that are to be drawn, for materials that do
// not cull faces themselves. Writes the indices kept to out (at most c->count) and returns how many.
//   mode 0: all of them (only those with hidden vertices are left out)
//   mode 1: one-sided faces: those seen from the back are left out. A face's side is its vertex
//           normals' (the sum of the three), compared with its winding's normal.
//   mode 2: two-sided faces: the indices are in sixes, a triangle and then its back; the front is
//           kept when its vertex normals face the viewer (the sum over its three vertices), else
//           the back.
// The viewer (eye) is in the positions' space multiplied by scale: x, y, z and w = 1 (a point) or
// w = 0 (a direction toward the viewer: orthographic views).
typedef struct EmuCullTriangles {
    const uint32_t* indices;  // 3 per triangle (mode 2: 6 per pair)
    size_t count;             // the number of indices
    const uint32_t* map;      // index -> vertex (into pos, nrm and hidden); null: the index is the vertex
    const float* pos;         // 3 floats per vertex
    const float* nrm;         // 3 floats per vertex
    const uint8_t* hidden;    // 1 per vertex: triangles with a hidden vertex are left out; may be null
    float eye[4];
    float scale;
    int32_t mode;
} EmuCullTriangles;
size_t emu_cull_triangles(const EmuCullTriangles* c, uint32_t* out);

// emu_pack_vertices: writes vertices in the game's vertex format (mce::VertexFormat: a position of
// 3 floats, a normal of 4 signed bytes, a uv of 2 unsigned shorts; rounded toward +infinity as the
// game's Tessellator does) - e.g. straight into the Tessellator's buffer. Vertex i (< count) is
// written at dst + i * stride from the source vertex s = map ? map[i] : i:
//   position: (add + inner * (pre * pos[s])) * outer      (per axis; at pos_offset)
//   normal:   nrm[s] * 127, turned over when flip && i < flip_count && flip[i]   (at nrm_offset)
//   uv:       the 2 floats at uv + s * uv_stride, * 65535                         (at uv_offset)
// An offset of -1: that field is not written. The bytes of a vertex not written are left as they are.
typedef struct EmuPackVertices {
    uint8_t* dst;
    uint64_t stride;
    uint64_t count;
    const uint32_t* map;
    const float* pos;  // 3 floats per source vertex
    const float* nrm;  // 3 floats per source vertex
    const uint8_t* uv;
    uint64_t uv_stride;
    const uint8_t* flip;
    uint64_t flip_count;
    float pre, inner;
    float add[3];
    float outer[3];
    int32_t pos_offset, nrm_offset, uv_offset, reserved;
} EmuPackVertices;
void emu_pack_vertices(const EmuPackVertices* p);
// emu_pack_indices: count indices from src to dst as `size`-byte integers (1, 2 or 4; the low bytes).
void emu_pack_indices(void* dst, int size, const uint32_t* src, size_t count);
// emu_shadow_cast: how the entity draws that follow (until it is called again) cast the shader pack's shadows:
// 0 as usual (drawn, and cast a shadow), 1 drawn without a shadow, 2 only cast a shadow (drawn into the shadow map
// alone; without a pack with shadows nothing is drawn). Set it back to 0 after the draws. (Newer emulators only: dlsym.)
void emu_shadow_cast(int mode);

#ifdef __cplusplus
}
#endif

// printf-style logging
#define EMU_LOGF(...)                                   \
    do {                                                \
        char emu_log_buf_[512];                         \
        snprintf(emu_log_buf_, sizeof emu_log_buf_, __VA_ARGS__); \
        emu_log(emu_log_buf_);                          \
    } while (0)
