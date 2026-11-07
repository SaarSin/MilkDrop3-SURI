// music.h
//
// Phase 17 M2: the per-frame audio summary the dance engine consumes (spec section 3).
// Built by BeatTracker::Snapshot (section 11). Pure data; no D3D, no Win32.

#pragma once

namespace dance {

struct MusicSnapshot {
    float bpm;          // 0 = no estimate
    float confidence;   // 0..1, normalised autocorrelation peak height
    float beatPhase;    // 0..1, 0 = last detected onset (raw; the clock smooths it)
    float energy;       // 0..1, loudness relative to its sliding 30 s peak
    bool  silent;
    bool  drop;         // a level; the engine uses its rising edge
};

}  // namespace dance
