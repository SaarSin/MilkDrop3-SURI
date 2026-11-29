// context_menu_win32.cpp
//
// SURI: builds the right-click HMENU from MenuLayout() and the current AppSnapshot.

#include "context_menu.h"
#include "..\resstrings.h"

static std::wstring AutoChangeLabel(float seconds)
{
    if (seconds == 0.0f)
        return L"off";
    if (seconds == 16.0f)
        return L"15 sec";   // what F3 shows for its first step
    return std::to_wstring((int)seconds) + L" sec";
}

static std::wstring MenuEscape(const std::wstring& name)   // '&' would be a mnemonic
{
    std::wstring text;
    for (wchar_t ch : name) { if (ch == L'&') text += L'&'; text += ch; }
    return text;
}

static std::wstring ItemText(Cmd c, UINT labelId, const AppSnapshot& s)
{
    int ds, di;
    if (FigureDanceOf(c, &ds, &di))   // SURI (spike): a dance shows its own name
        return ds < 8 && di < kFigureDanceSlots ? MenuEscape(s.figureDanceName[ds][di]) : std::wstring();
    const int ch = FigureCharSlotOf(c);
    if (ch >= 0)   // SURI (dancer): a character slot shows the character's own name
        return ch < 4 ? MenuEscape(s.figureCharName[ch]) : std::wstring();
    std::wstring text = LoadResString(labelId);
    int slot = FigureStyleSlotOf(c);
    if (slot >= 0 && slot < 8) {   // SURI: a style slot shows the style's own name ('&' would be a mnemonic)
        text.clear();
        for (wchar_t ch : s.figureStyleName[slot]) { if (ch == L'&') text += L'&'; text += ch; }
    }
    else if (c == Cmd::FpsLimitCycle)
        text += L": " + FpsLimitMessage(s.fpsLimit);
    else if (c == Cmd::AutoChangeCycle)
        text += L": " + AutoChangeLabel(s.autoChangeSeconds);

    std::wstring key = PrimaryKeyLabel(c);
    if (!key.empty())
        text += L"\t" + key;
    return text;
}

static void AppendNodes(HMENU menu, const std::vector<MenuNode>& nodes, const AppSnapshot& s)
{
    for (const MenuNode& n : nodes) {
        switch (n.kind) {
        case MenuNodeKind::Separator:
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            break;
        case MenuNodeKind::Submenu: {
            HMENU sub = CreatePopupMenu();
            AppendNodes(sub, n.children, s);
            AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, LoadResString(n.labelId));
            break;
        }
        case MenuNodeKind::Item: {
            if (!CmdVisible(n.cmd, s)) break;   // SURI: style slots past the content's style count
            const int slot = FigureStyleSlotOf(n.cmd);
            if (slot >= 0 && slot < 8 && s.figureDanceCount[slot] > 0) {
                // SURI (spike): a style with dances is a submenu: All dances (the style lock), then each dance
                HMENU sub = CreatePopupMenu();
                CmdState st = QueryState(n.cmd, s);
                AppendMenuW(sub, MF_STRING | (st.enabled ? 0 : MF_GRAYED) | (st.checked ? MF_CHECKED : 0),
                            CmdToMenuId(n.cmd), L"All dances");
                AppendMenuW(sub, MF_SEPARATOR, 0, NULL);
                for (int i = 0; i < s.figureDanceCount[slot] && i < kFigureDanceSlots; i++) {
                    const Cmd dc = FigureDanceCmd(slot, i);
                    CmdState ds = QueryState(dc, s);
                    AppendMenuW(sub, MF_STRING | (ds.enabled ? 0 : MF_GRAYED) | (ds.checked ? MF_CHECKED : 0),
                                CmdToMenuId(dc), ItemText(dc, 0, s).c_str());
                }
                std::wstring label = MenuEscape(s.figureStyleName[slot]);
                if (s.figureStyleLock == slot) label += L"  (locked)";   // the locked style (a dance or all of them)
                AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, label.c_str());
                break;
            }
            CmdState st = QueryState(n.cmd, s);
            UINT flags = MF_STRING | (st.enabled ? 0 : MF_GRAYED) | (st.checked ? MF_CHECKED : 0);
            AppendMenuW(menu, flags, CmdToMenuId(n.cmd), ItemText(n.cmd, n.labelId, s).c_str());
            break;
        }
        }
    }
}

// SURI: any menu layout (the main menu, the tray menu)
HMENU BuildMenu(const std::vector<MenuNode>& nodes, const AppSnapshot& s)
{
    HMENU menu = CreatePopupMenu();
    AppendNodes(menu, nodes, s);
    return menu;
}

HMENU BuildContextMenu(const AppSnapshot& s)
{
    return BuildMenu(MenuLayout(), s);
}
