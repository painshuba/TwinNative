/* TwinNative: the graphics chip's side of hires.c. See hires_gl.h.
 *
 * The DS decides about a pixel by what is there already: polygon numbers, a stencil, a fog mark, an alpha of 5 bits. So
 * the shader reads the pixel under it (EXT_shader_framebuffer_fetch), and depth is kept beside it, as the DS's rules for
 * equal depths are not a chip's. Textures are read from the DS's own memory in the shader, so that a whole scene is
 * one draw call whatever its textures.
 *
 * Everything is looked up at run time: no headers and no libraries, and a device without it uses the software renderer. */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hires.h"
#include "hires_gl.h"

typedef unsigned GLenum, GLuint; typedef int GLint; typedef void *P;
#define F(ret, name, ...) static ret (*name)(__VA_ARGS__);
#define GLFUNCS \
    X(void, glViewport, int, int, int, int) X(GLuint, glCreateShader, GLenum) X(void, glShaderSource, GLuint, int, const char *const *, const int *) \
    X(void, glCompileShader, GLuint) X(void, glGetShaderiv, GLuint, GLenum, int *) X(void, glGetShaderInfoLog, GLuint, int, int *, char *) \
    X(GLuint, glCreateProgram, void) X(void, glAttachShader, GLuint, GLuint) X(void, glLinkProgram, GLuint) X(void, glGetProgramiv, GLuint, GLenum, int *) \
    X(void, glGetProgramInfoLog, GLuint, int, int *, char *) X(void, glUseProgram, GLuint) X(int, glGetUniformLocation, GLuint, const char *) \
    X(void, glUniform1i, int, int) X(void, glUniform4f, int, float, float, float, float) X(void, glDeleteProgram, GLuint) X(void, glDeleteShader, GLuint) X(void, glUniform4i, int, int, int, int, int) X(void, glUniform4uiv, int, int, const u32 *) \
    X(void, glGenTextures, int, GLuint *) X(void, glDeleteTextures, int, const GLuint *) X(void, glBindTexture, GLenum, GLuint) X(void, glActiveTexture, GLenum) \
    X(void, glTexStorage2D, GLenum, int, GLenum, int, int) X(void, glTexSubImage2D, GLenum, int, int, int, int, int, GLenum, GLenum, const void *) X(void, glTexParameteri, GLenum, GLenum, int) \
    X(void, glPixelStorei, GLenum, int) X(void, glGenFramebuffers, int, GLuint *) X(void, glDeleteFramebuffers, int, const GLuint *) X(void, glBindFramebuffer, GLenum, GLuint) \
    X(void, glFramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, int) X(GLenum, glCheckFramebufferStatus, GLenum) X(void, glDrawBuffers, int, const GLenum *) \
    X(void, glInvalidateFramebuffer, GLenum, int, const GLenum *) X(void, glReadPixels, int, int, int, int, GLenum, GLenum, void *) \
    X(void, glGenVertexArrays, int, GLuint *) X(void, glBindVertexArray, GLuint) X(void, glGenBuffers, int, GLuint *) X(void, glBindBuffer, GLenum, GLuint) X(void, glBufferData, GLenum, long, const void *, GLenum) \
    X(void, glEnableVertexAttribArray, GLuint) X(void, glVertexAttribPointer, GLuint, int, GLenum, u8, int, const void *) X(void, glVertexAttribIPointer, GLuint, int, GLenum, int, const void *) \
    X(void, glDrawArrays, GLenum, int, int) X(void, glDisable, GLenum) X(GLenum, glGetError, void) X(const u8 *, glGetString, GLenum) X(void, glFlush, void) X(void, glFinish, void) \
    X(void, glGenQueries, int, GLuint *) X(void, glBeginQuery, GLenum, GLuint) X(void, glEndQuery, GLenum) X(void, glGetQueryObjectuiv, GLuint, GLenum, u32 *)
#define EGLFUNCS \
    X(P, eglGetDisplay, P) X(int, eglInitialize, P, int *, int *) X(int, eglBindAPI, GLenum) X(int, eglChooseConfig, P, const int *, P *, int, int *) X(P, eglCreateContext, P, P, P, const int *) \
    X(int, eglMakeCurrent, P, P, P, P) X(P, eglCreatePbufferSurface, P, P, const int *) X(const char *, eglQueryString, P, int)
/* not everywhere; all or none of them */
#define EXTFUNCS \
    X(P, eglCreateImageKHR, P, P, GLenum, P, const int *) X(int, eglDestroyImageKHR, P, P) X(P, eglGetNativeClientBufferANDROID, const void *) X(void, glEGLImageTargetTexture2DOES, GLenum, P) \
    X(P, eglCreateSyncKHR, P, GLenum, const int *) X(int, eglDestroySyncKHR, P, P) X(int, eglDupNativeFenceFDANDROID, P, P)
#define X(ret, name, ...) static ret (*name)(__VA_ARGS__);
GLFUNCS EGLFUNCS EXTFUNCS
#undef X
static void (*buffer_keep)(P), (*buffer_drop)(P);

enum { T_TEX, T_PAL, T_COLOR, T_INFO, T_COLOR2, T_WITHOUT, T_OTHER, T_KIND, T_LINES, T_FB, T_SOFT, T_COPY, T_PIC0, T_PIC1, T_GLOW, T_GLOW2, T_SHEET, NT };
#define NTARGET 16
#define SHEET 2048
#define NQ 64      /* time measurements under way: with too few, those of a chip that falls behind would be missed */
struct Gl {
    P dpy, ctx, sur;
    char name[100];
    int straight, timer;                /* drawing into the display's buffers works; so do the timer queries */
    struct { GLuint p; int at[3], bad; } layer[3];      /* for loose textures too; for those on the sheet only: as they are, or smoothed */
    struct { int y, h, x; } shelf[SHEET / 8]; int shelves, full; u32 sheet, layers, cleared;
    GLuint finish, compose, vao, none, vbo, t[NT], fbo, fbo2, fbocopy;
    int at_finish[4], at_compose[4];
    int n, finished;                    /* the size the layer's textures have; the layer's colours are in T_COLOR2 */
    u32 texver[512], palver[128];
    int first;
    GlFrame f; int fn;                  /* m, and the layer's n, of the last gl_frame */
    u32 lines[192 * 2]; u8 keb[256 * 192 * 4];
    struct { P b, image; GLuint tex, fbo; u32 used; } target[NTARGET];
    u32 paints;
    struct { GLuint p; int at[3], bad; } fx[EF_COUNT];
    char *own, fault[300];              /* the player's effect, and what is wrong with one */
    int pic[2]; GLuint fbopic[2];       /* scale of the pictures effects are made from */
    GLuint bright, blur, fboglow[2];    /* the glow, made small: 256 by 192 */
    int cw, ch;                         /* the copy target's size */
    GLuint q[NQ]; u32 qn, qread; double ms, sum; int open, painted;
};

/* ---- shaders ---------------------------------------------------------------------------------------- */
#define HEAD "#version 300 es\n"
#define PREC "precision highp float; precision highp int; precision highp usampler2D; precision highp sampler2D;\n"
static const char vs_layer[] = HEAD PREC
    "layout(location=0) in vec2 p; layout(location=1) in vec4 l0; layout(location=2) in vec4 l1; layout(location=3) in vec4 r0; layout(location=4) in vec4 r1; layout(location=5) in uvec4 f; layout(location=6) in uvec2 g; uniform ivec4 size;\n"
    "out vec4 L0; out vec4 L1; out vec4 R0; out vec4 R1; flat out uvec4 poly; flat out uvec2 box;\n"
    "void main() { gl_Position = vec4(p / vec2(size.xy) * 2.0 - 1.0, 0.0, 1.0); L0 = l0; L1 = l1; R0 = r0; R1 = r1; poly = f; box = g; }\n";
static const char vs_all[] = HEAD "void main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }\n";

/* C: r, g, b (6 bits) and alpha (5). D: the depth's float as bits; polygon number, translucent number << 6, marks as in hires.c. */
#define COMMON \
    "uniform uvec4 regs[16];\n" \
    "uint R32(uint o) { return regs[o >> 4][(o >> 2) & 3u]; }\nuint R16(uint o) { return (R32(o) >> ((o & 2u) * 8u)) & 0xFFFFu; }\nuint R8(uint o) { return (R32(o) >> ((o & 3u) * 8u)) & 0xFFu; }\n" \
    "uint x6(uint c) { return c == 0u ? 0u : c * 2u + 1u; }\nuvec3 rgb6(uint c) { return uvec3(x6(c & 31u), x6((c >> 5) & 31u), x6((c >> 10) & 31u)); }\n" \
    "float depth24(uint d) { d &= 0x7FFFu; return float(d * 0x200u + ((d + 1u) / 0x8000u) * 0x1FFu); }\n" \
    "const uint TRANS = 0x1000u, FOG = 0x2000u, EDGE = 0x4000u, STENCIL = 0x8000u;\n"
/* Three programs come from this. The chip runs a shader on fewer pixels at a time the more it might have to do, also when it doesn't. */
#define LAYER_HEAD HEAD "#extension GL_EXT_shader_framebuffer_fetch : require\n"
static const char *const layer_kind[3] = {LAYER_HEAD "#define LOOSE\n#define SMOOTHED\n", LAYER_HEAD, LAYER_HEAD "#define SMOOTHED\n"};
static const char fs_layer[] = PREC
    "in vec4 L0; in vec4 L1; in vec4 R0; in vec4 R1; flat in uvec4 poly; flat in uvec2 box; uniform ivec4 size; uniform int smoothing; uniform usampler2D tx, pl, sheet;\n"
    "layout(location=0) inout uvec4 C; layout(location=1) inout uvec4 D;\n" COMMON
    "uint T8(uint a) { return texelFetch(tx, ivec2(a & 1023u, (a >> 10) & 511u), 0).r; }\n"
    "uint P16(uint a) { a = (a >> 1) & 0xFFFFu; return texelFetch(pl, ivec2(a & 511u, a >> 9), 0).r; }\n"
    "#ifdef LOOSE\n"
    "uint mix15(uint a, uint b, uint wa, uint wb, uint dv) { uint o = 0u; for (uint k = 0u; k < 15u; k += 5u) o |= ((((a >> k) & 31u) * wa + ((b >> k) & 31u) * wb) / dv) << k; return o; }\n"
    "uvec4 texel(uint tex, uint pltt, uint x, uint y) {\n"
    "    uint fmt = (tex >> 26) & 7u, sw = 8u << ((tex >> 20) & 7u), base = (tex & 0xFFFFu) * 8u, pb = pltt * (fmt == 2u ? 8u : 16u), i = y * sw + x, v; bool t0 = (tex & 0x20000000u) != 0u;\n"
    "    if (fmt == 1u) { v = T8(base + i); return uvec4(rgb6(P16(pb + (v & 31u) * 2u)), (v >> 5) * 4u + (v >> 6)); }\n"
    "    if (fmt == 6u) { v = T8(base + i); return uvec4(rgb6(P16(pb + (v & 7u) * 2u)), v >> 3); }\n"
    "    if (fmt == 7u) { v = T8(base + i * 2u) | T8(base + i * 2u + 1u) << 8; return uvec4(rgb6(v), (v & 0x8000u) != 0u ? 31u : 0u); }\n"
    "    if (fmt == 5u) {\n"
    "        uint blk = (y >> 2) * (sw >> 2) + (x >> 2), tv = (T8(base + blk * 4u + (y & 3u)) >> ((x & 3u) * 2u)) & 3u, slot = (base >> 17) & 3u;\n"
    "        uint pi = 0x20000u + ((slot & 2u) != 0u ? 0x10000u : 0u) + ((base & 0x1FFFFu) >> 1) + blk * 2u; pi = T8(pi) | T8(pi + 1u) << 8;\n"
    "        uint pa = pb + (pi & 0x3FFFu) * 4u, mode = pi >> 14;\n"
    "        if ((mode & 1u) != 0u) {\n"
    "            uint c0 = P16(pa), c1 = P16(pa + 2u);\n"
    "            if (tv < 2u) return uvec4(rgb6(tv != 0u ? c1 : c0), 31u);\n"
    "            if (mode == 1u) return tv == 3u ? uvec4(0u) : uvec4(rgb6(mix15(c0, c1, 1u, 1u, 2u)), 31u);\n"
    "            return uvec4(rgb6(tv == 2u ? mix15(c0, c1, 5u, 3u, 8u) : mix15(c0, c1, 3u, 5u, 8u)), 31u);\n"
    "        }\n"
    "        return mode == 0u && tv == 3u ? uvec4(0u) : uvec4(rgb6(P16(pa + tv * 2u)), 31u);\n"
    "    }\n"
    "    if (fmt == 2u) v = (T8(base + (i >> 2)) >> ((i & 3u) * 2u)) & 3u; else if (fmt == 3u) v = (T8(base + (i >> 1)) >> ((i & 1u) * 4u)) & 15u; else v = T8(base + i);\n"
    "    return v == 0u && t0 ? uvec4(0u) : uvec4(rgb6(P16(pb + v * 2u)), 31u);\n"
    "}\n"
    "#endif\n"
    "uint along(int x, uint sz, bool rep, bool flip) { int n = int(sz); if (!rep) return uint(clamp(x, 0, n - 1)); if (!flip) return uint(x & (n - 1)); x &= 2 * n - 1; return uint(x < n ? x : 2 * n - 1 - x); }\n"
    "int near(int x, uint b) { return clamp(x, int(b << 16) >> 16, int(b) >> 16); }\n"
    "uvec4 tap(ivec2 q) {\n    uint tex = poly.y, z = poly.z; uvec2 p = uvec2(along(q.x, 8u << ((tex >> 20) & 7u), (tex & 0x10000u) != 0u, (tex & 0x40000u) != 0u), along(q.y, 8u << ((tex >> 23) & 7u), (tex & 0x20000u) != 0u, (tex & 0x80000u) != 0u));\n"
    "#ifdef LOOSE\n    if ((z & 0x2000u) == 0u) return texel(tex, z & 0x1FFFu, p.x, p.y);\n#endif\n"
    "    uint v = texelFetch(sheet, ivec2(p + (uvec2(z >> 14, z >> 22) & 255u) * 8u), 0).r; return uvec4(v & 63u, (v >> 6) & 63u, (v >> 12) & 63u, v >> 18);\n}\n"
    "#ifdef SMOOTHED\n"
    "uvec4 hop(ivec2 q) { return tap(ivec2(near(q.x, box.x), near(q.y, box.y))); }\n"
    "float apart(uvec4 a, uvec4 b) { if ((a.a == 0u) != (b.a == 0u)) return 64.0; if (a.a == 0u) return 0.0; vec3 d = abs(vec3(a.rgb) - vec3(b.rgb)); return d.r * 0.6 + d.g + d.b * 0.4; }\n"
    /* Between the four texels around: see-through ones lend no colour, and a texture that knows only solid and see-through keeps to that. */
    "uvec4 smoothed(vec2 st, bool crisp, float px) {\n"
    "    vec2 u = st - 0.5, f = fract(u); ivec2 i = ivec2(floor(u)); vec2 e = crisp ? f * f * (3.0 - 2.0 * f) : f;\n"
    "    uvec4 T[4]; T[0] = hop(i); T[1] = hop(i + ivec2(1, 0)); T[2] = hop(i + ivec2(0, 1)); T[3] = hop(i + ivec2(1, 1));\n"
    "    if (T[0] == T[1] && T[0] == T[2] && T[0] == T[3]) return T[0];\n"
    "    vec4 w = vec4((1.0 - e.x) * (1.0 - e.y), e.x * (1.0 - e.y), (1.0 - e.x) * e.y, e.x * e.y);\n"
    "    int m = (f.x < 0.5 ? 0 : 1) + (f.y < 0.5 ? 0 : 2); uvec4 own = T[m]; vec4 k = w;\n"
    "    if (crisp) for (int j = 0; j < 4; j++) { float q = apart(T[j], own) / 9.0; q *= q; k[j] /= 1.0 + q * q; }\n"
    "    float al = 0.0, sum = 0.0, all = 0.0; vec3 c = vec3(0.0);\n"
    "    for (int j = 0; j < 4; j++) { float a = float(T[j].a); al += w[j] * a; all += k[j] * a; c += vec3(T[j].rgb) * k[j] * a; }\n"
    "    c = all > 0.0 ? c / all : vec3(own.rgb);\n"
    "    if (crisp) {\n"                                                       /* a stair's corner goes to the texels on both its sides when they agree: outlines run slantwise */
    "        ivec2 s = ivec2(m & 1, m >> 1); uvec4 h = T[m ^ 1], v = T[m ^ 2]; ivec2 o = i + s, d = s * 2 - 1;\n"
    "        if (apart(h, v) < 7.0 && apart(h, own) > 12.0) {\n"
    "            uvec4 h2 = hop(o + ivec2(d.x, 0)), v2 = hop(o + ivec2(0, d.y));\n"
    "            if (apart(h2, h) > 7.0 || apart(v2, v) > 7.0) {\n"
    "                vec2 q = abs(f - vec2(s)); float t = smoothstep(0.5 - px, 0.5 + px, q.x + q.y);\n"         /* q: from the texel's middle, up to a half each way */
    "                if (h.a == 0u || own.a == 0u) al = mix(float(own.a), float(h.a), t); else al = float(own.a);\n"
    "                c = own.a == 0u ? vec3(h.rgb) : h.a == 0u ? c : mix(c, vec3(h.rgb), t);\n"
    "            } else if ((h.a == 0u) != (own.a == 0u)) al = float(own.a);\n"
    "        } else if (apart(h, own) >= 64.0 || apart(v, own) >= 64.0) al = float(own.a);\n"
    "    }\n"
    "    uint fmt = (poly.y >> 26) & 7u, a = fmt == 1u || fmt == 6u ? uint(al + 0.5) : al >= 15.5 ? 31u : 0u;\n"
    "    return uvec4(min(uvec3(c + 0.5), uvec3(63u)), a);\n"
    "}\n"
    "#endif\n"
    "uvec3 modulate(uvec3 t, uvec3 c) { return ((t + 1u) * (c + 1u) - 1u) >> 6; }\n"
    "void main() {\n"
    "    uint attr = poly.x, tex = poly.y, flags = poly.w, disp = uint(size.z), pa = D.y;\n"
    "    if ((flags & 32u) != 0u) {\n"                                          /* the rear plane */
    "        uint cc = R32(0x50u), id = (cc >> 24) & 63u;\n"
    "        if ((disp & 0x4000u) != 0u) {\n"
    "            uint off = R16(0x56u), k = (((uint(gl_FragCoord.y) / uint(size.w) + (off >> 8)) & 255u) * 256u + ((uint(gl_FragCoord.x) / uint(size.w) + (off & 255u)) & 255u)) * 2u;\n"
    "            uint c = T8(0x40000u + k) | T8(0x40001u + k) << 8, d = T8(0x60000u + k) | T8(0x60001u + k) << 8;\n"
    "            C = uvec4(rgb6(c), (c & 0x8000u) != 0u ? 31u : 0u); D = uvec4(floatBitsToUint(depth24(d)), id | ((d & 0x8000u) != 0u ? FOG : 0u), 0u, 0u);\n"
    "        } else { C = uvec4(rgb6(cc), (cc >> 16) & 31u); D = uvec4(floatBitsToUint(depth24(R16(0x54u))), id | ((cc & 0x8000u) != 0u ? FOG : 0u), 0u, 0u); }\n"
    "        return;\n"
    "    }\n"
    "    float span = R1.w - L1.w, across = span > 1e-5 ? clamp((gl_FragCoord.x - L1.w) / span, 0.0, 1.0) : 0.0; vec4 a = mix(L0, R0, across), b = mix(L1, R1, across);\n"      /* z, iw, r, g; b, s, t */
    "    float w = 1.0 / a.y, d = (flags & 4u) != 0u ? w : a.x, old = uintBitsToFloat(D.x);\n"
    "    vec2 st = b.yz * w, gx = dFdx(st), gy = dFdy(st); float grain = sqrt(max(dot(gx, gx), dot(gy, gy)));\n"          /* texels a pixel */
    "    if ((attr & 0x4000u) != 0u ? !(d + 512.0 >= old && d <= old + 512.0) : !(d < old)) discard;\n"
    "    if ((flags & 2u) != 0u) { D.y = pa | STENCIL; return; }\n"
    "    uvec3 c = min(uvec3(max(vec3(a.zw, b.x) * w + 0.004, 0.0)), uvec3(63u));\n"
    "    uint mode = (attr >> 4) & 3u, al = (flags & 1u) != 0u ? 31u : (attr >> 16) & 31u, id = (attr >> 24) & 63u;\n"
    "    if (mode == 2u) c = rgb6(R16(0x80u + 2u * (c.r >> 1)));\n"
    "    if ((flags & 16u) != 0u) {\n"
    "#ifdef SMOOTHED\n"
    "        uvec4 T = smoothing != 0 && grain < 0.75 ? smoothed(st, smoothing == 2, clamp(grain * 0.7, 0.02, 0.5)) : tap(ivec2(floor(st)));\n"      /* smaller texels than that are not seen one by one */
    "#else\n        uvec4 T = tap(ivec2(floor(st)));\n#endif\n"
    "        if (mode == 1u) { uint k = x6(T.a); if (T.a == 31u) c = T.rgb; else if (T.a != 0u) c = (T.rgb * k + c * (63u - k)) / 64u; }\n"
    "        else {\n"
    "            if (T.a == 0u) discard;\n"
    "            uvec3 m = modulate(T.rgb, c); if (mode == 2u && (disp & 2u) != 0u) m = min(m + c, uvec3(63u));\n"
    "            c = m; al = (((x6(T.a) + 1u) * (x6(al) + 1u) - 1u) / 64u) >> 1;\n"
    "        }\n"
    "    }\n"
    "    if ((disp & 4u) != 0u ? al <= (R8(0x40u) & 31u) : al == 0u) discard;\n"
    "    if (mode == 3u && id != 0u) { if ((pa & STENCIL) != 0u) { D.y = pa & ~STENCIL; return; } if ((pa & 63u) == id) discard; }\n"
    "    if (al < 31u) {\n"
    "        if ((pa & TRANS) != 0u && ((pa >> 6) & 63u) == id) discard;\n"
    "        uint oa = C.a; if ((disp & 8u) != 0u && oa != 0u) { c = (c * (al + 1u) + C.rgb * (31u - al)) >> 5; al = max(al, oa); }\n"
    "        uint na = (pa & (63u | EDGE | STENCIL)) | id << 6 | TRANS; if ((pa & FOG) != 0u && (attr & 0x8000u) != 0u) na |= FOG;\n"
    "        C = uvec4(c, al); D = uvec4((attr & 0x800u) != 0u ? floatBitsToUint(d) : D.x, na, 0u, 0u); return;\n"
    "    }\n"
    "    C = uvec4(c, 31u); D = uvec4(floatBitsToUint(d), (pa & STENCIL) | id | ((attr & 0x8000u) != 0u ? FOG : 0u) | ((flags & 8u) != 0u ? EDGE : 0u), 0u, 0u);\n"
    "}\n";

/* hires.c's finish_row: edge marking and fog */
static const char fs_finish[] = HEAD PREC "uniform ivec4 size; uniform usampler2D cl, nf; layout(location=0) out uvec4 O;\n" COMMON
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy); uvec4 c = texelFetch(cl, p, 0); uvec2 i = texelFetch(nf, p, 0).rg; uint disp = uint(size.z); float d = uintBitsToFloat(i.x);\n"
    "    if ((disp & 0x20u) != 0u && (i.y & EDGE) != 0u) {\n"
    "        uint id = i.y & 63u, rid = (R32(0x50u) >> 24) & 63u; float rd = depth24(R16(0x54u)); int e = (size.w + 1) / 2; bool mark = false;\n"
    "        for (int k = 0; k < 4 && !mark; k++) {\n"
    "            ivec2 q = p + (k == 0 ? ivec2(e, 0) : k == 1 ? ivec2(-e, 0) : k == 2 ? ivec2(0, e) : ivec2(0, -e));\n"
    "            if (q.x < 0 || q.y < 0 || q.x >= size.x || q.y >= size.y) mark = rid != id && d < rd;\n"
    "            else { uvec2 j = texelFetch(nf, q, 0).rg; mark = (j.y & 63u) != id && d < uintBitsToFloat(j.x); }\n"
    "        }\n"
    "        if (mark) c = uvec4(rgb6(R16(0x30u + 2u * (id >> 3))), (disp & 0x10u) != 0u ? 16u : 31u);\n"
    "    }\n"
    "    if ((disp & 0x80u) != 0u && (i.y & FOG) != 0u) {\n"
    "        uint fc = R32(0x58u), off = R16(0x5Cu) & 0x7FFFu, stp = 0x400u >> ((disp >> 8) & 15u), fa = (fc >> 16) & 31u, z = uint(min(d, 16777215.0)) >> 9, first = off + stp, dens;\n"
    "        if (z < first) dens = R8(0x60u) & 127u; else if (stp == 0u || z >= off + stp * 32u) dens = R8(0x7Fu) & 127u;\n"
    "        else { uint n = (z - off) / stp - 1u, f = (z - off) % stp; dens = ((R8(0x60u + n) & 127u) * (stp - f) + (R8(0x61u + n) & 127u) * f) / stp; }\n"
    "        if (dens >= 127u) dens = 128u;\n"
    "        uint o = 128u - dens, al = ((z < first ? 31u : fa) * dens + c.a * o) / 128u;\n"
    "        if ((disp & 0x40u) == 0u) c.rgb = (rgb6(fc) * dens + c.rgb * o) / 128u;\n"
    "        c.a = al;\n"
    "    }\n"
    "    O = c;\n"
    "}\n";

/* hires.c's band_compose and host.c's paint. size: DS pixels to the picture's (k * m), m, n, screen; how: filter, colours, softened */
static const char fs_compose[] = HEAD PREC "uniform ivec4 size, how; uniform usampler2D cl, wo, ot, kn, ln, fb, so; layout(location=0) out vec4 O;\n"
    "uvec3 rgb8(uint c) { uvec3 v = uvec3(c & 31u, (c >> 5) & 31u, (c >> 10) & 31u); return v << 3 | v >> 2; }\n"
    "uvec3 bright(uvec3 c, uint mode, uint f) { return mode == 1u ? c + ((255u - c) * f >> 4) : mode == 2u ? c - (c * f >> 4) : c; }\n"
    "uvec3 blend(uvec3 a, uvec3 b, uint ea, uint eb) { return min((a * ea + b * eb) >> 4, uvec3(255u)); }\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy), ds = p / size.x, at = p * size.y / size.x; int scr = size.w;\n"           /* at: in the picture of m */
    "    uvec4 l = texelFetch(ln, ivec2(0, ds.y), 0), l2 = texelFetch(ln, ivec2(1, ds.y), 0); bool hi = l.x != 0u && int(l.y) == scr; uint mm = l.z, mf = l.w;\n"
    "    uvec3 c = hi ? bright(rgb8(texelFetch(wo, ds, 0).r), mm, mf) : texelFetch(fb, ds + ivec2(0, scr * 192), 0).bgr;\n"
    "    if (how.z != 0) c = texelFetch(so, at * 4 / size.y + ivec2(0, scr * 768), 0).bgr;\n"
    "    if (hi) {\n"
    "        uvec4 k = texelFetch(kn, ds, 0); uint sx = (uint(ds.x) + (l2.x | l2.y << 8)) & 511u;\n"
    "        if (k.x != 0u && sx < 256u) {\n"
    "            ivec2 sub = at * size.z / size.y; uvec4 v = texelFetch(cl, ivec2(int(sx) * size.z + sub.x - ds.x * size.z, sub.y), 0);\n"
    "            if (v.a != 0u) {\n"
    "                uvec3 t = v.rgb << 2 | v.rgb >> 4, o = rgb8(texelFetch(ot, ds, 0).r);\n"
    "                if (k.x == 2u) t = v.a < 31u ? blend(t, o, v.a / 2u, 16u - v.a / 2u) : t; else if (k.x == 3u) t = bright(t, 1u, k.y); else if (k.x == 4u) t = bright(t, 2u, k.y);\n"
    "                else if (k.x == 5u) t = blend(o, t, k.y, k.z); else if (k.x == 6u) t = o;\n"
    "                c = bright(t, mm, mf);\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "    if (how.y != 0) c = uvec3(c.r * 208u + c.g * 40u + c.b * 8u, c.r * 20u + c.g * 204u + c.b * 32u, c.r * 24u + c.g * 36u + c.b * 180u) >> 8;\n"
    "    if (how.x == 2 && p.x % size.x == size.x - 1) c = c * 3u >> 2;\n"
    "    if (how.x >= 2 && p.y % size.x == size.x - 1) c = c * (how.x == 2 ? 3u : 2u) >> 2;\n"
    "    O = vec4(vec3(c) / 255.0, 1.0);\n"
    "}\n";

/* ---- effects: a second pass over the finished picture ----
 * at(uv): the picture's colour, with whole pixels kept sharp; uv 0 to 1, from the top left. cell: how far into which DS pixel. */
static const char fs_effect[] = HEAD PREC "uniform sampler2D pic; uniform vec4 to, from; uniform ivec4 opt; layout(location=0) out vec4 O;\n"
    "vec3 panel(vec3 c) { return opt.y == 0 ? c : vec3(dot(c, vec3(.8125, .15625, .03125)), dot(c, vec3(.078125, .796875, .125)), dot(c, vec3(.09375, .140625, .703125))); }\n"
    "vec3 at(vec2 uv) { vec2 p = uv * from.xy, r = max(to.xy / from.xy, 1.0), f = fract(p) - 0.5; p = floor(p) + 0.5 + sign(f) * max(abs(f) - (0.5 - 0.5 / r), 0.0) * r; vec4 t = textureLod(pic, p / from.xy, 0.0); return panel(opt.x != 0 ? t.bgr : t.rgb); }\n"
    "float luma(vec3 c) { return dot(c, vec3(.299, .587, .114)); }\n"
    "vec2 cell(vec2 uv) { return uv * vec2(256.0, 192.0); }\n";
#define DOT "vec2(1.0 / 256.0, 1.0 / 192.0)"
static const char *const fx_body[EF_COUNT] = {
    [EF_LCD] =          /* the gaps between a panel's pixels, and the three colours side by side in each */
    "vec3 effect(vec2 uv) { vec2 p = cell(uv), px = 256.0 / to.xy * vec2(1.0, 0.75), f = fract(p); vec3 c = at(uv); c *= c;\n"
    "  vec2 e = smoothstep(vec2(0.0), vec2(0.10) + px * 0.5, f) * smoothstep(vec2(0.0), vec2(0.10) + px * 0.5, 1.0 - f); float gap = 0.55 + 0.45 * e.x * e.y;\n"
    "  vec3 stripe = 0.86 + 0.24 * cos(6.2831853 * (f.x - vec3(0.18, 0.5, 0.82))); return sqrt(clamp(c * gap * stripe * 1.32, 0.0, 1.0)); }\n",
    [EF_CRT] =
    "vec3 effect(vec2 uv) { vec2 q = uv * 2.0 - 1.0; q *= 1.0 + 0.045 * q.yx * q.yx; vec2 v = q * 0.5 + 0.5; vec2 edge = smoothstep(vec2(0.0), vec2(0.006), v) * smoothstep(vec2(0.0), vec2(0.006), 1.0 - v);\n"
    "  vec2 d = " DOT "; vec3 c = at(v) * 0.6 + (at(v + vec2(d.x * 0.45, 0.0)) + at(v - vec2(d.x * 0.45, 0.0))) * 0.2; c *= c;\n"
    "  vec3 g = vec3(0.0); for (int i = -2; i <= 2; i++) { vec3 t = at(v + vec2(float(i) * 1.6, float(i & 1) * 1.6) * d); g += t * t; } c += g * 0.05;\n"
    "  float y = fract(cell(v).y) - 0.5, wide = 0.22 + 0.16 * luma(c); c *= 1.55 * exp(-y * y / (2.0 * wide * wide));\n"
    "  int m = int(gl_FragCoord.x) % 3; c *= vec3(m == 0 ? 1.15 : 0.85, m == 1 ? 1.15 : 0.85, m == 2 ? 1.15 : 0.85); q *= q; c *= 1.0 - 0.22 * dot(q, q) * 0.5; return sqrt(clamp(c, 0.0, 1.0)) * edge.x * edge.y; }\n",
    [EF_GLOW] =         /* the light around bright things comes ready from the two shaders below */
    "uniform sampler2D glow; vec3 effect(vec2 uv) { return 1.0 - (1.0 - at(uv)) * (1.0 - textureLod(glow, uv, 0.0).rgb * 0.65); }\n",
    [EF_VIVID] =
    "vec3 effect(vec2 uv) { vec3 c = at(uv); c = mix(vec3(luma(c)), c, 1.35); c = clamp(c, 0.0, 1.0); return mix(c, c * c * (3.0 - 2.0 * c), 0.45); }\n",
    [EF_SHARPEN] =
    "vec3 effect(vec2 uv) { vec2 d = 1.0 / to.xy * max(1.0, to.x / from.x); vec3 c = at(uv), n = at(uv - vec2(0.0, d.y)), s = at(uv + vec2(0.0, d.y)), w = at(uv - vec2(d.x, 0.0)), e = at(uv + vec2(d.x, 0.0));\n"
    "  vec3 lo = min(c, min(min(n, s), min(w, e))), hi = max(c, max(max(n, s), max(w, e))); vec3 k = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, 1e-3), 0.0, 1.0)) * -0.19; return clamp((c + (n + s + w + e) * k) / (1.0 + 4.0 * k), 0.0, 1.0); }\n",
    [EF_OLD] =          /* four shades of a green-grey panel */
    "vec3 effect(vec2 uv) { vec2 p = cell(uv), f = fract(p); vec2 u = (floor(p) + 0.5) * " DOT "; float l = pow(luma(at(u)), 0.85) * 3.0, t = fract(dot(mod(floor(p), 2.0), vec2(0.5, 0.75))) - 0.375; float s = clamp(floor(l + 0.5 + t * 0.6), 0.0, 3.0) / 3.0;\n"
    "  vec3 c = mix(vec3(0.16, 0.21, 0.15), vec3(0.73, 0.77, 0.58), s); vec2 e = smoothstep(vec2(0.0), vec2(0.18), f) * smoothstep(vec2(0.0), vec2(0.18), 1.0 - f); return mix(vec3(0.75, 0.78, 0.60), c, 0.80 + 0.20 * e.x * e.y); }\n",
};
#define OURS "#define luma own_luma\n#define cell own_cell\n#define panel own_panel\n"      /* names a player's shader may well use too */
#define OURS_END "\n#undef luma\n#undef cell\n#undef panel\n"
/* the bright parts, shrunk to 256 by 192; then blurred along a row, then along a column. Blurring the large picture itself
 * took two dozen reads for each pixel of the display, too much for an Adreno 740 at 120 pictures a second. */
static const char fs_bright[] =
    "void main() { vec3 g = vec3(0.0); for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { vec4 t = textureLod(pic, (floor(gl_FragCoord.xy) + (vec2(x, y) + 0.5) * 0.25) / to.xy, 0.0); vec3 c = panel(opt.x != 0 ? t.bgr : t.rgb); g += c * smoothstep(0.5, 1.0, luma(c)); }\n"
    "  O = vec4(g / 16.0, 1.0); }\n";
static const char fs_blur[] =
    "void main() { vec3 g = vec3(0.0); float n = 0.0; for (int i = -7; i <= 7; i++) { float w = exp(float(i * i) * -0.045); g += textureLod(pic, (gl_FragCoord.xy + to.zw * float(i)) / to.xy, 0.0).rgb * w; n += w; } O = vec4(g / n, 1.0); }\n";
/* the player's: either effect(uv) as above, or a mainImage as shader sites have it, whose y goes up */
static const char fx_own_site[] = "uniform vec4 clock;\n#define iTime clock.x\n#define iTimeDelta (1.0 / 60.0)\n#define iFrame int(clock.x * 60.0)\n#define iMouse vec4(0.0)\n#define iResolution vec3(to.xy, 1.0)\n#define iChannel0 0\n#define iChannelResolution vec3[1](vec3(from.xy, 1.0))\n"
    "vec4 seen(int c, vec2 uv) { return vec4(at(vec2(uv.x, 1.0 - uv.y)), 1.0); }\nvec4 seen(int c, vec2 uv, float b) { return seen(c, uv); }\n#define texture seen\n#define texture2D seen\n#define at own_at\n" OURS "#line 1\n";
static const char fx_own_plain[] = "uniform vec4 clock;\n#define time clock.x\n" OURS "#line 1\n";
static const char fx_end[] = "\nvoid main() { vec2 uv = gl_FragCoord.xy / to.xy; O = vec4(mix(at(uv), effect(uv), to.z), 1.0); }\n";
static const char fx_end_site[] = OURS_END "#undef at\n#undef texture\n#undef texture2D\nvoid main() { vec2 uv = gl_FragCoord.xy / to.xy; vec4 c = vec4(0.0, 0.0, 0.0, 1.0); mainImage(c, vec2(gl_FragCoord.x, to.y - gl_FragCoord.y)); O = vec4(mix(at(uv), clamp(c.rgb, 0.0, 1.0), to.z), 1.0); }\n";

static GLuint shader(GLenum kind, const char *src, char *why, u32 len) {
    int ok = 0;
    GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &src, 0); glCompileShader(s); glGetShaderiv(s, 0x8B81, &ok);
    if (!ok) { char log[400] = ""; glGetShaderInfoLog(s, sizeof log, 0, log); snprintf(why, len, "%s", log); glDeleteShader(s); return 0; }
    return s;
}
static GLuint program(const char *vs, const char *fs, char *why, u32 len) {
    GLuint v = shader(0x8B31, vs, why, len), f = v ? shader(0x8B30, fs, why, len) : 0;
    if (!f) return 0;
    GLuint p = glCreateProgram(); int ok = 0;
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p); glGetProgramiv(p, 0x8B82, &ok);
    glDeleteShader(v); glDeleteShader(f);
    if (!ok) { char log[400] = ""; glGetProgramInfoLog(p, sizeof log, 0, log); snprintf(why, len, "program: %s", log); return 0; }
    return p;
}
static void sampler(GLuint p, const char *name, int t) { glUniform1i(glGetUniformLocation(p, name), t); }

/* ---- setting up -------------------------------------------------------------------------------------- */
#define RGBA8UI 0x8D7C
#define RG32UI 0x823C
#define R16UI 0x8234
#define R8UI 0x8232
static void storage(Gl *g, int i, GLenum format, int w, int h) {
    if (g->t[i]) glDeleteTextures(1, &g->t[i]);
    glGenTextures(1, &g->t[i]);
    glActiveTexture(0x84C0 + (GLenum)i); glBindTexture(0x0DE1, g->t[i]);
    glTexStorage2D(0x0DE1, 1, format, w, h);
    glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
    glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
}
static void upload(int i, int y, int w, int h, GLenum format, GLenum type, const void *px) { glActiveTexture(0x84C0 + (GLenum)i); glTexSubImage2D(0x0DE1, 0, 0, y, w, h, format, type, px); }

static int is_there(const char *all, const char *name) { size_t n = strlen(name); for (const char *p = all; p && (p = strstr(p, name)); p += n) if (p[n] == ' ' || !p[n]) return 1; return 0; }

static int layer_program(Gl *g, int k, char *why, u32 len) {
    if (g->layer[k].p) return 1;
    if (g->layer[k].bad) return 0;
    char *src = malloc(strlen(layer_kind[k]) + sizeof fs_layer);
    if (!src) return 0;
    strcpy(src, layer_kind[k]); strcat(src, fs_layer);
    GLuint p = g->layer[k].p = program(vs_layer, src, why, len);
    free(src);
    if (!p) { g->layer[k].bad = 1; fprintf(stderr, "graphics chip: layer %d: %s\n", k, why); return 0; }
    glUseProgram(p); sampler(p, "tx", T_TEX); sampler(p, "pl", T_PAL); sampler(p, "sheet", T_SHEET);
    static const char *const names[3] = {"size", "regs", "smoothing"};
    for (int i = 0; i < 3; i++) g->layer[k].at[i] = glGetUniformLocation(p, names[i]);
    return 1;
}
Gl *gl_create(char *why, u32 len) {
    void *h = dlopen("libEGL.so", RTLD_NOW);
    if (!h) h = dlopen("libEGL.so.1", RTLD_NOW);
    snprintf(why, len, "no OpenGL ES library");
    if (!h) return 0;
    P (*get)(const char *) = (P (*)(const char *))dlsym(h, "eglGetProcAddress");
    void *es = dlopen("libGLESv3.so", RTLD_NOW);
    if (!es) es = dlopen("libGLESv2.so.2", RTLD_NOW);
    if (!get) return 0;
#define X(ret, name, ...) if (!(*(void **)&name = dlsym(h, #name)) && !(*(void **)&name = get(#name))) { snprintf(why, len, "no " #name); return 0; }
    EGLFUNCS
#undef X
#define X(ret, name, ...) if (!(es && (*(void **)&name = dlsym(es, #name))) && !(*(void **)&name = get(#name))) { snprintf(why, len, "no " #name); return 0; }
    GLFUNCS
#undef X
    int ext = 1;
#define X(ret, name, ...) if (!(*(void **)&name = get(#name))) ext = 0;
    EXTFUNCS
#undef X
    void *nw = dlopen("libnativewindow.so", RTLD_NOW);
    if (nw) { *(void **)&buffer_keep = dlsym(nw, "AHardwareBuffer_acquire"); *(void **)&buffer_drop = dlsym(nw, "AHardwareBuffer_release"); }

    Gl *g = calloc(1, sizeof *g);
    if (!g) return 0;
    int a, b, n = 0; P cfg = 0;
    g->dpy = eglGetDisplay(0);
    if (!g->dpy || !eglInitialize(g->dpy, &a, &b)) {                        /* a PC without a screen: Mesa's own platform for that */
        P (*platform)(GLenum, P, const int *) = (P (*)(GLenum, P, const int *))get("eglGetPlatformDisplayEXT");
        g->dpy = platform ? platform(0x31DD, 0, 0) : 0;
        if (!g->dpy || !eglInitialize(g->dpy, &a, &b)) { snprintf(why, len, "EGL does not start"); free(g); return 0; }
    }
    eglBindAPI(0x30A0);
    static const int want[] = {0x3040, 0x40, 0x3033, 1, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3038}, bare[] = {0x3040, 0x40, 0x3038}, three[] = {0x3098, 3, 0x3038}, tiny[] = {0x3057, 16, 0x3056, 16, 0x3038};
    if (!eglChooseConfig(g->dpy, want, &cfg, 1, &n) || n < 1) eglChooseConfig(g->dpy, bare, &cfg, 1, &n);
    g->ctx = n > 0 ? eglCreateContext(g->dpy, cfg, 0, three) : 0;
    const char *ee = eglQueryString(g->dpy, 0x3055);
    if (g->ctx && !is_there(ee, "EGL_KHR_surfaceless_context")) g->sur = eglCreatePbufferSurface(g->dpy, cfg, tiny);
    if (!g->ctx || !eglMakeCurrent(g->dpy, g->sur, g->sur, g->ctx)) { snprintf(why, len, "no OpenGL ES 3"); free(g); return 0; }
    const char *e = (const char *)glGetString(0x1F03);
    snprintf(g->name, sizeof g->name, "%s", (const char *)glGetString(0x1F01));
    if (!is_there(e, "GL_EXT_shader_framebuffer_fetch")) { snprintf(why, len, "%s has no shader framebuffer fetch", g->name); free(g); return 0; }
    g->straight = ext && buffer_keep && buffer_drop && is_there(ee, "EGL_ANDROID_native_fence_sync") && is_there(ee, "EGL_ANDROID_get_native_client_buffer") && is_there(e, "GL_OES_EGL_image");
    g->timer = is_there(e, "GL_EXT_disjoint_timer_query");

    if (!layer_program(g, 0, why, len) || !layer_program(g, 1, why, len) || !(g->finish = program(vs_all, fs_finish, why, len)) || !(g->compose = program(vs_all, fs_compose, why, len))) { free(g); return 0; }
    glUseProgram(g->finish); sampler(g->finish, "cl", T_COLOR); sampler(g->finish, "nf", T_INFO);
    g->at_finish[0] = glGetUniformLocation(g->finish, "size"); g->at_finish[1] = glGetUniformLocation(g->finish, "regs");
    glUseProgram(g->compose); sampler(g->compose, "wo", T_WITHOUT); sampler(g->compose, "ot", T_OTHER); sampler(g->compose, "kn", T_KIND); sampler(g->compose, "ln", T_LINES); sampler(g->compose, "fb", T_FB); sampler(g->compose, "so", T_SOFT);
    g->at_compose[0] = glGetUniformLocation(g->compose, "size"); g->at_compose[1] = glGetUniformLocation(g->compose, "how"); g->at_compose[2] = glGetUniformLocation(g->compose, "cl");
    glPixelStorei(0x0CF5, 1);
    storage(g, T_TEX, R8UI, 1024, 512); storage(g, T_PAL, R16UI, 512, 128); storage(g, T_SHEET, 0x8236, SHEET, SHEET); g->sheet = 1;
    storage(g, T_WITHOUT, R16UI, 256, 192); storage(g, T_OTHER, R16UI, 256, 192); storage(g, T_KIND, RGBA8UI, 256, 192);
    storage(g, T_LINES, RGBA8UI, 2, 192); storage(g, T_FB, RGBA8UI, 256, 384); storage(g, T_SOFT, RGBA8UI, 1024, 1536);
    glGenFramebuffers(1, &g->fbo); glGenFramebuffers(1, &g->fbo2); glGenFramebuffers(1, &g->fbocopy); glGenFramebuffers(2, g->fbopic); glGenFramebuffers(2, g->fboglow);
    glGenVertexArrays(1, &g->vao); glGenVertexArrays(1, &g->none); glGenBuffers(1, &g->vbo);
    glBindVertexArray(g->vao); glBindBuffer(0x8892, g->vbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, 0x1406, 0, sizeof(GlVertex), (void *)0);
    for (GLuint i = 1; i < 5; i++) { glEnableVertexAttribArray(i); glVertexAttribPointer(i, 4, 0x1406, 0, sizeof(GlVertex), (void *)(size_t)(8 + 16 * (i - 1))); }
    glEnableVertexAttribArray(5); glVertexAttribIPointer(5, 4, 0x1405, sizeof(GlVertex), (void *)72);
    glEnableVertexAttribArray(6); glVertexAttribIPointer(6, 2, 0x1405, sizeof(GlVertex), (void *)88);
    glGenQueries(NQ, g->q);
    g->first = 1;
    if (glGetError()) { snprintf(why, len, "%s: OpenGL error while setting up", g->name); free(g); return 0; }
    why[0] = 0;
    return g;
}
const char *gl_name(Gl *g) { return g->name; }

/* ---- the chip's time ---- */
static void clock_in(Gl *g) { if (g->timer && g->qn - g->qread < NQ && !g->open) { glBeginQuery(0x88BF, g->q[g->qn % NQ]); g->open = 1; } }
static void clock_out(Gl *g) {
    if (g->open) { glEndQuery(0x88BF); g->open = 0; g->qn++; }
    while (g->qread != g->qn) {
        u32 there = 0, ns = 0;
        glGetQueryObjectuiv(g->q[g->qread % NQ], 0x8867, &there);
        if (!there) break;
        glGetQueryObjectuiv(g->q[g->qread++ % NQ], 0x8866, &ns);
        double t = ns * 1e-6;
        g->sum += t;
    }
}
int gl_straight(Gl *g) { return g->straight; }
/* for a whole picture, both screens of it: asked once after each */
double gl_ms(Gl *g) {
    if (g->painted) { g->ms = g->ms ? g->ms + (g->sum - g->ms) * 0.1 : g->sum; g->sum = 0; g->painted = 0; }       /* what came in since the last one */
    return g->ms;
}

/* ---- the 3D layer ------------------------------------------------------------------------------------ */
static void pages(int t, u32 *have, const u32 *ver, u32 n, int all, const u8 *mem, int w, GLenum type) {
    for (u32 i = 0; i < n;) {
        if (!all && have[i] == ver[i]) { i++; continue; }
        u32 e = i;
        while (e < n && (all || have[e] != ver[e])) { have[e] = ver[e]; e++; }
        upload(t, (int)i, w, (int)(e - i), 0x8D94, type, mem + i * 1024);
        i = e;
    }
}

int gl_no_sheet;
/* Shelves as high as what stands on them: sizes are powers of two, so little is lost. */
u32 gl_texture(Gl *g, const u32 *px, int w, int h, u32 place) {
    int x = 0, y = 0;
    if (gl_no_sheet) return 0;
    if (place) { x = (int)(place >> 1 & 255) * 8; y = (int)(place >> 9 & 255) * 8; }
    else {
        int k = 0, top = g->shelves ? g->shelf[g->shelves - 1].y + g->shelf[g->shelves - 1].h : 0;
        while (k < g->shelves && (g->shelf[k].h != h || g->shelf[k].x + w > SHEET)) k++;
        if (k == g->shelves) {
            if (top + h > SHEET) { g->full = 1; return 0; }
            g->shelf[k].y = top; g->shelf[k].h = h; g->shelf[k].x = 0; g->shelves++;
        }
        x = g->shelf[k].x; y = g->shelf[k].y; g->shelf[k].x += w;
        place = 1u | (u32)x / 8 << 1 | (u32)y / 8 << 9;
    }
    glActiveTexture(0x84C0 + T_SHEET);
    glTexSubImage2D(0x0DE1, 0, x, y, w, h, 0x8D94, 0x1405, px);
    return place;
}
u32 gl_sheet(Gl *g) {
    static int was;
    if (was != gl_no_sheet) { was = gl_no_sheet; g->full = 1; g->cleared = g->layers - 60; }
    g->layers++;
    if (g->full && g->layers - g->cleared > 60) { g->shelves = g->full = 0; g->sheet++; g->cleared = g->layers; }      /* not each time, should one scene have more than fits */
    return g->sheet;
}

int gl_layer(Gl *g, const GlState *s, const GlVertex *v, u32 n) {
    static const GLenum both[2] = {0x8CE0, 0x8CE1};
    int w = 256 * s->n, h = 192 * s->n, more = (s->disp3d & 0xA0) != 0;
    if (g->n != s->n) {
        storage(g, T_COLOR, RGBA8UI, w, h); storage(g, T_INFO, RG32UI, w, h); storage(g, T_COLOR2, RGBA8UI, w, h);
        glBindFramebuffer(0x8D40, g->fbo);
        glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, g->t[T_COLOR], 0); glFramebufferTexture2D(0x8D40, 0x8CE1, 0x0DE1, g->t[T_INFO], 0);
        glDrawBuffers(2, both);
        int ok = glCheckFramebufferStatus(0x8D40) == 0x8CD5;
        glBindFramebuffer(0x8D40, g->fbo2); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, g->t[T_COLOR2], 0);
        if (!ok || glCheckFramebufferStatus(0x8D40) != 0x8CD5) { fprintf(stderr, "graphics chip: no picture of %d by %d\n", w, h); return 0; }
        g->n = s->n;
    }
    pages(T_TEX, g->texver, s->texver, 512, g->first, s->tex, 1024, 0x1401);
    pages(T_PAL, g->palver, s->palver, 128, g->first, s->pal, 512, 0x1403);
    g->first = 0;
    clock_in(g);
    u32 regs[64];
    memcpy(regs, s->regs, 256);
    glViewport(0, 0, w, h);
    int k = s->loose ? 0 : s->textures ? 2 : 1;
    if (!layer_program(g, k, g->fault, sizeof g->fault)) k = 0;
    glUseProgram(g->layer[k].p);
    glUniform4i(g->layer[k].at[0], w, h, (int)s->disp3d, s->n); glUniform4uiv(g->layer[k].at[1], 16, regs); glUniform1i(g->layer[k].at[2], s->textures);
    glBindFramebuffer(0x8D40, g->fbo);
    glInvalidateFramebuffer(0x8D40, 2, both);
    glBindVertexArray(g->vao); glBindBuffer(0x8892, g->vbo);
    glBufferData(0x8892, (long)n * (long)sizeof *v, v, 0x88E0);
    glDrawArrays(4, 0, (int)n);
    if (more) {
        glBindVertexArray(g->none);
        glUseProgram(g->finish);
        glUniform4i(g->at_finish[0], w, h, (int)s->disp3d, s->n); glUniform4uiv(g->at_finish[1], 16, regs);
        glBindFramebuffer(0x8D40, g->fbo2);
        glInvalidateFramebuffer(0x8D40, 1, both);
        glDrawArrays(4, 0, 3);
    }
    g->finished = more;
    clock_out(g);
    glFlush();
    GLenum e = glGetError();
    if (e) { fprintf(stderr, "graphics chip: error %x in the 3D layer\n", e); return 0; }
    return 1;
}

/* ---- the picture ------------------------------------------------------------------------------------ */
void gl_frame(Gl *g, const GlFrame *f) {
    g->f = *f; g->fn = g->n;
    for (int i = 0; i < 256 * 192; i++) { g->keb[4 * i] = f->kind[i]; g->keb[4 * i + 1] = f->ea[i]; g->keb[4 * i + 2] = f->eb[i]; }
    for (int y = 0; y < 192; y++) { g->lines[2 * y] = (u32)f->lines[y] | (u32)f->screen[y] << 8 | (u32)f->mbm[y] << 16 | (u32)f->mbf[y] << 24; g->lines[2 * y + 1] = f->hofs[y]; }
    upload(T_WITHOUT, 0, 256, 192, 0x8D94, 0x1403, f->without); upload(T_OTHER, 0, 256, 192, 0x8D94, 0x1403, f->other);
    upload(T_KIND, 0, 256, 192, 0x8D99, 0x1401, g->keb); upload(T_LINES, 0, 2, 192, 0x8D99, 0x1401, g->lines);
    for (int i = 0; i < 2; i++) { upload(T_FB, 192 * i, 256, 192, 0x8D99, 0x1401, f->fb[i]); if (f->soft[i]) upload(T_SOFT, 768 * i, 1024, 768, 0x8D99, 0x1401, f->soft[i]); }
}

static void forget(Gl *g, int i) {
    if (!g->target[i].b) return;
    glDeleteFramebuffers(1, &g->target[i].fbo); glDeleteTextures(1, &g->target[i].tex);
    eglDestroyImageKHR(g->dpy, g->target[i].image);
    buffer_drop(g->target[i].b);
    memset(&g->target[i], 0, sizeof g->target[i]);
}
void gl_rest(Gl *g) { for (int i = 0; i < NTARGET; i++) forget(g, i); }
/* the framebuffer that is this buffer; 0 when it cannot be one */
static GLuint target(Gl *g, P b) {
    int k = 0;
    for (int i = 0; i < NTARGET; i++) {
        if (g->target[i].b == b) { g->target[i].used = g->paints; return g->target[i].fbo; }
        if (g->target[i].b && g->paints - g->target[i].used > 90) forget(g, i);        /* another size's, or a screen's that is gone */
        if (g->target[i].used < g->target[k].used || !g->target[i].b) k = i;
    }
    forget(g, k);
    static const int keep[] = {0x30D2, 1, 0x3038};
    P client = eglGetNativeClientBufferANDROID(b), image = client ? eglCreateImageKHR(g->dpy, 0, 0x3140, client, keep) : 0;
    if (!image) return 0;
    GLuint t, f;
    glGenTextures(1, &t); glActiveTexture(0x84C0 + T_COPY); glBindTexture(0x0DE1, t);
    glEGLImageTargetTexture2DOES(0x0DE1, image);
    glGenFramebuffers(1, &f); glBindFramebuffer(0x8D40, f); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, t, 0);
    if (glGetError() || glCheckFramebufferStatus(0x8D40) != 0x8CD5) { glDeleteFramebuffers(1, &f); glDeleteTextures(1, &t); eglDestroyImageKHR(g->dpy, image); return 0; }
    buffer_keep(b);
    g->target[k].b = b; g->target[k].image = image; g->target[k].tex = t; g->target[k].fbo = f; g->target[k].used = g->paints;
    return f;
}

void gl_own_effect(Gl *g, const char *source) {
    if (g->fx[EF_OWN].p) glDeleteProgram(g->fx[EF_OWN].p);
    memset(&g->fx[EF_OWN], 0, sizeof g->fx[EF_OWN]);
    free(g->own);
    g->own = source ? strdup(source) : 0;
    g->fault[0] = 0;
}
const char *gl_effect_error(Gl *g) { return g->fault; }
static GLuint glow_program(Gl *g, const char *body) {
    char *src = malloc(sizeof fs_effect + strlen(body) + 1);
    if (!src) return 0;
    strcpy(src, fs_effect); strcat(src, body);
    GLuint p = program(vs_all, src, g->fault, sizeof g->fault);
    free(src);
    if (!p) fprintf(stderr, "glow: %s\n", g->fault);
    return p;
}
static int effect(Gl *g, int k) {
    if (k <= 0 || k >= EF_COUNT || g->fx[k].bad) return 0;
    if (g->fx[k].p) return 1;
    int own = k == EF_OWN, site = own && g->own && strstr(g->own, "mainImage");
    const char *body = own ? g->own : fx_body[k];
    if (!body) { snprintf(g->fault, sizeof g->fault, "no shader file was chosen"); g->fx[k].bad = 1; return 0; }
    char *src = malloc(strlen(body) + sizeof fs_effect + sizeof fx_own_site + sizeof fx_end_site + sizeof fx_end + 8);
    if (!src) return 0;
    strcpy(src, fs_effect);
    if (own) strcat(src, site ? fx_own_site : fx_own_plain);
    strcat(src, body); strcat(src, site ? fx_end_site : fx_end);
    if (k == EF_GLOW && ((!g->bright && !(g->bright = glow_program(g, fs_bright))) || (!g->blur && !(g->blur = glow_program(g, fs_blur))))) { free(src); g->fx[k].bad = 1; return 0; }
    g->fx[k].p = program(vs_all, src, g->fault, sizeof g->fault);
    free(src);
    if (!g->fx[k].p) { g->fx[k].bad = 1; fprintf(stderr, "effect %d: %s\n", k, g->fault); return 0; }
    glUseProgram(g->fx[k].p);
    static const char *const names[3] = {"to", "from", "opt"};
    for (int i = 0; i < 3; i++) g->fx[k].at[i] = glGetUniformLocation(g->fx[k].p, names[i]);
    return 1;
}

static void small_pass(GLuint p, GLuint to, int from, float dx, float dy, int swap, int colours) {
    static const GLenum one = 0x8CE0;
    glBindFramebuffer(0x8D40, to);
    glInvalidateFramebuffer(0x8D40, 1, &one);
    glUseProgram(p);
    sampler(p, "pic", from);
    glUniform4f(glGetUniformLocation(p, "to"), 256, 192, dx, dy); glUniform4i(glGetUniformLocation(p, "opt"), swap, colours, 0, 0);
    glDrawArrays(4, 0, 3);
}
/* T_GLOW from picture i */
static void glow(Gl *g, int i, int swap, int colours) {
    if (!g->t[T_GLOW]) for (int k = 0; k < 2; k++) {
        storage(g, T_GLOW + k, 0x8058, 256, 192);
        glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glBindFramebuffer(0x8D40, g->fboglow[k]); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, g->t[T_GLOW + k], 0);
    }
    glViewport(0, 0, 256, 192);
    glBindVertexArray(g->none);
    small_pass(g->bright, g->fboglow[0], T_PIC0 + i, 0, 0, swap, colours);
    small_pass(g->blur, g->fboglow[1], T_GLOW, 1, 0, 0, 0);
    small_pass(g->blur, g->fboglow[0], T_GLOW2, 0, 1, 0, 0);
}

static void compose(Gl *g, GLuint to, int screen, int size, int filter, int colours) {
    static const GLenum one = 0x8CE0;
    glBindFramebuffer(0x8D40, to);
    glInvalidateFramebuffer(0x8D40, 1, &one);
    glViewport(0, 0, 256 * size, 192 * size);
    glBindVertexArray(g->none);
    glUseProgram(g->compose);
    glUniform1i(g->at_compose[2], g->finished ? T_COLOR2 : T_COLOR);
    glUniform4i(g->at_compose[0], size, g->f.m, g->fn, screen); glUniform4i(g->at_compose[1], filter, colours, g->f.soft[screen] != 0, 0);
    glDrawArrays(4, 0, 3);
}

int gl_effect(Gl *g, int k) { if (!effect(g, k)) return 0; g->fault[0] = 0; return 1; }

int gl_paint(Gl *g, const HiresPaint *p) {
    static const GLenum one = 0x8CE0;
    int fx = p->effect && effect(g, p->effect) ? p->effect : 0, i = p->screen & 1;
    if (!fx && p->px) return 0;                                     /* nothing to do here that the caller can't */
    int w = fx ? p->w : 256 * p->size, h = fx ? p->h : 192 * p->size;
    if (p->fence) *p->fence = -1;
    if ((p->hardware && !g->straight) || (!p->px && !g->f.without) || w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
    g->paints++;
    GLuint to = p->hardware ? target(g, p->hardware) : g->fbocopy;
    if (!to) { g->straight = 0; return 0; }
    if (!p->hardware && (g->cw != w || g->ch != h)) {
        storage(g, T_COPY, 0x8058, w, h);
        glBindFramebuffer(0x8D40, g->fbocopy); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, g->t[T_COPY], 0);
        g->cw = w; g->ch = h;
    }
    clock_in(g);
    if (fx) {
        int scale = p->px ? p->scale : g->f.m;
        if (g->pic[i] != scale) {
            storage(g, T_PIC0 + i, 0x8058, 256 * scale, 192 * scale);
            glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
            glBindFramebuffer(0x8D40, g->fbopic[i]); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, g->t[T_PIC0 + i], 0);
            g->pic[i] = scale;
        }
        if (p->px) upload(T_PIC0 + i, 0, 256 * scale, 192 * scale, 0x1908, 0x1401, p->px);
        else compose(g, g->fbopic[i], i, scale, 0, p->colours);
        if (fx == EF_GLOW) glow(g, i, p->px != 0, p->px && p->colours);
        glBindFramebuffer(0x8D40, to);
        glInvalidateFramebuffer(0x8D40, 1, &one);
        glViewport(0, 0, w, h);
        glBindVertexArray(g->none);
        glUseProgram(g->fx[fx].p);
        sampler(g->fx[fx].p, "pic", T_PIC0 + i);
        glUniform4f(g->fx[fx].at[0], (float)w, (float)h, p->strength, 0); glUniform4f(g->fx[fx].at[1], 256.0f * (float)scale, 192.0f * (float)scale, (float)scale, 0);
        glUniform4i(g->fx[fx].at[2], p->px != 0, p->px && p->colours, 0, 0);
        if (fx == EF_GLOW) sampler(g->fx[fx].p, "glow", T_GLOW);
        if (fx == EF_OWN) glUniform4f(glGetUniformLocation(g->fx[fx].p, "clock"), p->time, 0, 0, 0);
        glDrawArrays(4, 0, 3);
    } else compose(g, to, i, p->size, p->filter, p->colours);
    clock_out(g);
    if (p->hardware) {
        P s = eglCreateSyncKHR(g->dpy, 0x3144, 0);
        glFlush();
        *p->fence = s ? eglDupNativeFenceFDANDROID(g->dpy, s) : -1;
        if (s) eglDestroySyncKHR(g->dpy, s);
        if (*p->fence < 0) glFinish();
    } else {
        glPixelStorei(0x0D02, p->stride);
        glReadPixels(0, 0, w, h, 0x1908, 0x1401, p->out);
    }
    g->painted = 1;
    return !glGetError();
}
