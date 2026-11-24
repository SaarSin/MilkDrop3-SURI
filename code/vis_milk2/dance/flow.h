// flow.h
//
// SURI (spike): flow dance - the join graph of short recorded pieces (content/dance/flow/graph.json, written by
// tools/dance-lab/flow_build.py) and the walker that picks the next piece. Design and plan (outside git):
// research-data/choreographer/2026-11-24-flow-dance-{design,plan}.md.
#pragma once
#include "dance/content.h"
#include "dance/seeded_random.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace dance {

struct FlowEdge { int to; float dist; bool natural; int joinCounts; };

struct FlowPiece {
    std::string id;            // e.g. "party-07"
    int motion = -1;           // registry motion index (its id is "flow.<id>")
    std::string recording;     // e.g. "party"
    int index = 0;             // position in the recording
    float energy = 0;          // 0..1 over the graph
    int foot0 = 0, foot1 = 0;  // weight foot at start / end (0 left, 1 right)
    float headingDeg = 0;      // Hips yaw end - start
    std::vector<FlowEdge> edges;
};

struct FlowGraph {
    int pieceCounts = 4;
    std::vector<FlowPiece> pieces;
    std::vector<std::pair<std::string, std::vector<std::string>>> styles;   // style id -> recordings
    float distScale = 1.f;     // the median join-1 distance (Finish): the walker's distance unit
    bool Empty() const { return pieces.empty(); }
    bool StyleHasRecordings(const std::string& styleId) const;
    bool InStyle(int piece, const std::string& styleId) const;   // "" = every piece
    void Finish();             // computes distScale
};

// <root>/flow/graph.json. An absent file gives true and an empty graph. Unknown motions, edges to unknown pieces, a
// join other than 1 or 2 or a piece motion whose durationCounts is not pieceCounts: errors in *d, false.
bool LoadFlowGraph(const std::filesystem::path& root, const Registry& reg, FlowGraph* out, Diagnostics* d);

struct FlowPick { int piece; int joinCounts; };

class FlowWalker {
public:
    void Reset();
    // The next piece after `current` (-1: any piece of the style). Score per candidate:
    // exp(-dist / distScale) * (natural ? 1.5 : 1) * exp(-((energy - target) / 0.25)^2) * pref * novelty;
    // pref = 1 for the style's recordings ("" = all), else 0.3, or 0 when styleLocked (if every edge then scores 0,
    // the closest edge is taken); novelty = 0.05 within 16 counts of its last play, 0.5 within 32, else 1.
    // Allocation-free. A piece without edges gives {-1, 1}.
    FlowPick Next(const FlowGraph& g, int current, const std::string& styleId, bool styleLocked, float energyTarget,
                  SeededRandom* rng) const;
    // A piece has finished playing for `counts` counts: earlier plays age by that much.
    void Played(int piece, float counts);
private:
    static const int kRing = 16;
    int piece_[kRing] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    float age_[kRing] = {};
    int head_ = 0;
    float Novelty(int piece) const;
};

}  // namespace dance
