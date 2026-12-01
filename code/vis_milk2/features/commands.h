// commands.h
//
// SURI: one table of user commands. The keyboard, the right-click menu (and later the
// tray icon) all go through Cmd, so a command is defined once.
// Pure code: no D3D, no window; unit-tested in code/tests/test_commands.cpp.

#pragma once

#include <windows.h>
#include <string>
#include "shader_fx.h"

enum class Cmd : unsigned short {
    None = 0,
    // preset
    PresetNext, PresetPrev, PresetRandom, PresetLockToggle, PresetOrderToggle,
    PresetLoadMenu, PresetSave, PresetDelete, PresetEditMenu,
    PresetRateUp, PresetRateDown, ShaderLockCycle,
    PlaylistScreen,    // SURI: the session playlist (playlist_screen.h)
    // view
    ViewFullscreen, ViewStretch, ViewAlwaysOnTop, ViewFps, ViewPresetInfo,
    ViewRating, ViewShaderHelp, ViewSongTitle, ViewNowPlaying, FpsLimitCycle, AutoChangeCycle,
    ViewDesktopMode,   // SURI: wallpaper mode (desktop_mode.h)
    // SURI: calm motion - the current preset's own Speed / Sensitivity / Anti-flicker (calm.h)
    SpeedUp, SpeedDown, SensitivityUp, SensitivityDown, CalmReset,
    AntiFlickerOff, AntiFlickerSoft, AntiFlickerStrong,
    CalmMeterToggle, CalmApplySuggestion,   // SURI: calm meter (phase 15): measure / apply the suggestion
    // SURI: dancing figure (phase 17). Ctrl+5, Ctrl+Shift+5 and Ctrl+6 have keys; the rest are menu items.
    FigureToggle, FigureGlobalToggle, FigureStyleLockCycle,
    FigurePresetFollow, FigurePresetOn, FigurePresetOff,
    FigureStyleAuto, FigureStyle0, FigureStyle1, FigureStyle2, FigureStyle3,
    FigureStyle4, FigureStyle5, FigureStyle6, FigureStyle7,
    // SURI (spike): one dance of a style - style slot s, dance i is FigureDanceFirst + s * kFigureDanceSlots + i.
    // Drawn under their style's menu item (context_menu_win32.cpp), not in MenuLayout().
    FigureDanceFirst,
    FigureDanceLast = FigureDanceFirst + 8 * 24 - 1,
    FigureActivityLow, FigureActivityMedium, FigureActivityHigh,
    FigureModeFlow, FigureModeClassic,   // SURI: Figure > Dance mode (flow plan Task 7)
    FigureReload,                        // SURI: Figure > Reload dance content (phase 17 M6, spec 13.5)
    FigureChar0, FigureChar1, FigureChar2, FigureChar3,   // SURI: Figure > Character (a models\ subfolder each)
    // effects (right-click menu only)
    FxMirrorX, FxMirrorY, FxKaleido, FxRipple, FxZoomIn, FxSwapAxes, FxTunnel,
    FxInvert, FxMono, FxPosterize, FxHueSpin,
    FxBrightnessUp, FxBrightnessDown, FxContrastUp, FxContrastDown, FxClearAll,
    // SURI: sprites and custom messages (phase 9)
    SpriteLoadImage, SpriteLaunchPrompt, SpriteRemoveSelected, SpriteRemoveAll,
    SpriteBlendImage, SpriteBlendAlpha, SpriteBlendDecal, SpriteBlendAdditive,
    SpriteBlendColorMask, SpriteBlendColorKey, SpriteEditList,
    MessageRandom, MessagePrompt, MessageEditList,
    // help / app
    HelpOverlay, HelpUserGuide, HelpAuthoringGuide, HelpAbout,
    HelpSupport,   // SURI: Help > Buy me a coffee (opens kSupportUrl in the browser)
    AppQuit,
    Count
};

// Where a key is routed from; each scope is looked up at one place in the window procs.
enum class KeyScope : unsigned char {
    Char,        // WM_CHAR, in CPlugin::HandleRegularKey
    VKeyGlobal,  // WM_KEYDOWN, top of CPlugin::MyWindowProc (works even while editing text, like F2-F9)
    VKeyNormal,  // WM_KEYDOWN, CPlugin::MyWindowProc "case 3" (after waitstring and on-screen menu)
    VKeyAlt,     // WM_SYSKEYDOWN, StaticWndProc
    VKeyCtrl,       // SURI: WM_KEYDOWN, "case 3", Ctrl down (no Shift, no Alt)
    VKeyCtrlShift   // SURI: WM_KEYDOWN, "case 3", Ctrl+Shift down (no Alt)
};

struct KeyBinding { KeyScope scope; unsigned short key; Cmd cmd; };

const KeyBinding* KeyBindings(size_t* count);
Cmd  LookupKey(KeyScope scope, unsigned key);          // Cmd::None if unbound
std::wstring KeyLabel(const KeyBinding& b);            // "F7", "Alt+Enter", "Space", "Backspace", "`"
std::wstring PrimaryKeyLabel(Cmd c);                   // label of c's first binding, L"" if none

// SURI: the project's support page, opened by Help > Buy me a coffee
const wchar_t* const kSupportUrl = L"https://buymeacoffee.com/saarsin";

const UINT kCmdMenuIdBase = 41000;
UINT CmdToMenuId(Cmd c);
Cmd  MenuIdToCmd(UINT id);                             // Cmd::None outside (None, Count)

// What the menu needs to know to grey out / check items.
struct AppSnapshot {
    bool presetLockedByUser = false, presetLockedByCode = false, sequentialOrder = false;
    bool showFps = false, showPresetInfo = false, showRating = false, showShaderHelp = false, showHelp = false;
    bool alwaysOnTop = false, fullscreen = false, stretch = false;
    bool desktopMode = false, desktopAvailable = false;   // SURI: running as wallpaper / Progman exists
    bool loadMenuOpen = false, editMenuOpen = false;
    bool playlistOpen = false;     // SURI: m_UI_mode == UI_PLAYLIST
    bool textEditActive = false;   // waitstring active, or a Y/N prompt (UI_LOAD_DEL, UI_SAVE_OVERWRITE, UI_UPGRADE_PIXEL_SHADER)
    bool inputModeOpen = false;    // SURI: a list, menu or number prompt has the keys (m_UI_mode != UI_REGULAR, K / Y prompt)
    bool canDeleteCurrent = false; // m_nDirs <= m_nCurrentPreset < m_nPresets
    int  fpsLimit = 0;             // m_max_fps_w, 0 = unlimited
    float autoChangeSeconds = 0;   // m_fTimeBetweenPresets
    bool  shadersAvailable = false; // m_nMaxPSVersion > 0: effects need pixel shaders
    unsigned fxMask = 0;           // CPlugin::m_fx
    float fxBrightness = 1, fxContrast = 1;
    bool nowPlayingAvailable = false; // the media-controls reader has not failed (NowPlayingState != Unavailable)
    bool nowPlayingOn = false;        // CPlugin::m_bNowPlaying
    bool hasSongTitle = false;        // m_szSongTitle is not empty: T has something to show
    int spriteCount = 0;              // SURI: sprite slots with a texture
    int selectedSprite = -1;          // SURI: CPlugin::m_nSelectedSprite (-1 = none)
    int selectedSpriteBlend = -1;     // SURI: blend mode of the selected sprite (0..5), -1 = none
    int  antiFlicker = 0;             // SURI: AntiFlicker of the current preset (0 Off, 1 Soft, 2 Strong)
    bool hasPresetFile = false;       // SURI: a preset file is loaded, so the calm settings can be saved
    bool calmMeterOn = false;         // SURI: CPlugin::m_bCalmMeter (Ctrl+9)
    // SURI: dancing figure (phase 17)
    bool figureHasModel = false;      // a figure model was found (all figure commands need it)
    int  figurePreset = -1;           // nFigure of the current preset: -1 follow global, 0 off, 1 on
    bool figureGlobal = false;        // bFigure in milk2.ini
    bool figureOn = false;            // the figure is running now (the style commands need it)
    int  figureStyleCount = 0;        // dance styles of the loaded content (the menu shows at most 8)
    std::wstring figureStyleName[8];  // their display names, for the Style radio items
    int  figureStyleLock = -1;        // -1 Auto, else the locked style index (this session only)
    int  figureDanceCount[8] = {};    // SURI (spike): dances of each style slot (the menu shows at most kFigureDanceSlots)
    std::wstring figureDanceName[8][24];
    int  figureDanceLock = -1;        // -1 any dance of the locked style, else the locked dance index
    int  figureActivity = 1;          // nFigureActivity: 0 Low, 1 Medium, 2 High
    bool figureFlow = true;           // bFigureFlow: flow dance (true, the default) or Classic
    int  figureCharCount = 0;         // SURI: characters found (models\ subfolders with a model; the menu shows at most 4)
    std::wstring figureCharName[4];   // their menu labels
    int  figureChar = -1;             // the chosen character's index (-1 none)
};
// Effect commands <-> FxId (FxMirrorX.. FxHueSpin are in FxId order).
Cmd  FxCmd(FxId id);
bool CmdToFx(Cmd c, FxId* out);
// SURI: sprite blend commands -> var_blendmode value: Image 5, Alpha 0, Decal 1, Additive 2,
// ColorMask 3, ColorKey 4; -1 for any other command.
int  SpriteBlendOf(Cmd c);

struct CmdState { bool enabled; bool checked; };
CmdState QueryState(Cmd c, const AppSnapshot& s);
bool CmdVisible(Cmd c, const AppSnapshot& s);   // SURI: false only for style / character slots past their count

// SURI: dancing figure (phase 17). Pure helpers; the plugin does the I/O.
int  FigureNextPresetSetting(int current);            // Ctrl+5: -1 follow -> 1 on -> 0 off -> -1
bool FigureEffective(int presetSetting, bool global); // the preset's 0 / 1 wins, anything else follows global
std::wstring FigurePresetMessage(int presetSetting, bool global);   // L"Figure: on (this preset)" ...
std::wstring FigureGlobalMessage(bool global, int presetSetting);   // Ctrl+Shift+5 toast; notes a differing preset override
int  NextStyleLock(int current, int styleCount);      // Ctrl+6: -1 -> 0 .. count-1 -> -1; count 0 -> -1
int  FigureStyleSlotOf(Cmd c);                        // FigureStyleAuto -1, FigureStyle0..7 -> 0..7, else -2
const int kFigureDanceSlots = 24;                     // dances per style in the menu
// SURI (spike): a dance command -> its style slot and dance index (true), else false. FigureDanceCmd: the reverse
// (Cmd::None out of range).
bool FigureDanceOf(Cmd c, int* style, int* dance);
Cmd  FigureDanceCmd(int style, int dance);
std::wstring DanceLockMessage(const std::wstring& styleName, const std::wstring& danceName);   // L"Figure: House - Party (locked)"
int  FigureActivityOf(Cmd c);                         // Low 0, Medium 1, High 2, else -1
int  FigureModeOf(Cmd c);                             // FigureModeFlow 1, FigureModeClassic 0, else -1
int  FigureCharSlotOf(Cmd c);                         // SURI: FigureChar0..3 -> 0..3, else -1
std::wstring StyleLockMessage(int lock, const std::wstring& styleName);   // L"Figure: style Auto" / L"Figure: style House (locked)"

// The info card line. state: 0 Normal, 1 Silence, 2 Warm-up, 3 Peak. In a state the state's name
// replaces the style and the phrase is left out. The phrase has no style prefix.
struct FigureCard { int state = 0; std::wstring style, phrase; float bpm = 0; bool freeRun = false, locked = false,
                    flow = false;   // flow: the playing piece is flow dance (adds "flow", Normal only)
                    float trackerBpm = -1, trackerConf = -1; };   // SURI (spike): diagnostics, < 0 = not shown
std::wstring FigureCardLine(const FigureCard& c);

// F2: max fps 30 -> 60 -> 90 -> 120 -> 144 -> 240 -> 360 -> unlimited (0) -> 30
int          NextFpsLimit(int current);
std::wstring FpsLimitMessage(int limit);        // L"60 fps", L"unlimited fps"

// F3: time between presets 15 (16) -> 30 -> 60 -> 120 -> 180 sec -> off (preset locked)
struct AutoChangeStep { float seconds; float randSeconds; bool lockPreset; const wchar_t* message; };
AutoChangeStep NextAutoChange(float currentSeconds);
