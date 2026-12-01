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
static const MenuNode* TopSubmenu(UINT labelId) {
    for (const MenuNode& n : MenuLayout())
        if (n.kind == MenuNodeKind::Submenu && n.labelId == labelId) return &n;
    return nullptr;
}

// 0 = separator, otherwise the item's command
static void CheckItems(const MenuNode* sub, const Cmd* want, size_t count) {
    CHECK(sub != nullptr);
    if (!sub) return;
    CHECK(sub->children.size() == count);
    for (size_t i = 0; i < count && i < sub->children.size(); i++) {
        const MenuNode& n = sub->children[i];
        if (want[i] == Cmd::None) CHECK(n.kind == MenuNodeKind::Separator);
        else CHECK(n.kind == MenuNodeKind::Item && n.cmd == want[i]);
    }
}

// 2026-11-29: Motion and Figure at the top level (docs/superpowers/specs/2026-11-29-context-menu-order-design.md)
TEST(TestMenu_TopLevelOrder) {
    const std::vector<MenuNode>& m = MenuLayout();
    const UINT subs[] = { IDS_MENU_PRESET, IDS_MENU_VIEW, IDS_MENU_MOTION, IDS_MENU_FIGURE, IDS_MENU_EFFECTS,
                          IDS_MENU_SPRITES, IDS_MENU_MESSAGES, IDS_MENU_HELP };
    CHECK(m.size() == 3 + 1 + 8 + 1 + 1);
    if (m.size() != 14) return;
    CHECK(m[0].cmd == Cmd::PresetNext && m[1].cmd == Cmd::PresetPrev && m[2].cmd == Cmd::PresetRandom);
    CHECK(m[3].kind == MenuNodeKind::Separator);
    for (int i = 0; i < 8; i++)
        CHECK(m[4 + i].kind == MenuNodeKind::Submenu && m[4 + i].labelId == subs[i]);
    CHECK(m[12].kind == MenuNodeKind::Separator);
    CHECK(m[13].kind == MenuNodeKind::Item && m[13].cmd == Cmd::AppQuit);
}

// 2026-12-01: Help ends with About and a support link (Buy me a coffee)
TEST(TestMenu_HelpOrderAndSupportLink) {
    const Cmd help[] = { Cmd::HelpOverlay, Cmd::HelpUserGuide, Cmd::HelpAuthoringGuide, Cmd::None,
                         Cmd::HelpAbout, Cmd::HelpSupport };
    CheckItems(TopSubmenu(IDS_MENU_HELP), help, sizeof(help) / sizeof(help[0]));
    CHECK(std::wstring(kSupportUrl) == L"https://buymeacoffee.com/saarsin");
}

TEST(TestMenu_PresetAndViewOrder) {
    const Cmd preset[] = { Cmd::PresetLoadMenu, Cmd::PlaylistScreen, Cmd::None,
                           Cmd::PresetLockToggle, Cmd::PresetOrderToggle, Cmd::None,
                           Cmd::PresetSave, Cmd::PresetDelete, Cmd::None,
                           Cmd::PresetEditMenu, Cmd::PresetRateUp, Cmd::PresetRateDown, Cmd::ShaderLockCycle };
    CheckItems(TopSubmenu(IDS_MENU_PRESET), preset, sizeof(preset) / sizeof(preset[0]));
    const Cmd view[] = { Cmd::ViewFullscreen, Cmd::ViewAlwaysOnTop, Cmd::ViewDesktopMode, Cmd::ViewStretch, Cmd::None,
                         Cmd::ViewPresetInfo, Cmd::ViewSongTitle, Cmd::ViewNowPlaying, Cmd::ViewFps, Cmd::ViewRating,
                         Cmd::ViewShaderHelp, Cmd::None,
                         Cmd::FpsLimitCycle, Cmd::AutoChangeCycle };
    CheckItems(TopSubmenu(IDS_MENU_VIEW), view, sizeof(view) / sizeof(view[0]));
}

TEST(TestMenu_MotionSubmenuTopLevel) {   // SURI: calm motion
    const MenuNode* motion = TopSubmenu(IDS_MENU_MOTION);
    CHECK(motion != nullptr);
    if (!motion) return;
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
TEST(TestMenu_FigureSubmenuTopLevel) {   // SURI: dancing figure (phase 17)
    const MenuNode* fig = TopSubmenu(IDS_MENU_FIGURE);
    CHECK(fig != nullptr);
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
