#pragma once
// ============================================================================
//  SunShaftsView.h                                                  [SLE v1.4]
//
//  View-angle dependent sun shafts intensity.
//
//  Why: CEnvDescriptorMixer::m_fSunShaftsIntensity is ONE number that feeds TWO
//  different renderers:
//    * volumetric   (accum_direct_volumetric): ray-march in world space.
//                   With the sun behind the player all beams converge on one far
//                   vanishing point -> thin, hard, long lines. Seen from the side
//                   the same beams are wide and soft.
//    * screen_space (phase_sunshafts): radial blur towards the sun PROJECTED on the
//                   screen. With the sun behind the camera that point is mirrored,
//                   the blur collapses into long converging streaks.
//  Both are evaluated here from dot(camera direction, direction to the sun), once per
//  frame, so there is no tick lag, no mode switching and no vid_restart.
//
//    volumetric_k   : back_vol (sun straight behind)  ->  1 (sun to the side / in front)
//    screen_space_k : 0 (sun outside of the frame)    ->  1 (sun in front of the camera)
//
//  Console (archived, pushed by sun_light_everywhere.script):
//    r2_sunshafts_view        0|1      master switch of this profile
//    r2_sunshafts_back_vol    0..1     volumetric share with the sun behind          (default 0.40)
//    r2_sunshafts_back_from  -1..0.9   dot <= this -> full attenuation               (default -0.60)
//    r2_sunshafts_back_to    -0.9..1   dot >= this -> no attenuation                 (default 0.35)
//    r2_sunshafts_ss_from    -0.5..0.9 screen-space starts to appear above this dot  (default 0.05)
//    r2_sunshafts_ss_to      -0.4..1   screen-space is at full strength at this dot  (default 0.55)
//    r2_sunshafts_engine_ver  1        marker, the script uses it to detect this patch
// ============================================================================
#include "xrRender_console.h"

namespace sunshafts_view
{
inline float smooth01(float e0, float e1, float x)
{
	if (e1 <= e0)
		return x >= e1 ? 1.f : 0.f;
	float t = (x - e0) / (e1 - e0);
	if (t < 0.f)
		t = 0.f;
	else if (t > 1.f)
		t = 1.f;
	return t * t * (3.f - 2.f * t);
}

// dot(camera view direction, direction to the sun): 1 = looking straight at the sun, -1 = sun behind
inline float view_dot(const CEnvDescriptor& env)
{
	Fvector to_sun;
	to_sun.set(env.sun_dir).invert(); // sun_dir is the direction the light TRAVELS
	const float len = to_sun.magnitude();
	if (len < 1e-4f)
		return 1.f;
	to_sun.mul(1.f / len);
	return Device.vCameraDirection.dotproduct(to_sun);
}

inline float volumetric_k(const CEnvDescriptor& env)
{
	if (!ps_r2_sunshafts_view)
		return 1.f;
	const float d = view_dot(env);
	return ps_r2_sunshafts_back_vol +
		(1.f - ps_r2_sunshafts_back_vol) * smooth01(ps_r2_sunshafts_back_from, ps_r2_sunshafts_back_to, d);
}

inline float screen_space_k(const CEnvDescriptor& env)
{
	if (!ps_r2_sunshafts_view)
		return 1.f;
	return smooth01(ps_r2_sunshafts_ss_from, ps_r2_sunshafts_ss_to, view_dot(env));
}
} // namespace sunshafts_view
