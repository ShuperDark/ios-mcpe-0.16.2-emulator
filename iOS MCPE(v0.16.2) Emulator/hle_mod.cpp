// Services for mods (guest dylibs loaded from <data>/mods, see guest/include/emu/mod.h).
#include "hle.h"
#include "macho.h"
#include "shaderpack.h"
#include "vmem.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace {
// Instructions whose meaning depends on their address cannot be moved into a trampoline.
bool pc_relative(u32 i) {
    return (i & 0x1f000000) == 0x10000000 ||  // ADR / ADRP
           (i & 0x7c000000) == 0x14000000 ||  // B / BL
           (i & 0xff000010) == 0x54000000 ||  // B.cond
           (i & 0x7e000000) == 0x34000000 ||  // CBZ / CBNZ
           (i & 0x7e000000) == 0x36000000 ||  // TBZ / TBNZ
           (i & 0x3b000000) == 0x18000000;    // LDR (literal)
}
constexpr u32 kLdrX16Lit8 = 0x58000050;  // ldr x16, #8
constexpr u32 kBrX16 = 0xd61f0200;       // br x16
}  // namespace

HLE_FUNC(emu_log, void, (const char* msg)) { LOGI("[mod] %s", msg ? msg : "(null)"); }

HLE_FUNC(emu_game_base, u64, ()) {
    for (auto& i : macho::images())
        if (i->install_name == "minecraftpe") return i->base;
    return 0x100000000ull;
}

// the number of mods loaded (<data>/mods/*.dylib; the debug screen's "0.16.2/N mods")
HLE_FUNC(emu_mod_count, int, ()) {
    int n = 0;
    for (auto& i : macho::images())
        if (i->install_name.rfind("@mods/", 0) == 0) n++;
    return n;
}

// Redirects the function at `target` to `replacement`. If `original` is not null it
// receives a trampoline that runs the replaced function. The first 16 bytes of the
// target are overwritten, so they must not contain PC-relative instructions (a function
// that is already hooked - by the emulator or another mod - can be hooked again: the
// trampoline then runs the previous hook).
// Returns 0 on success. Call it from the mod's constructor (before the game runs the
// target for the first time) - code that was already translated by the JIT keeps
// running the old version on threads other than the calling one.
HLE_FUNC(emu_hook, int, (u64 target, u64 replacement, u64* original)) { return hle::hook_guest(target, replacement, original); }
int hle::hook_guest(u64 target, u64 replacement, u64* original) {
    if (!target || !replacement || !vmem::is_mapped(target, 16)) {
        LOGW("[mod] emu_hook: bad address %llx", (unsigned long long)target);
        return -1;
    }
    u32* t = gptr<u32>(target);
    // already redirected (by the emulator or another mod): chain to the current replacement
    const bool chained = t[0] == kLdrX16Lit8 && t[1] == kBrX16;
    for (int k = 0; k < 4 && !chained; k++)
        if (pc_relative(t[k])) {
            LOGW("[mod] emu_hook: %llx starts with a PC-relative instruction (%08x), not hooked", (unsigned long long)target, t[k]);
            return -2;
        }
    if (original) {
        u32* tr = static_cast<u32*>(vmem::gmemalign(16, 32));
        if (chained) {
            memcpy(tr, t, 16);  // jumps to the previous replacement
        } else {
            memcpy(tr, t, 16);
            tr[4] = kLdrX16Lit8;
            tr[5] = kBrX16;
            *reinterpret_cast<u64*>(tr + 6) = target + 16;
        }
        *original = gaddr_of(tr);
    }
    t[0] = kLdrX16Lit8;
    t[1] = kBrX16;
    *reinterpret_cast<u64*>(t + 2) = replacement;
    if (g_cpu) g_cpu->invalidate_code(target, 16);
    LOGI("[mod] hooked %llx -> %llx", (unsigned long long)target, (unsigned long long)replacement);
    return 0;
}

// ---------------------------------------------------------------- skinned models (see emu_mod.h)
// The loops of a mod drawing MMD models each frame (some 100 000 vertices and triangles a model): natively they take a
// fraction of a millisecond, in emulated code tens of milliseconds. Large ones are split over a few threads (the
// calling guest thread waits in the call meanwhile).
namespace {
#pragma pack(push, 1)
struct SkinVertex {  // EmuSkinVertex (guest arm64 layout: no padding)
    float pos[3];
    float nrm[3];
    float uv[2];
    uint16_t bone[4];
    float weight[4];
    int32_t bones;
};
struct CullTriangles {  // EmuCullTriangles
    u64 indices, count, map, pos, nrm, hidden;
    float eye[4];
    float scale;
    int32_t mode;
};
struct PackVertices {  // EmuPackVertices
    u64 dst, stride, count, map, pos, nrm, uv, uv_stride, flip, flip_count;
    float pre, inner;
    float add[3];
    float outer[3];
    int32_t pos_offset, nrm_offset, uv_offset, reserved;
};
#pragma pack(pop)
static_assert(offsetof(SkinVertex, bone) == 32 && offsetof(SkinVertex, weight) == 40 && sizeof(SkinVertex) == 60);
static_assert(offsetof(CullTriangles, eye) == 48 && sizeof(CullTriangles) == 72);
static_assert(offsetof(PackVertices, pre) == 80 && offsetof(PackVertices, pos_offset) == 112 && sizeof(PackVertices) == 128);

// a few worker threads: run(chunks, fn) calls fn(0..chunks-1), the caller taking part, and returns when all are done
class Workers {
public:
    static Workers& get() {
        static Workers w;
        return w;
    }
    int count() const { return (int)threads_.size() + 1; }
    void run(int chunks, const std::function<void(int)>& fn) {
        if (chunks <= 1 || threads_.empty()) {
            for (int i = 0; i < chunks; i++) fn(i);
            return;
        }
        std::lock_guard one(run_lock_);  // (one job at a time: guest threads may call at once)
        {
            std::lock_guard lk(m_);
            fn_ = &fn;
            chunks_ = chunks;
            next_ = 0;
            left_ = chunks;
            generation_++;
        }
        cv_.notify_all();
        work();
        std::unique_lock lk(m_);
        done_cv_.wait(lk, [&] { return left_ == 0; });
        fn_ = nullptr;
    }

private:
    Workers() {
        unsigned hw = std::thread::hardware_concurrency();
        int n = (int)std::clamp(hw > 2 ? hw / 2 : 1u, 1u, 4u) - 1;  // (up to 4 with the caller; the game's own threads keep theirs)
        for (int i = 0; i < n; i++)
            threads_.emplace_back([this] {
                u64 seen = 0;
                for (;;) {
                    {
                        std::unique_lock lk(m_);
                        cv_.wait(lk, [&] { return generation_ != seen; });
                        seen = generation_;
                    }
                    work();
                }
            });
        for (auto& t : threads_) t.detach();
    }
    void work() {
        for (;;) {
            const std::function<void(int)>* fn;
            int i;
            {
                std::lock_guard lk(m_);
                if (!fn_ || next_ >= chunks_) return;
                fn = fn_;
                i = next_++;
            }
            (*fn)(i);
            std::lock_guard lk(m_);
            if (--left_ == 0) done_cv_.notify_all();
        }
    }
    std::vector<std::thread> threads_;
    std::mutex run_lock_, m_;
    std::condition_variable cv_, done_cv_;
    const std::function<void(int)>* fn_ = nullptr;
    int chunks_ = 0, next_ = 0, left_ = 0;
    u64 generation_ = 0;
};
// [0, n) in pieces of at least `min_piece` (one piece when small): fn(begin, end, piece index); returns the number of pieces
int split(u64 n, u64 min_piece, const std::function<void(u64, u64, int)>& fn) {
    Workers& w = Workers::get();
    int pieces = (int)std::clamp<u64>(n / std::max<u64>(min_piece, 1), 1, (u64)w.count());
    if (pieces == 1) {
        fn(0, n, 0);
        return 1;
    }
    w.run(pieces, [&](int i) { fn(n * i / pieces, n * (i + 1) / pieces, i); });
    return pieces;
}
constexpr u64 kMinPiece = 4096;
// ceil(v) as an int, as the game rounds (toward +infinity; ARM's FCVTPS). std::ceil is a call into the CRT here (no
// SSE4.1), several times slower than this; the same for |v| < 2^31
inline int ceil_int(float v) {
    int i = (int)v;  // (toward 0: already the ceiling of a negative v)
    return i + ((float)i < v ? 1 : 0);
}
}  // namespace

HLE_FUNC(emu_skin, void, (const u8* verts, u64 stride, const uint32_t* idx, u64 n, const float* rest, const float* bones,
                          u64 bone_count, float* out_pos, float* out_nrm)) {
    if (!verts || !bones || !out_pos || !out_nrm || stride < sizeof(SkinVertex)) return;
    split(n, kMinPiece, [&](u64 i0, u64 i1, int) {
        for (u64 i = i0; i < i1; i++) {
            const u64 vi = idx ? idx[i] : i;
            SkinVertex v;
            memcpy(&v, verts + vi * stride, sizeof v);
            const float* src = rest ? rest + vi * 3 : v.pos;
            float p[3] = {0, 0, 0}, q[3] = {0, 0, 0};
            const int nb = v.bones < 0 ? 0 : v.bones > 4 ? 4 : v.bones;
            for (int k = 0; k < nb; k++) {
                if (v.bone[k] >= bone_count) continue;
                const float* x = bones + size_t(v.bone[k]) * 12;  // r[9], t[3]
                const float w = v.weight[k];
                for (int c = 0; c < 3; c++) {
                    const float a = x[c * 3] * src[0] + x[c * 3 + 1] * src[1] + x[c * 3 + 2] * src[2];
                    const float b = x[c * 3] * v.nrm[0] + x[c * 3 + 1] * v.nrm[1] + x[c * 3 + 2] * v.nrm[2];
                    p[c] += w * (a + x[9 + c]);
                    q[c] += w * b;
                }
            }
            memcpy(out_pos + vi * 3, p, sizeof p);
            memcpy(out_nrm + vi * 3, q, sizeof q);
        }
    });
}

HLE_FUNC(emu_cull_triangles, u64, (const CullTriangles* c, uint32_t* out)) {
    if (!c || !out || !c->indices) return 0;
    const uint32_t* ind = gptr<const uint32_t>(c->indices);
    const uint32_t* map = c->map ? gptr<const uint32_t>(c->map) : nullptr;
    const float* pos = c->pos ? gptr<const float>(c->pos) : nullptr;
    const float* nrm = c->nrm ? gptr<const float>(c->nrm) : nullptr;
    const u8* hidden = c->hidden ? gptr<const u8>(c->hidden) : nullptr;
    const int mode = (pos && nrm) ? c->mode : 0;
    const float eye[4] = {c->eye[0], c->eye[1], c->eye[2], c->eye[3]};
    const float s = c->scale;
    const u64 step = mode == 2 ? 6 : 3;
    const u64 total = c->count;
    // pieces of whole triangles (pairs); each keeps its own, put together in order after
    auto piece = [&](u64 g0, u64 g1, uint32_t* dst) -> u64 {
        auto vert = [&](uint32_t i) -> u64 { return map ? map[i] : i; };
        u64 kept = 0;
        for (u64 k = g0 * step; k < g1 * step && k + 2 < total; k += step) {
            u64 at = k;
            if (mode == 1) {
                const float* p[3];
                float ns[3] = {0, 0, 0};
                for (int j = 0; j < 3; j++) {
                    const u64 vi = vert(ind[k + j]);
                    p[j] = pos + vi * 3;
                    for (int d = 0; d < 3; d++) ns[d] += nrm[vi * 3 + d];
                }
                float e1[3], e2[3], fn[3];
                for (int d = 0; d < 3; d++) e1[d] = p[1][d] - p[0][d], e2[d] = p[2][d] - p[0][d];
                fn[0] = e1[1] * e2[2] - e1[2] * e2[1];
                fn[1] = e1[2] * e2[0] - e1[0] * e2[2];
                fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                float side = 0, to_eye = 0;
                for (int d = 0; d < 3; d++) {
                    side += fn[d] * ns[d];
                    to_eye += fn[d] * (eye[d] - eye[3] * p[0][d] * s);
                }
                if (side * to_eye < 0) continue;
            } else if (mode == 2 && k + 5 < total) {
                float sum = 0;
                for (int j = 0; j < 3; j++) {
                    const u64 vi = vert(ind[k + j]);
                    const float* p = pos + vi * 3;
                    const float* q = nrm + vi * 3;
                    for (int d = 0; d < 3; d++) sum += q[d] * (eye[d] - eye[3] * p[d] * s);
                }
                if (sum < 0) at = k + 3;
            }
            const uint32_t a = ind[at], b = ind[at + 1], d = ind[at + 2];
            if (hidden && (hidden[vert(a)] || hidden[vert(b)] || hidden[vert(d)])) continue;
            dst[kept++] = a;
            dst[kept++] = b;
            dst[kept++] = d;
        }
        return kept;
    };
    const u64 groups = (total + step - 1) / step;
    if (groups * 3 < kMinPiece * 2) return piece(0, groups, out);
    // (the calling thread's buffers: named here, as a worker thread would get its own thread_local ones)
    static thread_local std::vector<uint32_t> buffers[8];
    std::vector<uint32_t>* parts = buffers;
    u64 got[8] = {};
    int pieces = split(groups, kMinPiece / 3, [&](u64 g0, u64 g1, int i) {
        parts[i].resize((g1 - g0) * 3);
        got[i] = piece(g0, g1, parts[i].data());
    });
    u64 kept = 0;
    for (int i = 0; i < pieces; i++) {
        memcpy(out + kept, parts[i].data(), got[i] * 4);
        kept += got[i];
    }
    return kept;
}

HLE_FUNC(emu_pack_vertices, void, (const PackVertices* p)) {
    if (!p || !p->dst || !p->pos || !p->stride) return;
    u8* dst = gptr<u8>(p->dst);
    const uint32_t* map = p->map ? gptr<const uint32_t>(p->map) : nullptr;
    const float* pos = gptr<const float>(p->pos);
    const float* nrm = p->nrm ? gptr<const float>(p->nrm) : nullptr;
    const u8* uv = p->uv ? gptr<const u8>(p->uv) : nullptr;
    const u8* flip = p->flip ? gptr<const u8>(p->flip) : nullptr;
    const PackVertices c = *p;
    split(c.count, kMinPiece, [&](u64 i0, u64 i1, int) {
        for (u64 i = i0; i < i1; i++) {
            u8* v = dst + i * c.stride;
            const u64 s = map ? map[i] : i;
            if (c.pos_offset >= 0) {
                const float* q = pos + s * 3;
                float xyz[3];
                for (int k = 0; k < 3; k++) xyz[k] = (c.add[k] + c.inner * (c.pre * q[k])) * c.outer[k];
                memcpy(v + c.pos_offset, xyz, sizeof xyz);
            }
            if (c.nrm_offset >= 0 && nrm) {
                const float f = flip && i < c.flip_count && flip[i] ? -1.0f : 1.0f;
                const float* q = nrm + s * 3;
                int8_t nn[4] = {(int8_t)ceil_int(f * q[0] * 127.0f), (int8_t)ceil_int(f * q[1] * 127.0f),
                                (int8_t)ceil_int(f * q[2] * 127.0f), 0};
                memcpy(v + c.nrm_offset, nn, sizeof nn);
            }
            if (c.uv_offset >= 0 && uv) {
                float u[2];
                memcpy(u, uv + s * c.uv_stride, sizeof u);
                uint16_t uu[2] = {(uint16_t)ceil_int(u[0] * 65535.0f), (uint16_t)ceil_int(u[1] * 65535.0f)};
                memcpy(v + c.uv_offset, uu, sizeof uu);
            }
        }
    });
}

HLE_FUNC(emu_pack_indices, void, (u8* dst, int size, const uint32_t* src, u64 count)) {
    if (!dst || !src) return;
    if (size == 4) {
        memcpy(dst, src, count * 4);
    } else if (size == 2) {
        uint16_t* o = reinterpret_cast<uint16_t*>(dst);
        for (u64 i = 0; i < count; i++) o[i] = (uint16_t)src[i];
    } else if (size == 1) {
        for (u64 i = 0; i < count; i++) dst[i] = (u8)src[i];
    }
}

// how the entity draws that follow cast the shader pack's shadows (shaderpack::set_shadow_cast)
HLE_FUNC(emu_shadow_cast, void, (int mode)) { shaderpack::set_shadow_cast(mode); }
