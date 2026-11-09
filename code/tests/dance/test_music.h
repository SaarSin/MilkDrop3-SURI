// test_music.h
//
// Synthetic music snapshots for the dance engine tests (test_engine.cpp, test_library.cpp).
#pragma once

#include "dance/engine.h"

#include <cmath>

// synthetic snapshots with a continuous beat phase (the true beat counter keeps accumulating across tempo changes)
struct Music {
    double beats = 0.3;
    dance::MusicSnapshot Step(float dt, float bpm, float conf, float energy, bool silent = false, bool drop = false)
    {
        beats += (double)bpm / 60.0 * (double)dt;
        dance::MusicSnapshot s;
        s.bpm = silent ? 0.f : bpm;
        s.confidence = silent ? 0.f : conf;
        s.beatPhase = (float)(beats - std::floor(beats));
        s.energy = silent ? 0.f : energy;
        s.silent = silent;
        s.drop = drop;
        return s;
    }
};
