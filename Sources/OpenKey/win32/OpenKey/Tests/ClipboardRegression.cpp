#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

static std::map<UINT, HGLOBAL> testClipboard;
static bool clipboardOpen = false;
static bool blockOpen = false;
static int openCount = 0;
static int changeOnOpen = -1;
static DWORD clipboardSequence = 1;
static UINT failWrite = 0;
static std::vector<KEYBDINPUT> sentKeys;

static BOOL mockOpenClipboard(HWND window) {
    if (!window || clipboardOpen || blockOpen) return FALSE;
    if (++openCount == changeOnOpen) ++clipboardSequence;
    clipboardOpen = true;
    return TRUE;
}
static BOOL mockCloseClipboard() {
    if (!clipboardOpen) std::abort();
    clipboardOpen = false;
    return TRUE;
}
static BOOL mockEmptyClipboard() {
    if (!clipboardOpen) std::abort();
    for (auto& entry : testClipboard) GlobalFree(entry.second);
    testClipboard.clear();
    ++clipboardSequence;
    return TRUE;
}
static HANDLE mockGetClipboardData(UINT format) {
    if (!clipboardOpen) std::abort();
    auto it = testClipboard.find(format);
    return it == testClipboard.end() ? nullptr : it->second;
}
static HANDLE mockSetClipboardData(UINT format, HANDLE handle) {
    if (!clipboardOpen || !handle) std::abort();
    if (format == failWrite) {
        failWrite = 0;
        return nullptr;
    }
    if (testClipboard.count(format)) GlobalFree(testClipboard.at(format));
    testClipboard[format] = handle;
    ++clipboardSequence;
    return handle;
}
static BOOL mockIsClipboardFormatAvailable(UINT format) {
    return testClipboard.count(format) != 0;
}
static DWORD mockGetClipboardSequenceNumber() { return clipboardSequence; }
static UINT mockSendInput(UINT size, LPINPUT inputs, int inputSize) {
    if (inputSize != sizeof(INPUT)) std::abort();
    for (UINT i = 0; i < size; ++i) sentKeys.push_back(inputs[i].ki);
    return size;
}

// Exercise the real clipboard and typing code without changing the runner's desktop.
#define OpenClipboard mockOpenClipboard
#define CloseClipboard mockCloseClipboard
#define EmptyClipboard mockEmptyClipboard
#define GetClipboardData mockGetClipboardData
#define SetClipboardData mockSetClipboardData
#define IsClipboardFormatAvailable mockIsClipboardFormatAvailable
#define GetClipboardSequenceNumber mockGetClipboardSequenceNumber
#define SendInput mockSendInput
#include "../OpenKey/OpenKeyHelper.cpp"
#include "../OpenKey/OpenKey.cpp"
#include "../OpenKey/SystemTrayHelper.cpp"

static void require(bool condition, const char* title) {
    if (!condition) {
        std::cerr << "FAIL " << title << '\n';
        std::exit(1);
    }
    std::cout << "PASS " << title << '\n';
}

template <typename Char>
static std::basic_string<Char> clipboardText(UINT format) {
    const Clipboard clipboard(nid.hWnd);
    std::basic_string<Char> result;
    if (!readClipboardText(format, result)) std::abort();
    return result;
}

static void seedClipboard(const std::wstring& unicode, const std::string& html = {}) {
    const Clipboard clipboard(nid.hWnd);
    if (!clipboard || !mockEmptyClipboard()) std::abort();
    auto unicodeMemory = makeClipboardText(unicode);
    if (!publishClipboardText(CF_UNICODETEXT, unicodeMemory)) std::abort();
    if (!html.empty()) {
        auto htmlMemory = makeClipboardText(html);
        if (!publishClipboardText(CF_HTML, htmlMemory)) std::abort();
    }
}

int main() {
    nid.hWnd = reinterpret_cast<HWND>(1);
    CF_HTML = 0xC001;
    vSupportMetroApp = 0;
    vFixRecommendBrowser = 0;
    vKeyHookState state{};
    pData = &state;
    vector<Uint16> lengths;

    vCodeTable = 3;
    state.charData[0] = KEY_T;
    state.charData[1] = CHAR_CODE_MASK | 0x2061;
    state.newCharCount = 2;
    require(PrepareClipboardText(false, lengths, L'!') &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"a\u0301t!" && lengths == vector<Uint16>{2, 1, 1},
        "compound Unicode output and restored delimiter");

    vCodeTable = 2;
    lengths.clear();
    state.charData[0] = CHAR_CODE_MASK | 0xF161;
    state.newCharCount = 1;
    require(PrepareClipboardText(false, lengths) &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"a\u00f1" && lengths == vector<Uint16>{2},
        "two-unit VNI output and short overwrite");

    vCodeTable = 3;
    lengths.clear();
    state.macroData.assign(40000, CHAR_CODE_MASK | 0x2061);
    std::wstring expected;
    for (int i = 0; i < 40000; ++i) expected += L"a\u0301";
    require(PrepareClipboardText(true, lengths) && lengths.size() == 40000 &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == expected, "80,000-unit batch");

    seedClipboard(L"original");
    state.macroData.assign(1, CHAR_CODE_MASK | 0x2061);
    state.backspaceCount = 1;
    _keycode = KEY_SPACE;
    _syncKey.assign(1, 1);
    vSendKeyStepByStep = 0;
    blockOpen = true;
    handleMacro();
    blockOpen = false;
    bool pasted = std::any_of(sentKeys.begin(), sentKeys.end(), [](const KEYBDINPUT& key) { return key.wVk == VK_INSERT; });
    require(!pasted && clipboardText<wchar_t>(CF_UNICODETEXT) == L"original" &&
        sentKeys.size() == 8 && _syncKey == vector<Uint16>{2, 1}, "busy clipboard falls back to direct macro typing");

    failWrite = CF_UNICODETEXT;
    require(!OpenKeyHelper::setClipboardText(L"replacement") &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"original", "failed typing write restores copied text");

    convertToolToAllNonCaps = true;
    seedClipboard(L"TEST", "TEXT");
    failWrite = CF_HTML;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"TEST" &&
        clipboardText<char>(CF_HTML) == "TEXT", "partial Quick Convert failure restores both source formats");

    changeOnOpen = openCount + 2;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"TEST",
        "Quick Convert leaves newer clipboard contents alone");
    require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"test" &&
        clipboardText<char>(CF_HTML) == "text", "Quick Convert publishes both converted formats");

    {
        const Clipboard clipboard(nid.hWnd);
        mockEmptyClipboard();
    }
    require(!OpenKeyHelper::quickConvert() && testClipboard.empty() && !clipboardOpen, "empty clipboard is a no-op");
}
