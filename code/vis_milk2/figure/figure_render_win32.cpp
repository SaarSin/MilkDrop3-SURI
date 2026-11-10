// figure_render_win32.cpp
//
// Phase 17 M5: the dancing figure, Direct3D 9 side. See figure_render_win32.h. Ported from phase 16; the vertical
// beat sway is gone (ruling 6) and the placement is dance::FigurePlacement. Win32 / D3D9 code: not part of the
// unit tests.

#include "figure_render_win32.h"

#include <d3dx9.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace {

// c0..c3: world * view * projection, c4..c7: world * view (both transposed for mul(v, M)).
const char kVertexShader[] =
    "float4x4 g_wvp : register(c0);\n"
    "float4x4 g_wv  : register(c4);\n"
    "struct VsOut { float4 pos : POSITION; float3 n : TEXCOORD0; float3 v : TEXCOORD1; };\n"
    "VsOut main(float3 p : POSITION, float3 n : NORMAL) {\n"
    "    VsOut o;\n"
    "    o.pos = mul(float4(p, 1), g_wvp);\n"
    "    o.n   = mul(n, (float3x3)g_wv);\n"
    "    o.v   = -mul(float4(p, 1), g_wv).xyz;\n"   // towards the eye, view space
    "    return o;\n"
    "}\n";

// Neon: a dim body plus a bright rim (Fresnel-like), pixel = colour * (0.15 + 1.2 * rim^2).
// c0.rgb = colour * glow.
const char kPixelShader[] =
    "float4 g_col : register(c0);\n"
    "float4 main(float3 n : TEXCOORD0, float3 v : TEXCOORD1) : COLOR {\n"
    "    float rim = 1 - abs(dot(normalize(n), normalize(v)));\n"
    "    return float4(g_col.rgb * (0.15 + 1.2 * rim * rim), 1);\n"
    "}\n";

// Body: darkens what lies behind the figure (dest * (1 - alpha)), so the preset's lines and waves do not show
// through it. c0.x = alpha (kFigBodyOpacity * glow). Same inputs as the neon shader, so it links to the same
// vertex shader.
const char kBodyPixelShader[] =
    "float4 g_a : register(c0);\n"
    "float4 main(float3 n : TEXCOORD0, float3 v : TEXCOORD1) : COLOR {\n"
    "    return float4(0, 0, 0, g_a.x);\n"
    "}\n";

const DWORD kFvf = D3DFVF_XYZ | D3DFVF_NORMAL;
const UINT  kStride = 6 * sizeof(float);

// Camera. View units: the view's height spans y in [-1, 1] at z = 0 (dance::FigurePlacement). The eye sits on +z
// looking at the origin, at the distance where a vertical field of view of kFovY shows exactly that height.
const float kFovY = D3DX_PI / 6.0f;
// Near / far hug the figure: phase 16 used +-1.5 for a figure of height 1; the placement makes it 2 * kFill = 1.3
// view units tall, so the same margin is 1.5 * 1.3. A tight range keeps the 16-bit depth precise enough to sort
// the figure's own surfaces.
const float kDepthHalf = 1.5f * 2.0f * dance::FigureFrame::kFill;

void SetError(std::wstring* error, const wchar_t* text)
{
    if (error)
        *error = text;
}

bool Compile(const char* src, const char* profile, LPD3DXBUFFER* code, std::wstring* error)
{
    LPD3DXBUFFER errs = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile,
                                   D3DXSHADER_OPTIMIZATION_LEVEL3, code, &errs, NULL);
    if (errs)
        errs->Release();
    if (FAILED(hr) || !*code) {
        if (*code) {
            (*code)->Release();
            *code = NULL;
        }
        SetError(error, profile[0] == 'v' ? L"shader compile failed (vs_2_0)" : L"shader compile failed (ps_2_0)");
        return false;
    }
    return true;
}

template <class T> void SafeRel(T*& p)
{
    if (p) { p->Release(); p = NULL; }
}

bool Finite(float v)
{
    return v == v && v - v == 0.0f;   // false for NaN and +-inf
}

}  // namespace

FigureRenderer::FigureRenderer()
    : m_vb(NULL), m_ib(NULL), m_vs(NULL), m_ps(NULL), m_psBody(NULL), m_depth(NULL), m_hasMesh(false), m_numVerts(0),
      m_numTris(0)
{
    m_place.scale = 1.0f;
    m_place.offset[0] = m_place.offset[1] = m_place.offset[2] = 0.0f;
}

FigureRenderer::~FigureRenderer()
{
    Release();
}

void FigureRenderer::Release()
{
    SafeRel(m_vb);
    SafeRel(m_ib);
    SafeRel(m_vs);
    SafeRel(m_ps);
    SafeRel(m_psBody);
    SafeRel(m_depth);
    m_hasMesh = false;
    m_numVerts = m_numTris = 0;
}

bool FigureRenderer::MakeDepth(LPDIRECT3DDEVICE9 dev, const D3DSURFACE_DESC& rt)
{
    SafeRel(m_depth);
    if (FAILED(dev->CreateDepthStencilSurface(rt.Width, rt.Height, D3DFMT_D16, rt.MultiSampleType,
                                              rt.MultiSampleQuality, TRUE, &m_depth, NULL)) || !m_depth) {
        m_depth = NULL;
        return false;
    }
    return true;
}

bool FigureRenderer::Init(LPDIRECT3DDEVICE9 dev, const dance::FigureModel& m, const dance::FigurePlacement& p,
                          std::wstring* error)
{
    Release();
    if (!dev || m.vertices.empty() || m.indices.size() < 3) {
        SetError(error, L"nothing to draw");
        return false;
    }
    if (!(Finite(p.scale) && p.scale > 0.0f && Finite(p.offset[0]) && Finite(p.offset[1]) && Finite(p.offset[2]))) {
        SetError(error, L"bad model placement");
        return false;
    }
    const UINT nv = (UINT)m.vertices.size();
    const UINT ni = (UINT)(m.indices.size() / 3 * 3);

    // shaders
    LPD3DXBUFFER vsCode = NULL, psCode = NULL, bodyCode = NULL;
    bool ok = Compile(kVertexShader, "vs_2_0", &vsCode, error) && Compile(kPixelShader, "ps_2_0", &psCode, error) &&
              Compile(kBodyPixelShader, "ps_2_0", &bodyCode, error);
    if (ok && (FAILED(dev->CreateVertexShader((const DWORD*)vsCode->GetBufferPointer(), &m_vs)) || !m_vs)) {
        m_vs = NULL;
        SetError(error, L"can't create the vertex shader");
        ok = false;
    }
    if (ok && (FAILED(dev->CreatePixelShader((const DWORD*)psCode->GetBufferPointer(), &m_ps)) || !m_ps)) {
        m_ps = NULL;
        SetError(error, L"can't create the pixel shader");
        ok = false;
    }
    if (ok && (FAILED(dev->CreatePixelShader((const DWORD*)bodyCode->GetBufferPointer(), &m_psBody)) || !m_psBody)) {
        m_psBody = NULL;
        SetError(error, L"can't create the pixel shader");
        ok = false;
    }
    SafeRel(vsCode);
    SafeRel(psCode);
    SafeRel(bodyCode);

    // static index buffer (16-bit when the vertex count allows it)
    const bool idx16 = nv <= 65535;
    if (ok) {
        UINT bytes = ni * (idx16 ? 2 : 4);
        void* dst = NULL;
        if (FAILED(dev->CreateIndexBuffer(bytes, D3DUSAGE_WRITEONLY, idx16 ? D3DFMT_INDEX16 : D3DFMT_INDEX32,
                                          D3DPOOL_MANAGED, &m_ib, NULL)) || !m_ib) {
            m_ib = NULL;
            SetError(error, L"can't create the index buffer");
            ok = false;
        } else if (FAILED(m_ib->Lock(0, 0, &dst, 0)) || !dst) {
            SetError(error, L"can't create the index buffer");
            ok = false;
        } else {
            for (UINT i = 0; i < ni; i++) {
                uint32_t v = m.indices[i] < nv ? m.indices[i] : 0;
                if (idx16) ((uint16_t*)dst)[i] = (uint16_t)v;
                else       ((uint32_t*)dst)[i] = v;
            }
            m_ib->Unlock();
        }
    }

    // dynamic vertex buffer: position + normal, rewritten every step
    if (ok && (FAILED(dev->CreateVertexBuffer(nv * kStride, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, kFvf,
                                             D3DPOOL_DEFAULT, &m_vb, NULL)) || !m_vb)) {
        m_vb = NULL;
        SetError(error, L"can't create the vertex buffer");
        ok = false;
    }

    // own depth surface like the back buffer (size and multisampling). The render device does have a D24X8 auto
    // depth buffer; the figure uses its own D16 so it never depends on or disturbs it (Draw binds it only for the
    // figure and puts the device's one back). Draw re-makes it if the target differs.
    if (ok) {
        LPDIRECT3DSURFACE9 bb = NULL;
        D3DSURFACE_DESC bd;
        ok = SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb && SUCCEEDED(bb->GetDesc(&bd)) &&
             MakeDepth(dev, bd);
        SafeRel(bb);
        if (!ok)
            SetError(error, L"can't create the depth surface");
    }

    if (!ok) {
        Release();
        return false;
    }

    m_numVerts = nv;
    m_numTris = ni / 3;
    m_place = p;
    return true;
}

bool FigureRenderer::Upload(LPDIRECT3DDEVICE9 dev, const std::vector<float>& pos, const std::vector<float>& nrm)
{
    m_hasMesh = false;
    if (!dev || !Ready() || pos.size() < (size_t)m_numVerts * 3 || nrm.size() < (size_t)m_numVerts * 3)
        return false;
    float* dst = NULL;
    if (FAILED(m_vb->Lock(0, 0, (void**)&dst, D3DLOCK_DISCARD)) || !dst)
        return false;
    for (UINT v = 0; v < m_numVerts; v++) {
        dst[v * 6 + 0] = pos[v * 3 + 0];
        dst[v * 6 + 1] = pos[v * 3 + 1];
        dst[v * 6 + 2] = pos[v * 3 + 2];
        dst[v * 6 + 3] = nrm[v * 3 + 0];
        dst[v * 6 + 4] = nrm[v * 3 + 1];
        dst[v * 6 + 5] = nrm[v * 3 + 2];
    }
    m_vb->Unlock();
    m_hasMesh = true;
    return true;
}

void FigureRenderer::Draw(LPDIRECT3DDEVICE9 dev, const RECT& view, float yaw, const float colour[3], float glow)
{
    if (!dev || !Ready() || !m_hasMesh || !colour || view.right <= view.left || view.bottom <= view.top)
        return;

    // the depth surface must match the current target (size >= target, same multisampling)
    LPDIRECT3DSURFACE9 rt = NULL;
    D3DSURFACE_DESC rd, dd;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt)
        return;
    const bool rtOk = SUCCEEDED(rt->GetDesc(&rd));
    SafeRel(rt);
    if (!rtOk)
        return;
    if (!m_depth || FAILED(m_depth->GetDesc(&dd)) || dd.Width < rd.Width || dd.Height < rd.Height ||
        dd.MultiSampleType != rd.MultiSampleType || dd.MultiSampleQuality != rd.MultiSampleQuality) {
        if (!MakeDepth(dev, rd))
            return;   // no depth surface: skip the figure this frame (tried again next frame)
    }

    // the visible part of the target; the figure is framed to it
    D3DVIEWPORT9 vp;
    vp.X = (DWORD)(view.left > 0 ? view.left : 0);
    vp.Y = (DWORD)(view.top > 0 ? view.top : 0);
    const LONG right = view.right < (LONG)rd.Width ? view.right : (LONG)rd.Width;
    const LONG bottom = view.bottom < (LONG)rd.Height ? view.bottom : (LONG)rd.Height;
    if (right <= (LONG)vp.X || bottom <= (LONG)vp.Y)
        return;
    vp.Width = (DWORD)(right - (LONG)vp.X);
    vp.Height = (DWORD)(bottom - (LONG)vp.Y);
    vp.MinZ = 0.0f;
    vp.MaxZ = 1.0f;
    float aspect = vp.Width / (float)vp.Height;
    if (!(aspect > 0.05f && aspect < 20.0f))
        aspect = 1.0f;

    // world: v = p * scale + offset (the placement, fixed at load), then the yaw about the vertical axis through
    // the origin (0 = facing the camera). The camera shows y in [-1, 1] at z = 0, so the placement's 65 % height and
    // 12 % feet line hold on screen.
    const float dist = 1.0f / tanf(0.5f * kFovY);
    D3DXMATRIX mS, mT, mR, world, mView, proj, wv, wvp;
    D3DXMatrixScaling(&mS, m_place.scale, m_place.scale, m_place.scale);
    D3DXMatrixTranslation(&mT, m_place.offset[0], m_place.offset[1], m_place.offset[2]);
    D3DXMatrixRotationY(&mR, Finite(yaw) ? yaw : 0.0f);
    world = mS * mT * mR;
    D3DXVECTOR3 eye(0.0f, 0.0f, dist), at(0.0f, 0.0f, 0.0f), up(0.0f, 1.0f, 0.0f);
    D3DXMatrixLookAtRH(&mView, &eye, &at, &up);   // glTF is right-handed, y up, facing +z
    D3DXMatrixPerspectiveFovRH(&proj, kFovY, aspect, dist - kDepthHalf, dist + kDepthHalf);
    wv = world * mView;
    wvp = wv * proj;
    D3DXMATRIX cs[2];
    D3DXMatrixTranspose(&cs[0], &wvp);
    D3DXMatrixTranspose(&cs[1], &wv);
    if (!(glow > 0.0f)) glow = 0.0f;   // also NaN
    if (glow > 1.0f) glow = 1.0f;
    float c[3];
    for (int i = 0; i < 3; i++)
        c[i] = (colour[i] > 0.0f) ? (colour[i] < 1.0f ? colour[i] : 1.0f) : 0.0f;   // also NaN
    const float col[4] = { c[0] * glow, c[1] * glow, c[2] * glow, 1.0f };
    const float bodyA[4] = { kFigBodyOpacity * glow, 0.0f, 0.0f, 0.0f };

    // ---- save the state this draw changes ------------------------------------------------------------------------
    static const D3DRENDERSTATETYPE kStates[] = {
        D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND,
        D3DRS_BLENDOP, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_CULLMODE, D3DRS_COLORWRITEENABLE, D3DRS_ALPHATESTENABLE,
        D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_FILLMODE, D3DRS_SRGBWRITEENABLE,
        D3DRS_CLIPPLANEENABLE, D3DRS_LIGHTING,
    };
    const int kNumStates = sizeof(kStates) / sizeof(kStates[0]);
    DWORD oldStates[kNumStates];
    for (int i = 0; i < kNumStates; i++)
        if (FAILED(dev->GetRenderState(kStates[i], &oldStates[i])))
            oldStates[i] = 0xFFFFFFFF;   // unknown: left as this draw sets it
    LPDIRECT3DSURFACE9 oldDepth = NULL;
    if (FAILED(dev->GetDepthStencilSurface(&oldDepth)))
        oldDepth = NULL;   // none bound (D3DERR_NOTFOUND)
    D3DVIEWPORT9 oldVp;
    const bool vpOk = SUCCEEDED(dev->GetViewport(&oldVp));
    LPDIRECT3DVERTEXSHADER9 oldVs = NULL;
    LPDIRECT3DPIXELSHADER9 oldPs = NULL;
    LPDIRECT3DVERTEXDECLARATION9 oldDecl = NULL;
    LPDIRECT3DVERTEXBUFFER9 oldVb = NULL;
    LPDIRECT3DINDEXBUFFER9 oldIb = NULL;
    DWORD oldFvf = 0;
    UINT oldOffset = 0, oldStride = 0;
    float oldVsConst[8 * 4], oldPsConst[4];
    dev->GetVertexShader(&oldVs);
    dev->GetPixelShader(&oldPs);
    dev->GetVertexDeclaration(&oldDecl);
    dev->GetFVF(&oldFvf);
    dev->GetStreamSource(0, &oldVb, &oldOffset, &oldStride);
    dev->GetIndices(&oldIb);
    const bool vsConstOk = SUCCEEDED(dev->GetVertexShaderConstantF(0, oldVsConst, 8));
    const bool psConstOk = SUCCEEDED(dev->GetPixelShaderConstantF(0, oldPsConst, 1));

    // ---- draw ----------------------------------------------------------------------------------------------------
    dev->SetDepthStencilSurface(m_depth);
    dev->SetViewport(&vp);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);   // before Clear: a scissor rect would also clip the clear
    dev->Clear(0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);   // the viewport only
    dev->SetVertexShader(m_vs);
    dev->SetPixelShader(m_ps);
    dev->SetFVF(kFvf);
    dev->SetStreamSource(0, m_vb, 0, kStride);
    dev->SetIndices(m_ib);
    dev->SetVertexShaderConstantF(0, (const float*)cs, 8);
    dev->SetPixelShaderConstantF(0, col, 1);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);

    // pass 1: depth only, so the figure hides its own back side (additive colour can't)
    dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, m_numVerts, 0, m_numTris);

    // pass 2: the body. Darkens the frame where the figure's front surface is (depth from pass 1, LESSEQUAL), so
    // the preset's lines and waves are hidden behind it instead of showing through
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,
                        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetPixelShader(m_psBody);
    dev->SetPixelShaderConstantF(0, bodyA, 1);
    dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, m_numVerts, 0, m_numTris);

    // pass 3: the neon colour, added on top where the surface is in front
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    dev->SetPixelShader(m_ps);
    dev->SetPixelShaderConstantF(0, col, 1);
    dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, m_numVerts, 0, m_numTris);

    // ---- restore -------------------------------------------------------------------------------------------------
    for (int i = 0; i < kNumStates; i++)
        if (oldStates[i] != 0xFFFFFFFF)
            dev->SetRenderState(kStates[i], oldStates[i]);
    dev->SetDepthStencilSurface(oldDepth);   // before the viewport: setting a surface does not reset it
    SafeRel(oldDepth);
    if (vpOk)
        dev->SetViewport(&oldVp);
    if (vsConstOk) dev->SetVertexShaderConstantF(0, oldVsConst, 8);
    if (psConstOk) dev->SetPixelShaderConstantF(0, oldPsConst, 1);
    dev->SetVertexShader(oldVs);
    dev->SetPixelShader(oldPs);
    if (oldDecl)
        dev->SetVertexDeclaration(oldDecl);
    if (oldFvf)
        dev->SetFVF(oldFvf);
    dev->SetStreamSource(0, oldVb, oldOffset, oldStride);
    dev->SetIndices(oldIb);
    SafeRel(oldVs);
    SafeRel(oldPs);
    SafeRel(oldDecl);
    SafeRel(oldVb);
    SafeRel(oldIb);
}
