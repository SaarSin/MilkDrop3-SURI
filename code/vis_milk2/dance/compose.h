// compose.h
//
// Phase 17 M3a: layer composition and global post-processing (spec 7.3-7.5, 6.7, 9.3, 10.4, 13.1).
// Per-frame code: Compose allocates nothing (every buffer is sized in Bind) and throws nothing.
#pragma once

#include "dance/bind.h"
#include "dance/content.h"
#include "dance/motion.h"
#include "dance/pose.h"
#include "dance/rig.h"
#include <stddef.h>
#include <vector>

namespace dance {

const int kMaxComposeLayers = 4;

struct ActiveLayer {
    int motion;              // registry motion index
    bool accent;             // role: accent (true) or primary (false)
    float weight;            // 0..1
    unsigned regionMask;     // bit (1u << (int)Region)
    double count;            // counts since the layer started (tracks)
    ClipPlayer* clip;        // the layer's player (clip motions); Compose reads Time(), the caller advances it
    float span;              // layer end - start in counts (tracks; EvaluateTracks)
    bool stretch;            // the layer's stretch flag (tracks; EvaluateTracks)
};

inline unsigned RegionBit(Region r) { return 1u << (int)r; }
const unsigned kAllRegions = (1u << (int)Region::Count) - 1u;

class PoseComposer {
public:
    PoseComposer();

    // Sizes every buffer once (poses, globals, filter state). Call again after a rebind.
    // rig and bc must outlive the composer (or the next Bind).
    void Bind(const RigModel& rig, const BoundCharacter& bc, const Tuning& t);

    // One frame. layers: at most 4 (extra ones are ignored), already filtered to usable motions.
    // intensityFactor: MusicalClock::IntensityFactorSmoothed(). Steps (7.4, 7.5): neutral -> primary (tracks: delta
    // applied to N; clip: sampled pose, own regions only, in-place Hips X/Z) -> accent (delta*weight, Euler components
    // clamped +-accentMaxDeg, translation +-accentMaxH) -> intensity, per layer: i = lerp(min, max, activity) *
    // intensityFactor -> joint limits (own rotation) -> speed limit -> smoothing. Non-finite joint -> neutral. The output
    // and the filter state are always finite, even for a non-finite bc.neutral or rig.height (13.1). A clip motion
    // in the accent role is rejected by the content validator; if one reaches Compose anyway it is skipped.
    // The layers are applied in a canonical order (primaries, then accents; then by motion, regions, ...), so the
    // order of the array does not change the result. *out is resized to the joint count when it differs.
    void Compose(const Registry& reg, const ActiveLayer* layers, int count, float activity, float intensityFactor,
                 float dtSec, Pose* out);

    void ResetFilter();                        // next Compose output = its unfiltered result

    int NonFiniteCount() const { return nonFinite_; }   // debug counter (13.1)
    size_t CapacitySignature() const;          // test only: hash of every internal buffer's capacity and address

private:
    // one usable layer of this frame: its motion, model clip (-1 = tracks), sanitised weight and intensity
    struct Slot { const Motion* m; const ActiveLayer* l; int clip; float w; float i; };

    const RigModel* rig_;
    const BoundCharacter* bc_;
    Tuning t_;
    int n_;
    int hips_;                                 // model joint of Hips, -1 if unmapped
    std::vector<int> sweep_;                   // regions in 5.1 order, parents first
    std::vector<int> canon_;                   // per model joint: canonical joint mapped to it, -1
    Pose neutral_;                             // bc.neutral, every non-finite joint replaced (rest, else identity)
    Pose pose_;                                // the composed (unfiltered) pose
    std::vector<Mat4> g_;                      // its globals
    Pose clipPose_[kMaxComposeLayers];         // per layer slot: the sampled clip pose
    MotionDeltas deltas_[kMaxComposeLayers];   // per layer slot: the evaluated tracks
    Slot slots_[kMaxComposeLayers];
    Pose lim_;                                 // speed-limiter state
    Pose out_;                                 // smoothing state = the last output
    bool hasState_;
    int nonFinite_;
};

} // namespace dance
