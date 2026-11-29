// test_context_menu.cpp
//
// SURI: tests for the right-click menu layout (features/context_menu.*).

#include "mini_test.h"
#include "..\vis_milk2\features\context_menu.h"
#include "..\vis_milk2\resource.h"

static void CountItems(const std::vector<MenuNode>& nodes, int* seen) {
    for (const MenuNode& n : nodes) {
        if (n.kind == MenuNodeKind::Item) seen[(int)n.cmd]++;
        if (n.kind == MenuNodeKind::Submenu) CountItems(n.children, seen);
    }
}

static void CheckLabels(const std::vector<MenuNode>& nodes) {
    for (const MenuNode& n : nodes) {
        if (n.kind == MenuNodeKind::Item) {
            CHECK(n.labelId != 0);
            CHECK(n.labelId == CmdLabelId(n.cmd));
        }
        if (n.kind == MenuNodeKind::Submenu) {
            CHECK(n.labelId != 0);
            CheckLabels(n.children);
        }
    }
}

static void CheckShape(const std::vector<MenuNode>& nodes) {
    CHECK(!nodes.empty());
    CHECK(nodes.front().kind != MenuNodeKind::Separator);
    CHECK(nodes.back().kind != MenuNodeKind::Separator);
    for (size_t i = 1; i < nodes.size(); i++)
        CHECK(!(nodes[i].kind == MenuNodeKind::Separator && nodes[i - 1].kind == MenuNodeKind::Separator));
    for (const MenuNode& n : nodes)
        if (n.kind == MenuNodeKind::Submenu) CheckShape(n.children);
}

TEST(TestMenu_EveryCommandExactlyOnce) {
    int seen[(int)Cmd::Count] = {};
    CountItems(MenuLayout(), seen);
    for (int c = 1; c < (int)Cmd::Count; c++) {
        // SURI: Ctrl+5 and Ctrl+6 are key-only (the menu has the radio items instead)
        // SURI (spike): the dance commands are drawn under their style item from the snapshot, not in the layout
        if ((Cmd)c == Cmd::FigureToggle || (Cmd)c == Cmd::FigureStyleLockCycle || FigureDanceOf((Cmd)c, nullptr, nullptr))
            CHECK(seen[c] == 0);
        else CHECK(seen[c] == 1);
    }
    CHECK(seen[0] == 0);
}

TEST(TestMenu_LabelsExist) {
    CheckLabels(MenuLayout());
}

TEST(TestMenu_NoEmptySubmenuNoEdgeSeparators) {
    CheckShape(MenuLayout());
}

TEST(TestMenu_Anchor) {   // Review Focus 4
    RECT r = { 100, 100, 900, 700 };
    POINT k = MenuAnchor((LPARAM)-1, r);                   CHECK(k.x == 500 && k.y == 400);
    POINT m = MenuAnchor(MAKELPARAM(250, 300), r);         CHECK(m.x == 250 && m.y == 300);
    POINT neg = MenuAnchor(MAKELPARAM((WORD)-500, 20), r); CHECK(neg.x == -500 && neg.y == 20);
}
TEST(TestMenu_MotionSubmenuInView) {   // SURI: calm motion
    const MenuNode* view = nullptr;
    for (const MenuNode& n : MenuLayout())
        if (n.kind == MenuNodeKind::Submenu && n.labelId == IDS_MENU_VIEW) view = &n;
    CHECK(view != nullptr);
    const MenuNode* motion = nullptr;
    for (const MenuNode& n : view->children)
        if (n.kind == MenuNodeKind::Submenu && n.labelId == IDS_MENU_MOTION) motion = &n;
    CHECK(motion != nullptr);
    const Cmd want[] = { Cmd::SpeedUp, Cmd::SpeedDown, Cmd::SensitivityUp, Cmd::SensitivityDown, Cmd::CalmReset,
                         Cmd::None, Cmd::AntiFlickerOff, Cmd::AntiFlickerSoft, Cmd::AntiFlickerStrong,
                         Cmd::None, Cmd::CalmMeterToggle, Cmd::CalmApplySuggestion };   // SURI: calm meter (phase 15)
    CHECK(motion->children.size() == 12);
    for (size_t i = 0; i < 12 && i < motion->children.size(); i++) {
        const MenuNode& n = motion->children[i];
        if (want[i] == Cmd::None) CHECK(n.kind == MenuNodeKind::Separator);
        else CHECK(n.kind == MenuNodeKind::Item && n.cmd == want[i]);
    }
}
TEST(TestMenu_FigureSubmenuInView) {   // SURI: dancing figure (phase 17)
    const MenuNode* view = nullptr;
    for (const MenuNode& n : MenuLayout())
        if (n.kind == MenuNodeKind::Submenu && n.labelId == IDS_MENU_VIEW) view = &n;
    CHECK(view != nullptr);
    if (!view) return;
    size_t motionAt = 0, figureAt = 0; const MenuNode* fig = nullptr;
    for (size_t i = 0; i < view->children.size(); i++) {
        const MenuNode& n = view->children[i];
        if (n.kind != MenuNodeKind::Submenu) continue;
        if (n.labelId == IDS_MENU_MOTION) motionAt = i;
        if (n.labelId == IDS_MENU_FIGURE) { figureAt = i; fig = &n; }
    }
    CHECK(fig != nullptr);
    CHECK(motionAt != 0 && figureAt == motionAt + 1);   // right after Motion
    if (!fig || fig->children.size() != 7) { CHECK(!"Figure submenu shape"); return; }
    const MenuNode& pre = fig->children[0];
    CHECK(pre.kind == MenuNodeKind::Submenu && pre.labelId == IDS_MENU_FIGURE_PRESET && pre.children.size() == 3);
    if (pre.children.size() == 3) {
        CHECK(pre.children[0].cmd == Cmd::FigurePresetFollow);
        CHECK(pre.children[1].cmd == Cmd::FigurePresetOn);
        CHECK(pre.children[2].cmd == Cmd::FigurePresetOff);
    }
    CHECK(fig->children[1].kind == MenuNodeKind::Item && fig->children[1].cmd == Cmd::FigureGlobalToggle);
    // SURI (dancer): Character, four slots (the Win32 builder hides those past figureCharCount)
    const MenuNode& chr = fig->children[2];
    CHECK(chr.kind == MenuNodeKind::Submenu && chr.labelId == IDS_MENU_FIGURE_CHARACTER && chr.children.size() == 4);
    for (size_t i = 0; i < chr.children.size() && i < 4; i++)
        CHECK(chr.children[i].cmd == (Cmd)((unsigned)Cmd::FigureChar0 + i));
    const MenuNode& sty = fig->children[3];
    CHECK(sty.kind == MenuNodeKind::Submenu && sty.labelId == IDS_MENU_FIGURE_STYLE && sty.children.size() == 9);
    if (sty.children.size() == 9) {
        CHECK(sty.children[0].cmd == Cmd::FigureStyleAuto);
        for (int i = 0; i < 8; i++) CHECK(sty.children[1 + i].cmd == (Cmd)((unsigned)Cmd::FigureStyle0 + i));
    }
    const MenuNode& act = fig->children[4];
    CHECK(act.kind == MenuNodeKind::Submenu && act.labelId == IDS_MENU_FIGURE_ACTIVITY && act.children.size() == 3);
    if (act.children.size() == 3) {
        CHECK(act.children[0].cmd == Cmd::FigureActivityLow);
        CHECK(act.children[1].cmd == Cmd::FigureActivityMedium);
        CHECK(act.children[2].cmd == Cmd::FigureActivityHigh);
    }
    // flow plan Task 7: Dance mode > Flow / Classic
    const MenuNode& mode = fig->children[5];
    CHECK(mode.kind == MenuNodeKind::Submenu && mode.labelId == IDS_MENU_FIGURE_MODE && mode.children.size() == 2);
    if (mode.children.size() == 2) {
        CHECK(mode.children[0].cmd == Cmd::FigureModeFlow);
        CHECK(mode.children[1].cmd == Cmd::FigureModeClassic);
    }
    // M6: Reload dance content, last
    CHECK(fig->children[6].kind == MenuNodeKind::Item && fig->children[6].cmd == Cmd::FigureReload);
}
// SURI (dancer): character slots past the characters found are hidden
TEST(TestMenu_CharSlotsHidden) {
    AppSnapshot s; s.figureCharCount = 2;
    CHECK(CmdVisible(Cmd::FigureChar0, s) && CmdVisible(Cmd::FigureChar1, s));
    CHECK(!CmdVisible(Cmd::FigureChar2, s) && !CmdVisible(Cmd::FigureChar3, s));
    s.figureCharCount = 0;
    CHECK(!CmdVisible(Cmd::FigureChar0, s));
}
TEST(TestMenu_StyleSlotsHidden) {
    AppSnapshot s; s.figureStyleCount = 3;
    CHECK(CmdVisible(Cmd::FigureStyleAuto, s));
    CHECK(CmdVisible(Cmd::FigureStyle0, s) && CmdVisible(Cmd::FigureStyle2, s));
    CHECK(!CmdVisible(Cmd::FigureStyle3, s) && !CmdVisible(Cmd::FigureStyle7, s));
    CHECK(CmdVisible(Cmd::PresetNext, s) && CmdVisible(Cmd::FigureToggle, s));
    s.figureStyleCount = 0;
    CHECK(CmdVisible(Cmd::FigureStyleAuto, s) && !CmdVisible(Cmd::FigureStyle0, s));
    s.figureStyleCount = 8;
    CHECK(CmdVisible(Cmd::FigureStyle7, s));
}
