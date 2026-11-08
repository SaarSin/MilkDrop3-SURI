// planner.cpp
//
// Phase 17 M4 Task 5: the deterministic planner (spec 8.3, 10, 13.2).
#include "dance/planner.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace dance {

int RunPlays(const Phrase& p, float activity)
{
    float a = activity;
    if (!(a > 0.0f)) a = 0.0f;       // also catches NaN
    if (a > 1.0f) a = 1.0f;
    const float span = (float)(p.repeatMax - p.repeatMin) * (1.0f - a);
    return p.repeatMin + (int)std::round(span);
}

float Fit(float x, float lo, float hi)
{
    float d = 0.0f;
    if (x < lo) d = lo - x;
    else if (x > hi) d = x - hi;
    if (d <= 0.0f) return 1.0f;
    const float q = d / 10.0f;
    return std::exp(-(q * q));
}

BpmFit PhraseBpmFit(const Style& s, float bpmS)
{
    BpmFit r = { 0.5f, 1.0f };
    if (!(bpmS > 0.0f)) return r;
    static const float kOne[1] = { 1.0f };
    const float* rates = s.countRates.empty() ? kOne : s.countRates.data();
    const size_t n = s.countRates.empty() ? 1 : s.countRates.size();
    float best = -1.0f, bestRate = 1.0f;
    for (size_t i = 0; i < n; i++) {
        const float v = Fit(bpmS * rates[i], s.bpmMin, s.bpmMax) * (rates[i] == 1.0f ? 1.0f : 0.8f);
        if (v > best) { best = v; bestRate = rates[i]; }
    }
    r.value = best; r.countRate = bestRate;
    return r;
}

float EnergyFit(float energy, float target, float width)
{
    const float w = width > 1e-6f ? width : 1e-6f;
    const float q = (energy - target) / w;
    return std::exp(-(q * q));
}

float ActivityFit(float phraseIntensity, float activity)
{
    return std::max(0.2f, 1.0f - 0.8f * std::fabs(phraseIntensity - activity));
}

void RunHistory::Push(int phrase)
{
    ring_[head_] = phrase;
    head_ = (head_ + 1) % 8;
    if (n_ < 8) n_++;
}

float RunHistory::Novelty(int phrase) const
{
    for (int age = 0; age < n_; age++) {   // age 0 = the most recent run
        const int slot = ((head_ - 1 - age) % 8 + 8) % 8;
        if (ring_[slot] == phrase) return age < 2 ? 0.3f : 0.6f;
    }
    return 1.0f;
}

float PhraseScore(const Phrase& p, float poolWeight, float bpmFit, float energy, float activity, float novelty)
{
    return poolWeight * bpmFit * EnergyFit(energy, p.energyTarget, p.energyWidth) *
           ActivityFit(p.intensity, activity) * novelty;
}

bool PickPhrase(const Registry& reg, const BoundCharacter& bc, int style, const char* tag, float bpmS, float energy,
                float activity, const RunHistory& h, SeededRandom* rng, RunPlan* out)
{
    if (style < 0 || style >= (int)reg.styles.size()) return false;
    const Style& s = reg.styles[style];
    const BpmFit fit = PhraseBpmFit(s, bpmS);
    const size_t n = s.phrasePool.size();

    // two passes over the pool: the score sum, then the draw
    double sum = 0, u = 0;
    int last = -1;
    for (int pass = 0; pass < 2; pass++) {
        double cum = 0;
        for (size_t i = 0; i < n; i++) {
            const int pi = reg.FindPhrase(s.phrasePool[i].phrase);
            if (pi < 0 || pi >= (int)bc.phraseUsable.size() || !bc.phraseUsable[pi]) continue;
            const Phrase& p = reg.phrases[pi];
            if (tag && std::find(p.tags.begin(), p.tags.end(), std::string(tag)) == p.tags.end()) continue;
            const float sc = PhraseScore(p, s.phrasePool[i].weight, fit.value, energy, activity, h.Novelty(pi));
            if (!(sc > 0.0f)) continue;
            if (pass == 0) { sum += sc; continue; }
            cum += sc;
            last = pi;
            if (cum > u) {
                out->phrase = pi; out->countRate = fit.countRate; out->plays = RunPlays(p, activity);
                out->safeMotion = -1;
                return true;
            }
        }
        if (pass == 0) {
            if (!(sum > 0.0)) return false;
            u = rng->NextUnit() * sum;
        }
    }
    // rounding left the cumulative sum at or below u: take the last positive candidate
    out->phrase = last; out->countRate = fit.countRate; out->plays = RunPlays(reg.phrases[last], activity);
    out->safeMotion = -1;
    return true;
}

float StyleScore(const Style& s, float bpmS, float energy, float confidence)
{
    const float conf = confidence >= s.minConfidence ? 1.0f : 0.5f;
    return PhraseBpmFit(s, bpmS).value * EnergyFit(energy, s.energyTarget, s.energyWidth) * conf;
}

bool ShouldSwitchStyle(float sBest, float sCurrent, double countsInStyle, double secondsInStyle, const Tuning& t)
{
    if (countsInStyle < (double)t.styleHoldCounts) return false;
    if (secondsInStyle < t.minRunSec) return false;
    return (double)sBest >= (double)sCurrent * t.styleSwitchRatio + 0.05;
}

int ChooseStyle(const Registry& reg, int current, double countsInStyle, double secondsInStyle, float bpmS, float energy,
                float confidence, const Tuning& t)
{
    int best = -1;
    float bestS = 0;
    for (size_t i = 0; i < reg.styles.size(); i++) {
        if (reg.styles[i].role == "core") continue;
        const float sc = StyleScore(reg.styles[i], bpmS, energy, confidence);
        if (best < 0 || sc > bestS) { best = (int)i; bestS = sc; }
    }
    if (best < 0) return -1;
    if (current < 0 || current >= (int)reg.styles.size() || reg.styles[current].role == "core") return best;
    if (best == current) return current;
    const float curS = StyleScore(reg.styles[current], bpmS, energy, confidence);
    return ShouldSwitchStyle(bestS, curS, countsInStyle, secondsInStyle, t) ? best : current;
}

int FindSafeMotion(const Registry& reg, const BoundCharacter& bc, const Character& character)
{
    std::vector<std::string> queue = character.fallback;
    std::vector<int> seen;
    for (size_t q = 0; q < queue.size() && q < 256; q++) {
        const int mi = reg.FindMotion(queue[q]);
        if (mi < 0 || std::find(seen.begin(), seen.end(), mi) != seen.end()) continue;
        seen.push_back(mi);
        if (mi < (int)bc.motionUsable.size() && bc.motionUsable[mi]) return mi;
        for (const std::string& f : reg.motions[mi].fallback) queue.push_back(f);
    }
    return -1;
}

PlanSource PlanRun(const Registry& reg, const BoundCharacter& bc, const Character& character, int style, const char* tag,
                   float bpmS, float energy, float activity, const RunHistory& h, SeededRandom* rng, RunPlan* out)
{
    int cur = style;
    for (int hop = 0; hop < (int)reg.styles.size() + 1 && cur >= 0 && cur < (int)reg.styles.size(); hop++) {
        if (PickPhrase(reg, bc, cur, tag, bpmS, energy, activity, h, rng, out))
            return hop == 0 ? PlanSource::Pool : PlanSource::FallbackStyle;
        cur = reg.FindStyle(reg.styles[cur].fallbackStyle);   // "" -> -1 ends the chain; a cycle ends by the hop bound
    }
    out->phrase = -1; out->countRate = 1.0f; out->plays = 1;
    out->safeMotion = FindSafeMotion(reg, bc, character);
    return out->safeMotion >= 0 ? PlanSource::SafeMotion : PlanSource::Neutral;
}

} // namespace dance
