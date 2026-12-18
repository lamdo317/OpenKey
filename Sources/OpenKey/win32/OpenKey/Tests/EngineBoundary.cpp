// Boundary tests for the shared engine (SEC-11, SEC-12). Build with AddressSanitizer:
// reads outside TypingWord or charData stop the run with a report.
#include "../../../engine/Engine.h"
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

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // keep failures printed before a sanitizer abort
    standaloneOnEmptyWord();
    quickConsonantNormalWords();
    quickConsonantNearCapacity();
    quickConsonantDoubleUnitTables();
    if (failures) {
        std::printf("%d engine boundary check(s) failed\n", failures);
        return 1;
    }
    std::printf("Engine boundary checks passed\n");
    return 0;
}
