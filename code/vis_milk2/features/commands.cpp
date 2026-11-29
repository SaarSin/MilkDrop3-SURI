// commands.cpp
//
// SURI: command table - see commands.h.

#include "commands.h"
#include <cstdio>

static const KeyBinding g_keyBindings[] = {
    { KeyScope::Char, 'h', Cmd::PresetNext },
    { KeyScope::Char, 'H', Cmd::PresetNext },
    { KeyScope::Char, '`', Cmd::PresetLockToggle },
    { KeyScope::Char, '~', Cmd::PresetLockToggle },
    { KeyScope::Char, 'r', Cmd::PresetOrderToggle },
    { KeyScope::Char, 'R', Cmd::PresetOrderToggle },   // SURI: Shift+R too
    { KeyScope::Char, 'l', Cmd::PresetLoadMenu },
    { KeyScope::Char, 'L', Cmd::PresetLoadMenu },
    { KeyScope::Char, 's', Cmd::PresetSave },
    { KeyScope::Char, 'S', Cmd::PresetSave },
    { KeyScope::Char, 'm', Cmd::PresetEditMenu },
    { KeyScope::Char, 'M', Cmd::PresetEditMenu },
    { KeyScope::Char, '+', Cmd::PresetRateUp },
    { KeyScope::Char, '-', Cmd::PresetRateDown },
    { KeyScope::Char, 'd', Cmd::ShaderLockCycle },
    { KeyScope::Char, 'D', Cmd::ShaderLockCycle },
    { KeyScope::Char, 'p', Cmd::PlaylistScreen },
    { KeyScope::Char, 'P', Cmd::PlaylistScreen },
    { KeyScope::Char, 't', Cmd::ViewSongTitle },
    { KeyScope::Char, 'T', Cmd::ViewSongTitle },
    { KeyScope::Char, 'k', Cmd::SpriteLaunchPrompt },   // SURI: Shift+K (remove) stays in HandleRegularKey
    { KeyScope::Char, 'y', Cmd::MessagePrompt },
    { KeyScope::Char, 'Y', Cmd::MessagePrompt },
    { KeyScope::VKeyGlobal, VK_F2, Cmd::FpsLimitCycle },
    { KeyScope::VKeyGlobal, VK_F3, Cmd::AutoChangeCycle },
    { KeyScope::VKeyGlobal, VK_F4, Cmd::ViewPresetInfo },
    { KeyScope::VKeyGlobal, VK_F5, Cmd::ViewFps },
    { KeyScope::VKeyGlobal, VK_F6, Cmd::ViewRating },
    { KeyScope::VKeyGlobal, VK_F7, Cmd::ViewAlwaysOnTop },
    { KeyScope::VKeyGlobal, VK_F9, Cmd::ViewShaderHelp },
    { KeyScope::VKeyNormal, VK_SPACE, Cmd::PresetRandom },
    { KeyScope::VKeyNormal, VK_BACK, Cmd::PresetPrev },
    { KeyScope::VKeyNormal, VK_F1, Cmd::HelpOverlay },
    { KeyScope::VKeyAlt, VK_RETURN, Cmd::ViewFullscreen },
    // SURI: Stretch has no key. Alt+Shift is the Windows keyboard-language switch.
    { KeyScope::VKeyAlt, VK_F4, Cmd::AppQuit },
    // SURI: calm motion. The main-keyboard key comes first: it is the one shown in the menu.
    { KeyScope::VKeyCtrl, VK_OEM_PLUS, Cmd::SensitivityUp },
    { KeyScope::VKeyCtrl, VK_ADD, Cmd::SensitivityUp },
    { KeyScope::VKeyCtrl, VK_OEM_MINUS, Cmd::SensitivityDown },
    { KeyScope::VKeyCtrl, VK_SUBTRACT, Cmd::SensitivityDown },
    { KeyScope::VKeyCtrl, '0', Cmd::CalmReset },
    { KeyScope::VKeyCtrl, '9', Cmd::CalmMeterToggle },       // SURI: calm meter (phase 15)
    { KeyScope::VKeyCtrl, '7', Cmd::CalmApplySuggestion },
    { KeyScope::VKeyCtrl, '5', Cmd::FigureToggle },          // SURI: dancing figure (phase 17)
    { KeyScope::VKeyCtrl, '6', Cmd::FigureStyleLockCycle },
    { KeyScope::VKeyCtrlShift, '5', Cmd::FigureGlobalToggle },
    { KeyScope::VKeyCtrlShift, VK_OEM_PLUS, Cmd::SpeedUp },
    { KeyScope::VKeyCtrlShift, VK_ADD, Cmd::SpeedUp },
    { KeyScope::VKeyCtrlShift, VK_OEM_MINUS, Cmd::SpeedDown },
    { KeyScope::VKeyCtrlShift, VK_SUBTRACT, Cmd::SpeedDown },
};

const KeyBinding* KeyBindings(size_t* count)
{
    *count = sizeof(g_keyBindings) / sizeof(g_keyBindings[0]);
    return g_keyBindings;
}

Cmd LookupKey(KeyScope scope, unsigned key)
{
    for (const KeyBinding& b : g_keyBindings)
        if (b.scope == scope && b.key == key)
            return b.cmd;
    return Cmd::None;
}

static std::wstring VKeyName(unsigned short vk)
{
    if (vk >= VK_F1 && vk <= VK_F12)
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    switch (vk) {
    case VK_SPACE:  return L"Space";
    case VK_BACK:   return L"Backspace";
    case VK_RETURN: return L"Enter";
    case VK_SHIFT:  return L"Shift";
    case VK_OEM_PLUS:  case VK_ADD:      return L"+";
    case VK_OEM_MINUS: case VK_SUBTRACT: return L"-";
    }
    return std::wstring(1, (wchar_t)vk);
}

std::wstring KeyLabel(const KeyBinding& b)
{
    switch (b.scope) {
    case KeyScope::Char:    return std::wstring(1, (wchar_t)b.key);
    case KeyScope::VKeyAlt: return L"Alt+" + VKeyName(b.key);
    case KeyScope::VKeyCtrl:      return L"Ctrl+" + VKeyName(b.key);
    case KeyScope::VKeyCtrlShift: return L"Ctrl+Shift+" + VKeyName(b.key);
    default:                return VKeyName(b.key);
    }
}

std::wstring PrimaryKeyLabel(Cmd c)
{
    for (const KeyBinding& b : g_keyBindings)
        if (b.cmd == c)
            return KeyLabel(b);
    return L"";
}

UINT CmdToMenuId(Cmd c)
{
    return kCmdMenuIdBase + (UINT)c;
}

Cmd MenuIdToCmd(UINT id)
{
    if (id <= kCmdMenuIdBase || id >= kCmdMenuIdBase + (UINT)Cmd::Count)
        return Cmd::None;
    return (Cmd)(id - kCmdMenuIdBase);
}

Cmd FxCmd(FxId id)
{
    return (Cmd)((unsigned)Cmd::FxMirrorX + (unsigned)id);
}

bool CmdToFx(Cmd c, FxId* out)
{
    if (c < Cmd::FxMirrorX || c > Cmd::FxHueSpin)
        return false;
    *out = (FxId)((unsigned)c - (unsigned)Cmd::FxMirrorX);
    return true;
}

int SpriteBlendOf(Cmd c)
{
    switch (c) {
    case Cmd::SpriteBlendImage:     return 5;
    case Cmd::SpriteBlendAlpha:     return 0;
    case Cmd::SpriteBlendDecal:     return 1;
    case Cmd::SpriteBlendAdditive:  return 2;
    case Cmd::SpriteBlendColorMask: return 3;
    case Cmd::SpriteBlendColorKey:  return 4;
    default:                        return -1;
    }
}

CmdState QueryState(Cmd c, const AppSnapshot& s)
{
    CmdState st = { true, false };

    switch (c) {
    case Cmd::PresetLockToggle:  st.checked = s.presetLockedByUser; break;
    case Cmd::PresetOrderToggle: st.checked = s.sequentialOrder; break;
    case Cmd::PresetLoadMenu:    st.checked = s.loadMenuOpen; break;
    case Cmd::PresetEditMenu:    st.checked = s.editMenuOpen; break;
    case Cmd::PlaylistScreen:    // SURI: it does nothing while text is typed or a prompt is open
        st.checked = s.playlistOpen; st.enabled = s.playlistOpen || !s.textEditActive; break;
    case Cmd::ViewFullscreen:    st.checked = s.fullscreen; break;
    case Cmd::ViewStretch:       st.checked = s.stretch; break;
    case Cmd::ViewAlwaysOnTop:   st.checked = s.alwaysOnTop; break;
    case Cmd::ViewDesktopMode:   // SURI
        st.enabled = s.desktopAvailable; st.checked = s.desktopMode; break;
    case Cmd::ViewFps:           st.checked = s.showFps; break;
    case Cmd::ViewPresetInfo:    st.checked = s.showPresetInfo; break;
    case Cmd::ViewRating:        st.checked = s.showRating; break;
    case Cmd::ViewShaderHelp:    st.checked = s.showShaderHelp; break;
    case Cmd::HelpOverlay:       st.checked = s.showHelp; break;
    case Cmd::PresetRandom:      st.enabled = !s.presetLockedByCode; break;
    case Cmd::PresetDelete:      st.enabled = s.canDeleteCurrent; break;
    case Cmd::ViewSongTitle:     st.enabled = s.hasSongTitle; break;
    case Cmd::ViewNowPlaying:    st.enabled = s.nowPlayingAvailable; st.checked = s.nowPlayingOn; break;
    // SURI: sprites and messages. File dialogs and Notepad would hide behind a full-screen window.
    case Cmd::SpriteLoadImage:
    case Cmd::SpriteEditList:
    case Cmd::MessageEditList:      st.enabled = !s.fullscreen; break;
    case Cmd::SpriteLaunchPrompt:
    case Cmd::MessagePrompt:        st.enabled = !s.textEditActive; break;
    case Cmd::SpriteRemoveSelected: st.enabled = s.selectedSprite >= 0; break;
    case Cmd::SpriteRemoveAll:      st.enabled = s.spriteCount > 0; break;
    // SURI: calm motion changes the preset file, so it needs one, and no list, menu or prompt
    // may have the keys
    case Cmd::SpeedUp: case Cmd::SpeedDown: case Cmd::SensitivityUp: case Cmd::SensitivityDown:
    case Cmd::CalmReset:
        st.enabled = s.hasPresetFile && !s.textEditActive && !s.inputModeOpen; break;
    case Cmd::AntiFlickerOff: case Cmd::AntiFlickerSoft: case Cmd::AntiFlickerStrong:
        st.enabled = s.hasPresetFile && !s.textEditActive && !s.inputModeOpen;
        st.checked = s.antiFlicker == (int)((unsigned)c - (unsigned)Cmd::AntiFlickerOff); break;
    // SURI: calm meter. Applying needs the meter on: it applies what the meter shows (phase 15 rule).
    case Cmd::CalmMeterToggle:
        st.enabled = s.hasPresetFile && !s.textEditActive && !s.inputModeOpen; st.checked = s.calmMeterOn; break;
    case Cmd::CalmApplySuggestion:
        st.enabled = s.hasPresetFile && !s.textEditActive && !s.inputModeOpen && s.calmMeterOn; break;
    // SURI: dancing figure. All need a model and no list, menu or prompt with the keys (ruling 23);
    // the per-preset ones also a preset file; the style ones a running figure (ruling 10).
    case Cmd::FigureToggle:
    case Cmd::FigurePresetFollow: case Cmd::FigurePresetOn: case Cmd::FigurePresetOff:
        st.enabled = s.figureHasModel && s.hasPresetFile && !s.textEditActive && !s.inputModeOpen;
        if (c == Cmd::FigurePresetFollow) st.checked = s.figurePreset != 0 && s.figurePreset != 1;
        if (c == Cmd::FigurePresetOn)     st.checked = s.figurePreset == 1;
        if (c == Cmd::FigurePresetOff)    st.checked = s.figurePreset == 0;
        break;
    case Cmd::FigureGlobalToggle:
        st.enabled = s.figureHasModel && !s.textEditActive && !s.inputModeOpen; st.checked = s.figureGlobal; break;
    case Cmd::FigureActivityLow: case Cmd::FigureActivityMedium: case Cmd::FigureActivityHigh:
        st.enabled = s.figureHasModel && !s.textEditActive && !s.inputModeOpen;
        st.checked = s.figureActivity == FigureActivityOf(c); break;
    case Cmd::FigureModeFlow: case Cmd::FigureModeClassic:
        st.enabled = s.figureHasModel && !s.textEditActive && !s.inputModeOpen;
        st.checked = (s.figureFlow ? 1 : 0) == FigureModeOf(c); break;
    case Cmd::FigureReload:   // M6: loads the dance content again (the figure may be on or off)
        st.enabled = s.figureHasModel && !s.textEditActive && !s.inputModeOpen; break;
    case Cmd::FigureChar0: case Cmd::FigureChar1: case Cmd::FigureChar2: case Cmd::FigureChar3:
        st.enabled = s.figureHasModel && !s.textEditActive && !s.inputModeOpen;
        st.checked = s.figureChar == FigureCharSlotOf(c); break;
    case Cmd::FigureStyleLockCycle:
    case Cmd::FigureStyleAuto:
    case Cmd::FigureStyle0: case Cmd::FigureStyle1: case Cmd::FigureStyle2: case Cmd::FigureStyle3:
    case Cmd::FigureStyle4: case Cmd::FigureStyle5: case Cmd::FigureStyle6: case Cmd::FigureStyle7:
        st.enabled = s.figureHasModel && s.figureOn && !s.textEditActive && !s.inputModeOpen;
        if (c != Cmd::FigureStyleLockCycle) st.checked = s.figureStyleLock == FigureStyleSlotOf(c) && s.figureDanceLock < 0;
        break;
    default: break;
    }
    {
        int ds, di;
        if (FigureDanceOf(c, &ds, &di)) {
            st.enabled = s.figureHasModel && s.figureOn && !s.textEditActive && !s.inputModeOpen;
            st.checked = s.figureStyleLock == ds && s.figureDanceLock == di;
        }
    }

    if (SpriteBlendOf(c) >= 0) {
        st.enabled = s.selectedSprite >= 0;
        st.checked = st.enabled && s.selectedSpriteBlend == SpriteBlendOf(c);
    }

    // SURI: in wallpaper mode the window is not ours to resize
    if (s.desktopMode && (c == Cmd::ViewFullscreen || c == Cmd::ViewStretch))
        st.enabled = false;

    // effects: need pixel shaders; the +/- items stop at the ends of the range
    if (c >= Cmd::FxMirrorX && c <= Cmd::FxClearAll) {
        FxId id;
        if (!s.shadersAvailable) st.enabled = false;
        if (CmdToFx(c, &id)) st.checked = (s.fxMask & (1u << (unsigned)id)) != 0;
        switch (c) {
        case Cmd::FxBrightnessUp:   st.enabled = st.enabled && StepLevel(s.fxBrightness, +1) != s.fxBrightness; break;
        case Cmd::FxBrightnessDown: st.enabled = st.enabled && StepLevel(s.fxBrightness, -1) != s.fxBrightness; break;
        case Cmd::FxContrastUp:     st.enabled = st.enabled && StepLevel(s.fxContrast, +1) != s.fxContrast; break;
        case Cmd::FxContrastDown:   st.enabled = st.enabled && StepLevel(s.fxContrast, -1) != s.fxContrast; break;
        case Cmd::FxClearAll:
            st.enabled = st.enabled && (s.fxMask != 0 || s.fxBrightness != 1.0f || s.fxContrast != 1.0f); break;
        default: break;
        }
    }

    // while the user is typing (or answering Y/N), or the playlist screen is open,
    // preset commands would fight it
    bool presetCmd = (c >= Cmd::PresetNext && c <= Cmd::ShaderLockCycle) || c == Cmd::ViewSongTitle;
    if ((s.textEditActive || s.playlistOpen) && presetCmd)
        st.enabled = false;

    return st;
}

int NextFpsLimit(int current)
{
    static const int steps[] = { 0, 30, 60, 90, 120, 144, 240, 360 };
    const int n = sizeof(steps) / sizeof(steps[0]);
    for (int i = 0; i < n; i++)
        if (steps[i] == current)
            return steps[(i + 1) % n];
    return 30;
}

std::wstring FpsLimitMessage(int limit)
{
    if (limit == 0)
        return L"unlimited fps";
    return std::to_wstring(limit) + L" fps";
}

AutoChangeStep NextAutoChange(float currentSeconds)
{
    // 16 (shown as "15 sec") is what the F3 key has always used
    static const AutoChangeStep steps[] = {
        {   0.0f, 0.0f, true,  L"unlimited sec" },
        {  16.0f, 5.0f, false, L"15 sec" },
        {  30.0f, 5.0f, false, L"30 sec" },
        {  60.0f, 5.0f, false, L"60 sec" },
        { 120.0f, 5.0f, false, L"120 sec" },
        { 180.0f, 5.0f, false, L"180 sec" },
    };
    const int n = sizeof(steps) / sizeof(steps[0]);
    for (int i = 0; i < n; i++)
        if (steps[i].seconds == currentSeconds)
            return steps[(i + 1) % n];
    return steps[2];
}

bool CmdVisible(Cmd c, const AppSnapshot& s)
{
    int ds, di;
    if (FigureDanceOf(c, &ds, &di)) return ds < s.figureStyleCount && di < s.figureDanceCount[ds];
    const int ch = FigureCharSlotOf(c);
    if (ch >= 0) return ch < s.figureCharCount;
    int slot = FigureStyleSlotOf(c);
    return slot < 0 || slot < s.figureStyleCount;
}

bool FigureDanceOf(Cmd c, int* style, int* dance)
{
    if (c < Cmd::FigureDanceFirst || c > Cmd::FigureDanceLast) return false;
    const int k = (int)((unsigned)c - (unsigned)Cmd::FigureDanceFirst);
    if (style) *style = k / kFigureDanceSlots;
    if (dance) *dance = k % kFigureDanceSlots;
    return true;
}

Cmd FigureDanceCmd(int style, int dance)
{
    if (style < 0 || style >= 8 || dance < 0 || dance >= kFigureDanceSlots) return Cmd::None;
    return (Cmd)((unsigned)Cmd::FigureDanceFirst + (unsigned)(style * kFigureDanceSlots + dance));
}

std::wstring DanceLockMessage(const std::wstring& styleName, const std::wstring& danceName)
{
    return L"Figure: " + styleName + L" - " + danceName + L" (locked)";
}

int FigureNextPresetSetting(int current)
{
    if (current == 1) return 0;
    if (current == 0) return -1;
    return 1;
}

bool FigureEffective(int presetSetting, bool global)
{
    if (presetSetting == 0 || presetSetting == 1)
        return presetSetting == 1;
    return global;
}

std::wstring FigurePresetMessage(int presetSetting, bool global)
{
    if (presetSetting == 1) return L"Figure: on (this preset)";
    if (presetSetting == 0) return L"Figure: off (this preset)";
    return global ? L"Figure: follow global (on)" : L"Figure: follow global (off)";
}

std::wstring FigureGlobalMessage(bool global, int presetSetting)
{
    std::wstring msg = global ? L"Figure: on" : L"Figure: off";
    if (presetSetting == 1 && !global) msg += L" (this preset: on)";
    else if (presetSetting == 0 && global) msg += L" (this preset: off)";
    return msg;
}

int NextStyleLock(int current, int styleCount)
{
    if (styleCount <= 0) return -1;
    if (current < -1 || current >= styleCount) return -1;
    return current + 1 < styleCount ? current + 1 : -1;
}

int FigureStyleSlotOf(Cmd c)
{
    if (c == Cmd::FigureStyleAuto) return -1;
    if (c >= Cmd::FigureStyle0 && c <= Cmd::FigureStyle7)
        return (int)((unsigned)c - (unsigned)Cmd::FigureStyle0);
    return -2;
}

int FigureCharSlotOf(Cmd c)
{
    if (c >= Cmd::FigureChar0 && c <= Cmd::FigureChar3)
        return (int)((unsigned)c - (unsigned)Cmd::FigureChar0);
    return -1;
}

int FigureModeOf(Cmd c)
{
    if (c == Cmd::FigureModeFlow) return 1;
    if (c == Cmd::FigureModeClassic) return 0;
    return -1;
}

int FigureActivityOf(Cmd c)
{
    if (c >= Cmd::FigureActivityLow && c <= Cmd::FigureActivityHigh)
        return (int)((unsigned)c - (unsigned)Cmd::FigureActivityLow);
    return -1;
}

std::wstring StyleLockMessage(int lock, const std::wstring& styleName)
{
    if (lock < 0) return L"Figure: style Auto";
    return L"Figure: style " + styleName + L" (locked)";
}

std::wstring FigureCardLine(const FigureCard& c)
{
    static const wchar_t* const kStates[] = { L"", L"Silence", L"Warm-up", L"Peak" };
    const std::wstring dot = L" \u00B7 ";   // middle dot
    std::wstring s = L"Figure: ";
    s += (c.state >= 1 && c.state <= 3) ? std::wstring(kStates[c.state]) : c.style;
    if (c.state == 0 && !c.phrase.empty())
        s += dot + c.phrase;
    int bpm = (int)(c.bpm + 0.5f);
    if (c.bpm > 0.0f && bpm > 0)
        s += dot + std::to_wstring(bpm) + L" BPM";
    if (c.state == 0 && c.flow) s += dot + L"flow";
    if (c.freeRun) s += dot + L"free";
    if (c.locked)  s += L" (locked)";
    if (c.trackerConf >= 0.0f) {   // SURI (spike, diagnostics): what the beat tracker hears
        wchar_t buf[64];
        swprintf_s(buf, L"  [beat %d BPM, conf %.2f]", (int)(c.trackerBpm + 0.5f), c.trackerConf);
        s += buf;
    }
    return s;
}
