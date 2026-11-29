// test_commands.cpp
//
// SURI: tests for the command table (features/commands.*): key bindings, menu ids,
// key labels, command state and the F2/F3 cycles.

#include "mini_test.h"
#include "..\vis_milk2\features\commands.h"

TEST(TestCommands_LegacyKeysPreserved) {
    CHECK(LookupKey(KeyScope::Char, 'h') == Cmd::PresetNext);
    CHECK(LookupKey(KeyScope::Char, 'H') == Cmd::PresetNext);
    CHECK(LookupKey(KeyScope::Char, '`') == Cmd::PresetLockToggle);
    CHECK(LookupKey(KeyScope::Char, '~') == Cmd::PresetLockToggle);
    CHECK(LookupKey(KeyScope::Char, 'r') == Cmd::PresetOrderToggle);
    CHECK(LookupKey(KeyScope::Char, 'R') == Cmd::PresetOrderToggle);   // SURI: Shift+R too
    CHECK(LookupKey(KeyScope::Char, 'l') == Cmd::PresetLoadMenu);
    CHECK(LookupKey(KeyScope::Char, 'L') == Cmd::PresetLoadMenu);
    CHECK(LookupKey(KeyScope::Char, 's') == Cmd::PresetSave);
    CHECK(LookupKey(KeyScope::Char, 'S') == Cmd::PresetSave);
    CHECK(LookupKey(KeyScope::Char, 'm') == Cmd::PresetEditMenu);
    CHECK(LookupKey(KeyScope::Char, 'M') == Cmd::PresetEditMenu);
    CHECK(LookupKey(KeyScope::Char, '+') == Cmd::PresetRateUp);
    CHECK(LookupKey(KeyScope::Char, '-') == Cmd::PresetRateDown);
    CHECK(LookupKey(KeyScope::Char, 'd') == Cmd::ShaderLockCycle);
    CHECK(LookupKey(KeyScope::Char, 'D') == Cmd::ShaderLockCycle);
    CHECK(LookupKey(KeyScope::Char, 't') == Cmd::ViewSongTitle);
    CHECK(LookupKey(KeyScope::Char, 'T') == Cmd::ViewSongTitle);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F2) == Cmd::FpsLimitCycle);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F3) == Cmd::AutoChangeCycle);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F4) == Cmd::ViewPresetInfo);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F5) == Cmd::ViewFps);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F6) == Cmd::ViewRating);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F7) == Cmd::ViewAlwaysOnTop);
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F9) == Cmd::ViewShaderHelp);
    CHECK(LookupKey(KeyScope::VKeyNormal, VK_SPACE) == Cmd::PresetRandom);
    CHECK(LookupKey(KeyScope::VKeyNormal, VK_BACK) == Cmd::PresetPrev);
    CHECK(LookupKey(KeyScope::VKeyNormal, VK_F1) == Cmd::HelpOverlay);
    CHECK(LookupKey(KeyScope::VKeyAlt, VK_RETURN) == Cmd::ViewFullscreen);
    CHECK(LookupKey(KeyScope::VKeyAlt, VK_SHIFT) == Cmd::None);   // SURI: Alt+Shift switches the keyboard language
    CHECK(LookupKey(KeyScope::VKeyAlt, VK_F4) == Cmd::AppQuit);
}

TEST(TestCommands_UnboundKeysReturnNone) {
    CHECK(LookupKey(KeyScope::Char, 'q') == Cmd::None);         // preset-tuning keys stay in the legacy switch
    CHECK(LookupKey(KeyScope::VKeyNormal, VK_F7) == Cmd::None); // scope matters
    CHECK(LookupKey(KeyScope::VKeyGlobal, VK_F1) == Cmd::None);
}

TEST(TestCommands_NoKeyBoundTwice) {
    size_t n = 0;
    const KeyBinding* b = KeyBindings(&n);
    CHECK(n > 0);
    for (size_t i = 0; i < n; i++) {
        CHECK(b[i].cmd != Cmd::None);
        for (size_t j = i + 1; j < n; j++)
            CHECK(!(b[i].scope == b[j].scope && b[i].key == b[j].key));
    }
}

TEST(TestCommands_MenuIdRoundTrip) {
    for (unsigned c = 1; c < (unsigned)Cmd::Count; c++)
        CHECK(MenuIdToCmd(CmdToMenuId((Cmd)c)) == (Cmd)c);
    CHECK(MenuIdToCmd(0) == Cmd::None);
    CHECK(MenuIdToCmd(kCmdMenuIdBase) == Cmd::None);
    CHECK(MenuIdToCmd(kCmdMenuIdBase + (UINT)Cmd::Count) == Cmd::None);
    CHECK(MenuIdToCmd('s') == Cmd::None);
}

TEST(TestCommands_KeyLabels) {
    CHECK(PrimaryKeyLabel(Cmd::ViewAlwaysOnTop) == L"F7");
    CHECK(PrimaryKeyLabel(Cmd::ViewFullscreen) == L"Alt+Enter");
    CHECK(PrimaryKeyLabel(Cmd::ViewStretch) == L"");   // menu only
    CHECK(PrimaryKeyLabel(Cmd::AppQuit) == L"Alt+F4");
    CHECK(PrimaryKeyLabel(Cmd::PresetPrev) == L"Backspace");
    CHECK(PrimaryKeyLabel(Cmd::PresetRandom) == L"Space");
    CHECK(PrimaryKeyLabel(Cmd::PresetLockToggle) == L"`");
    CHECK(PrimaryKeyLabel(Cmd::PresetNext) == L"h");
    CHECK(PrimaryKeyLabel(Cmd::PresetDelete) == L"");
}

TEST(TestCommands_FpsCycle) {
    CHECK(NextFpsLimit(0) == 30);    CHECK(NextFpsLimit(30) == 60);   CHECK(NextFpsLimit(60) == 90);
    CHECK(NextFpsLimit(90) == 120);  CHECK(NextFpsLimit(120) == 144); CHECK(NextFpsLimit(144) == 240);
    CHECK(NextFpsLimit(240) == 360); CHECK(NextFpsLimit(360) == 0);   CHECK(NextFpsLimit(75) == 30);
    CHECK(FpsLimitMessage(0) == L"unlimited fps");
    CHECK(FpsLimitMessage(144) == L"144 fps");
}

TEST(TestCommands_AutoChangeCycle) {
    AutoChangeStep a = NextAutoChange(0.0f);
    CHECK(a.seconds == 16.0f && a.randSeconds == 5.0f && !a.lockPreset && std::wstring(a.message) == L"15 sec");
    CHECK(NextAutoChange(16.0f).seconds == 30.0f);
    CHECK(NextAutoChange(30.0f).seconds == 60.0f);
    CHECK(NextAutoChange(60.0f).seconds == 120.0f);
    CHECK(NextAutoChange(120.0f).seconds == 180.0f);
    AutoChangeStep off = NextAutoChange(180.0f);
    CHECK(off.seconds == 0.0f && off.randSeconds == 0.0f && off.lockPreset && std::wstring(off.message) == L"unlimited sec");
    AutoChangeStep odd = NextAutoChange(45.0f);
    CHECK(odd.seconds == 30.0f && !odd.lockPreset && std::wstring(odd.message) == L"30 sec");
}

TEST(TestCommands_StateChecks) {
    AppSnapshot s;
    CHECK(!QueryState(Cmd::PresetLockToggle, s).checked);
    s.presetLockedByUser = true; s.fullscreen = true; s.alwaysOnTop = true; s.showFps = true;
    s.sequentialOrder = true; s.loadMenuOpen = true;
    CHECK(QueryState(Cmd::PresetLockToggle, s).checked);
    CHECK(QueryState(Cmd::ViewFullscreen, s).checked);
    CHECK(QueryState(Cmd::ViewAlwaysOnTop, s).checked);
    CHECK(QueryState(Cmd::ViewFps, s).checked);
    CHECK(QueryState(Cmd::PresetOrderToggle, s).checked);
    CHECK(QueryState(Cmd::PresetLoadMenu, s).checked);
    CHECK(!QueryState(Cmd::PresetNext, s).checked);
    CHECK(QueryState(Cmd::PresetNext, s).enabled);
}

TEST(TestCommands_TextEditDisablesPresetCommands) {   // Review Focus 1
    AppSnapshot s; s.textEditActive = true; s.canDeleteCurrent = true;
    for (unsigned c = (unsigned)Cmd::PresetNext; c <= (unsigned)Cmd::ShaderLockCycle; c++)
        CHECK(!QueryState((Cmd)c, s).enabled);
    CHECK(!QueryState(Cmd::ViewSongTitle, s).enabled);
    CHECK(QueryState(Cmd::ViewFullscreen, s).enabled);
    CHECK(QueryState(Cmd::HelpOverlay, s).enabled);
    CHECK(QueryState(Cmd::AppQuit, s).enabled);
}

TEST(TestCommands_RandomDisabledWhenLockedByCode) {
    AppSnapshot s; s.presetLockedByCode = true;
    CHECK(!QueryState(Cmd::PresetRandom, s).enabled);
    CHECK(QueryState(Cmd::PresetNext, s).enabled);
}

TEST(TestCommands_DeleteNeedsPresetFile) {
    AppSnapshot s;
    CHECK(!QueryState(Cmd::PresetDelete, s).enabled);
    s.canDeleteCurrent = true;
    CHECK(QueryState(Cmd::PresetDelete, s).enabled);
}

TEST(TestCommands_FxMapping) {
    for (unsigned i = 0; i < (unsigned)FxId::Count; i++) {
        FxId back; CHECK(CmdToFx(FxCmd((FxId)i), &back) && back == (FxId)i);
    }
    FxId x; CHECK(!CmdToFx(Cmd::PresetNext, &x));
    CHECK(FxCmd(FxId::MirrorX) == Cmd::FxMirrorX);   // SURI: ends of the range
    CHECK(FxCmd(FxId::HueSpin) == Cmd::FxHueSpin);
}
TEST(TestCommands_FxState) {
    AppSnapshot s; s.shadersAvailable = true; s.fxMask = 1u << (unsigned)FxId::Mono; s.fxBrightness = 3.0f;
    CHECK(QueryState(Cmd::FxMono, s).checked);
    CHECK(!QueryState(Cmd::FxInvert, s).checked);
    CHECK(!QueryState(Cmd::FxBrightnessUp, s).enabled);    // at the 3.0 ceiling
    CHECK(QueryState(Cmd::FxBrightnessDown, s).enabled);
    CHECK(QueryState(Cmd::FxClearAll, s).enabled);
    s.shadersAvailable = false;
    CHECK(!QueryState(Cmd::FxMono, s).enabled);
}
TEST(TestCommands_FxClearDisabledWhenIdle) {
    AppSnapshot s; s.shadersAvailable = true;
    CHECK(!QueryState(Cmd::FxClearAll, s).enabled);
    CHECK(QueryState(Cmd::FxInvert, s).enabled);
}

TEST(TestCommands_DesktopModeState) {   // SURI
    AppSnapshot s;
    CHECK(!QueryState(Cmd::ViewDesktopMode, s).enabled);   // no Progman
    s.desktopAvailable = true;
    CmdState d = QueryState(Cmd::ViewDesktopMode, s);
    CHECK(d.enabled && !d.checked);
    CHECK(QueryState(Cmd::ViewFullscreen, s).enabled);
    s.desktopMode = true;
    CHECK(QueryState(Cmd::ViewDesktopMode, s).checked);
    CHECK(!QueryState(Cmd::ViewFullscreen, s).enabled);
    CHECK(!QueryState(Cmd::ViewStretch, s).enabled);
}

TEST(TestCommands_NowPlayingState) {
    AppSnapshot s;
    s.nowPlayingAvailable = false; s.nowPlayingOn = true;
    CHECK(!QueryState(Cmd::ViewNowPlaying, s).enabled);
    s.nowPlayingAvailable = true;
    CHECK(QueryState(Cmd::ViewNowPlaying, s).enabled);
    CHECK(QueryState(Cmd::ViewNowPlaying, s).checked);
}
TEST(TestCommands_SongTitleNeedsTitle) {
    AppSnapshot s;
    s.hasSongTitle = false;
    CHECK(!QueryState(Cmd::ViewSongTitle, s).enabled);
    s.hasSongTitle = true;
    CHECK(QueryState(Cmd::ViewSongTitle, s).enabled);
}

// SURI: phase 9 - sprites and messages menus
TEST(TestCommands_SpriteSelectionGates) {
    AppSnapshot s;
    CHECK(QueryState(Cmd::SpriteLoadImage, s).enabled);
    CHECK(!QueryState(Cmd::SpriteRemoveSelected, s).enabled);
    CHECK(!QueryState(Cmd::SpriteRemoveAll, s).enabled);
    CHECK(!QueryState(Cmd::SpriteBlendAlpha, s).enabled);
    s.spriteCount = 1; s.selectedSprite = 3; s.selectedSpriteBlend = 2;
    CHECK(QueryState(Cmd::SpriteRemoveSelected, s).enabled);
    CHECK(QueryState(Cmd::SpriteRemoveAll, s).enabled);
    CHECK(QueryState(Cmd::SpriteBlendAdditive, s).checked);
    CHECK(!QueryState(Cmd::SpriteBlendImage, s).checked);
}
TEST(TestCommands_FileDialogsNotInFullscreen) {
    AppSnapshot s; s.fullscreen = true;
    CHECK(!QueryState(Cmd::SpriteLoadImage, s).enabled);
    CHECK(!QueryState(Cmd::SpriteEditList, s).enabled);
    CHECK(!QueryState(Cmd::MessageEditList, s).enabled);
}
TEST(TestCommands_PromptsBlockedWhileTyping) {
    AppSnapshot s; s.textEditActive = true;
    CHECK(!QueryState(Cmd::SpriteLaunchPrompt, s).enabled);
    CHECK(!QueryState(Cmd::MessagePrompt, s).enabled);
}
TEST(TestCommands_SpriteBlendOf) {
    CHECK(SpriteBlendOf(Cmd::SpriteBlendImage) == 5);
    CHECK(SpriteBlendOf(Cmd::SpriteBlendAlpha) == 0);
    CHECK(SpriteBlendOf(Cmd::SpriteBlendColorKey) == 4);
    CHECK(SpriteBlendOf(Cmd::AppQuit) == -1);
}
TEST(TestCommands_PlaylistKey) {
    CHECK(LookupKey(KeyScope::Char, 'p') == Cmd::PlaylistScreen);
    CHECK(LookupKey(KeyScope::Char, 'P') == Cmd::PlaylistScreen);
}
TEST(TestCommands_PlaylistOpenDisablesPresetCommands) {
    AppSnapshot s; s.playlistOpen = true;
    CHECK(!QueryState(Cmd::PresetRandom, s).enabled);
    CHECK(!QueryState(Cmd::PresetNext, s).enabled);
    CHECK(QueryState(Cmd::PlaylistScreen, s).checked);
}
TEST(TestCommands_PlaylistGreyedDuringPrompt) {
    AppSnapshot s; s.textEditActive = true;            // e.g. the drop's "new presets" prompt
    CHECK(!QueryState(Cmd::PlaylistScreen, s).enabled);
    s.playlistOpen = true;                             // open: it still closes the screen
    CHECK(QueryState(Cmd::PlaylistScreen, s).enabled);
    AppSnapshot r;
    CHECK(QueryState(Cmd::PlaylistScreen, r).enabled);
}
TEST(TestCommands_CtrlScopes) {   // SURI: calm motion keys
    CHECK(LookupKey(KeyScope::VKeyCtrl, VK_OEM_PLUS) == Cmd::SensitivityUp);
    CHECK(LookupKey(KeyScope::VKeyCtrl, VK_ADD) == Cmd::SensitivityUp);
    CHECK(LookupKey(KeyScope::VKeyCtrl, VK_OEM_MINUS) == Cmd::SensitivityDown);
    CHECK(LookupKey(KeyScope::VKeyCtrl, VK_SUBTRACT) == Cmd::SensitivityDown);
    CHECK(LookupKey(KeyScope::VKeyCtrl, '0') == Cmd::CalmReset);
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, VK_OEM_PLUS) == Cmd::SpeedUp);
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, VK_ADD) == Cmd::SpeedUp);
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, VK_OEM_MINUS) == Cmd::SpeedDown);
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, VK_SUBTRACT) == Cmd::SpeedDown);
    CHECK(LookupKey(KeyScope::Char, '+') == Cmd::PresetRateUp);
    CHECK(LookupKey(KeyScope::Char, '-') == Cmd::PresetRateDown);
}
TEST(TestCommands_CtrlLabels) {
    CHECK(PrimaryKeyLabel(Cmd::SensitivityUp) == L"Ctrl++");
    CHECK(PrimaryKeyLabel(Cmd::SensitivityDown) == L"Ctrl+-");
    CHECK(PrimaryKeyLabel(Cmd::SpeedUp) == L"Ctrl+Shift++");
    CHECK(PrimaryKeyLabel(Cmd::SpeedDown) == L"Ctrl+Shift+-");
    CHECK(PrimaryKeyLabel(Cmd::CalmReset) == L"Ctrl+0");
    CHECK(PrimaryKeyLabel(Cmd::AntiFlickerSoft) == L"");
}
TEST(TestCommands_AntiFlickerRadio) {
    AppSnapshot s; s.hasPresetFile = true; s.antiFlicker = 1;
    CHECK(!QueryState(Cmd::AntiFlickerOff, s).checked);
    CHECK(QueryState(Cmd::AntiFlickerSoft, s).checked);
    CHECK(!QueryState(Cmd::AntiFlickerStrong, s).checked);
    const Cmd calm[] = { Cmd::SpeedUp, Cmd::SpeedDown, Cmd::SensitivityUp, Cmd::SensitivityDown,
                         Cmd::CalmReset, Cmd::AntiFlickerOff, Cmd::AntiFlickerSoft, Cmd::AntiFlickerStrong };
    for (Cmd c : calm) CHECK(QueryState(c, s).enabled);
    s.textEditActive = true;
    for (Cmd c : calm) CHECK(!QueryState(c, s).enabled);
    s.textEditActive = false; s.hasPresetFile = false;
    for (Cmd c : calm) CHECK(!QueryState(c, s).enabled);
}
TEST(TestCommands_CalmBlockedWhileInputOpen) {   // SURI: L list, M menu, K / Y number prompts
    AppSnapshot s; s.hasPresetFile = true; s.calmMeterOn = true;
    const Cmd calm[] = { Cmd::SpeedUp, Cmd::SpeedDown, Cmd::SensitivityUp, Cmd::SensitivityDown,
                         Cmd::CalmReset, Cmd::AntiFlickerOff, Cmd::AntiFlickerSoft, Cmd::AntiFlickerStrong,
                         Cmd::CalmMeterToggle, Cmd::CalmApplySuggestion };
    for (Cmd c : calm) CHECK(QueryState(c, s).enabled);
    s.inputModeOpen = true;
    for (Cmd c : calm) CHECK(!QueryState(c, s).enabled);
}
TEST(TestCommands_CalmMeterKeys) {   // SURI: calm meter (phase 15)
    CHECK(LookupKey(KeyScope::VKeyCtrl, '9') == Cmd::CalmMeterToggle);
    CHECK(LookupKey(KeyScope::VKeyCtrl, '7') == Cmd::CalmApplySuggestion);
    CHECK(PrimaryKeyLabel(Cmd::CalmMeterToggle) == L"Ctrl+9");
    CHECK(PrimaryKeyLabel(Cmd::CalmApplySuggestion) == L"Ctrl+7");
    AppSnapshot s; s.hasPresetFile = true; s.calmMeterOn = true;
    CHECK(QueryState(Cmd::CalmMeterToggle, s).enabled);
    CHECK(QueryState(Cmd::CalmMeterToggle, s).checked);
    CHECK(QueryState(Cmd::CalmApplySuggestion, s).enabled);
    CHECK(!QueryState(Cmd::CalmApplySuggestion, s).checked);
    s.textEditActive = true;
    CHECK(!QueryState(Cmd::CalmMeterToggle, s).enabled);
    CHECK(!QueryState(Cmd::CalmApplySuggestion, s).enabled);
    s.textEditActive = false; s.hasPresetFile = false;
    CHECK(!QueryState(Cmd::CalmMeterToggle, s).enabled);
    CHECK(!QueryState(Cmd::CalmApplySuggestion, s).enabled);
}
TEST(TestCommands_CalmApplyNeedsMeterOn) {   // SURI: phase 15 rule - nothing applies while the meter is off
    AppSnapshot s; s.hasPresetFile = true; s.calmMeterOn = false;
    CHECK(QueryState(Cmd::CalmMeterToggle, s).enabled);
    CHECK(!QueryState(Cmd::CalmMeterToggle, s).checked);
    CHECK(!QueryState(Cmd::CalmApplySuggestion, s).enabled);
}

// SURI: dancing figure (phase 17)
TEST(TestCommands_FigurePresetCycle) {
    CHECK(FigureNextPresetSetting(-1) == 1);
    CHECK(FigureNextPresetSetting(1) == 0);
    CHECK(FigureNextPresetSetting(0) == -1);
    CHECK(FigurePresetMessage(1, false) == L"Figure: on (this preset)");
    CHECK(FigurePresetMessage(0, true) == L"Figure: off (this preset)");
    CHECK(FigurePresetMessage(-1, true) == L"Figure: follow global (on)");
    CHECK(FigurePresetMessage(-1, false) == L"Figure: follow global (off)");
    CHECK(FigureGlobalMessage(true, -1) == L"Figure: on");
    CHECK(FigureGlobalMessage(false, -1) == L"Figure: off");
    CHECK(FigureGlobalMessage(true, 0) == L"Figure: on (this preset: off)");
    CHECK(FigureGlobalMessage(false, 1) == L"Figure: off (this preset: on)");
}
TEST(TestCommands_FigureEffective) {
    CHECK(FigureEffective(1, false));
    CHECK(!FigureEffective(0, true));
    CHECK(FigureEffective(-1, true));
    CHECK(!FigureEffective(-1, false));
    CHECK(!FigureEffective(7, false));   // anything else follows the global setting
}
TEST(TestCommands_NextStyleLock) {
    int v = -1;
    const int want[] = { 0, 1, 2, 3, 4, -1 };
    for (int w : want) { v = NextStyleLock(v, 5); CHECK(v == w); }
    CHECK(NextStyleLock(-1, 0) == -1);
    CHECK(NextStyleLock(3, 0) == -1);
    CHECK(NextStyleLock(9, 5) == -1);   // a lock past the (shrunken) list falls back to Auto
    CHECK(NextStyleLock(-1, 1) == 0);
    CHECK(NextStyleLock(0, 1) == -1);
}
TEST(TestCommands_FigureSlotsAndMessages) {
    CHECK(FigureStyleSlotOf(Cmd::FigureStyleAuto) == -1);
    CHECK(FigureStyleSlotOf(Cmd::FigureStyle0) == 0);
    CHECK(FigureStyleSlotOf(Cmd::FigureStyle7) == 7);
    CHECK(FigureStyleSlotOf(Cmd::FigureToggle) == -2);
    CHECK(FigureStyleSlotOf(Cmd::FigureActivityLow) == -2);
    CHECK(FigureActivityOf(Cmd::FigureActivityLow) == 0);
    CHECK(FigureActivityOf(Cmd::FigureActivityMedium) == 1);
    CHECK(FigureActivityOf(Cmd::FigureActivityHigh) == 2);
    CHECK(FigureActivityOf(Cmd::FigureStyle0) == -1);
    CHECK(StyleLockMessage(-1, L"House") == L"Figure: style Auto");
    CHECK(StyleLockMessage(2, L"House") == L"Figure: style House (locked)");
}
TEST(TestCommands_FigureKeysBlockedInPrompts) {
    const Cmd keys[] = { Cmd::FigureToggle, Cmd::FigureGlobalToggle, Cmd::FigureStyleLockCycle };
    AppSnapshot s; s.figureHasModel = true; s.hasPresetFile = true; s.figureOn = true;
    for (Cmd c : keys) CHECK(QueryState(c, s).enabled);
    s.textEditActive = true;
    for (Cmd c : keys) CHECK(!QueryState(c, s).enabled);
    s.textEditActive = false; s.inputModeOpen = true;
    for (Cmd c : keys) CHECK(!QueryState(c, s).enabled);
    s.inputModeOpen = false; s.figureHasModel = false;   // no model: all greyed
    for (Cmd c : keys) CHECK(!QueryState(c, s).enabled);
    CHECK(!QueryState(Cmd::FigureActivityHigh, s).enabled);
    CHECK(!QueryState(Cmd::FigurePresetOn, s).enabled);
}
// flow plan Task 7: View > Figure > Dance mode > Flow / Classic (radio), greyed with no model or in a prompt
TEST(TestCommands_FigureDanceMode) {
    AppSnapshot s; s.figureHasModel = true; s.hasPresetFile = true;
    CHECK(s.figureFlow);   // flow is the default
    CHECK(QueryState(Cmd::FigureModeFlow, s).enabled && QueryState(Cmd::FigureModeClassic, s).enabled);
    CHECK(QueryState(Cmd::FigureModeFlow, s).checked && !QueryState(Cmd::FigureModeClassic, s).checked);
    s.figureFlow = false;
    CHECK(!QueryState(Cmd::FigureModeFlow, s).checked && QueryState(Cmd::FigureModeClassic, s).checked);
    s.textEditActive = true;
    CHECK(!QueryState(Cmd::FigureModeFlow, s).enabled);
    s.textEditActive = false; s.figureHasModel = false;
    CHECK(!QueryState(Cmd::FigureModeClassic, s).enabled);
    CHECK(FigureModeOf(Cmd::FigureModeFlow) == 1 && FigureModeOf(Cmd::FigureModeClassic) == 0);
    CHECK(FigureModeOf(Cmd::FigureActivityLow) == -1);
}
// M6: View > Figure > Reload dance content: with a model, the figure on or off; greyed in a prompt or with no model
TEST(TestCommands_FigureReload) {
    AppSnapshot s; s.figureHasModel = true;
    CHECK(QueryState(Cmd::FigureReload, s).enabled);
    s.figureOn = true;
    CHECK(QueryState(Cmd::FigureReload, s).enabled);
    CHECK(!QueryState(Cmd::FigureReload, s).checked);
    s.inputModeOpen = true;
    CHECK(!QueryState(Cmd::FigureReload, s).enabled);
    s.inputModeOpen = false; s.textEditActive = true;
    CHECK(!QueryState(Cmd::FigureReload, s).enabled);
    s.textEditActive = false; s.figureHasModel = false;
    CHECK(!QueryState(Cmd::FigureReload, s).enabled);
}
// SURI (dancer): View > Figure > Character: needs a model, no prompt; the chosen one is checked
TEST(TestCommands_FigureCharacter) {
    AppSnapshot s; s.figureHasModel = true; s.figureCharCount = 2; s.figureChar = 1;
    CHECK(QueryState(Cmd::FigureChar0, s).enabled && !QueryState(Cmd::FigureChar0, s).checked);
    CHECK(QueryState(Cmd::FigureChar1, s).enabled && QueryState(Cmd::FigureChar1, s).checked);
    s.inputModeOpen = true;
    CHECK(!QueryState(Cmd::FigureChar1, s).enabled);
    s.inputModeOpen = false; s.textEditActive = true;
    CHECK(!QueryState(Cmd::FigureChar1, s).enabled);
    s.textEditActive = false; s.figureHasModel = false;
    CHECK(!QueryState(Cmd::FigureChar0, s).enabled);
    CHECK(FigureCharSlotOf(Cmd::FigureChar0) == 0 && FigureCharSlotOf(Cmd::FigureChar3) == 3);
    CHECK(FigureCharSlotOf(Cmd::FigureReload) == -1 && FigureCharSlotOf(Cmd::FigureStyle0) == -1);
}
TEST(TestCommands_FigurePresetNeedsPresetFile) {
    AppSnapshot s; s.figureHasModel = true; s.hasPresetFile = false;
    CHECK(!QueryState(Cmd::FigureToggle, s).enabled);
    CHECK(!QueryState(Cmd::FigurePresetFollow, s).enabled);
    CHECK(QueryState(Cmd::FigureGlobalToggle, s).enabled);
    CHECK(QueryState(Cmd::FigureActivityLow, s).enabled);
    s.hasPresetFile = true;
    CHECK(QueryState(Cmd::FigurePresetOn, s).enabled);
}
TEST(TestCommands_StyleNeedsFigureOn) {
    AppSnapshot s; s.figureHasModel = true; s.hasPresetFile = true; s.figureOn = false;
    CHECK(!QueryState(Cmd::FigureStyleLockCycle, s).enabled);
    CHECK(!QueryState(Cmd::FigureStyleAuto, s).enabled);
    CHECK(!QueryState(Cmd::FigureStyle3, s).enabled);
    s.figureOn = true;
    CHECK(QueryState(Cmd::FigureStyleLockCycle, s).enabled);
    CHECK(QueryState(Cmd::FigureStyleAuto, s).enabled);
    CHECK(QueryState(Cmd::FigureStyle3, s).enabled);
}
TEST(TestCommands_FigureRadios) {
    AppSnapshot s; s.figureHasModel = true; s.hasPresetFile = true; s.figureOn = true;
    s.figurePreset = -1;
    CHECK(QueryState(Cmd::FigurePresetFollow, s).checked);
    CHECK(!QueryState(Cmd::FigurePresetOn, s).checked && !QueryState(Cmd::FigurePresetOff, s).checked);
    s.figurePreset = 1;
    CHECK(!QueryState(Cmd::FigurePresetFollow, s).checked && QueryState(Cmd::FigurePresetOn, s).checked);
    s.figurePreset = 0;
    CHECK(QueryState(Cmd::FigurePresetOff, s).checked && !QueryState(Cmd::FigurePresetOn, s).checked);
    s.figureGlobal = true; CHECK(QueryState(Cmd::FigureGlobalToggle, s).checked);
    s.figureStyleLock = -1;
    CHECK(QueryState(Cmd::FigureStyleAuto, s).checked && !QueryState(Cmd::FigureStyle0, s).checked);
    s.figureStyleLock = 2;
    CHECK(!QueryState(Cmd::FigureStyleAuto, s).checked && QueryState(Cmd::FigureStyle2, s).checked);
    CHECK(!QueryState(Cmd::FigureStyleLockCycle, s).checked);
    s.figureActivity = 2;
    CHECK(QueryState(Cmd::FigureActivityHigh, s).checked);
    CHECK(!QueryState(Cmd::FigureActivityLow, s).checked && !QueryState(Cmd::FigureActivityMedium, s).checked);
}
TEST(TestCommands_FigureCardLine) {   // ruling 13; U+00B7 is the middle dot
    FigureCard c; c.state = 0; c.style = L"House"; c.phrase = L"basic-eight"; c.bpm = 124.0f;
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 basic-eight \u00B7 124 BPM");
    c.bpm = 123.6f;
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 basic-eight \u00B7 124 BPM");   // rounded
    c.freeRun = true;
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 basic-eight \u00B7 124 BPM \u00B7 free");
    c.locked = true;
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 basic-eight \u00B7 124 BPM \u00B7 free (locked)");
    {   // flow plan Task 7: a flow piece says "flow"
        FigureCard f; f.state = 0; f.style = L"House"; f.phrase = L"party-07"; f.bpm = 124.0f; f.flow = true;
        CHECK(FigureCardLine(f) == L"Figure: House \u00B7 party-07 \u00B7 124 BPM \u00B7 flow");
        f.state = 1;   // Silence: no style, phrase or mode
        CHECK(FigureCardLine(f) == L"Figure: Silence \u00B7 124 BPM");
    }
    c.freeRun = false;
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 basic-eight \u00B7 124 BPM (locked)");
    c.locked = false; c.phrase.clear();                       // safe motion / neutral pose: no phrase
    CHECK(FigureCardLine(c) == L"Figure: House \u00B7 124 BPM");
    c.bpm = 0.0f;                                             // no BPM: left out
    CHECK(FigureCardLine(c) == L"Figure: House");
    c.bpm = 0.3f;                                             // rounds to 0: left out
    CHECK(FigureCardLine(c) == L"Figure: House");
    FigureCard st; st.bpm = 0.0f;
    st.state = 1; st.style = L"House"; st.phrase = L"basic-eight";
    CHECK(FigureCardLine(st) == L"Figure: Silence");
    st.state = 2; st.bpm = 124.0f;
    CHECK(FigureCardLine(st) == L"Figure: Warm-up \u00B7 124 BPM");
    st.state = 3; st.bpm = 128.0f;
    CHECK(FigureCardLine(st) == L"Figure: Peak \u00B7 128 BPM");
}
TEST(TestCommands_FigureKeyBindings) {
    CHECK(LookupKey(KeyScope::VKeyCtrl, '5') == Cmd::FigureToggle);
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, '5') == Cmd::FigureGlobalToggle);
    CHECK(LookupKey(KeyScope::VKeyCtrl, '6') == Cmd::FigureStyleLockCycle);
    CHECK(PrimaryKeyLabel(Cmd::FigureToggle) == L"Ctrl+5");
    CHECK(PrimaryKeyLabel(Cmd::FigureGlobalToggle) == L"Ctrl+Shift+5");
    CHECK(PrimaryKeyLabel(Cmd::FigureStyleLockCycle) == L"Ctrl+6");
    CHECK(PrimaryKeyLabel(Cmd::FigurePresetOn) == L"");
    CHECK(LookupKey(KeyScope::VKeyCtrlShift, '6') == Cmd::None);
}
