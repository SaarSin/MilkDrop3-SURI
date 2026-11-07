// motion.h
//
// Phase 17 M3a: clip sampling and tempo-matched clip playback (spec 9.2, 9.3).
// Per-frame code: no heap allocation, no exceptions.
#pragma once

#include "dance/pose.h"
#include "dance/rig.h"

namespace dance {

// Writes the clip's T/R/S at time t (wrapped to [0,duration)) into the joints it animates; other joints untouched.
// Linear (R: slerp) and step as in the file; cubic-spline samplers already hold only their key values.
// An invalid clip index, a non-positive duration or a pose with too few joints does nothing.
void SampleClip(const RigModel& rig, int clip, double t, Pose* inOut);

// One per active clip layer.
class ClipPlayer {
public:
    ClipPlayer();
    void Start();   // t = 0, rate = 1, first = true
    // rate = 1 when clipBpm or bpmS is 0; otherwise the target is clamp(bpmS/clipBpm, rateMin, rateMax),
    // approached at no more than 0.5 per second; the first Advance after Start takes the target directly.
    void Advance(float dtSec, float bpmS, float clipBpm, float rateMin, float rateMax, float duration);
    double Time() const { return t_; }
    float Rate() const { return rate_; }
private:
    double t_;
    float rate_;
    bool first_;
};

} // namespace dance
