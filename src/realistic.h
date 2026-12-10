// The realistic renderer: the game view drawn in true 3D by OpenGL 3.3 shaders.
// The drawing code is the same as the classic renderer's: every projected point (V2) also carries its world
// position, and the Batch hands the triangles to this renderer instead of drawing them flat. The frame is then
// rendered with sun shadow maps, physically based materials (photo-scanned textures with normal and roughness
// maps), ambient occlusion, sky lighting from an HDR image, aerial haze, bloom and filmic tone mapping.
#pragma once
#include <cstdint>
#include <string>

#include "render.h"

enum GfxQuality { GQ_LOW, GQ_MEDIUM, GQ_HIGH };

struct RealSettings {
    bool on = true;          // realistic graphics (false: the classic renderer)
    int quality = GQ_HIGH;   // shadow map size, anti-aliasing, ambient occlusion
    float exposure = 0.5f;
};
extern RealSettings g_real;

struct RVtx {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    uint8_t r, g, b, a;
    uint8_t tex, emit, flags, pad;
};

bool realInit();            // once, after initTextures(); false = the driver can't, classic only
bool realReady();           // realInit succeeded
std::string realInfo();     // what was loaded (for the log / settings window)

void realBegin(const Camera& cam, int fbw, int fbh);
void realTri(const RVtx* v, bool translucent); // three vertices (tex from v[0].tex)
void realRender();          // renders the collected frame into the default framebuffer
