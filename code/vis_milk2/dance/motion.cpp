// motion.cpp - see motion.h

#include "dance/motion.h"
#include "dance/frame.h"
#include <algorithm>
#include <cmath>

namespace dance {

namespace {

// index k with times[k] <= t < times[k+1]; -1 before the first key
int KeyBefore(const std::vector<float>& times, double t)
{
    int lo = 0, hi = (int)times.size();   // first index with times > t
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if ((double)times[mid] <= t) lo = mid + 1; else hi = mid;
    }
    return lo - 1;
}

}  // namespace

void SampleClip(const RigModel& rig, int clip, double t, Pose* inOut)
{
    if (!inOut || clip < 0 || clip >= (int)rig.clips.size()) return;
    const RigClip& c = rig.clips[clip];
    const double dur = c.duration;
    if (!(dur > 0) || !std::isfinite(t)) return;
    if (inOut->local.size() < rig.joints.size()) return;
    t = std::fmod(t, dur);
    if (t < 0) t += dur;
    if (t >= dur) t = 0;

    for (const RigTrack& tr : c.tracks) {
        if (tr.joint < 0 || tr.joint >= (int)rig.joints.size() || tr.times.empty()) continue;
        const int stride = tr.path == RigTrack::R ? 4 : 3;
        const int n = (int)tr.times.size();
        if ((int)tr.values.size() < n * stride) continue;
        int k = KeyBefore(tr.times, t);
        int k0, k1;
        float f = 0;
        if (k < 0) { k0 = k1 = 0; }
        else if (k >= n - 1) { k0 = k1 = n - 1; }
        else {
            k0 = k; k1 = k + 1;
            if (!tr.step) {
                const double span = (double)tr.times[k1] - (double)tr.times[k0];
                f = span > 0 ? (float)((t - (double)tr.times[k0]) / span) : 0.f;
            }
        }
        const float* a = &tr.values[k0 * stride];
        const float* b = &tr.values[k1 * stride];
        JointPose& jp = inOut->local[tr.joint];
        if (tr.path == RigTrack::R) {
            const Quat qa = { a[0], a[1], a[2], a[3] };
            const Quat qb = { b[0], b[1], b[2], b[3] };
            jp.r = (k0 == k1 || f == 0.f) ? qa : Slerp(qa, qb, f);
        } else {
            Vec3 v = { a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f };
            if (k0 == k1 || f == 0.f) v = { a[0], a[1], a[2] };
            if (tr.path == RigTrack::T) jp.t = v; else jp.s = v;
        }
    }
}

ClipPlayer::ClipPlayer() : t_(0), rate_(1.f), first_(true) {}

void ClipPlayer::Start()
{
    t_ = 0;
    rate_ = 1.f;
    first_ = true;
}

void ClipPlayer::Advance(float dtSec, float bpmS, float clipBpm, float rateMin, float rateMax, float duration)
{
    const float dt = SanitizeDt(dtSec);
    float target = 1.f;
    if (clipBpm > 0.f && bpmS > 0.f) {
        target = bpmS / clipBpm;
        const float lo = std::min(rateMin, rateMax), hi = std::max(rateMin, rateMax);
        target = std::min(std::max(target, lo), hi);
    }
    if (first_) {
        rate_ = target;
        first_ = false;
    } else {
        const float maxStep = 0.5f * dt;
        const float d = target - rate_;
        rate_ += std::min(std::max(d, -maxStep), maxStep);
    }
    t_ += (double)dt * (double)rate_;
    if (duration > 0.f) t_ = std::fmod(t_, (double)duration);
}

} // namespace dance
