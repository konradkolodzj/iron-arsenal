// The realistic renderer (see realistic.h). One frame:
//   1. shadow map: the opaque scene seen from the sun (fitted to the part of the map on screen)
//   2. depth pre-pass + screen-space ambient occlusion (half resolution, depth-aware blur)
//   3. main pass into a multisampled HDR target: physically based lighting (sun + sky from an HDR image),
//      photo textures with normal and roughness maps, the sky, then smoke, decals and fire
//   4. bloom (a mip chain), then exposure, filmic tone mapping and a little grading into the window
#include "realistic.h"

#include "gl3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_HDR
#include "stb_image.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

extern GLuint g_tex[TX_COUNT]; // tex.cpp

RealSettings g_real;

// ------------------------------------------------------------------ OpenGL 3.3 functions
#define IA_GL_DEFINE(ret, name, args) PFN_ia_##name ia_##name = nullptr;
IA_GL_FUNCS(IA_GL_DEFINE)
#undef IA_GL_DEFINE

bool loadGL3() {
    bool ok = true;
#define IA_GL_LOAD(ret, name, args)                                    \
    ia_##name = (PFN_ia_##name)glfwGetProcAddress(#name);            \
    if (!ia_##name) ok = false;
    IA_GL_FUNCS(IA_GL_LOAD)
#undef IA_GL_LOAD
    return ok;
}

// ------------------------------------------------------------------ small maths (row-major 4x4)
namespace {
struct M4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float& operator()(int r, int c) { return m[r * 4 + c]; }
    float operator()(int r, int c) const { return m[r * 4 + c]; }
};
M4 mul(const M4& a, const M4& b) {
    M4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a(i, k) * b(k, j);
            r(i, j) = s;
        }
    return r;
}
M4 inverse(const M4& a) {
    const float* m = a.m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    M4 r;
    if (std::fabs(det) < 1e-30f) return r;
    for (int i = 0; i < 16; i++) r.m[i] = inv[i] / det;
    return r;
}
void setM(GLuint prog, const char* name, const M4& m) { glUniformMatrix4fv(glGetUniformLocation(prog, name), 1, GL_TRUE, m.m); }
void set1i(GLuint p, const char* n, int v) { glUniform1i(glGetUniformLocation(p, n), v); }
void set1f(GLuint p, const char* n, float v) { glUniform1f(glGetUniformLocation(p, n), v); }
void set2f(GLuint p, const char* n, float a, float b) { glUniform2f(glGetUniformLocation(p, n), a, b); }
void set3f(GLuint p, const char* n, float a, float b, float c) { glUniform3f(glGetUniformLocation(p, n), a, b, c); }
void set3f(GLuint p, const char* n, P3 v) { glUniform3f(glGetUniformLocation(p, n), v.x, v.y, v.z); }
} // namespace

// ------------------------------------------------------------------ shaders
static const char* SCENE_VS = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aCol;
layout(location = 4) in vec4 aMisc;
uniform mat4 uVP;
out vec3 vPos;
out vec3 vNrm;
out vec2 vUV;
out vec4 vCol;
flat out float vEmit;
flat out float vFlags;
void main() {
    vPos = aPos; vNrm = aNrm; vUV = aUV; vCol = aCol;
    vEmit = floor(aMisc.y * 255.0 + 0.5);
    vFlags = floor(aMisc.z * 255.0 + 0.5);
    gl_Position = uVP * vec4(aPos, 1.0);
}
)GLSL";

static const char* COMMON_FS = R"GLSL(
#version 330 core
uniform vec3 uSH[9];
uniform sampler2D uSky;
uniform float uSkyRot, uSkyScale;
uniform vec3 uFogCol;
uniform float uFogDensity, uFogStart;
uniform vec3 uSunDir, uSunCol;
vec3 shIrr(vec3 n) {
    return max(vec3(0.0),
        uSH[0] * 0.282095 + uSH[1] * 0.488603 * n.y + uSH[2] * 0.488603 * n.z + uSH[3] * 0.488603 * n.x
      + uSH[4] * 1.092548 * n.x * n.y + uSH[5] * 1.092548 * n.y * n.z + uSH[6] * 0.315392 * (3.0 * n.z * n.z - 1.0)
      + uSH[7] * 1.092548 * n.x * n.z + uSH[8] * 0.546274 * (n.x * n.x - n.y * n.y));
}
vec2 equirect(vec3 d) {
    float u = atan(d.y, d.x) * 0.15915494 + 0.5 - uSkyRot;
    float v = acos(clamp(d.z, -1.0, 1.0)) * 0.31830989;
    return vec2(u, v);
}
vec3 skyRad(vec3 d, float lod) { return textureLod(uSky, equirect(d), lod).rgb * uSkyScale; }
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec3 haze(vec3 col, vec3 pos, vec3 eye) {
    float d = length(pos - eye);
    float f = 1.0 - exp(-max(d - uFogStart, 0.0) * uFogDensity);
    vec3 v = normalize(pos - eye);
    vec3 fc = uFogCol + uSunCol * 0.015 * pow(max(dot(v, uSunDir), 0.0), 6.0);
    return mix(col, fc, f);
}
)GLSL";

static const char* SCENE_FS = R"GLSL(
in vec3 vPos;
in vec3 vNrm;
in vec2 vUV;
in vec4 vCol;
flat in float vEmit;
flat in float vFlags;
out vec4 oColor;
uniform sampler2D uClassic, uDiff, uNor, uRough, uAO;
uniform sampler2DShadow uShadow;
uniform int uPhoto, uTriplanar, uAntiTile, uMode, uUseAO;
uniform vec3 uAvgClassic, uInvAvgPhoto;
uniform float uNatural;
uniform float uKeepClassic, uPhotoScale, uWorldScale, uNormalStr, uMetal, uRoughMul, uRoughBase, uSpecMul;
uniform float uSkyLod, uShadowOn, uShadowTexel, uShadowBias;
uniform vec3 uEye;
uniform mat4 uShadowVP;
uniform vec2 uInvScreen;
uniform int uDebug;

vec3 toLin(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
void photo(vec2 uv, out vec3 c, out vec3 t, out float r) {
    c = texture(uDiff, uv).rgb;
    t = texture(uNor, uv).xyz * 2.0 - 1.0;
    r = texture(uRough, uv).r;
}
// two scales mixed by a slow noise: the repeat of a texture over a large field is hard to see
void photoAT(vec2 uv, out vec3 c, out vec3 t, out float r) {
    photo(uv, c, t, r);
    vec3 c2, t2; float r2;
    vec2 uv2 = mat2(0.8, -0.6, 0.6, 0.8) * uv * 0.37 + vec2(0.31, 0.57);
    photo(uv2, c2, t2, r2);
    float b = uAntiTile == 1 ? smoothstep(0.25, 0.75, vnoise(uv * 0.21)) : 0.0;
    c = mix(c, c2, b); t = mix(t, t2, b); r = mix(r, r2, b);
}
vec3 perturb(vec3 N, vec3 tn, vec2 uv) {
    vec3 dp1 = dFdx(vPos), dp2 = dFdy(vPos);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2p = cross(dp2, N), dp1p = cross(N, dp1);
    vec3 T = dp2p * duv1.x + dp1p * duv2.x;
    vec3 B = dp2p * duv1.y + dp1p * duv2.y;
    float im = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-24));
    return normalize(T * im * tn.x + B * im * tn.y + N * tn.z);
}
void triplanar(vec3 p, vec3 n, out vec3 col, out vec3 nw, out float rg) {
    vec3 w = pow(abs(n), vec3(4.0));
    w /= (w.x + w.y + w.z);
    vec3 s = vec3(n.x < 0.0 ? -1.0 : 1.0, n.y < 0.0 ? -1.0 : 1.0, n.z < 0.0 ? -1.0 : 1.0);
    vec3 cx, cy, cz, tx, ty, tz; float rx, ry, rz;
    photo(p.yz * uWorldScale, cx, tx, rx);
    photo(p.xz * uWorldScale, cy, ty, ry);
    photo(p.xy * uWorldScale + vec2(0.37, 0.71), cz, tz, rz);
    float k = uNormalStr;
    vec3 nx = vec3(s.x * tx.z, tx.x * k, tx.y * k);
    vec3 ny = vec3(ty.x * k, s.y * ty.z, ty.y * k);
    vec3 nz = vec3(tz.x * k, tz.y * k, s.z * tz.z);
    col = cx * w.x + cy * w.y + cz * w.z;
    rg = rx * w.x + ry * w.y + rz * w.z;
    nw = normalize(nx * w.x + ny * w.y + nz * w.z);
}
float shadowAt(vec3 p, vec3 ng) {
    if (uShadowOn < 0.5) return 1.0;
    vec4 s = uShadowVP * vec4(p + ng * uShadowTexel * 1.5, 1.0);
    vec3 c = s.xyz / s.w * 0.5 + 0.5;
    if (c.x <= 0.001 || c.x >= 0.999 || c.y <= 0.001 || c.y >= 0.999 || c.z >= 1.0) return 1.0;
    float a = ign(gl_FragCoord.xy) * 6.2831853;
    mat2 r = mat2(cos(a), sin(a), -sin(a), cos(a));
    vec2 pd[12] = vec2[](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
                         vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893),
                         vec2(0.507, 0.064), vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
    float texel = 1.0 / float(textureSize(uShadow, 0).x);
    float sum = 0.0;
    for (int i = 0; i < 12; i++) sum += texture(uShadow, vec3(c.xy + r * pd[i] * texel * 1.6, c.z - uShadowBias));
    float sh = sum / 12.0;
    // fade out at the edge of the shadow map
    vec2 e = min(c.xy, 1.0 - c.xy);
    return mix(1.0, sh, clamp(min(e.x, e.y) * 20.0, 0.0, 1.0));
}
void main() {
    vec4 cl = texture(uClassic, vUV);
    vec4 vc = vCol;
    float alpha = vc.a * cl.a;
    if (vEmit > 0.5) { // fire, flashes, tracers, order markers: their own light
        vec3 e = toLin(vc.rgb * cl.rgb) * (vEmit / 32.0);
        oColor = vec4(haze(e, vPos, uEye), alpha);
        return;
    }
    if (uMode == 0 && alpha < 0.06) discard;
    vec3 ng = normalize(vNrm);
    vec3 N = ng;
    vec3 base;
    float rough = uRoughBase;
    if (uPhoto == 1) {
        vec3 pc, tn; float rg;
        if (uTriplanar == 1 && mod(vFlags, 2.0) > 0.5) {
            triplanar(vPos, ng, pc, N, rg);
        } else {
            vec2 uv = vUV * uPhotoScale;
            photoAT(uv, pc, tn, rg);
            tn.xy *= uNormalStr;
            N = perturb(ng, normalize(tn), uv);
        }
        vec3 intent = vc.rgb * mix(uAvgClassic, cl.rgb, uKeepClassic);
        vec3 tinted = toLin(intent) * pc * uInvAvgPhoto;
        // natural: the photo's own colour at the brightness the game asked for
        const vec3 LW = vec3(0.2126, 0.7152, 0.0722);
        vec3 natural = pc * (dot(toLin(intent), LW) / max(dot(1.0 / uInvAvgPhoto, LW), 1e-4));
        base = mix(tinted, natural, uNatural);
        rough = clamp(rg * uRoughMul, 0.05, 1.0);
    } else {
        base = toLin(vc.rgb * cl.rgb);
    }
    base = mix(vec3(dot(base, vec3(0.2126, 0.7152, 0.0722))), base, 0.85); // the classic palette is bright
    base = clamp(base, 0.0, 0.8);
    vec3 V = normalize(uEye - vPos);
    vec3 L = uSunDir;
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = clamp(dot(N, V), 0.02, 1.0);
    float sh = shadowAt(vPos, ng);
    if (dot(ng, L) <= 0.0 && uMode != 2) sh = 0.0;
    if (uDebug == 1) { oColor = vec4(vec3(sh) * 0.8, 1.0); return; }
    if (uDebug == 2) { vec4 s = uShadowVP * vec4(vPos, 1.0); oColor = vec4(s.xyz / s.w * 0.5 + 0.5, 1.0); return; }
    float ao = 1.0;
    if (uUseAO == 1 && uMode == 0) ao = texture(uAO, gl_FragCoord.xy * uInvScreen).r;
    vec3 col;
    if (uMode == 2) { // smoke, dust, steam and the marks on the ground: soft light, no gloss
        col = base * (shIrr(vec3(0.0, 0.0, 1.0)) + uSunCol * (0.3 + 0.45 * sh)) / 3.14159;
    } else {
        vec3 F0 = mix(vec3(0.04), base, uMetal);
        vec3 H = normalize(L + V);
        float NdotH = max(dot(N, H), 0.0), VdotH = max(dot(V, H), 0.0);
        float a = rough * rough, a2 = a * a;
        float dd = NdotH * NdotH * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159 * dd * dd);
        float k = (rough + 1.0) * (rough + 1.0) / 8.0;
        float G = (NdotL / (NdotL * (1.0 - k) + k)) * (NdotV / (NdotV * (1.0 - k) + k));
        vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
        vec3 spec = D * G * F / max(4.0 * NdotL * NdotV, 1e-4);
        vec3 kd = (1.0 - F) * (1.0 - uMetal);
        vec3 direct = (kd * base / 3.14159 + spec * uSpecMul) * uSunCol * NdotL * sh;
        vec3 irr = shIrr(N);
        vec3 R = reflect(-V, N);
        vec3 pre = skyRad(R, rough * uSkyLod);
        vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
        vec4 r4 = rough * c0 + c1;
        float a004 = min(r4.x * r4.x, exp2(-9.28 * NdotV)) * r4.x + r4.y;
        vec2 AB = vec2(-1.04, 1.04) * a004 + r4.zw;
        float specOcc = ao * mix(0.4, 1.0, sh) * clamp(R.z * 4.0 + 0.6, 0.0, 1.0);
        vec3 ambient = kd * base * irr / 3.14159 * ao + pre * (F0 * AB.x + AB.y) * specOcc * uSpecMul;
        col = direct + ambient;
    }
    oColor = vec4(haze(col, vPos, uEye), alpha);
}
)GLSL";

static const char* DEPTH_VS = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aCol;
layout(location = 4) in vec4 aMisc;
uniform mat4 uVP;
out vec2 vUV;
out float vA;
void main() {
    vUV = aUV;
    vA = aMisc.y > 0.0 ? 0.0 : aCol.a; // glowing things cast no shadow
    gl_Position = uVP * vec4(aPos, 1.0);
}
)GLSL";

static const char* DEPTH_FS = R"GLSL(
#version 330 core
in vec2 vUV;
in float vA;
uniform sampler2D uClassic;
void main() {
    if (texture(uClassic, vUV).a * vA < 0.5) discard;
}
)GLSL";

static const char* FULL_VS = R"GLSL(
#version 330 core
out vec2 vUV;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 1.0, 1.0);
}
)GLSL";

static const char* SKY_FS = R"GLSL(
in vec2 vUV;
out vec4 oColor;
uniform mat4 uInvVP;
uniform vec3 uEye;
void main() {
    vec4 a = uInvVP * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize(a.xyz / a.w - uEye);
    vec3 c = skyRad(dir, 0.0);
    // far away the land and the low sky melt into the haze
    float h = smoothstep(-0.01, 0.16, dir.z);
    vec3 fc = uFogCol + uSunCol * 0.015 * pow(max(dot(dir, uSunDir), 0.0), 6.0);
    oColor = vec4(mix(fc, c, h * 0.85 + 0.15 * step(0.0, dir.z)), 1.0);
}
)GLSL";

static const char* SSAO_FS = R"GLSL(
#version 330 core
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uDepth;
uniform mat4 uProj, uInvProj;
uniform vec2 uTexel;
uniform float uRadius;
uniform vec3 uKernel[16];
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec3 viewPos(vec2 uv) {
    float d = texture(uDepth, uv).r;
    vec4 p = uInvProj * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
void main() {
    float d0 = texture(uDepth, vUV).r;
    if (d0 >= 0.99999) { oColor = vec4(1.0); return; }
    vec3 P = viewPos(vUV);
    vec3 Pr = viewPos(vUV + vec2(uTexel.x, 0.0)), Pl = viewPos(vUV - vec2(uTexel.x, 0.0));
    vec3 Pu = viewPos(vUV + vec2(0.0, uTexel.y)), Pd = viewPos(vUV - vec2(0.0, uTexel.y));
    vec3 dx = abs(Pr.z - P.z) < abs(P.z - Pl.z) ? Pr - P : P - Pl;
    vec3 dy = abs(Pu.z - P.z) < abs(P.z - Pd.z) ? Pu - P : P - Pd;
    vec3 N = normalize(cross(dx, dy));
    float a = ign(gl_FragCoord.xy) * 6.2831853;
    vec3 rv = vec3(cos(a), sin(a), 0.0);
    vec3 T = normalize(rv - N * dot(rv, N));
    vec3 B = cross(N, T);
    float occ = 0.0;
    for (int i = 0; i < 16; i++) {
        vec3 S = P + (T * uKernel[i].x + B * uKernel[i].y + N * uKernel[i].z) * uRadius;
        vec4 o = uProj * vec4(S, 1.0);
        vec2 suv = o.xy / o.w * 0.5 + 0.5;
        float sz = viewPos(suv).z;
        float range = smoothstep(0.0, 1.0, uRadius / max(abs(P.z - sz), 1e-4));
        occ += (sz >= S.z + 0.01 * uRadius ? 1.0 : 0.0) * range;
    }
    float ao = 1.0 - occ / 16.0;
    oColor = vec4(pow(clamp(ao, 0.0, 1.0), 1.6), P.z, 0.0, 1.0);
}
)GLSL";

static const char* BLUR_FS = R"GLSL(
#version 330 core
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uSrc;
uniform vec2 uTexel;
void main() {
    vec2 c = texture(uSrc, vUV).rg;
    float sum = 0.0, wsum = 0.0;
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++) {
            vec2 s = texture(uSrc, vUV + vec2(x, y) * uTexel).rg;
            float w = exp(-abs(s.g - c.g) * 4.0 / max(0.05 * abs(c.g), 0.05));
            sum += s.r * w;
            wsum += w;
        }
    oColor = vec4(sum / max(wsum, 1e-4), 0.0, 0.0, 1.0);
}
)GLSL";

static const char* DOWN_FS = R"GLSL(
#version 330 core
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uSrc;
uniform vec2 uTexel;
uniform int uFirst;
vec3 s(vec2 o) { return texture(uSrc, vUV + o * uTexel).rgb; }
float w(vec3 c) { return 1.0 / (1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722))); }
void main() {
    vec3 a = s(vec2(-2, 2)), b = s(vec2(0, 2)), c = s(vec2(2, 2));
    vec3 d = s(vec2(-2, 0)), e = s(vec2(0, 0)), f = s(vec2(2, 0));
    vec3 g = s(vec2(-2, -2)), h = s(vec2(0, -2)), i = s(vec2(2, -2));
    vec3 j = s(vec2(-1, 1)), k = s(vec2(1, 1)), l = s(vec2(-1, -1)), m = s(vec2(1, -1));
    vec3 r;
    if (uFirst == 1) { // weight by brightness: single bright pixels don't flicker
        vec3 g0 = (a + b + d + e) * 0.25, g1 = (b + c + e + f) * 0.25, g2 = (d + e + g + h) * 0.25, g3 = (e + f + h + i) * 0.25, g4 = (j + k + l + m) * 0.25;
        float w0 = w(g0), w1 = w(g1), w2 = w(g2), w3 = w(g3), w4 = w(g4);
        r = (g0 * w0 * 0.125 + g1 * w1 * 0.125 + g2 * w2 * 0.125 + g3 * w3 * 0.125 + g4 * w4 * 0.5) /
            (w0 * 0.125 + w1 * 0.125 + w2 * 0.125 + w3 * 0.125 + w4 * 0.5);
    } else {
        r = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    }
    oColor = vec4(max(r, vec3(0.0)), 1.0);
}
)GLSL";

static const char* UP_FS = R"GLSL(
#version 330 core
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uSrc;
uniform vec2 uTexel;
void main() {
    vec3 r = texture(uSrc, vUV).rgb * 4.0;
    r += (texture(uSrc, vUV + vec2(-1, 0) * uTexel).rgb + texture(uSrc, vUV + vec2(1, 0) * uTexel).rgb +
          texture(uSrc, vUV + vec2(0, -1) * uTexel).rgb + texture(uSrc, vUV + vec2(0, 1) * uTexel).rgb) * 2.0;
    r += texture(uSrc, vUV + vec2(-1, -1) * uTexel).rgb + texture(uSrc, vUV + vec2(1, -1) * uTexel).rgb +
         texture(uSrc, vUV + vec2(-1, 1) * uTexel).rgb + texture(uSrc, vUV + vec2(1, 1) * uTexel).rgb;
    oColor = vec4(r / 16.0, 1.0);
}
)GLSL";

static const char* FINAL_FS = R"GLSL(
#version 330 core
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uHDR, uBloom;
uniform float uExposure, uBloomStr;
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec3 aces(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
void main() {
    vec3 c = texture(uHDR, vUV).rgb;
    c = mix(c, texture(uBloom, vUV).rgb, uBloomStr);
    c = aces(c * uExposure);
    // a little like the colour film of the time: slightly less saturated, warm highlights
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(l), c, 0.9);
    c *= mix(vec3(0.97, 0.99, 1.03), vec3(1.03, 1.0, 0.96), smoothstep(0.1, 0.8, l));
    vec2 q = vUV - 0.5;
    c *= 1.0 - dot(q, q) * 0.4;
    c = pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
    c += (ign(gl_FragCoord.xy) - 0.5) / 255.0;
    oColor = vec4(c, 1.0);
}
)GLSL";

// ------------------------------------------------------------------ state
namespace {
struct Photo {
    GLuint diff = 0, nor = 0, rough = 0;
    float avg[3] = {0.5f, 0.5f, 0.5f}; // linear
    bool ok = false;
};
// how a classic texture becomes a photo material
struct MatDef {
    int tex;
    const char* slot;  // assets/textures/<slot>_diff.jpg ...
    float uvScale;     // photo repeats per classic uv unit
    float worldScale;  // repeats per tile when mapped by world position (static things)
    float keep;        // how much of the classic texture's pattern stays (windows, camouflage)
    float normalStr;
    float metal;
    float roughMul;
    bool triplanar;    // static geometry may be mapped by world position
    bool antiTile;
};
// A tile is about 4 m. The ground's uv runs 0.25 per tile (gravel 0.5); a mesh's 1.6 per tile.
const MatDef MATS[] = {
    {TX_GRASS, "grass", 6.0f, 1.5f, 0.0f, 1.0f, 0.0f, 1.0f, false, true},
    {TX_YARD, "yard", 6.0f, 1.5f, 0.0f, 1.0f, 0.0f, 1.0f, false, true},
    {TX_MUD, "mud", 5.0f, 1.3f, 0.0f, 1.2f, 0.0f, 0.9f, false, true},
    {TX_GRAVEL, "gravel", 3.0f, 2.5f, 0.0f, 1.2f, 0.0f, 1.0f, true, true},
    {TX_CONCRETE, "concrete", 2.0f, 2.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false},
    {TX_BRICK, "brick", 2.0f, 2.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false},
    {TX_BRICKWIN, "brick", 2.0f, 2.0f, 1.0f, 0.5f, 0.0f, 1.0f, false, false},
    {TX_CORRUGATED, "corrugated", 2.0f, 2.0f, 0.0f, 1.0f, 0.3f, 1.0f, true, false},
    {TX_ROOF, "roof", 2.0f, 2.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false},
    {TX_TILES, "tiles", 2.0f, 2.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false},
    {TX_PLANKS, "planks", 2.0f, 2.0f, 0.0f, 1.0f, 0.0f, 1.0f, true, false},
    {TX_STEEL, "steel", 2.5f, 2.5f, 0.0f, 1.0f, 0.55f, 0.9f, true, false},
    {TX_CAMO_DE, "paint", 2.5f, 2.5f, 1.0f, 0.6f, 0.0f, 0.9f, false, false},
    {TX_GREEN_SU, "paint", 2.5f, 2.5f, 1.0f, 0.6f, 0.0f, 0.9f, false, false},
    {TX_GREY_DE, "paint", 2.5f, 2.5f, 1.0f, 0.6f, 0.0f, 0.9f, false, false},
    {TX_SANDBAG, "sandbag", 4.0f, 4.0f, 0.6f, 1.0f, 0.0f, 1.0f, false, false},
    {TX_CANVAS, "canvas", 3.0f, 3.0f, 0.3f, 0.8f, 0.0f, 1.0f, false, false},
};
// materials without photos: roughness and gloss
float roughFor(int t) {
    switch (t) {
    case TX_GLASS: return 0.08f;
    case TX_TRACK: return 0.55f;
    case TX_RUBBER: case TX_BELT: return 0.75f;
    case TX_LEAVES: case TX_PINE: return 0.7f;
    case TX_CLOTH: case TX_PUFF: case TX_PILE: return 0.95f;
    default: return 0.6f;
    }
}

struct Target { // a framebuffer with one colour texture (and maybe depth)
    GLuint fbo = 0, tex = 0, depth = 0;
    int w = 0, h = 0;
};

struct R {
    bool ready = false, tried = false;
    std::string info;
    GLuint pScene = 0, pDepth = 0, pSky = 0, pSsao = 0, pBlur = 0, pDown = 0, pUp = 0, pFinal = 0;
    GLuint vao = 0, vbo = 0, vaoFull = 0;
    size_t vboBytes = 0;
    Photo photo[TX_COUNT];
    const MatDef* mat[TX_COUNT] = {};
    float classicAvg[TX_COUNT][3];
    GLuint dummyWhite = 0, dummyNormal = 0;
    // sky
    GLuint sky = 0;
    int skyLevels = 1;
    float sh[9][3] = {};
    float skyRot = 0, skyScale = 1;
    P3 sunDir{0.3f, -0.42f, 0.86f};
    float sunCol[3] = {3, 3, 3};
    float fogCol[3] = {0.8f, 0.85f, 0.9f};
    // per frame
    Camera cam;
    int fbw = 0, fbh = 0;
    std::vector<RVtx> opq[TX_COUNT];
    std::vector<RVtx> trn;
    struct Run { int tex; int first, count; };
    std::vector<Run> runs;
    // targets
    int curW = 0, curH = 0, curQ = -1, samples = 0;
    GLuint msFbo = 0, msColor = 0, msDepth = 0;
    Target hdr;        // resolved scene (and the main pass itself without MSAA)
    Target pre;        // depth pre-pass (depth texture)
    Target ao, ao2;    // half resolution
    Target bloom[6];
    int bloomN = 0;
    Target shadow;
    int shadowSize = 0;
    float kernel[16][3];
};
R s_r;

GLuint compileStage(GLenum type, const std::string& src, std::string& log) {
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[4096];
        GLsizei n = 0;
        glGetShaderInfoLog(s, sizeof buf, &n, buf);
        log += std::string(buf, n);
        glDeleteShader(s);
        return 0;
    }
    return s;
}
GLuint makeProgram(const std::string& vs, const std::string& fs, std::string& log) {
    GLuint v = compileStage(GL_VERTEX_SHADER, vs, log), f = compileStage(GL_FRAGMENT_SHADER, fs, log);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) {
        char buf[4096];
        GLsizei n = 0;
        glGetProgramInfoLog(p, sizeof buf, &n, buf);
        log += std::string(buf, n);
        return 0;
    }
    return p;
}

// ---- files
std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf, n);
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    std::string p(buf, n > 0 ? (size_t)n : 0);
#endif
    size_t k = p.find_last_of("/\\");
    return k == std::string::npos ? std::string(".") : p.substr(0, k);
}
bool exists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
std::string assetPath(const std::string& rel) {
    std::string c[3] = {exeDir() + "/assets/" + rel, "assets/" + rel,
#ifdef IA_ASSET_DIR
                        std::string(IA_ASSET_DIR) + "/" + rel
#else
                        ""
#endif
    };
    for (auto& p : c)
        if (!p.empty() && exists(p)) return p;
    return "";
}

float srgbToLin(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

GLuint upload8(const unsigned char* px, int w, int h, int ch, bool srgb, float aniso) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    GLenum fmt = ch == 1 ? GL_RED : (ch == 3 ? GL_RGB : GL_RGBA);
    GLenum ifmt = ch == 1 ? GL_R8 : (srgb ? (ch == 3 ? GL_SRGB8 : GL_SRGB8_ALPHA8) : (ch == 3 ? GL_RGB8 : GL_RGBA8));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, px);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (aniso > 1) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, aniso);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return t;
}

bool loadPhoto(const char* slot, Photo& ph, float aniso) {
    std::string d = assetPath(std::string("textures/") + slot + "_diff.jpg");
    std::string n = assetPath(std::string("textures/") + slot + "_nor.jpg");
    std::string r = assetPath(std::string("textures/") + slot + "_rough.jpg");
    if (d.empty() || n.empty() || r.empty()) return false;
    stbi_set_flip_vertically_on_load(1); // texture t grows upwards in the image, as OpenGL normal maps expect
    int w, h, c;
    unsigned char* px = stbi_load(d.c_str(), &w, &h, &c, 3);
    if (!px) return false;
    double acc[3] = {0, 0, 0};
    long cnt = 0;
    static float lut[256];
    static bool lutOk = false;
    if (!lutOk) { for (int i = 0; i < 256; i++) lut[i] = srgbToLin(i / 255.0f); lutOk = true; }
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4) {
            const unsigned char* p = px + ((size_t)y * w + x) * 3;
            for (int k = 0; k < 3; k++) acc[k] += lut[p[k]];
            cnt++;
        }
    for (int k = 0; k < 3; k++) ph.avg[k] = std::max(0.02f, (float)(acc[k] / std::max(1L, cnt)));
    ph.diff = upload8(px, w, h, 3, true, aniso);
    stbi_image_free(px);
    px = stbi_load(n.c_str(), &w, &h, &c, 3);
    if (!px) return false;
    ph.nor = upload8(px, w, h, 3, false, aniso);
    stbi_image_free(px);
    px = stbi_load(r.c_str(), &w, &h, &c, 1);
    if (!px) return false;
    ph.rough = upload8(px, w, h, 1, false, aniso);
    stbi_image_free(px);
    ph.ok = true;
    return true;
}

// ---- sky: an equirectangular HDR image (z up). Sun found, sky turned so the sun stands where the game's sun
// does, ambient light projected onto 9 spherical harmonics.
void shBasis(P3 d, float* y) {
    y[0] = 0.282095f;
    y[1] = 0.488603f * d.y; y[2] = 0.488603f * d.z; y[3] = 0.488603f * d.x;
    y[4] = 1.092548f * d.x * d.y; y[5] = 1.092548f * d.y * d.z; y[6] = 0.315392f * (3 * d.z * d.z - 1);
    y[7] = 1.092548f * d.x * d.z; y[8] = 0.546274f * (d.x * d.x - d.y * d.y);
}
P3 dirOf(float u, float v) { // equirect (u,v) -> direction, as the shader's equirect() inverse (without the turn)
    float phi = (u - 0.5f) * 2 * PI_F, th = v * PI_F;
    return {std::sin(th) * std::cos(phi), std::sin(th) * std::sin(phi), std::cos(th)};
}

void setupSky(std::vector<float>& img, int W, int H, std::string& info) {
    R& r = s_r;
    // 1. the sun: the brightest spot of a blurred copy
    int bx = 0, by = 0;
    float best = -1;
    for (int y = 0; y < H / 2; y++)
        for (int x = 0; x < W; x++) {
            const float* p = &img[((size_t)y * W + x) * 3];
            float l = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
            if (l > best) { best = l; bx = x; by = y; }
        }
    P3 sunPix = dirOf((bx + 0.5f) / W, (by + 0.5f) / H);
    float sunAz = std::atan2(sunPix.y, sunPix.x), sunEl = std::asin(std::clamp(sunPix.z, -1.0f, 1.0f));
    // the game's sun comes from the upper left of the screen (as the classic renderer's)
    const float wantAz = std::atan2(-0.42f, 0.30f);
    float delta = wantAz - sunAz;
    r.skyRot = delta / (2 * PI_F);
    float el = std::clamp(sunEl, 0.72f, 1.0f); // 41..57 degrees: clear shadows that do not hide the battlefield
    r.sunDir = {std::cos(wantAz) * std::cos(el), std::sin(wantAz) * std::cos(el), std::sin(el)};
    // 2. median sky brightness: what counts as the sun's disc
    std::vector<float> lums;
    for (int y = 0; y < H / 2; y += 2)
        for (int x = 0; x < W; x += 2) {
            const float* p = &img[((size_t)y * W + x) * 3];
            lums.push_back(0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]);
        }
    std::nth_element(lums.begin(), lums.begin() + lums.size() / 2, lums.end());
    float med = std::max(1e-4f, lums[lums.size() / 2]);
    float cap = med * 12.0f;
    // 3. project: the sky (sun clamped) onto SH, the sun's excess into its own irradiance
    double c[9][3] = {};
    double sunE[3] = {0, 0, 0};
    double up[3] = {0, 0, 0};
    double horizon[3] = {0, 0, 0}, horizonW = 0;
    for (int y = 0; y < H; y++) {
        float v = (y + 0.5f) / H;
        float th = v * PI_F;
        float dOmega = (2 * PI_F / W) * (PI_F / H) * std::sin(th);
        for (int x = 0; x < W; x++) {
            float* p = &img[((size_t)y * W + x) * 3];
            P3 d0 = dirOf((x + 0.5f) / W, v);
            // the direction in the game's world (the image turned by delta)
            float ca = std::cos(delta), sa = std::sin(delta);
            P3 d{d0.x * ca - d0.y * sa, d0.x * sa + d0.y * ca, d0.z};
            float l = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
            float k = 1;
            if (l > cap) {
                k = cap / l;
                for (int i = 0; i < 3; i++) sunE[i] += (double)p[i] * (1 - k) * dOmega; // the sun's irradiance, face-on
            }
            float rgb[3] = {p[0] * k, p[1] * k, p[2] * k};
            float yb[9];
            shBasis(d, yb);
            for (int j = 0; j < 9; j++)
                for (int i = 0; i < 3; i++) c[j][i] += rgb[i] * yb[j] * dOmega;
            if (d.z > 0)
                for (int i = 0; i < 3; i++) up[i] += rgb[i] * d.z * dOmega;
            if (d.z > -0.02f && d.z < 0.12f) {
                for (int i = 0; i < 3; i++) horizon[i] += rgb[i];
                horizonW += 1;
            }
        }
    }
    // irradiance: convolve with the clamped cosine (A0 = pi, A1 = 2pi/3, A2 = pi/4)
    const float A[9] = {PI_F, 2 * PI_F / 3, 2 * PI_F / 3, 2 * PI_F / 3, PI_F / 4, PI_F / 4, PI_F / 4, PI_F / 4, PI_F / 4};
    // normalise: the sky lights an upward face with irradiance pi (a white face then reflects 1)
    double upL = 0.2126 * up[0] + 0.7152 * up[1] + 0.0722 * up[2];
    float norm = upL > 1e-6 ? (float)(PI_F / upL) : 1.0f;
    for (int j = 0; j < 9; j++)
        for (int i = 0; i < 3; i++) r.sh[j][i] = (float)(c[j][i] * A[j] * norm);
    r.skyScale = norm;
    double sunL = 0.2126 * sunE[0] + 0.7152 * sunE[1] + 0.0722 * sunE[2];
    float ratio = std::clamp((float)(sunL / std::max(upL, 1e-6)), 6.5f, 9.0f); // the sun face-on vs the sky on an upward face
    float sc[3] = {1, 0.95f, 0.88f};
    if (sunL > 1e-6) for (int i = 0; i < 3; i++) sc[i] = (float)(sunE[i] / sunL);
    float scl = 0.2126f * sc[0] + 0.7152f * sc[1] + 0.0722f * sc[2];
    for (int i = 0; i < 3; i++) r.sunCol[i] = sc[i] / scl * ratio * PI_F;
    for (int i = 0; i < 3; i++) r.fogCol[i] = (horizonW > 0 ? (float)(horizon[i] / horizonW) * norm : 1.0f) * 0.75f;
    char buf[256];
    snprintf(buf, sizeof buf, "sky: sun at %.0f deg (used %.0f), sun/sky %.1f (raw %.1f)\n", sunEl * 57.3f, el * 57.3f, ratio,
             sunL / std::max(upL, 1e-6));
    info += buf;
    // 4. upload with mipmaps (rough reflections read the blurry levels)
    for (auto& f : img) f = std::min(f, cap * 50); // keep the sun's disc but no infinities
    glGenTextures(1, &r.sky);
    glBindTexture(GL_TEXTURE_2D, r.sky);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F, W, H, 0, GL_RGB, GL_FLOAT, img.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    int lv = 1, m = std::max(W, H);
    while (m > 1) { m >>= 1; lv++; }
    r.skyLevels = lv;
}

void proceduralSky(std::vector<float>& img, int& W, int& H) {
    W = 256; H = 128;
    img.assign((size_t)W * H * 3, 0);
    P3 sun = norm3({0.30f, -0.42f, 0.8f});
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            P3 d = dirOf((x + 0.5f) / W, (y + 0.5f) / H);
            float t = std::clamp(d.z, 0.0f, 1.0f);
            float zen[3] = {0.22f, 0.38f, 0.75f}, hor[3] = {0.75f, 0.8f, 0.86f}, gnd[3] = {0.3f, 0.29f, 0.26f};
            float* p = &img[((size_t)y * W + x) * 3];
            for (int i = 0; i < 3; i++) p[i] = d.z >= 0 ? hor[i] + (zen[i] - hor[i]) * std::pow(t, 0.5f) : gnd[i];
            if (dot3(d, sun) > 0.9995f) for (int i = 0; i < 3; i++) p[i] = 3000.0f;
        }
}

void makeTarget(Target& t, int w, int h, GLenum ifmt, GLenum fmt, GLenum type, bool depthTex, bool linear) {
    if (t.fbo) { glDeleteFramebuffers(1, &t.fbo); t.fbo = 0; }
    if (t.tex) { glDeleteTextures(1, &t.tex); t.tex = 0; }
    if (t.depth) { glDeleteRenderbuffers(1, &t.depth); t.depth = 0; }
    t.w = w; t.h = h;
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (depthTex) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, t.tex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    } else {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    }
}

void freeTargets() {
    R& r = s_r;
    if (r.msFbo) { glDeleteFramebuffers(1, &r.msFbo); r.msFbo = 0; }
    if (r.msColor) { glDeleteRenderbuffers(1, &r.msColor); r.msColor = 0; }
    if (r.msDepth) { glDeleteRenderbuffers(1, &r.msDepth); r.msDepth = 0; }
}

bool ensureTargets(int w, int h, int q) {
    R& r = s_r;
    if (w == r.curW && h == r.curH && q == r.curQ) return true;
    r.curW = w; r.curH = h; r.curQ = q;
    freeTargets();
    GLint maxS = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxS);
    r.samples = std::min(q == GQ_HIGH ? 4 : (q == GQ_MEDIUM ? 2 : 0), (int)maxS);
    if (r.samples > 1) {
        glGenFramebuffers(1, &r.msFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, r.msFbo);
        glGenRenderbuffers(1, &r.msColor);
        glBindRenderbuffer(GL_RENDERBUFFER, r.msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, r.samples, GL_RGBA16F, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r.msColor);
        glGenRenderbuffers(1, &r.msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, r.msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, r.samples, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r.msDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { freeTargets(); r.samples = 0; }
    } else r.samples = 0;
    makeTarget(r.hdr, w, h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false, true);
    // the main pass draws straight into it without MSAA: it needs a depth buffer of its own
    glGenRenderbuffers(1, &r.hdr.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, r.hdr.depth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_DEPTH_COMPONENT24, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r.hdr.depth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    makeTarget(r.pre, w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT, true, false);
    int hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    makeTarget(r.ao, hw, hh, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false, true);
    makeTarget(r.ao2, hw, hh, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false, true);
    r.bloomN = 0;
    int bw = w, bh = h;
    for (int i = 0; i < 6; i++) {
        bw = std::max(1, bw / 2); bh = std::max(1, bh / 2);
        makeTarget(r.bloom[i], bw, bh, GL_R11F_G11F_B10F, GL_RGB, GL_FLOAT, false, true);
        r.bloomN++;
        if (bw < 8 || bh < 8) break;
    }
    int ss = q == GQ_HIGH ? 4096 : (q == GQ_MEDIUM ? 2048 : 1536);
    if (ss != r.shadowSize) {
        r.shadowSize = ss;
        makeTarget(r.shadow, ss, ss, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT, true, true);
        glBindTexture(GL_TEXTURE_2D, r.shadow.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}
} // namespace

// ------------------------------------------------------------------ public
bool realReady() { return s_r.ready; }
std::string realInfo() { return s_r.info; }

bool realInit() {
    R& r = s_r;
    if (r.tried) return r.ready;
    r.tried = true;
    const char* ver = (const char*)glGetString(GL_VERSION);
    int major = 0, minor = 0;
    if (ver) sscanf(ver, "%d.%d", &major, &minor);
    r.info = std::string("OpenGL ") + (ver ? ver : "?") + "\n";
    if (major * 10 + minor < 33) { r.info += "realistic graphics need OpenGL 3.3\n"; return false; }
    if (!loadGL3()) { r.info += "an OpenGL 3.3 function is missing\n"; return false; }
    std::string log;
    std::string common = COMMON_FS;
    r.pScene = makeProgram(SCENE_VS, common + SCENE_FS, log);
    r.pDepth = makeProgram(DEPTH_VS, DEPTH_FS, log);
    r.pSky = makeProgram(FULL_VS, common + SKY_FS, log);
    r.pSsao = makeProgram(FULL_VS, SSAO_FS, log);
    r.pBlur = makeProgram(FULL_VS, BLUR_FS, log);
    r.pDown = makeProgram(FULL_VS, DOWN_FS, log);
    r.pUp = makeProgram(FULL_VS, UP_FS, log);
    r.pFinal = makeProgram(FULL_VS, FINAL_FS, log);
    if (!r.pScene || !r.pDepth || !r.pSky || !r.pSsao || !r.pBlur || !r.pDown || !r.pUp || !r.pFinal) {
        r.info += "shader error:\n" + log;
        fprintf(stderr, "%s", r.info.c_str());
        return false;
    }
    // vertex layout
    glGenVertexArrays(1, &r.vao);
    glBindVertexArray(r.vao);
    glGenBuffers(1, &r.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    const GLsizei st = sizeof(RVtx);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void*)offsetof(RVtx, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void*)offsetof(RVtx, nx));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, (void*)offsetof(RVtx, u));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, (void*)offsetof(RVtx, r));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, (void*)offsetof(RVtx, tex));
    glGenVertexArrays(1, &r.vaoFull);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // dummies for materials without photos
    unsigned char white[4] = {255, 255, 255, 255}, flat[4] = {128, 128, 255, 255};
    r.dummyWhite = upload8(white, 1, 1, 4, false, 0);
    r.dummyNormal = upload8(flat, 1, 1, 4, false, 0);
    // the classic textures' average colours (photo materials keep the colour the game meant)
    for (int t = 0; t < TX_COUNT; t++) {
        r.classicAvg[t][0] = r.classicAvg[t][1] = r.classicAvg[t][2] = 1;
        GLint w = 0, h = 0;
        glBindTexture(GL_TEXTURE_2D, g_tex[t]);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
        if (w <= 0 || h <= 0) continue;
        std::vector<unsigned char> px((size_t)w * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        double acc[3] = {0, 0, 0}, wa = 0;
        for (size_t i = 0; i < (size_t)w * h; i++) {
            double a = px[i * 4 + 3] / 255.0;
            for (int k = 0; k < 3; k++) acc[k] += px[i * 4 + k] / 255.0 * a;
            wa += a;
        }
        if (wa > 0) for (int k = 0; k < 3; k++) r.classicAvg[t][k] = (float)(acc[k] / wa);
    }
    // photo materials
    GLfloat maxAniso = 1;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
    float aniso = std::min(8.0f, (float)maxAniso);
    int loaded = 0, wanted = 0;
    for (const MatDef& m : MATS) {
        wanted++;
        // several classic textures share one photo set
        Photo* shared = nullptr;
        for (const MatDef& o : MATS) {
            if (&o == &m) break;
            if (std::strcmp(o.slot, m.slot) == 0 && r.photo[o.tex].ok) { shared = &r.photo[o.tex]; break; }
        }
        if (shared) r.photo[m.tex] = *shared;
        else loadPhoto(m.slot, r.photo[m.tex], aniso);
        if (r.photo[m.tex].ok) { r.mat[m.tex] = &m; loaded++; }
    }
    char buf[128];
    snprintf(buf, sizeof buf, "photo materials: %d of %d\n", loaded, wanted);
    r.info += buf;
    // sky
    std::vector<float> img;
    int W = 0, H = 0;
    std::string sp = assetPath("sky/sky_2k.hdr");
    if (!sp.empty()) {
        stbi_set_flip_vertically_on_load(0);
        int c;
        float* f = stbi_loadf(sp.c_str(), &W, &H, &c, 3);
        if (f) {
            img.assign(f, f + (size_t)W * H * 3);
            stbi_image_free(f);
            r.info += "sky: " + sp + "\n";
        }
    }
    if (img.empty()) { proceduralSky(img, W, H); r.info += "sky: procedural\n"; }
    setupSky(img, W, H, r.info);
    // SSAO kernel: a hemisphere, denser near the centre
    unsigned seed = 12345;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    for (int i = 0; i < 16; i++) {
        P3 v{rnd() * 2 - 1, rnd() * 2 - 1, rnd() * 0.9f + 0.1f};
        v = norm3(v) * rnd();
        float sc = i / 16.0f;
        sc = 0.1f + 0.9f * sc * sc;
        r.kernel[i][0] = v.x * sc; r.kernel[i][1] = v.y * sc; r.kernel[i][2] = v.z * sc;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    r.ready = true;
    fprintf(stderr, "%s", r.info.c_str());
    return true;
}

void realBegin(const Camera& cam, int fbw, int fbh) {
    R& r = s_r;
    r.cam = cam;
    r.fbw = fbw; r.fbh = fbh;
    for (auto& v : r.opq) v.clear();
    r.trn.clear();
    r.runs.clear();
}

void realTri(const RVtx* v, bool translucent) {
    R& r = s_r;
    int t = v[0].tex < TX_COUNT ? v[0].tex : 0;
    if (!translucent) {
        r.opq[t].insert(r.opq[t].end(), v, v + 3);
        return;
    }
    if (r.runs.empty() || r.runs.back().tex != t) r.runs.push_back({t, (int)r.trn.size(), 0});
    r.trn.insert(r.trn.end(), v, v + 3);
    r.runs.back().count += 3;
}

// ------------------------------------------------------------------ the frame
namespace {
void bindTex(int unit, GLuint t) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, t);
}
void fullscreen() {
    glBindVertexArray(s_r.vaoFull);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
// material uniforms + textures of one classic texture id
void bindMaterial(int t) {
    R& r = s_r;
    GLuint p = r.pScene;
    bindTex(0, g_tex[t]);
    const MatDef* m = r.mat[t];
    if (m) {
        const Photo& ph = r.photo[t];
        bindTex(1, ph.diff);
        bindTex(2, ph.nor);
        bindTex(3, ph.rough);
        set1i(p, "uPhoto", 1);
        set1i(p, "uTriplanar", m->triplanar ? 1 : 0);
        set1i(p, "uAntiTile", m->antiTile ? 1 : 0);
        set3f(p, "uAvgClassic", r.classicAvg[t][0], r.classicAvg[t][1], r.classicAvg[t][2]);
        set3f(p, "uInvAvgPhoto", 1 / ph.avg[0], 1 / ph.avg[1], 1 / ph.avg[2]);
        set1f(p, "uKeepClassic", m->keep);
        set1f(p, "uNatural", (t == TX_GRASS || t == TX_YARD) ? 0.3f : (t == TX_MUD || t == TX_GRAVEL) ? 0.3f : 0.0f);
        set1f(p, "uPhotoScale", m->uvScale);
        set1f(p, "uWorldScale", m->worldScale);
        set1f(p, "uNormalStr", m->normalStr);
        set1f(p, "uMetal", m->metal);
        set1f(p, "uRoughMul", m->roughMul);
        set1f(p, "uRoughBase", 0.6f);
        set1f(p, "uSpecMul", 1.0f);
    } else {
        bindTex(1, r.dummyWhite);
        bindTex(2, r.dummyNormal);
        bindTex(3, r.dummyWhite);
        set1i(p, "uPhoto", 0);
        set1f(p, "uMetal", t == TX_TRACK ? 0.4f : 0.0f);
        set1f(p, "uRoughBase", roughFor(t));
        set1f(p, "uSpecMul", t == TX_GLASS ? 1.5f : 1.0f);
    }
}
void setLightUniforms(GLuint p) {
    R& r = s_r;
    glUniform3fv(glGetUniformLocation(p, "uSH"), 9, &r.sh[0][0]);
    set1f(p, "uSkyRot", r.skyRot);
    set1f(p, "uSkyScale", r.skyScale);
    set3f(p, "uFogCol", r.fogCol[0], r.fogCol[1], r.fogCol[2]);
    set1f(p, "uFogDensity", 0.0028f);
    set1f(p, "uFogStart", 45.0f);
    set3f(p, "uSunDir", r.sunDir);
    set3f(p, "uSunCol", r.sunCol[0], r.sunCol[1], r.sunCol[2]);
    set3f(p, "uEye", r.cam.ex, r.cam.ey, r.cam.ez);
}
} // namespace

void realRender() {
    R& r = s_r;
    if (!r.ready) return;
    const Camera& c = r.cam;
    const int W = r.fbw, H = r.fbh;
    if (W <= 0 || H <= 0) return;
    int q = std::clamp(g_real.quality, 0, 2);
    if (!ensureTargets(W, H, q)) return;

    // ---- upload: the opaque buckets one after another, then the translucent runs
    size_t total = r.trn.size();
    for (auto& v : r.opq) total += v.size();
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    size_t bytes = total * sizeof(RVtx);
    glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)std::max<size_t>(bytes, 64), nullptr, GL_STREAM_DRAW); // orphan
    int first[TX_COUNT], count[TX_COUNT];
    size_t off = 0;
    for (int t = 0; t < TX_COUNT; t++) {
        first[t] = (int)(off / sizeof(RVtx));
        count[t] = (int)r.opq[t].size();
        if (count[t]) glBufferSubData(GL_ARRAY_BUFFER, (ptrdiff_t)off, (ptrdiff_t)(count[t] * sizeof(RVtx)), r.opq[t].data());
        off += count[t] * sizeof(RVtx);
    }
    int trnFirst = (int)(off / sizeof(RVtx));
    if (!r.trn.empty()) glBufferSubData(GL_ARRAY_BUFFER, (ptrdiff_t)off, (ptrdiff_t)(r.trn.size() * sizeof(RVtx)), r.trn.data());

    // ---- camera: the same projection as Camera::toScreen, with depth range near..far
    float nearP = std::clamp(c.dist * 0.08f, 0.25f, 4.0f), farP = 1200.0f;
    M4 view;
    {
        P3 R_{c.rx, c.ry, 0}, U{c.ux, c.uy, c.uz}, F{c.fx, c.fy, c.fz}, E{c.ex, c.ey, c.ez};
        float rows[3][3] = {{R_.x, R_.y, R_.z}, {U.x, U.y, U.z}, {-F.x, -F.y, -F.z}};
        for (int i = 0; i < 3; i++) {
            view(i, 0) = rows[i][0]; view(i, 1) = rows[i][1]; view(i, 2) = rows[i][2];
            view(i, 3) = -(rows[i][0] * E.x + rows[i][1] * E.y + rows[i][2] * E.z);
        }
    }
    M4 proj;
    proj.m[0] = 2 * c.focal / c.sw; proj.m[1] = 0; proj.m[2] = -2 * c.ox / c.sw; proj.m[3] = 0;
    proj.m[4] = 0; proj.m[5] = 2 * c.focal / c.sh; proj.m[6] = 2 * c.oy / c.sh; proj.m[7] = 0;
    proj.m[8] = 0; proj.m[9] = 0; proj.m[10] = -(farP + nearP) / (farP - nearP); proj.m[11] = -2 * farP * nearP / (farP - nearP);
    proj.m[12] = 0; proj.m[13] = 0; proj.m[14] = -1; proj.m[15] = 0;
    M4 vp = mul(proj, view);

    // ---- the sun's view: an orthographic box around the ground on screen
    P3 L = r.sunDir, Fw = L * -1.0f;
    P3 Rt = norm3(cross3(Fw, P3{0, 0, 1})), Up = cross3(Rt, Fw);
    float lx0 = 1e9f, lx1 = -1e9f, ly0 = 1e9f, ly1 = -1e9f, lz0 = 1e9f, lz1 = -1e9f;
    {
        float rmax = std::max(30.0f, c.dist * 2.2f);
        float sx[9] = {0, 0.5f, 1, 1, 1, 0.5f, 0, 0, 0.5f}, sy[9] = {0, 0, 0, 0.5f, 1, 1, 1, 0.5f, 0.5f};
        for (int i = 0; i < 9; i++) {
            V2 g = c.toGrid(sx[i] * c.sw, sy[i] * c.sh);
            float dx = g.x - c.tx, dy = g.y - c.ty, d = std::sqrt(dx * dx + dy * dy);
            if (d > rmax) { g.x = c.tx + dx / d * rmax; g.y = c.ty + dy / d * rmax; }
            for (float z : {0.0f, 5.0f}) {
                P3 p{g.x, g.y, z};
                float a = dot3(p, Rt), b = dot3(p, Up), e = dot3(p, Fw);
                lx0 = std::min(lx0, a); lx1 = std::max(lx1, a);
                ly0 = std::min(ly0, b); ly1 = std::max(ly1, b);
                lz0 = std::min(lz0, e); lz1 = std::max(lz1, e);
            }
        }
    }
    float ext = std::max(lx1 - lx0, ly1 - ly0) + 4;
    float texel = ext / r.shadowSize;
    float cx = std::floor((lx0 + lx1) * 0.5f / texel) * texel, cy = std::floor((ly0 + ly1) * 0.5f / texel) * texel;
    lz0 -= 40; lz1 += 5; // casters between the sun and the ground on screen
    M4 lvp;
    float hx = ext * 0.5f;
    lvp(0, 0) = Rt.x / hx; lvp(0, 1) = Rt.y / hx; lvp(0, 2) = Rt.z / hx; lvp(0, 3) = -cx / hx;
    lvp(1, 0) = Up.x / hx; lvp(1, 1) = Up.y / hx; lvp(1, 2) = Up.z / hx; lvp(1, 3) = -cy / hx;
    float dz = lz1 - lz0;
    lvp(2, 0) = 2 * Fw.x / dz; lvp(2, 1) = 2 * Fw.y / dz; lvp(2, 2) = 2 * Fw.z / dz; lvp(2, 3) = -2 * lz0 / dz - 1;
    lvp(3, 0) = 0; lvp(3, 1) = 0; lvp(3, 2) = 0; lvp(3, 3) = 1;

    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(r.vao);

    auto drawOpaque = [&](bool withMaterials) {
        for (int t = 0; t < TX_COUNT; t++) {
            if (!count[t]) continue;
            if (withMaterials) bindMaterial(t);
            else bindTex(0, g_tex[t]);
            glDrawArrays(GL_TRIANGLES, first[t], count[t]);
        }
    };

    // ---- 1. shadow map
    glBindFramebuffer(GL_FRAMEBUFFER, r.shadow.fbo);
    glViewport(0, 0, r.shadowSize, r.shadowSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(r.pDepth);
    set1i(r.pDepth, "uClassic", 0);
    setM(r.pDepth, "uVP", lvp);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    drawOpaque(false);
    glDisable(GL_POLYGON_OFFSET_FILL);

    // ---- 2. depth pre-pass and ambient occlusion
    bool useAO = q >= GQ_MEDIUM;
    if (useAO) {
        glBindFramebuffer(GL_FRAMEBUFFER, r.pre.fbo);
        glViewport(0, 0, W, H);
        glClear(GL_DEPTH_BUFFER_BIT);
        setM(r.pDepth, "uVP", vp);
        glBindVertexArray(r.vao);
        drawOpaque(false);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glBindFramebuffer(GL_FRAMEBUFFER, r.ao.fbo);
        glViewport(0, 0, r.ao.w, r.ao.h);
        glUseProgram(r.pSsao);
        set1i(r.pSsao, "uDepth", 0);
        bindTex(0, r.pre.tex);
        setM(r.pSsao, "uProj", proj);
        setM(r.pSsao, "uInvProj", inverse(proj));
        set2f(r.pSsao, "uTexel", 1.0f / W, 1.0f / H);
        set1f(r.pSsao, "uRadius", 0.55f);
        glUniform3fv(glGetUniformLocation(r.pSsao, "uKernel"), 16, &r.kernel[0][0]);
        fullscreen();
        glBindFramebuffer(GL_FRAMEBUFFER, r.ao2.fbo);
        glUseProgram(r.pBlur);
        set1i(r.pBlur, "uSrc", 0);
        bindTex(0, r.ao.tex);
        set2f(r.pBlur, "uTexel", 1.0f / r.ao.w, 1.0f / r.ao.h);
        fullscreen();
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glBindVertexArray(r.vao);
    }

    // ---- 3. main pass
    glBindFramebuffer(GL_FRAMEBUFFER, r.samples > 1 ? r.msFbo : r.hdr.fbo);
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    GLuint p = r.pScene;
    glUseProgram(p);
    set1i(p, "uClassic", 0); set1i(p, "uDiff", 1); set1i(p, "uNor", 2); set1i(p, "uRough", 3);
    set1i(p, "uShadow", 4); set1i(p, "uAO", 5); set1i(p, "uSky", 6);
    setM(p, "uVP", vp);
    setM(p, "uShadowVP", lvp);
    setLightUniforms(p);
    set1f(p, "uSkyLod", (float)std::max(1, r.skyLevels - 3));
    set1f(p, "uShadowOn", 1.0f);
    set1f(p, "uShadowTexel", texel);
    set1f(p, "uShadowBias", 0.0004f);
    set2f(p, "uInvScreen", 1.0f / W, 1.0f / H);
    set1i(p, "uUseAO", useAO ? 1 : 0);
    bindTex(4, r.shadow.tex);
    bindTex(5, useAO ? r.ao2.tex : r.dummyWhite);
    bindTex(6, r.sky);
    set1i(p, "uMode", 0);
    static int dbg = getenv("IA_RDEBUG") ? atoi(getenv("IA_RDEBUG")) : 0;
    set1i(p, "uDebug", dbg);
    if (r.samples > 1) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    drawOpaque(true);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    // the sky where nothing was drawn
    glDepthMask(GL_FALSE);
    glUseProgram(r.pSky);
    set1i(r.pSky, "uSky", 6);
    setLightUniforms(r.pSky);
    setM(r.pSky, "uInvVP", inverse(vp));
    fullscreen();
    // smoke, decals, fire: back to front as the game ordered them
    glBindVertexArray(r.vao);
    glUseProgram(p);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -2.0f);
    for (auto& run : r.runs) {
        bindMaterial(run.tex);
        set1i(p, "uMode", run.tex == TX_PUFF ? 2 : 1);
        glDrawArrays(GL_TRIANGLES, trnFirst + run.first, run.count);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    if (r.samples > 1) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, r.msFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r.hdr.fbo);
        glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    // ---- 4. bloom
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUseProgram(r.pDown);
    set1i(r.pDown, "uSrc", 0);
    GLuint src = r.hdr.tex;
    int sw = W, sh = H;
    for (int i = 0; i < r.bloomN; i++) {
        glBindFramebuffer(GL_FRAMEBUFFER, r.bloom[i].fbo);
        glViewport(0, 0, r.bloom[i].w, r.bloom[i].h);
        bindTex(0, src);
        set2f(r.pDown, "uTexel", 1.0f / sw, 1.0f / sh);
        set1i(r.pDown, "uFirst", i == 0 ? 1 : 0);
        fullscreen();
        src = r.bloom[i].tex;
        sw = r.bloom[i].w; sh = r.bloom[i].h;
    }
    glUseProgram(r.pUp);
    set1i(r.pUp, "uSrc", 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int i = r.bloomN - 1; i > 0; i--) {
        glBindFramebuffer(GL_FRAMEBUFFER, r.bloom[i - 1].fbo);
        glViewport(0, 0, r.bloom[i - 1].w, r.bloom[i - 1].h);
        bindTex(0, r.bloom[i].tex);
        set2f(r.pUp, "uTexel", 1.0f / r.bloom[i].w, 1.0f / r.bloom[i].h);
        fullscreen();
    }
    glDisable(GL_BLEND);

    // ---- 5. into the window
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, W, H);
    glUseProgram(r.pFinal);
    set1i(r.pFinal, "uHDR", 0);
    set1i(r.pFinal, "uBloom", 1);
    bindTex(0, r.hdr.tex);
    bindTex(1, r.bloomN > 0 ? r.bloom[0].tex : r.hdr.tex);
    set1f(r.pFinal, "uExposure", g_real.exposure);
    set1f(r.pFinal, "uBloomStr", 0.045f);
    fullscreen();

    // ---- leave the fixed-function state the classic 2D drawing and Dear ImGui expect
    for (int u = 6; u >= 0; u--) bindTex(u, 0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
}
