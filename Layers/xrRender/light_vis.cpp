#include "StdAfx.h"
#include "light.h"
#include "QueryHelper.h"
#include "../../xrEngine/cl_intersect.h"
#if defined(USE_DX11) && RENDER == R_R4
#include "../xrRenderPC_R4/LocalLightDebug.h"
#include "../xrRenderPC_R4/Dlss/DlssIntegration.h"
#endif

const u32 delay_small_min = 1;
const u32 delay_small_max = 3;
const u32 delay_large_min = 10;
const u32 delay_large_max = 20;

#if defined(USE_DX11) && RENDER == R_R4
const u32 hidden_confirmations = 16;
static bool view_unchanged(const Fmatrix& a, const Fmatrix& b)
{
    const float* x = &a._11;
    const float* y = &b._11;
    for (u32 i = 0; i < 16; ++i)
        if (_abs(x[i] - y[i]) > (i >= 12 && i < 15 ? 1e-3f : 1e-4f))
            return false;
    return true;
}

bool light::vis_query_current() const
{
    return vis.query_view_valid &&
        view_unchanged(vis.query_view, Device.mView) &&
        !memcmp(&vis.query_world, &m_xform, sizeof(Fmatrix)) &&
        _abs(vis.query_parameters.x - Device.mProject._11) < .001f &&
        _abs(vis.query_parameters.y - Device.mProject._22) < .001f &&
        vis.query_parameters.z == float(RenderScreenWidth()) &&
        vis.query_parameters.w == float(RenderScreenHeight()) &&
        vis.query_svp == Device.m_SecondViewport.IsSVPFrame();
}
#endif

void light::vis_prepare()
{
    if (int(indirect_photons) != ps_r2_GI_photons)
        gi_generate();

    if (!flags.bActive)
    {
        vis.visible = false;
        vis.pending = false;
        return;
    }

    
    if (flags.type == IRender_Light::POINT || flags.type == IRender_Light::SPOT || !flags.bOccq || flags.bHudMode)
    {
        vis.visible = true;
        vis.pending = false;
#if defined(USE_DX11) && RENDER == R_R4
        vis.hidden_streak = 0;
#endif
        return;
    }

    u32 frame = Device.dwFrame;
    if (frame < vis.frame2test) return;

    bool skiptest = false;
    if (ps_r2_ls_flags.test(R2FLAG_EXP_DONT_TEST_UNSHADOWED) && !flags.bShadow) skiptest = true;
    if (ps_r2_ls_flags.test(R2FLAG_EXP_DONT_TEST_SHADOWED) && flags.bShadow) skiptest = true;

    vis.distance = Device.vCameraPosition.distance_to(SpatialComponent->spatial.sphere.P);
    if (skiptest || vis.distance <= (SpatialComponent->spatial.sphere.R * 1.5f)) 
    {
        vis.visible = true;
        vis.pending = false;
        vis.frame2test = frame + ::Random.randI(delay_small_min, delay_small_max);
        return;
    }

    if (vis.pending) return;

    vis.pending = true;
    RCache.set_xform_world(m_xform);
    CHK_DX(BeginQuery(vis.Q));
    
    if ((flags.type == IRender_Light::SPOT) && flags.bShadow && flags.bVolumetric)
        RCache.set_Stencil(FALSE);
    else
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);
        
    RImplementation.Target->draw_volume(this);
    CHK_DX(EndQuery(vis.Q));
}

void light::vis_update()
{
    if (!vis.pending) return;

    u32 frame = Device.dwFrame;
    R_occlusion::occq_result fragments = 0;
    HRESULT hr = GetData(vis.Q, &fragments, sizeof(fragments), 0x1);

    vis.pending = hr != S_OK;
    if (hr != S_OK)
    {
        if (hr != S_FALSE)
        {
            vis.visible = true;
            vis.pending = false;
#if defined(USE_DX11) && RENDER == R_R4
            vis.hidden_streak = 0;
#endif
        }  
        return;
    }
    
#if defined(USE_DX11) && RENDER == R_R4
    if (fragments > 0)
    {
        vis.visible = true;
        vis.hidden_streak = 0;
        vis.frame2test = frame + ::Random.randI(delay_large_min, delay_large_max);
    }
    else
    {
        vis.hidden_streak++;
        if (vis.hidden_streak >= hidden_confirmations)
        {
            vis.visible = false;
            vis.frame2test = frame + ::Random.randI(delay_small_min, delay_small_max);
        }
        else
        {
            vis.visible = true;
            vis.frame2test = frame + 1;
        }
    }
#else
    vis.visible = (fragments > 0);
    vis.frame2test = vis.visible ? (frame + ::Random.randI(delay_large_min, delay_large_max)) : (frame + 1);
#endif
}