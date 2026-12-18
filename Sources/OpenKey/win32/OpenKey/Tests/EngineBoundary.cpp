// Boundary tests for the shared engine (SEC-11, SEC-12), macro rules (SEC-09),
// smart-switch records (HARD-02) and typing history (SEC-01, SEC-17). Build with AddressSanitizer: reads outside
// TypingWord, charData or saved data stop the run with a report.
#include "../../../engine/Engine.h"
#include "../../../engine/Macro.h"
#include "../../../engine/SmartSwitchKey.h"
#include <cstdio>
#include <string>
#include <vector>

// Settings normally defined by the platform adapter (AppDelegate.cpp on Windows)
int vLanguage, vInputType, vFreeMark, vCodeTable, vCheckSpelling, vUseModernOrthography, vQuickTelex;
int vSwitchKeyStatus, vRestoreIfWrongSpelling, vFixRecommendBrowser, vUseMacro, vUseMacroInEnglishMode;
int vAutoCapsMacro, vSendKeyStepByStep, vUseSmartSwitchKey, vUpperCaseFirstChar, vTempOffSpelling;
int vAllowConsonantZFWJ, vQuickStartConsonant, vQuickEndConsonant, vOtherLanguage, vRememberCode, vTempOffOpenKey;

static vKeyHookState* hook;
static int failures = 0;
static std::wstring screen; // what the target application shows
static const Uint32 unwritten = 0xDEADBEEF;

static void fail(const char* test, const std::string& detail) {
    ++failures;
    std::printf("FAIL %s: %s\n", test, detail.c_str());
}

static std::string narrow(const std::wstring& text) {
    std::string out;
    for (wchar_t c : text) {
        if (c < 0x80) out += (char)c;
        else { char buffer[12]; std::snprintf(buffer, sizeof buffer, "\\u%04X", (unsigned)c); out += buffer; }
    }
    return out;
}

// Character the Windows adapter would type for engine output or a pressed key (Unicode table)
static wchar_t toCharacter(Uint32 data) {
    const wchar_t code = (wchar_t)(data & CHAR_MASK);
    if (data & CHAR_CODE_MASK) return code;
    if (code >= L'A' && code <= L'Z') return (data & CAPS_MASK) ? code : (wchar_t)(code + 32);
    if (code == KEY_SPACE) return L' ';
    if (code == KEY_LEFT_BRACKET) return L'[';
    if (code == KEY_RIGHT_BRACKET) return L']';
    if (code == KEY_DOT) return L'.';
    if (code >= L'0' && code <= L'9') return code;
    return L'?';
}

static void reset(int inputType = vTelex) {
    vLanguage = 1;
    vInputType = inputType;
    vCodeTable = 0;
    vFreeMark = 0;
    vCheckSpelling = 0;
    vUseModernOrthography = 1;
    vQuickTelex = 0;
    vRestoreIfWrongSpelling = 0;
    vUseMacro = 0;
    vUseMacroInEnglishMode = 0;
    vUpperCaseFirstChar = 0;
    vTempOffSpelling = 0;
    vAllowConsonantZFWJ = 1;
    vQuickStartConsonant = 0;
    vQuickEndConsonant = 0;
    vTempOffOpenKey = 0;
    hook = (vKeyHookState*)vKeyInit();
    startNewSession();
    screen.clear();
}

// Press a key, check the output invariants and apply the result to the screen as OpenKey.cpp does
static void press(const char* test, Uint16 key, bool caps = false) {
    for (Uint32& slot : hook->charData) slot = unwritten;
    vKeyHandleEvent(vKeyEvent::Keyboard, vKeyEventState::KeyDown, key, caps ? 1 : 0, false);

    const Byte code = hook->code;
    if (code == vDoNothing) {
        if (key == KEY_DELETE) { if (!screen.empty()) screen.pop_back(); }
        else screen += toCharacter(key | (caps ? CAPS_MASK : 0));
        return;
    }
    if (code != vWillProcess && code != vRestore && code != vRestoreAndStartNewSession) return;

    if (hook->newCharCount > MAX_BUFF) {
        fail(test, "newCharCount " + std::to_string(hook->newCharCount) + " exceeds MAX_BUFF");
        return;
    }
    if (hook->backspaceCount >= MAX_BUFF)
        fail(test, "backspaceCount " + std::to_string(hook->backspaceCount) + " would be ignored by the adapter");
    for (int i = 0; i < hook->newCharCount; ++i) {
        if (hook->charData[i] == unwritten) {
            fail(test, "charData[" + std::to_string(i) + "] reported but not written");
            return;
        }
    }
    for (int i = 0; i < hook->backspaceCount && !screen.empty(); ++i) screen.pop_back();
    for (int i = hook->newCharCount - 1; i >= 0; --i) screen += toCharacter(hook->charData[i]);
    if (code != vWillProcess) screen += toCharacter(key | (caps ? CAPS_MASK : 0));
    if (code == vRestoreAndStartNewSession) startNewSession();
}

static void type(const char* test, const std::string& keys) {
    for (char c : keys) {
        if (c == ' ') press(test, KEY_SPACE);
        else if (c == '[') press(test, KEY_LEFT_BRACKET);
        else if (c == ']') press(test, KEY_RIGHT_BRACKET);
        else if (c == '<') press(test, KEY_DELETE);
        else if (c == '.') press(test, KEY_DOT);
        else if (c >= '0' && c <= '9') press(test, (Uint16)c);
        else if (c >= 'A' && c <= 'Z') press(test, (Uint16)c, true);
        else press(test, (Uint16)(c - 32));
    }
}

static void expectScreen(const char* test, const std::wstring& expected) {
    if (screen != expected) fail(test, "screen \"" + narrow(screen) + "\", expected \"" + narrow(expected) + "\"");
}

// SEC-11: standalone keys on an empty word must not read TypingWord[-1]
static void standaloneOnEmptyWord() {
    const struct { int inputType; const char* keys; const char* name; } cases[] = {
        { vTelex, "w", "telex w" },
        { vTelex, "[", "telex [" },
        { vTelex, "]", "telex ]" },
        { vTelex, "ww", "telex ww" },
        { vTelex, "w<w", "telex w backspace w" },
        { vTelex, "a w", "telex w after space" },
        { vTelex, "[[]]ww", "telex repeated corrections" },
        { vVNI, "7", "vni 7" },
        { vVNI, "8", "vni 8" },
        { vSimpleTelex1, "w", "simple telex 1 w" },
        { vSimpleTelex2, "w", "simple telex 2 w" },
        { vSimpleTelex2, "w<w", "simple telex 2 w backspace w" },
    };
    for (const auto& c : cases) {
        reset(c.inputType);
        type(c.name, c.keys);
        reset(c.inputType);
        vCheckSpelling = 1;
        type(c.name, c.keys);
    }
}

// SEC-12: quick consonant expansion must publish only the characters it wrote
static void quickConsonantNormalWords() {
    const struct { const char* keys; const wchar_t* expected; } cases[] = {
        { "fa ", L"pha " },
        { "ja ", L"gia " },
        { "Fa ", L"Pha " },
        { "FA ", L"PHA " },
        { "ag ", L"ang " },
        { "ah ", L"anh " },
        { "ak ", L"ach " },
        { "AG ", L"ANG " },
        { "fag ", L"phang " },
        { "jg ", L"ging " },
        { "bg ", L"bg " },
    };
    for (const auto& c : cases) {
        reset();
        vQuickStartConsonant = 1;
        vQuickEndConsonant = 1;
        type(c.keys, c.keys);
        expectScreen(c.keys, c.expected);
    }
}

static void quickConsonantNearCapacity() {
    for (int length = MAX_BUFF - 3; length <= MAX_BUFF + 2; ++length) {
        const struct { bool start, end; const char* name; } kinds[] = {
            { true, false, "start" }, { false, true, "end" }, { true, true, "start and end" },
        };
        for (const auto& kind : kinds) {
            // f bbb...b    /    bbb...b a g    /    f bbb...b a g
            std::string word = kind.start ? "f" : "";
            std::wstring expanded = kind.start ? L"ph" : L"";
            const int tail = kind.end ? 2 : 0;
            const int fill = length - (int)word.size() - tail;
            word += std::string(fill, 'b');
            expanded += std::wstring(fill, L'b');
            if (kind.end) { word += "ag"; expanded += L"ang"; }

            const int expandedLength = length + (kind.start ? 1 : 0) + (kind.end ? 1 : 0);
            const bool fits = length <= MAX_BUFF && expandedLength <= MAX_BUFF;
            std::wstring expected = fits ? expanded : std::wstring(word.begin(), word.end());
            expected += L' ';

            const std::string name = std::string(kind.name) + " length " + std::to_string(length);
            reset();
            vQuickStartConsonant = 1;
            vQuickEndConsonant = 1;
            type(name.c_str(), word + " ");
            expectScreen(name.c_str(), expected);

            // the word after a failed expansion must still edit normally
            type(name.c_str(), "ba ");
            expectScreen(name.c_str(), expected + L"ba ");
        }
    }
}

static void quickConsonantDoubleUnitTables() {
    for (int table = 1; table <= 4; ++table) {
        for (int length = MAX_BUFF - 2; length <= MAX_BUFF + 1; ++length) {
            const std::string name = "code table " + std::to_string(table) + " length " + std::to_string(length);
            reset();
            vCodeTable = table;
            vQuickStartConsonant = 1;
            vQuickEndConsonant = 1;
            type(name.c_str(), "f" + std::string(length - 3, 'b') + "ag ");
        }
    }
}

static std::vector<Byte> savedMacros() {
    std::vector<Byte> bytes;
    getMacroSaveData(bytes);
    return bytes;
}

static std::string expansionOf(const std::string& shortcut) {
    std::vector<std::vector<Uint32>> keys;
    std::vector<std::string> texts, contents;
    getAllMacro(keys, texts, contents);
    for (size_t i = 0; i < texts.size(); i++)
        if (texts[i] == shortcut) return contents[i];
    return "<missing>";
}

// Appends one record in the saved macro format (count is patched by the caller).
static void appendMacroRecord(std::vector<Byte>& data, const std::string& shortcut, const std::string& expansion) {
    data.push_back((Byte)shortcut.size());
    data.insert(data.end(), shortcut.begin(), shortcut.end());
    data.push_back((Byte)expansion.size());
    data.push_back((Byte)(expansion.size() >> 8));
    data.insert(data.end(), expansion.begin(), expansion.end());
}

// SEC-09: shortcuts allow no control characters; expansions allow tab and line breaks
// (stored as "\n") from the editor and saved settings.
static void macroControlCharacters() {
    const char* test = "macro control characters";
    vCodeTable = 0;
    initMacroMap(nullptr, 0);
    if (!addMacro("vn", "Vi\xe1\xbb\x87t Nam") || !addMacro("tab", "a\tb"))
        fail(test, "Vietnamese text or a tab in an expansion was rejected");
    if (!addMacro("sig", "Line 1\r\nLine 2\rLine 3\nEnd") || expansionOf("sig") != "Line 1\nLine 2\nLine 3\nEnd")
        fail(test, "line breaks were not stored as \\n: " + expansionOf("sig"));

    const auto before = savedMacros();
    const struct { const char* shortcut; const char* expansion; const char* what; } rejected[] = {
        {"a\tb", "x", "tab in a shortcut"},
        {"a\rb", "x", "carriage return in a shortcut"},
        {"a\nb", "x", "line feed in a shortcut"},
        {"a\x1b", "x", "escape in a shortcut"},
        {"a\x7f", "x", "DEL in a shortcut"},
        {"a\xc2\x85", "x", "C1 next-line in a shortcut"},
        {"esc", "x\x1b[31m", "escape in an expansion"},
        {"bel", "x\x07", "bell in an expansion"},
        {"del", "x\x7f", "DEL in an expansion"},
        {"csi", "x\xc2\x9b" "31m", "C1 CSI in an expansion"},
        {"bad", "\xff", "invalid UTF-8"},
        {"", "x", "empty shortcut"},
        {"empty", "", "empty expansion"},
        {"vn", "changed\x1b", "update with an escape"},
    };
    for (const auto& entry : rejected) {
        if (addMacro(entry.shortcut, entry.expansion)) fail(test, std::string("accepted ") + entry.what);
    }
    if (savedMacros() != before || expansionOf("vn") != "Vi\xe1\xbb\x87t Nam")
        fail(test, "a rejected macro changed the stored macros");

    // Size limits of the saved format, counted after line breaks are cleaned.
    if (!addMacro(std::string(255, 's'), "x") || addMacro(std::string(256, 's'), "x"))
        fail(test, "shortcut limit is not 255 bytes");
    if (!addMacro("long", std::string(65535, 'a')) || addMacro("longer", std::string(65536, 'a')))
        fail(test, "expansion limit is not 65535 bytes");
    if (!addMacro("crlf", std::string(32767, 'a') + "\r\n" + std::string(32767, 'a')))
        fail(test, "a CRLF pair is not counted as one stored byte");

    // Saved settings can be edited by other programs: bad records are skipped, the rest load.
    std::vector<Byte> data(2);
    appendMacroRecord(data, "ok", "fine");
    appendMacroRecord(data, "esc", "x\x1b");
    appendMacroRecord(data, "t\tb", "y");
    appendMacroRecord(data, "win", "1\r\n2");
    appendMacroRecord(data, "", "z");
    data[0] = 5;
    initMacroMap(data.data(), (int)data.size());
    if (!hasMacro("ok") || !hasMacro("win") || hasMacro("esc") || hasMacro("t\tb") || expansionOf("win") != "1\n2")
        fail(test, "saved records were not filtered by the macro rules");
    data[0] = 9; // claims more records than present
    data.pop_back();
    initMacroMap(data.data(), (int)data.size());
    if (!hasMacro("ok") || !hasMacro("win"))
        fail(test, "truncated saved data lost the complete records");
    initMacroMap(nullptr, 0);
}

// HARD-02: each saved identifier has a one-byte length, so longer ones must not be written.
static void smartSwitchRecords() {
    const char* test = "smart switch records";
    initSmartSwitchKey(nullptr, 0);
    const std::string fits(255, 'a'), tooLong(256, 'b');
    std::string multibyte; // 86 characters, 258 bytes
    for (int i = 0; i < 86; i++) multibyte += "\xe1\xbb\xa9";
    setAppInputMethodStatus(fits, 1);
    setAppInputMethodStatus(tooLong, 1);
    setAppInputMethodStatus(multibyte, 1);
    setAppInputMethodStatus("zz.exe", 0); // sorts after the long identifier
    if (getAppInputMethodStatus("new.exe", 1) != -1)
        fail(test, "an unknown app was reported as remembered");

    std::vector<Byte> data;
    getSmartSwitchKeySaveData(data);
    initSmartSwitchKey(data.data(), (int)data.size());
    if (data.size() < 2 || data[0] != 3 || data[1] != 0)
        fail(test, "record count includes identifiers that cannot be saved");
    if (getAppInputMethodStatus(fits, 9) != 1)
        fail(test, "a 255-byte identifier was not kept");
    if (getAppInputMethodStatus("zz.exe", 9) != 0 || getAppInputMethodStatus("new.exe", 9) != 1)
        fail(test, "records after a long identifier were misaligned");
    if (getAppInputMethodStatus(tooLong, 9) != -1 || getAppInputMethodStatus(multibyte, 9) != -1)
        fail(test, "an identifier over 255 bytes was saved");
    // The current app still switches while it has focus, without being stored.
    setAppInputMethodStatus(tooLong, 1);
    if (getAppInputMethodStatus(tooLong, 0) != 1)
        fail(test, "a long identifier lost its setting while focused");
    getSmartSwitchKeySaveData(data);
    if (data[0] != 3)
        fail(test, "a long identifier was stored after a language switch");
    initSmartSwitchKey(nullptr, 0);
}

// SEC-01: once the input target changes, Backspace and a tone key must not bring back
// or edit words typed in the previous target. The new target already shows "ab".
static void contextResetForgetsEarlierWords() {
    const struct { const char* before; const char* name; } cases[] = {
        { "viet", "context reset after a word in progress" },
        { "viet ", "context reset after a word and a space" },
        { "viet   ", "context reset after a word and spaces" },
        { "viet.", "context reset after a word and punctuation" },
        { "ba viet ", "context reset after two words" },
        { "viet[", "context reset after a bracket" },
    };
    for (const auto& c : cases) {
        for (int spelling = 0; spelling <= 1; ++spelling) {
            reset();
            vCheckSpelling = spelling;
            vSetCheckSpelling();
            type(c.name, c.before);
            vResetContext();
            screen = L"ab";
            type(c.name, "<s");
            expectScreen(c.name, L"as");
            // the new target composes normally afterwards
            type(c.name, " vieetj");
            expectScreen(c.name, L"as vi\u1ec7t");
        }
    }
}

// SEC-01: a shortcut half typed in the previous target must not expand in the new one.
static void contextResetForgetsMacroKeys() {
    const char* test = "context reset forgets macro keys";
    initMacroMap(nullptr, 0);
    reset();
    vUseMacro = 1;
    addMacro("hnm", "h\xc3\xb4m nay"); // no Telex keys, so the shortcut types as is
    type(test, "hn");
    vResetContext();
    type(test, "m");
    press(test, KEY_SPACE);
    if (hook->code == vReplaceMaro) fail(test, "Vietnamese mode expanded a shortcut across the reset");
    type(test, "hnm");
    press(test, KEY_SPACE);
    if (hook->code != vReplaceMaro) fail(test, "Vietnamese mode no longer expands macros");

    vLanguage = 0;
    vUseMacroInEnglishMode = 1;
    vEnglishMode(KeyDown, KEY_H, false, false);
    vEnglishMode(KeyDown, KEY_N, false, false);
    vResetContext();
    vEnglishMode(KeyDown, KEY_M, false, false);
    vEnglishMode(KeyDown, KEY_SPACE, false, false);
    if (hook->code == vReplaceMaro) fail(test, "English mode expanded a shortcut across the reset");
    initMacroMap(nullptr, 0);
}

// SEC-17: Backspace history keeps the most recent 32 entries, which is 16 words and the
// spaces between them. "ba" stays editable behind 16 later words but not behind 17.
static void historyIsBounded() {
    for (int words = 14; words <= 19; ++words) {
        const std::string name = "history behind " + std::to_string(words) + " words";
        reset();
        std::string keys = "ba";
        for (int i = 0; i < words; ++i) keys += " ca";
        type(name.c_str(), keys + std::string(3 * words, '<') + "s");
        expectScreen(name.c_str(), words <= 16 ? L"b\u00e1" : L"bas");
    }
}

// SEC-17: with history off (a password field), a finished word cannot be brought back,
// while the word being typed still composes.
static void sensitiveFieldKeepsNoHistory() {
    const struct { const char* keys; const wchar_t* expected; const char* name; } cases[] = {
        { "ba ca<<<s", L"bas", "no history after a space" },
        { "ba.<s", L"bas", "no history after punctuation" },
        { "bas", L"b\u00e1", "current word still composes" },
        { "bas<as", L"b\u00e1", "Backspace within the word still works" },
    };
    for (const auto& c : cases) {
        reset();
        vSetKeepHistory(false);
        type(c.name, c.keys);
        expectScreen(c.name, c.expected);
    }
    reset();
    vSetKeepHistory(true);
    type("history back on", "ba ca<<<s");
    expectScreen("history back on", L"b\u00e1");
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // keep failures printed before a sanitizer abort
    contextResetForgetsEarlierWords();
    contextResetForgetsMacroKeys();
    historyIsBounded();
    sensitiveFieldKeepsNoHistory();
    standaloneOnEmptyWord();
    quickConsonantNormalWords();
    quickConsonantNearCapacity();
    quickConsonantDoubleUnitTables();
    macroControlCharacters();
    smartSwitchRecords();
    if (failures) {
        std::printf("%d engine boundary check(s) failed\n", failures);
        return 1;
    }
    std::printf("Engine boundary checks passed\n");
    return 0;
}
