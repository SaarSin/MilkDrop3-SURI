// messages.h
//
// SURI: pure part of the custom messages / sprites feature: random message selection,
// sample milk2_msg.ini / milk2_img.ini templates and a UTF-16 ini writer.
// Unit-tested in code/tests/test_messages.cpp.

#pragma once

#include <string>

// Picks the (randomValue % n)-th (zero based) index whose hasText entry is true, where n is the
// number of true entries. Returns -1 when count <= 0 or no entry is true.
int PickRandomMessage(const bool* hasText, int count, int randomValue);

// Sample milk2_msg.ini: [font00], one English and one Hebrew message, with comments.
std::wstring MessagesIniTemplate();

// Sample milk2_img.ini: two sprites using textures that ship in content/textures.
std::wstring SpritesIniTemplate();

// Writes text as UTF-16LE with a BOM. Returns false when the file already exists or on failure.
bool WriteUtf16IniIfMissing(const wchar_t* path, const std::wstring& text);

// The numeric input mode a typed digit goes to (0 = custom message, as NUMERIC_INPUT_MODE_CUST_MSG).
// K / Shift+K set the sprite modes for their prompt only: once the prompt is closed (answered,
// cancelled or timed out), a new number is a custom message again. A digit that completes a
// number started inside the prompt keeps the prompt's mode.
inline int DigitInputMode(int mode, bool promptOpen, int digitsSoFar)
{
    return (promptOpen || digitsSoFar > 0) ? mode : 0;
}
