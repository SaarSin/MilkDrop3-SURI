// figure_render_win32.h
//
// Phase 17 M5: the dancing figure, Direct3D 9 side. Owns the GPU resources and draws the skinned mesh as a neon
// figure on top of the finished frame (the back buffer, after the preset's composite pass), with its own depth
// surface. Ported from phase 16 (figure_render_win32.*) without the vertical beat sway; the placement comes from
// dance::PlaceFigure (fixed at load, ruling 26). Win32 / D3D9 code: not part of the unit tests. The pure parts
// live in figure_model.*, figure_motion.* and figure_session.*.
#pragma once

#include <windows.h>
#include <d3d9.h>
#include <string>
#include <vector>
#include "figure_model.h"
#include "figure_motion.h"

// How much the figure's body hides the preset behind it (0 = see-through, 1 = black). The neon edge is added on
// top. Tuning value.
const float kFigBodyOpacity = 0.85f;

class FigureRenderer {   // global namespace, as in phase 16
public:
    FigureRenderer();
    ~FigureRenderer();

    // Static IB, dynamic VB (D3DPOOL_DEFAULT, written with D3DLOCK_DISCARD), vs_2_0/ps_2_0 shaders
    // (D3DXCompileShader) and a D3DFMT_D16 depth surface matching the back buffer (size and multisampling).
    // p is the model's placement (dance::PlaceFigure). On failure releases everything and returns false with a
    // short English reason in *error (shown as "Figure: <reason>"); error may be NULL.
    bool Init(LPDIRECT3DDEVICE9 dev, const dance::FigureModel& m, const dance::FigurePlacement& p, std::wstring* error);
    // Releases every D3D object (call from CleanUpMyDX9Stuff, before a device reset, and when the figure is
    // turned off).
    void Release();
    bool Ready() const { return m_vb != NULL; }

    // Writes the skinned mesh (pos / nrm: 3 floats per vertex, model units) to the VB. Call after each skin; the
    // VB is empty again after Init (device reset), see HasMesh.
    bool Upload(LPDIRECT3DDEVICE9 dev, const std::vector<float>& pos, const std::vector<float>& nrm);
    bool HasMesh() const { return m_hasMesh; }

    // Draws the last uploaded mesh into the current render target, inside `view` (the visible part of the target,
    // in pixels; the aspect comes from it). yaw = turn about the vertical axis in radians, 0 = facing the camera
    // (dance::FigureYaw); colour = neon colour (dance::FigureNeonColour); glow = brightness multiplier (0..1,
    // fade-in). Passes: depth, body (darkens the frame behind the figure by kFigBodyOpacity * glow), neon.
    // Restores every state it changes, including the depth surface and the viewport.
    void Draw(LPDIRECT3DDEVICE9 dev, const RECT& view, float yaw, const float colour[3], float glow);

private:
    FigureRenderer(const FigureRenderer&) = delete;
    FigureRenderer& operator=(const FigureRenderer&) = delete;

    bool MakeDepth(LPDIRECT3DDEVICE9 dev, const D3DSURFACE_DESC& rt);   // D16 like rt (size, MSAA)

    LPDIRECT3DVERTEXBUFFER9 m_vb;
    LPDIRECT3DINDEXBUFFER9  m_ib;
    LPDIRECT3DVERTEXSHADER9 m_vs;
    LPDIRECT3DPIXELSHADER9  m_ps;       // neon
    LPDIRECT3DPIXELSHADER9  m_psBody;   // body (occlusion)
    LPDIRECT3DSURFACE9      m_depth;
    bool  m_hasMesh;
    UINT  m_numVerts, m_numTris;
    dance::FigurePlacement m_place;     // model units -> view units (the view height spans y in [-1, 1])
};
