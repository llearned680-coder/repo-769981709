// DetailManager_Budget.h  [MT-GRASS v2]
//
// Instance budget + CPU-time governor for the grass renderer.
//
// WHY: the DX11 grass path submits one RCache.Render() + two constant-buffer
// map/discard operations for every hw_BatchSize (=61) blades, in every pass.
// CPU cost is therefore ~linear in the number of VISIBLE blades, no matter how
// many cores the machine has, while the GPU sits idle. This header keeps the
// visible blade count under a budget by thinning the far field (stable hash,
// no flicker) and compensating the lost coverage with slightly larger blades.
//
// Header-only, no engine dependencies, so it can be unit-tested stand-alone.
#pragma once

#include <cmath>
#include <cstring>

namespace grass_budget
{
constexpr unsigned kBuckets = 128;

// Stable per-blade random in [0,1). Decorrelated from the ssa-survival hash.
inline float item_rand(unsigned slot_hash, unsigned index)
{
    unsigned h = slot_hash ^ (index * 0x9E3779B9u);
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return float(h) * (1.0f / 4294967296.0f);
}

// Snapshot of the thinning curve for one visibility pass.
struct Thinning
{
    bool active = false;
    float near_r = 1.0e9f; // metres, 100% density inside
    float exponent = 1.5f; // keep = (near_r / d) ^ exponent
    float min_keep = 0.03f;
    float max_comp = 1.4f; // max blade scale compensation

    float keep(float dist) const
    {
        if (!active || dist <= near_r) return 1.0f;
        const float k = std::pow(near_r / dist, exponent);
        return k < min_keep ? min_keep : k;
    }

    float comp(float k) const
    {
        if (k >= 0.999f) return 1.0f;
        const float c = 1.0f / std::sqrt(k);
        return c > max_comp ? max_comp : c;
    }
};

struct State
{
    float hist_cur[kBuckets];
    float hist_prev[kBuckets];
    float hist_radius = 0.0f; // fade radius the histogram was built for
    float bucket_w = 1.0f;
    float total_prev = 0.0f;  // all candidate blades seen last frame
    float budget_eff = 120000.0f;
    float ms_smooth = 0.0f;
    float near_smooth = 0.0f;
    Thinning th;

    State() { reset(); }

    void reset()
    {
        std::memset(hist_cur, 0, sizeof(hist_cur));
        std::memset(hist_prev, 0, sizeof(hist_prev));
        total_prev = 0.0f;
        near_smooth = 0.0f;
        th.active = false;
        th.near_r = 1.0e9f;
    }

    // Collected for every visible slot, every frame (cheap).
    void add(float dist, float count)
    {
        int b = int(dist / bucket_w);
        if (b < 0) b = 0;
        if (b >= int(kBuckets)) b = int(kBuckets) - 1;
        hist_cur[b] += count;
    }

    float kept_estimate(float near_r, float exponent, float min_keep) const
    {
        float sum = 0.0f;
        for (unsigned b = 0; b < kBuckets; ++b)
        {
            const float h = hist_prev[b];
            if (h <= 0.0f) continue;
            const float d = (float(b) + 0.5f) * bucket_w;
            float k = d <= near_r ? 1.0f : std::pow(near_r / d, exponent);
            if (k < min_keep) k = min_keep;
            sum += h * k;
        }
        return sum;
    }

    // Call once at the start of the visibility pass.
    // cap: user cap in blades (<=0 -> unlimited). automatic: governor active.
    void begin_frame(float fade_radius, float cap, bool automatic, float exponent, float min_keep, float max_comp)
    {
        if (fade_radius < 1.0f) fade_radius = 1.0f;
        if (std::fabs(fade_radius - hist_radius) > 0.01f)
        {
            hist_radius = fade_radius;
            reset();
        }
        bucket_w = fade_radius / float(kBuckets);

        th.exponent = exponent;
        th.min_keep = min_keep;
        th.max_comp = max_comp;

        float budget = (cap > 0.0f) ? cap : 1.0e9f;
        if (automatic && budget_eff < budget) budget = budget_eff;

        const float total = total_prev;
        if (total <= budget || total <= 0.0f)
        {
            th.active = false;
            th.near_r = 1.0e9f;
            near_smooth = 0.0f;
            return;
        }

        // Bisection on near_r: kept(near_r) is monotonic, so 24 steps are plenty.
        float lo = bucket_w, hi = fade_radius * 4.0f;
        if (kept_estimate(lo, exponent, min_keep) >= budget)
            hi = lo; // even the floor exceeds the budget; take the harshest curve
        else
            for (int i = 0; i < 24; ++i)
            {
                const float mid = 0.5f * (lo + hi);
                if (kept_estimate(mid, exponent, min_keep) > budget) hi = mid;
                else lo = mid;
            }
        const float target = hi;

        // Smooth in the log domain so the curve glides instead of snapping.
        if (near_smooth <= 0.0f) near_smooth = target;
        else near_smooth = std::exp(std::log(near_smooth) * 0.9f + std::log(target) * 0.1f);
        th.active = true;
        th.near_r = near_smooth;
    }

    // Call once at the end of the visibility pass.
    void end_frame()
    {
        float total = 0.0f;
        for (unsigned b = 0; b < kBuckets; ++b) total += hist_cur[b];
        std::memcpy(hist_prev, hist_cur, sizeof(hist_cur));
        std::memset(hist_cur, 0, sizeof(hist_cur));
        total_prev = total;
    }

    // Governor: steer budget_eff so grass submission costs ~target_ms of CPU.
    void feed_time(float ms, float target_ms, float cap)
    {
        if (!(ms > 0.0f) || !(target_ms > 0.0f)) return;
        ms_smooth = (ms_smooth <= 0.0f) ? ms : ms_smooth + 0.15f * (ms - ms_smooth);
        float step = std::pow(target_ms / ms_smooth, 0.05f);
        if (step < 0.97f) step = 0.97f;
        if (step > 1.01f) step = 1.01f;
        budget_eff *= step;

        const float lo = 15000.0f;
        float hi = (cap > 0.0f) ? cap : 4.0e6f;
        // anti wind-up: no point in a budget far above what is ever visible
        if (total_prev > 0.0f && hi > total_prev * 2.0f) hi = total_prev * 2.0f;
        if (hi < lo) hi = lo;
        if (budget_eff < lo) budget_eff = lo;
        if (budget_eff > hi) budget_eff = hi;
    }
};
} // namespace grass_budget
