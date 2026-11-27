// SURI (spike): flow dance - the join graph loader and walker (plan research-data/choreographer/2026-11-24-flow-dance-plan.md,
// Task 3) and flow mode in the engine (Task 4+).
#include "../mini_test.h"
#include "dance/content.h"
#include "dance/flow.h"
#include "dance/seeded_random.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <process.h>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

FlowPiece MakePiece(const char* id, const char* rec, int index, float energy, std::vector<FlowEdge> edges)
{
    FlowPiece p;
    p.id = id; p.motion = -1; p.recording = rec; p.index = index; p.energy = energy;
    p.foot0 = p.foot1 = 0; p.headingDeg = 0; p.edges = edges;
    return p;
}

// pieces: 0 a-00, 1 a-01, 2 a-02, 3 b-00, 4 b-01; styles: s.a -> {a}, s.b -> {b}
FlowGraph SmallGraph()
{
    FlowGraph g;
    g.pieces.push_back(MakePiece("a-00", "a", 0, 0.3f, { { 1, 10, true, 1 }, { 3, 12, false, 1 }, { 4, 25, false, 2 } }));   // b-00: a close jump (no far jump while a-01 is there)
    g.pieces.push_back(MakePiece("a-01", "a", 1, 0.3f, { { 2, 10, true, 1 }, { 0, 20, false, 1 } }));
    g.pieces.push_back(MakePiece("a-02", "a", 2, 0.3f, { { 0, 15, false, 1 }, { 3, 15, false, 1 } }));
    g.pieces.push_back(MakePiece("b-00", "b", 0, 0.3f, { { 4, 10, true, 1 }, { 0, 20, false, 1 } }));
    g.pieces.push_back(MakePiece("b-01", "b", 1, 0.3f, { { 3, 20, false, 1 } }));
    g.styles.push_back({ "s.a", { "a" } });
    g.styles.push_back({ "s.b", { "b" } });
    g.Finish();
    return g;
}

bool IsEdge(const FlowGraph& g, int from, int to)
{
    for (const FlowEdge& e : g.pieces[from].edges) if (e.to == to) return true;
    return false;
}

}  // namespace

TEST(TestFlow_WalkerFollowsEdges)
{
    const FlowGraph g = SmallGraph();
    FlowWalker w;
    SeededRandom rng(11);
    int bad = 0;
    for (int i = 0; i < 1000; i++) {
        const FlowPick p = w.Next(g, 0, "", false, 0.3f, &rng);
        if (!IsEdge(g, 0, p.piece)) bad++;
        if (p.piece == 4) CHECK(p.joinCounts == 2); else CHECK(p.joinCounts == 1);
    }
    CHECK(bad == 0);
    const FlowPick first = w.Next(g, -1, "s.b", false, 0.3f, &rng);   // no current piece: a piece of the style
    CHECK(first.piece == 3 || first.piece == 4);
}

TEST(TestFlow_WalkerNovelty)
{
    const FlowGraph g = SmallGraph();
    int same = 0;
    for (int i = 0; i < 500; i++) {
        FlowWalker w;
        SeededRandom rng(100 + i);
        w.Played(1, 4.f);   // a-01 just played: from a-00 its natural edge is the novelty-penalised one
        if (w.Next(g, 0, "", false, 0.3f, &rng).piece == 1) same++;
    }
    printf("  novelty: a-01 again in %d of 500\n", same);
    // flow plan Task 8 (ten-minute run: with-drink 09 -> 10 -> 11 -> 09, a loop): a piece played within 16 counts is
    // never drawn while another edge scores; it stays the way out when it is the only edge
    CHECK(same == 0);
    int only = 0;
    for (int i = 0; i < 100; i++) {
        FlowWalker w;
        SeededRandom rng(300 + i);
        w.Played(3, 4.f);   // b-00 just played: b-01's only edge goes to it
        if (w.Next(g, 4, "", false, 0.3f, &rng).piece == 3) only++;
    }
    CHECK(only == 100);
}

TEST(TestFlow_WalkerLockedStyle)
{
    const FlowGraph g = SmallGraph();
    FlowWalker w;
    SeededRandom rng(5);
    for (int i = 0; i < 300; i++) CHECK(g.pieces[w.Next(g, 0, "s.a", true, 0.3f, &rng).piece].recording == "a");
    // b-01 has only an edge into b: locked to s.a the walk goes back into the style (a piece of "a", 2-count join)
    // instead of staying outside it
    for (int i = 0; i < 50; i++) {
        const FlowPick p = w.Next(g, 4, "s.a", true, 0.3f, &rng);
        CHECK(g.pieces[p.piece].recording == "a" && p.joinCounts == 2);
    }
    CHECK(g.StyleHasRecordings("s.a") && !g.StyleHasRecordings("s.none"));
}

// p17-flow-tempo: a walk outside the (unlocked) style with no edge back into it re-enters the style (2-count join);
// with an edge back it may take it even when far
TEST(TestFlow_WalkerReturnsToStyle)
{
    const FlowGraph g = SmallGraph();
    FlowWalker w;
    SeededRandom rng(17);
    for (int i = 0; i < 50; i++) {
        const FlowPick p = w.Next(g, 4, "s.a", false, 0.3f, &rng);   // b-01: its only edge goes to b-00
        CHECK(g.pieces[p.piece].recording == "a");
        CHECK(p.joinCounts == 2);
    }
    int back = 0;
    for (int i = 0; i < 200; i++) if (g.pieces[w.Next(g, 3, "s.a", false, 0.3f, &rng).piece].recording == "a") back++;
    printf("  b-00 -> back into s.a in %d of 200\n", back);   // b-00 has an edge to a-00
    CHECK(back > 0);
}

TEST(TestFlow_WalkerTopK)
{
    // piece 0 has 6 edges with growing distance: only the kFlowTopK closest are ever drawn, and every one of them is
    FlowGraph g;
    std::vector<FlowEdge> e;
    for (int k = 1; k <= 6; k++) e.push_back({ k, 10.f * (float)k, false, 1 });
    g.pieces.push_back(MakePiece("a-00", "a", 0, 0.3f, e));
    for (int k = 1; k <= 6; k++) {
        const std::string id = "b-0" + std::to_string(k);
        g.pieces.push_back(MakePiece(id.c_str(), "b", k, 0.3f, { { 0, 10, false, 1 } }));
    }
    g.Finish();
    FlowWalker w;
    SeededRandom rng(9);
    int hits[7] = {};
    for (int i = 0; i < 4000; i++) hits[w.Next(g, 0, "", false, 0.3f, &rng).piece]++;
    printf("  top-k draws: %d %d %d %d | %d %d\n", hits[1], hits[2], hits[3], hits[4], hits[5], hits[6]);
    for (int k = 1; k <= kFlowTopK; k++) CHECK(hits[k] > 0);
    for (int k = kFlowTopK + 1; k <= 6; k++) CHECK(hits[k] == 0);
    CHECK(hits[1] > hits[kFlowTopK]);   // still weighted: the closest is drawn most
}

// user 2026-11-26 (08 music run, a recording every ~4 s): no jump out of a recording before kFlowMinStayCounts while it
// goes on; after that a close jump may be drawn again
TEST(TestFlow_WalkerMinStay)
{
    FlowGraph g;
    for (int i = 0; i < 8; i++) {
        const std::string id = "a-0" + std::to_string(i);
        std::vector<FlowEdge> e;
        if (i < 7) e.push_back({ i + 1, 10, true, 1 });
        e.push_back({ 8, 10, false, 1 });   // b-00: as close as the natural successor
        g.pieces.push_back(MakePiece(id.c_str(), "a", i, 0.3f, e));
    }
    g.pieces.push_back(MakePiece("b-00", "b", 0, 0.3f, { { 0, 10, false, 1 } }));
    g.Finish();
    int early = 0, late = 0;
    for (int i = 0; i < 300; i++) {
        FlowWalker w;
        SeededRandom rng(900 + i);
        w.Played(0, 4.f);                                       // 4 counts in "a"
        if (w.Next(g, 0, "", false, 0.3f, &rng).piece == 8) early++;
        for (int k = 1; k <= 4; k++) w.Played(k, 4.f);          // 20 counts in "a"
        if (w.Next(g, 4, "", false, 0.3f, &rng).piece == 8) late++;
    }
    printf("  min stay: jump after 4 counts %d, after 20 counts %d of 300\n", early, late);
    CHECK(early == 0);
    CHECK(late > 0);
}

TEST(TestFlow_LoadShipped)
{
    Registry reg;
    Diagnostics d;
    const fs::path root = Repo() / "content" / "dance";
    CHECK(LoadContent(root, &reg, &d));
    FlowGraph g;
    CHECK(LoadFlowGraph(root, reg, &g, &d));
    if (d.HasErrors()) printf("%s", d.ToText().c_str());
    printf("  flow graph: %d pieces of %d counts, distance scale %.1f\n", (int)g.pieces.size(), g.pieceCounts, g.distScale);
    CHECK(g.pieces.size() > 40);
    CHECK(g.distScale > 0.f);
    for (const FlowPiece& p : g.pieces) {
        CHECK(p.motion >= 0 && p.motion < (int)reg.motions.size());
        if (p.motion >= 0) CHECK((int)reg.motions[p.motion].durationCounts == g.pieceCounts);
        CHECK(!p.edges.empty());
        for (const FlowEdge& e : p.edges) CHECK(e.to >= 0 && e.to < (int)g.pieces.size() && (e.joinCounts == 1 || e.joinCounts == 2));
    }
    // p17-flow-tempo: Trance has a recording too (party) - a song read as Trance walked with no style at all
    CHECK(g.StyleHasRecordings("house.style") && g.StyleHasRecordings("chillout.style") && g.StyleHasRecordings("trance.style"));
}

TEST(TestFlow_NoGraphFallsBack)
{
    const fs::path src = Repo() / "content" / "dance";
    const fs::path dst = fs::temp_directory_path() / ("md3-noflow-dance-" + std::to_string(_getpid()));
    std::error_code ec;
    fs::remove_all(dst, ec);
    fs::copy(src, dst, fs::copy_options::recursive, ec);
    fs::remove_all(dst / "flow", ec);
    Registry reg;
    Diagnostics d;
    CHECK(LoadContent(dst, &reg, &d));
    FlowGraph g;
    CHECK(LoadFlowGraph(dst, reg, &g, &d));
    CHECK(g.Empty());
    fs::remove_all(dst, ec);
}

// dance-motion-check (2026-11-25): a JUMP (non-natural edge) is drawn only when its join is no farther than the
// graph's typical join (distScale) while the natural successor is there - far jumps morphed (peak ~2x)
TEST(TestFlow_WalkerNoFarJumpWhileNaturalExists)
{
    FlowGraph g;
    g.pieces.push_back(MakePiece("a-00", "a", 0, 0.3f, { { 1, 10, true, 1 }, { 2, 12, false, 1 }, { 3, 80, false, 1 } }));
    g.pieces.push_back(MakePiece("a-01", "a", 1, 0.3f, { { 0, 15, false, 1 } }));
    g.pieces.push_back(MakePiece("b-00", "b", 0, 0.3f, { { 0, 15, false, 1 } }));
    g.pieces.push_back(MakePiece("c-00", "c", 0, 0.3f, { { 0, 80, false, 1 } }));   // only a far way out: still allowed
    g.Finish();
    int far = 0, close = 0, fromC = 0;
    for (int i = 0; i < 500; i++) {
        FlowWalker w;
        SeededRandom rng(700 + i);
        for (int k = 0; k < 4; k++) w.Played(0, 4.f);   // past the minimum stay in "a" (TestFlow_WalkerMinStay)
        const int p = w.Next(g, 0, "", false, 0.3f, &rng).piece;
        if (p == 3) far++;
        if (p == 2) close++;
        if (w.Next(g, 3, "", false, 0.3f, &rng).piece == 0) fromC++;
    }
    printf("  distScale %.1f: far jump %d, close jump %d of 500; a piece with only a far edge takes it %d of 500\n",
           g.distScale, far, close, fromC);
    CHECK(far == 0);
    CHECK(close > 0);
    CHECK(fromC == 500);
}
