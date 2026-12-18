#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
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
static int acceptedInputs = -1;
static std::wstring startupValue;
static bool denyRegistry = false;
static bool copyDuringEdit = false;
static std::map<std::wstring, std::vector<BYTE>> registryValues; // OpenKey settings by value name
static bool isRunKey(LPCWSTR subKey) {
    return wcscmp(subKey, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run") == 0;
}
static LSTATUS mockRegSetKeyValue(HKEY, LPCWSTR subKey, LPCWSTR name, DWORD type, const void* data, DWORD bytes) {
    if (denyRegistry) return ERROR_ACCESS_DENIED;
    if (!isRunKey(subKey)) {
        const BYTE* begin = static_cast<const BYTE*>(data);
        registryValues[name].assign(begin, begin + bytes);
        return ERROR_SUCCESS;
    }
    if (type != REG_SZ || bytes < sizeof(wchar_t)) std::abort();
    startupValue.assign(static_cast<const wchar_t*>(data), bytes / sizeof(wchar_t) - 1);
    return ERROR_SUCCESS;
}
static LSTATUS mockRegDeleteKeyValue(HKEY, LPCWSTR, LPCWSTR) {
    if (denyRegistry) return ERROR_ACCESS_DENIED;
    if (startupValue.empty()) return ERROR_FILE_NOT_FOUND;
    startupValue.clear();
    return ERROR_SUCCESS;
}
static LSTATUS mockRegGetValue(HKEY, LPCWSTR subKey, LPCWSTR name, DWORD, LPDWORD, PVOID data, LPDWORD bytes) {
    if (denyRegistry) return ERROR_ACCESS_DENIED;
    std::vector<BYTE> value;
    if (!isRunKey(subKey)) {
        const auto it = registryValues.find(name);
        if (it == registryValues.end()) return ERROR_FILE_NOT_FOUND;
        value = it->second;
    } else {
        if (startupValue.empty()) return ERROR_FILE_NOT_FOUND;
        const BYTE* begin = reinterpret_cast<const BYTE*>(startupValue.c_str());
        value.assign(begin, begin + (startupValue.size() + 1) * sizeof(wchar_t));
    }
    const DWORD required = (DWORD)value.size();
    if (data && *bytes < required) return ERROR_MORE_DATA;
    if (data) memcpy(data, value.data(), required);
    *bytes = required;
    return ERROR_SUCCESS;
}
static int messageBoxes = 0;
static int WINAPI mockMessageBox(HWND, LPCWSTR, LPCWSTR, UINT) {
    ++messageBoxes;
    return IDOK;
}
static int shellLaunches = 0;
static HINSTANCE mockShellExecute(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT) {
    ++shellLaunches;
    return reinterpret_cast<HINSTANCE>(33);
}
static BOOL mockShellNotifyIcon(DWORD, PNOTIFYICONDATAW) { return TRUE; }
static UINT failWrite = 0;
static int failWriteTimes = 1; // writes of failWrite that fail before it clears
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
        if (--failWriteTimes <= 0) {
            failWrite = 0;
            failWriteTimes = 1;
        }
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
    if (copyDuringEdit) {
        ++clipboardSequence;
        copyDuringEdit = false;
    }
    if (acceptedInputs >= 0) {
        size = (std::min)(size, (UINT)acceptedInputs);
        acceptedInputs -= size;
    }
    for (UINT i = 0; i < size; ++i) sentKeys.push_back(inputs[i].ki);
    return size;
}

// Keep the keyboard hook away from real windows and the runner's key state.
static HWND imeWindow = nullptr;
static LRESULT imeOpenStatus = -1; // -1: the IME window times out
static int imeQueries = 0;
static UINT imeFlags = 0, imeTimeout = 0;
static std::vector<UINT> postedMessages;
static HWND mockImmGetDefaultIMEWnd(HWND) { return imeWindow; }
static LRESULT mockSendMessageTimeout(HWND window, UINT message, WPARAM, LPARAM, UINT flags, UINT timeout, PDWORD_PTR result) {
    if (!window || window != imeWindow || message != WM_IME_CONTROL || !result) std::abort();
    ++imeQueries;
    imeFlags = flags;
    imeTimeout = timeout;
    if (imeOpenStatus < 0) return 0;
    *result = (DWORD_PTR)imeOpenStatus;
    return 1;
}
static BOOL mockPostMessage(HWND window, UINT message, WPARAM, LPARAM) {
    if (!window) return FALSE;
    postedMessages.push_back(message);
    return TRUE;
}
static SHORT mockGetKeyState(int) { return 0; }

// The focused control the password check sees (SEC-17); none by default.
static HWND focusWindow = nullptr;
static std::wstring focusClass = L"Edit";
static LONG focusStyle = 0;
static BOOL mockGetGUIThreadInfo(DWORD thread, PGUITHREADINFO info) {
    if (thread != 0 || !info || info->cbSize != sizeof(GUITHREADINFO)) std::abort();
    info->hwndFocus = focusWindow;
    return TRUE;
}
static LONG mockGetWindowLong(HWND window, int index) {
    if (!window || window != focusWindow || index != GWL_STYLE) std::abort();
    return focusStyle;
}
static int mockGetClassName(HWND window, LPWSTR name, int size) {
    if (!window || window != focusWindow || size <= 0) std::abort();
    const int length = (std::min)((int)focusClass.size(), size - 1);
    wmemcpy(name, focusClass.c_str(), length);
    name[length] = L'\0';
    return length;
}

// The desktop folder the shortcut code sees (HARD-01).
static std::wstring desktopFolder;
static HRESULT desktopFolderResult = S_OK;
static int desktopFolderLookups = 0;
static HRESULT WINAPI mockSHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD, HANDLE, PWSTR* path) {
    ++desktopFolderLookups;
    if (id != FOLDERID_Desktop || !path) std::abort();
    *path = nullptr;
    if (FAILED(desktopFolderResult)) return desktopFolderResult;
    const size_t bytes = (desktopFolder.size() + 1) * sizeof(wchar_t);
    *path = static_cast<PWSTR>(CoTaskMemAlloc(bytes));
    if (!*path) std::abort();
    memcpy(*path, desktopFolder.c_str(), bytes);
    return S_OK;
}

// Exercise the real clipboard and typing code without changing the runner's desktop.
#define RegSetKeyValueW mockRegSetKeyValue
#define RegDeleteKeyValueW mockRegDeleteKeyValue
#define RegGetValueW mockRegGetValue
#define CountClipboardFormats() ((int)testClipboard.size())
#define OpenClipboard mockOpenClipboard
#define CloseClipboard mockCloseClipboard
#define EmptyClipboard mockEmptyClipboard
#define GetClipboardData mockGetClipboardData
#define SetClipboardData mockSetClipboardData
#define IsClipboardFormatAvailable mockIsClipboardFormatAvailable
#define GetClipboardSequenceNumber mockGetClipboardSequenceNumber
#define SendInput mockSendInput
#define ImmGetDefaultIMEWnd mockImmGetDefaultIMEWnd
#define SendMessageTimeoutW mockSendMessageTimeout
#define PostMessageW mockPostMessage
#define GetKeyState mockGetKeyState
#define GetGUIThreadInfo mockGetGUIThreadInfo
#define GetWindowLongW mockGetWindowLong
#define GetClassNameW mockGetClassName
#define MessageBoxW mockMessageBox
#define ShellExecuteW mockShellExecute
#define Shell_NotifyIconW mockShellNotifyIcon
#define SHGetKnownFolderPath mockSHGetKnownFolderPath
#include "../OpenKey/OpenKeyHelper.cpp"
#include "../OpenKey/OpenKey.cpp"
#include "../OpenKey/SystemTrayHelper.cpp"
#include "../OpenKey/OpenKeyManager.cpp"

extern map<vector<Uint32>, MacroData> macroMap;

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

static std::string htmlSample(const std::string& text) {
    std::string header = "Version:1.0\r\nStartHTML:%010u\r\nEndHTML:%010u\r\n"
        "StartFragment:%010u\r\nEndFragment:%010u\r\nStartSelection:%010u\r\nEndSelection:%010u\r\n";
    std::string before = "<html><!--StartFragment-->";
    std::string link = "<a href=\"/MyPath?x=>\">", tail = "&amp;</a><!--Keep-->";
    std::string after = "<!--EndFragment--></html>";
    char buffer[256];
    unsigned start = sprintf_s(buffer, header.c_str(), 0u, 0u, 0u, 0u, 0u, 0u);
    unsigned fragment = start + (unsigned)before.size();
    unsigned selection = fragment + (unsigned)link.size();
    unsigned end = selection + (unsigned)text.size();
    unsigned last = end + (unsigned)tail.size();
    sprintf_s(buffer, header.c_str(), start, last + (unsigned)after.size(), fragment, last, selection, end);
    return buffer + before + link + text + tail + after;
}

static bool clipboardDword(UINT format, DWORD expected) {
    auto it = testClipboard.find(format);
    if (it == testClipboard.end() || GlobalSize(it->second) < sizeof(DWORD)) return false;
    const DWORD* value = static_cast<const DWORD*>(GlobalLock(it->second));
    const bool matches = value && *value == expected;
    GlobalUnlock(it->second);
    return matches;
}

static bool hasHistoryExclusion() {
    auto monitor = testClipboard.find(CF_EXCLUDE_MONITOR);
    return monitor != testClipboard.end() && GlobalSize(monitor->second) != 0 &&
        clipboardDword(CF_CAN_INCLUDE_IN_HISTORY, 0) && clipboardDword(CF_CAN_UPLOAD_TO_CLOUD, 0);
}

static bool lacksHistoryExclusion() {
    return !testClipboard.count(CF_EXCLUDE_MONITOR) && !testClipboard.count(CF_CAN_INCLUDE_IN_HISTORY) &&
        !testClipboard.count(CF_CAN_UPLOAD_TO_CLOUD) && !testClipboard.count(CF_VIEWER_IGNORE);
}

static const UINT privacyMarkers[] = {CF_EXCLUDE_MONITOR, CF_CAN_INCLUDE_IN_HISTORY, CF_CAN_UPLOAD_TO_CLOUD, CF_VIEWER_IGNORE};

static void addMarker(UINT format, DWORD value, size_t bytes = sizeof(DWORD)) {
    const Clipboard clipboard(nid.hWnd);
    if (!clipboard) std::abort();
    auto memory = makeClipboardData(&value, bytes);
    if (!publishClipboardText(format, memory)) std::abort();
}

// True if exactly the given markers are present, each with its value.
static bool hasMarkers(std::initializer_list<std::pair<UINT, DWORD>> expected) {
    size_t count = 0;
    for (UINT format : privacyMarkers) count += testClipboard.count(format);
    return count == expected.size() && std::all_of(expected.begin(), expected.end(),
        [](const std::pair<UINT, DWORD>& marker) { return clipboardDword(marker.first, marker.second); });
}

static LRESULT hookKey(DWORD vk, bool down) {
    KBDLLHOOKSTRUCT key{};
    key.vkCode = vk;
    key.flags = down ? 0 : LLKHF_UP;
    return keyboardHookProcess(HC_ACTION, down ? WM_KEYDOWN : WM_KEYUP, reinterpret_cast<LPARAM>(&key));
}

static LRESULT pressKey(DWORD vk) {
    const LRESULT result = hookKey(vk, true);
    hookKey(vk, false);
    return result;
}

static size_t sentSpaces() {
    return std::count_if(sentKeys.begin(), sentKeys.end(), [](const KEYBDINPUT& key) {
        return !(key.dwFlags & KEYEVENTF_KEYUP) &&
            (key.wVk == VK_SPACE || ((key.dwFlags & KEYEVENTF_UNICODE) && key.wScan == L' '));
    });
}

static size_t sentBackspaces() {
    return std::count_if(sentKeys.begin(), sentKeys.end(), [](const KEYBDINPUT& key) {
        return !(key.dwFlags & KEYEVENTF_KEYUP) && key.wVk == VK_BACK;
    });
}

// Types "okk" and the space that triggers the macro; returns the space's hook result.
static LRESULT typeMacroTrigger() {
    pressKey('O');
    pressKey('K');
    pressKey('K');
    sentKeys.clear();
    const LRESULT result = hookKey(VK_SPACE, true);
    hookKey(VK_SPACE, false);
    return result;
}

static void testKeyboardHook() {
    pData = (vKeyHookState*)vKeyInit();
    // OpenKeyInit is not run here; build the backspace pair the same way.
    for (int i = 0; i < 2; ++i)
        prepareKeyEvent(backspaceEvent[i], VK_BACK, i == 0);
    vCodeTable = 0;
    vSendKeyStepByStep = 1;
    vUseMacro = 1;
    vUseMacroInEnglishMode = 1;
    vLanguage = 0;
    addMacro("okk", "OpenKey");

    // #4: English-mode macro consumes the trigger space it already sent.
    imeWindow = nullptr;
    imeQueries = 0;
    const LRESULT expanded = typeMacroTrigger();
    require(expanded != 0 && sentSpaces() == 1 && sentBackspaces() == 3 && imeQueries == 0,
        "English-mode macro sends one space and consumes the original");

    // #1: the IME query is bounded and a timeout counts as IME closed.
    imeWindow = reinterpret_cast<HWND>(2);
    imeOpenStatus = -1;
    const LRESULT afterTimeout = typeMacroTrigger();
    require(afterTimeout != 0 && sentSpaces() == 1 && imeQueries > 0 &&
        imeFlags == (SMTO_ABORTIFHUNG | SMTO_BLOCK) && imeTimeout == 20,
        "hung IME window times out and typing continues");
    imeOpenStatus = 1;
    sentKeys.clear();
    require(pressKey('O') == 0 && sentKeys.empty(), "open IME passes keys through");
    imeOpenStatus = 0;
    imeWindow = nullptr;

    // #2: the convert hotkey only posts to the tray window.
    const int savedHotKey = convertToolHotKey;
    const int opens = openCount;
    postedMessages.clear();
    convertToolHotKey = 0x100 | 'Q'; // Ctrl + Q
    hookKey(VK_LCONTROL, true);
    const LRESULT hotKey = hookKey('Q', true);
    hookKey('Q', false);
    hookKey(VK_LCONTROL, false);
    convertToolHotKey = 0x900 | 0xFE; // Ctrl + Shift, modifiers only
    hookKey(VK_LCONTROL, true);
    hookKey(VK_LSHIFT, true);
    hookKey(VK_LSHIFT, false);
    hookKey(VK_LCONTROL, false);
    convertToolHotKey = savedHotKey;
    require(hotKey != 0 && openCount == opens &&
        postedMessages == std::vector<UINT>{WM_QUICK_CONVERT, WM_QUICK_CONVERT},
        "convert hotkeys post Quick Convert instead of opening the clipboard");

    convertToolDontAlertWhenCompleted = 1;
    seedClipboard(L"ABC");
    WndProc(nid.hWnd, WM_QUICK_CONVERT, 0, 0);
    require(clipboardText<wchar_t>(CF_UNICODETEXT) == L"abc", "tray window runs posted Quick Convert");
    vLanguage = 1;
}

static const std::vector<Uint32>& macroCodes(const std::string& text) {
    for (const auto& entry : macroMap)
        if (entry.second.macroText == text) return entry.second.macroContentCode;
    std::abort();
}

static bool sentUnicode(wchar_t character);

static size_t sentKeyDowns(WORD vk) {
    return std::count_if(sentKeys.begin(), sentKeys.end(), [vk](const KEYBDINPUT& key) {
        return !(key.dwFlags & (KEYEVENTF_KEYUP | KEYEVENTF_UNICODE)) && key.wVk == vk;
    });
}

// SEC-09: line breaks the editor allows are typed as Enter, never as raw control characters.
static void testMacroLineBreaks() {
    vLanguage = 0;
    vSendKeyStepByStep = 1;
    require(addMacro("okk", "A\r\nB\tC"), "editor accepts a line break and a tab in an expansion");
    typeMacroTrigger();
    require(sentKeyDowns(VK_RETURN) == 1 && !sentUnicode(L'\r') && !sentUnicode(L'\n') && sentUnicode(L'\t'),
        "a macro line break is typed as one Enter");

    // Clipboard typing pastes CRLF, which is still one caret position.
    {
        const Clipboard clipboard(nid.hWnd); // typing only writes over an empty or OpenKey clipboard
        mockEmptyClipboard();
    }
    vCodeTable = 2;
    vector<Uint16> lengths;
    pData->macroData = macroCodes("okk");
    require(PrepareClipboardText(true, lengths) && clipboardText<wchar_t>(CF_UNICODETEXT) == L"A\r\nB\tC" &&
        lengths == vector<Uint16>(5, 1), "a macro line break is pasted as CRLF");
    vCodeTable = 0;
    vLanguage = 1;
    addMacro("okk", "OpenKey");
}

static void testMacroCodeTable() {
    vRememberCode = 0;
    vCodeTable = 0;
    addMacro("vn", "Vi\xe1\xbb\x87t Nam");
    const auto unicode = macroCodes("vn");
    AppDelegate::getInstance()->onTableCode(1);
    addMacro("vn2", "Vi\xe1\xbb\x87t Nam");
    require(vCodeTable == 1 && macroCodes("vn") == macroCodes("vn2") && macroCodes("vn") != unicode,
        "table code switch reconverts macro content");
    AppDelegate::getInstance()->onTableCode(0);
    require(macroCodes("vn") == unicode, "switching back restores Unicode macro content");
    deleteMacro("vn");
    deleteMacro("vn2");
}

static void testMacroImport() {
    wchar_t folder[MAX_PATH], file[MAX_PATH];
    DWORD length = GetTempPathW(MAX_PATH, folder);
    require(length && length < MAX_PATH && GetTempFileNameW(folder, L"okm", 0, file),
        "create isolated macro fixture");
    const auto path = wideStringToUtf8(file);
    const std::string header = ";Compatible OpenKey Macro Data file for UniKey*** version=1 ***\r\n";
    auto load = [&](const std::string& contents, bool append = false) {
        std::ofstream out(file, std::ios::binary);
        out << contents;
        out.close();
        if (!out) std::abort();
        readFromFile(path, append);
    };
    auto snapshot = [] {
        std::vector<Byte> bytes;
        getMacroSaveData(bytes);
        return bytes;
    };
    addMacro("old", "original");
    const auto before = snapshot();
    load(header + "new:value\r\ninvalid line\r\n");
    require(snapshot() == before, "invalid replacement preserves every macro");
    load(header + "new:value\r\ninvalid line\r\n", true);
    require(snapshot() == before, "invalid append leaves no partial entries");
    load("");
    load(header);
    load(header + "new:\xff\r\n");
    load(header + "new:" + std::string(65536, 'a'));
    require(snapshot() == before, "empty, invalid UTF-8 and oversized imports preserve macros");
    load(header + "old:changed\r\nnew:http://example.org\r\n", true);
    require(hasMacro("old") && hasMacro("new"), "valid append retains previous entries");
    load(header + "only:value\r\n");
    require(hasMacro("only") && !hasMacro("old") && !hasMacro("new"), "valid replacement commits");

    // SEC-09: a line is one macro, so control characters inside it are rejected.
    const auto kept = snapshot();
    load(header + "cr:a\rb\r\n", true);
    load(header + "esc:\x1b[31m\r\n", true);
    load(header + "c1:\xc2\x9b" "31m\r\n", true);
    load(header + "t\tb:value\r\n", true);
    load(header + "ok:value\r\nbell:\x07\r\n", true);
    require(snapshot() == kept, "imports with control characters or embedded carriage returns change nothing");
    load(header + "tab:a\tb\r\nlf:unix\n", true);
    require(hasMacro("only") && hasMacro("tab") && hasMacro("lf"), "tabs in expansions and LF line endings import");
    DeleteFileW(file);
}

static void testMacroExport() {
    wchar_t temp[MAX_PATH];
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    require(length && length < MAX_PATH, "find the temporary folder");
    const std::wstring folder = std::wstring(temp) + L"okm Vi\u1ec7t";
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring file = folder + L"\\macros.txt";
    initMacroMap(nullptr, 0);
    addMacro("one", "single line");
    addMacro("sig", "Line 1\r\nLine 2");
    require(saveToFile(wideStringToUtf8(file)) == 1, "export leaves out the multi-line macro and reports it");
    require(readFromFile(wideStringToUtf8(file), false) && hasMacro("one") && !hasMacro("sig"),
        "export to a non-ASCII folder imports again");
    require(saveToFile(wideStringToUtf8(folder + L"\\missing\\macros.txt")) == -1,
        "export reports a file it cannot write");
    DeleteFileW(file.c_str());
    RemoveDirectoryW(folder.c_str());
    initMacroMap(nullptr, 0);
}

static bool fileExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring shortcutTarget(const std::wstring& path) {
    std::wstring target;
    IShellLinkW* link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        IPersistFile* file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
            wchar_t buffer[MAX_PATH];
            if (SUCCEEDED(file->Load(path.c_str(), STGM_READ)) &&
                link->GetPath(buffer, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK)
                target = buffer;
            file->Release();
        }
        link->Release();
    }
    return target;
}

// HARD-01: the desktop shortcut uses the folder lookup result, fits long paths
// without fixed buffers and reports every failure.
static void testDesktopShortcut() {
    wchar_t temp[MAX_PATH];
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    require(length && length < MAX_PATH, "find the temporary folder for the shortcut");
    const std::wstring folder = std::wstring(temp) + L"okd Vi\u1ec7t " + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring shortcut = folder + L"\\OpenKey.lnk";
    DeleteFileW(shortcut.c_str());
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) std::abort();

    desktopFolder = folder;
    desktopFolderResult = S_OK;
    require(OpenKeyManager::createDesktopShortcut() == S_OK && fileExists(shortcut),
        "desktop shortcut is saved in the desktop folder");
    require(_wcsicmp(shortcutTarget(shortcut).c_str(), OpenKeyHelper::getFullPath().c_str()) == 0,
        "desktop shortcut points at the running executable");
    DeleteFileW(shortcut.c_str());

    desktopFolderResult = E_ACCESSDENIED;
    require(OpenKeyManager::createDesktopShortcut() == E_ACCESSDENIED && !fileExists(shortcut),
        "a failed desktop folder lookup is reported and writes nothing");

    // Save itself would cut a long path short and write under the shorter name.
    desktopFolderResult = S_OK;
    const size_t suffix = std::wstring(L"\\OpenKey.lnk").size();
    const std::wstring longest = folder + L"\\" + std::wstring(MAX_PATH - 1 - suffix - folder.size() - 1, L'a');
    require(CreateDirectoryW(longest.c_str(), nullptr) != 0, "create the longest desktop folder that fits");
    desktopFolder = longest;
    require(OpenKeyManager::createDesktopShortcut() == S_OK && fileExists(longest + L"\\OpenKey.lnk"),
        "a shortcut path of MAX_PATH - 1 characters is saved");
    DeleteFileW((longest + L"\\OpenKey.lnk").c_str());
    RemoveDirectoryW(longest.c_str());
    for (size_t extra : { 1, 300 }) {
        desktopFolder = longest + std::wstring(extra, L'a');
        require(OpenKeyManager::createDesktopShortcut() == HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE),
            "a longer shortcut path is reported as too long");
    }

    elevationState = 1;
    const int lookups = desktopFolderLookups;
    require(OpenKeyManager::createDesktopShortcut() == S_FALSE && desktopFolderLookups == lookups,
        "elevated OpenKey skips the desktop shortcut");
    elevationState = 0;

    CoUninitialize();
    require(RemoveDirectoryW(folder.c_str()) != 0, "shortcut checks leave no stray files");
}

// Child modes for the instance checks: the test starts copies of itself.
static int runChildMode() {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::wstring mode = arguments && count > 1 ? arguments[1] : L"";
    LocalFree(arguments);
    if (mode.rfind(L"--sleep=", 0) == 0) {
        Sleep(wcstoul(mode.c_str() + 8, nullptr, 10));
        return 0;
    }
    if (mode == L"--window") { // a window of OpenKey's class, as another program might create
        WNDCLASSEXW windowClass{ sizeof(windowClass) };
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = APP_CLASS;
        if (!RegisterClassExW(&windowClass) || !CreateWindowExW(0, APP_CLASS, L"", WS_OVERLAPPEDWINDOW,
            0, 0, 0, 0, nullptr, nullptr, windowClass.hInstance, nullptr))
            return 2;
        Sleep(30000); // the checks read the window without sending it messages
        return 0;
    }
    return -1;
}

struct ChildProcess {
    PROCESS_INFORMATION info{};
    ChildProcess(const std::wstring& exe, const std::wstring& argument) {
        std::wstring commandLine = L"\"" + exe + L"\" " + argument;
        STARTUPINFOW startup{ sizeof(startup) };
        if (!CreateProcessW(exe.c_str(), &commandLine[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info))
            std::abort();
    }
    ~ChildProcess() {
        TerminateProcess(info.hProcess, 0);
        WaitForSingleObject(info.hProcess, 5000);
        CloseHandle(info.hProcess);
        CloseHandle(info.hThread);
    }
    bool running() const { return WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT; }
    HWND window() const { // its window of OpenKey's class, once created
        for (int attempt = 0; attempt < 100; ++attempt) {
            HWND window = nullptr;
            while ((window = FindWindowExW(nullptr, window, APP_CLASS, nullptr)) != nullptr) {
                DWORD processId = 0;
                GetWindowThreadProcessId(window, &processId);
                if (processId == info.dwProcessId) return window;
            }
            Sleep(50);
        }
        std::abort();
    }
};

// HARD-03: another program using OpenKey's window class or a reused PID must
// neither stop OpenKey from starting nor make a restart wait for it.
static void testInstanceChecks() {
    wchar_t temp[MAX_PATH];
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    require(length && length < MAX_PATH, "find the temporary folder for the instance checks");
    const std::wstring folder = std::wstring(temp) + L"oki " + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring self = OpenKeyHelper::getFullPath();
    const std::wstring openKey = folder + L"\\OpenKey64.exe", other = folder + L"\\Other.exe";
    require(!self.empty() && CopyFileW(self.c_str(), openKey.c_str(), FALSE) && CopyFileW(self.c_str(), other.c_str(), FALSE),
        "copy the test executable for the instance checks");
    {
        const ChildProcess named(openKey, L"--window"), renamed(self, L"--window"), unrelated(other, L"--window");
        require(OpenKeyHelper::isRunningInstanceWindow(named.window()), "a window of OpenKey64.exe is a running instance");
        require(OpenKeyHelper::isRunningInstanceWindow(renamed.window()),
            "a window of an executable with this one's name is a running instance");
        require(!OpenKeyHelper::isRunningInstanceWindow(unrelated.window()),
            "another program's window of OpenKey's class is not a running instance");
        require(OpenKeyHelper::findRunningInstance(0) != nullptr, "the search finds the running instance");
    }
    {
        const ChildProcess starting(openKey, L"--window");
        require(OpenKeyHelper::findRunningInstance(5000) != nullptr, "the search waits for an instance that is starting");
    }
    {
        const ChildProcess exiting(self, L"--sleep=300");
        require(OpenKeyHelper::waitForPreviousInstance(exiting.info.dwProcessId, 10000) && !exiting.running(),
            "a restart waits for the previous instance to exit");
    }
    {
        const ChildProcess hung(self, L"--sleep=30000");
        require(!OpenKeyHelper::waitForPreviousInstance(hung.info.dwProcessId, 200) && hung.running(),
            "a restart reports a previous instance that does not exit");
    }
    {
        // Same name and contents, different file: the PID was reused by another program.
        const ChildProcess reused(other, L"--sleep=30000");
        const ULONGLONG start = GetTickCount64();
        require(OpenKeyHelper::waitForPreviousInstance(reused.info.dwProcessId, 10000) &&
            GetTickCount64() - start < 5000 && reused.running(),
            "a restart does not wait for another program that has the PID");
    }
    require(OpenKeyHelper::waitForPreviousInstance(0x7FFFFFFC, 10000), "a restart continues when the PID is gone");
    DeleteFileW(openKey.c_str());
    DeleteFileW(other.c_str());
    require(RemoveDirectoryW(folder.c_str()) != 0, "instance checks leave no stray files");
}

static void setRegistryInt(const wchar_t* name, DWORD value) {
    const BYTE* begin = reinterpret_cast<const BYTE*>(&value);
    registryValues[name].assign(begin, begin + sizeof(value));
}

static bool sentPaste() {
    return std::any_of(sentKeys.begin(), sentKeys.end(), [](const KEYBDINPUT& key) { return key.wVk == VK_INSERT; });
}

static bool sentUnicode(wchar_t character) {
    return std::any_of(sentKeys.begin(), sentKeys.end(), [character](const KEYBDINPUT& key) {
        return (key.dwFlags & KEYEVENTF_UNICODE) && !(key.dwFlags & KEYEVENTF_KEYUP) && key.wScan == character;
    });
}

static void prepareVietnameseTyping(int sendKeyStepByStep) {
    pData = (vKeyHookState*)vKeyInit();
    startNewSession();
    vLanguage = 1;
    vInputType = vTelex;
    vCodeTable = 0;
    vCheckSpelling = 1;
    vSetCheckSpelling();
    vQuickTelex = 0;
    vUseMacro = 0;
    vSendKeyStepByStep = sendKeyStepByStep;
    vUseSmartSwitchKey = 0;
    vRememberCode = 0;
    // An empty clipboard is one that clipboard typing would normally write to.
    const Clipboard clipboard(nid.hWnd);
    mockEmptyClipboard();
}

static void typeKeys(const char* keys) {
    for (const char* key = keys; *key; ++key)
        pressKey(*key == ' ' ? VK_SPACE : *key == '<' ? VK_BACK : (DWORD)*key);
}

// SEC-01: a new foreground window resets the engine whatever the smart switch and
// remembered code table settings. Backspace and S in the new window must not rebuild
// and retype a word from the previous one.
static void testForegroundReset() {
    prepareVietnameseTyping(1);
    focusWindow = nullptr;
    // In the same window Backspace brings the word back and S edits it.
    typeKeys("BAN <");
    sentKeys.clear();
    require(pressKey('S') != 0 && sentUnicode(L'\u00e1'), "Backspace brings back the previous word in the same window");
    typeKeys(" ");
    winEventProcCallback(nullptr, EVENT_SYSTEM_FOREGROUND, reinterpret_cast<HWND>(3), OBJID_WINDOW, CHILDID_SELF, 0, 0);
    sentKeys.clear();
    require(pressKey(VK_BACK) == 0 && pressKey('S') == 0 && sentKeys.empty(),
        "a new foreground window forgets the words typed in the previous one");
    typeKeys(" BA");
    sentKeys.clear();
    require(pressKey('S') != 0 && sentUnicode(L'\u00e1'), "the new window composes normally");
}

// SEC-17: in a Win32 password box, typing never goes through the clipboard and finished
// words are not kept for Backspace. Ordinary fields keep both.
static void testPasswordField() {
    focusWindow = reinterpret_cast<HWND>(4);
    const struct { const wchar_t* className; LONG style; bool password; } fields[] = {
        { L"Edit", ES_PASSWORD, true },
        { L"RICHEDIT50W", ES_PASSWORD, true },
        { L"WindowsForms10.EDIT.app.0.141b42a_r6_ad1", ES_PASSWORD, true },
        { L"Edit", 0, false },
        { L"Button", BS_LEFTTEXT, false }, // the same style bit means something else here
    };
    for (const auto& field : fields) {
        focusClass = field.className;
        focusStyle = field.style;
        const std::string name = wideStringToUtf8(field.className) + (field.password ? " password box" : " ordinary field");

        prepareVietnameseTyping(0);
        typeKeys("BA");
        sentKeys.clear();
        const bool composed = pressKey('S') != 0;
        const bool direct = composed && sentUnicode(L'\u00e1') && !sentPaste() && testClipboard.empty();
        require(field.password ? direct : composed && sentPaste(),
            (name + (field.password ? " types directly, not through the clipboard" : " keeps clipboard typing")).c_str());

        prepareVietnameseTyping(1);
        typeKeys("BA CA<<<");
        sentKeys.clear();
        const bool restored = pressKey('S') != 0 && sentUnicode(L'\u00e1');
        require(restored != field.password,
            (name + (field.password ? " keeps no earlier words" : " keeps earlier words for Backspace")).c_str());
    }
    focusWindow = nullptr;
    focusClass = L"Edit";
    focusStyle = 0;
}

// Replays sentKeys against the given held Shift keys. True when every Backspace went
// out with no Shift down and the held keys are down again afterwards.
static bool backspacesSentWithoutShift(bool left, bool right) {
    bool down[2] = { left, right };
    size_t backspaces = 0;
    for (const KEYBDINPUT& key : sentKeys) {
        const bool up = (key.dwFlags & KEYEVENTF_KEYUP) != 0;
        if (key.wVk == VK_LSHIFT || key.wVk == VK_RSHIFT)
            down[key.wVk == VK_RSHIFT] = !up;
        else if (key.wVk == VK_SHIFT)
            return false; // which key would come back up is unknown
        else if (key.wVk == VK_BACK && !up) {
            if (down[0] || down[1]) return false;
            ++backspaces;
        }
    }
    return backspaces > 0 && down[0] == left && down[1] == right;
}

static size_t sentShiftEvents() {
    return std::count_if(sentKeys.begin(), sentKeys.end(), [](const KEYBDINPUT& key) {
        return key.wVk == VK_SHIFT || key.wVk == VK_LSHIFT || key.wVk == VK_RSHIFT;
    });
}

// Shift held for a capital turns OpenKey's Backspaces into Shift+Backspace, which
// Firefox's address bar takes as "remove this suggestion": "I R" left "I" and a gap.
static void testShiftReleasedForBackspace() {
    const int savedFix = vFixRecommendBrowser;
    vFixRecommendBrowser = 1; // the narrow-space fix: one extra character, one extra Backspace
    for (const DWORD shift : { (DWORD)VK_LSHIFT, (DWORD)VK_RSHIFT }) {
        const bool left = shift == VK_LSHIFT;
        const std::string name = left ? "left" : "right";
        prepareVietnameseTyping(1);
        hookKey(shift, true);
        pressKey('I');
        sentKeys.clear();
        require(pressKey('R') != 0 && sentUnicode(L'\u1EC8') && sentBackspaces() == 2 &&
            backspacesSentWithoutShift(left, !left),
            ("held " + name + " Shift is released for the Backspaces of I R and pressed again").c_str());
        sentKeys.clear();
        require(pressKey('R') != 0 && sentUnicode(L'I') && sentUnicode(L'R') &&
            backspacesSentWithoutShift(left, !left),
            ("held " + name + " Shift is released for the Backspaces of I R R").c_str());
        hookKey(shift, false);
    }

    prepareVietnameseTyping(1);
    pressKey('I');
    sentKeys.clear();
    require(pressKey('R') != 0 && sentUnicode(L'\u1EC9') && sentShiftEvents() == 0,
        "no Shift events without a held Shift");
    vFixRecommendBrowser = savedFix;
}

// SEC-08: elevated OpenKey must not act on settings or clipboard data that
// unelevated processes of the same user can change.
static void testElevatedMode() {
    // Stored preferences ask for macros in both languages and clipboard typing.
    initMacroMap(nullptr, 0);
    addMacro("okk", "OpenKey");
    std::vector<Byte> macros;
    getMacroSaveData(macros);
    registryValues[L"macroData"] = macros;
    setRegistryInt(L"vUseMacro", 1);
    setRegistryInt(L"vUseMacroInEnglishMode", 1);
    setRegistryInt(L"vSendKeyStepByStep", 0);
    setRegistryInt(L"vFixRecommendBrowser", 0);
    setRegistryInt(L"vCodeTable", 0);
    setRegistryInt(L"vInputType", 0);
    const auto stored = registryValues;

    elevationState = 1;
    loadSettings();
    require(!vUseMacro && vSendKeyStepByStep && !hasMacro("okk") && registryValues == stored,
        "elevated start ignores stored macros and clipboard typing without changing them");

    // Settings changed in memory afterwards still cannot turn either on.
    vUseMacro = 1;
    vUseMacroInEnglishMode = 1;
    vSendKeyStepByStep = 0;
    addMacro("okk", "OpenKey");
    pData = (vKeyHookState*)vKeyInit();
    // An empty clipboard is one that clipboard typing would normally write to.
    {
        const Clipboard clipboard(nid.hWnd);
        mockEmptyClipboard();
    }
    const DWORD sequence = clipboardSequence;
    vLanguage = 0;
    require(typeMacroTrigger() == 0 && sentKeys.empty(), "elevated English mode passes the macro trigger through");
    vLanguage = 1;
    startNewSession();
    require(typeMacroTrigger() == 0 && sentKeys.empty(), "elevated Vietnamese mode passes the macro trigger through");
    startNewSession();
    pressKey('A');
    sentKeys.clear();
    require(pressKey('S') != 0 && sentUnicode(L'\u00e1') && !sentPaste() && clipboardSequence == sequence &&
        testClipboard.empty(), "elevated Vietnamese typing sends keys directly, not through the clipboard");
    require(!OpenKeyHelper::setClipboardText(L"typed") && clipboardSequence == sequence && testClipboard.empty(),
        "elevated OpenKey writes no typing text to the clipboard");
    seedClipboard(L"ABC");
    const DWORD seeded = clipboardSequence;
    require(!OpenKeyHelper::quickConvert() && clipboardSequence == seeded &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"ABC", "elevated Quick Convert leaves the clipboard alone");

    // Menu, hotkey and dialog entry points explain why the feature is off.
    const int notices = messageBoxes;
    WndProc(nid.hWnd, WM_QUICK_CONVERT, 0, 0);
    AppDelegate::getInstance()->onConvertTool();
    AppDelegate::getInstance()->onMacroTable();
    AppDelegate::getInstance()->onToggleUseMacro();
    OpenKeyHelper::openLink(nullptr, L"https://github.com/tuyenvm/OpenKey");
    require(messageBoxes == notices + 5 && shellLaunches == 0 && clipboardSequence == seeded &&
        registryValues == stored, "elevated menu, hotkey, dialog and link actions are refused");

    popupMenu = CreatePopupMenu();
    otherCode = CreatePopupMenu();
    const UINT restricted[] = {POPUP_USE_MACRO, POPUP_MACRO_TABLE, POPUP_CONVERT_TOOL, POPUP_QUICK_CONVERT};
    for (UINT command : restricted) AppendMenuW(popupMenu, MF_STRING, command, L"item");
    AppendMenuW(popupMenu, MF_STRING, POPUP_CONTROL_PANEL, L"item");
    SystemTrayHelper::updateData();
    require(std::all_of(std::begin(restricted), std::end(restricted),
        [](UINT command) { return (GetMenuState(popupMenu, command, MF_BYCOMMAND) & MF_GRAYED) != 0; }) &&
        !(GetMenuState(popupMenu, POPUP_CONTROL_PANEL, MF_BYCOMMAND) & MF_GRAYED),
        "elevated tray menu grays macro and conversion items");

    elevationState = 0;
    SystemTrayHelper::updateData();
    require(!(GetMenuState(popupMenu, POPUP_MACRO_TABLE, MF_BYCOMMAND) & MF_GRAYED), "normal tray menu enables macro items");
    DestroyMenu(popupMenu);
    DestroyMenu(otherCode);
    popupMenu = otherCode = nullptr;
    loadSettings();
    require(vUseMacro == 1 && vUseMacroInEnglishMode == 1 && vSendKeyStepByStep == 0 && hasMacro("okk"),
        "normal start restores stored macros and clipboard typing");
    OpenKeyHelper::openLink(nullptr, L"https://github.com/tuyenvm/OpenKey");
    require(shellLaunches == 1 && messageBoxes == notices + 5, "links open when not elevated");
}

int main() {
    const int childResult = runChildMode();
    if (childResult >= 0)
        return childResult;
    AppDelegate app;
    // Decide elevation here so an elevated test shell runs the normal-mode checks too.
    elevationState = 0;
    nid.hWnd = reinterpret_cast<HWND>(1);
    CF_HTML = 0xC001;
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

    sentKeys.clear();
    seedClipboard(L"copied", "formatted");
    handleMacro();
    require(clipboardText<wchar_t>(CF_UNICODETEXT) == L"copied" &&
        clipboardText<char>(CF_HTML) == "formatted" && sentKeys.size() == 8,
        "typing leaves copied text and HTML intact");
    for (UINT format : {CF_DIB, CF_HDROP, CF_PRIVATEFIRST}) {
        {
            const Clipboard clipboard(nid.hWnd);
            mockEmptyClipboard();
            testClipboard[format] = GlobalAlloc(GMEM_MOVEABLE, 16);
        }
        DWORD before = clipboardSequence;
        handleMacro();
        require(clipboardSequence == before && testClipboard.count(format), "non-text clipboard untouched");
    }
    {
        const Clipboard clipboard(nid.hWnd);
        mockEmptyClipboard();
    }
    require(CF_EXCLUDE_MONITOR && CF_CAN_INCLUDE_IN_HISTORY && CF_CAN_UPLOAD_TO_CLOUD &&
        CF_EXCLUDE_MONITOR != (UINT)CF_HTML && CF_CAN_INCLUDE_IN_HISTORY != (UINT)CF_HTML &&
        CF_CAN_UPLOAD_TO_CLOUD != (UINT)CF_HTML, "clipboard history formats registered");
    require(OpenKeyHelper::setClipboardText(L"original") && OpenKeyHelper::ownsTypingClipboard() &&
        hasHistoryExclusion() && testClipboard.size() == 4, "typing write is excluded from clipboard history");
    failWrite = CF_UNICODETEXT;
    require(!OpenKeyHelper::setClipboardText(L"replacement") && OpenKeyHelper::ownsTypingClipboard() &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"original" && hasHistoryExclusion(),
        "failed typing write restores copied text");
    for (UINT format : {CF_EXCLUDE_MONITOR, CF_CAN_INCLUDE_IN_HISTORY, CF_CAN_UPLOAD_TO_CLOUD}) {
        failWrite = format;
        require(!OpenKeyHelper::setClipboardText(L"secret") && testClipboard.empty(),
            "failed history exclusion leaves no typing text");
    }
    require(OpenKeyHelper::setClipboardText(L"original") && hasHistoryExclusion(),
        "typing recovers after a failed exclusion");

    copyDuringEdit = true;
    sentKeys.clear();
    require(handleMacro() && std::none_of(sentKeys.begin(), sentKeys.end(),
        [](const KEYBDINPUT& event) { return event.wVk == VK_INSERT; }),
        "new clipboard sequence during edit cancels paste");
    seedClipboard(L"copied");
    for (int limit : {0, 1, 2}) {
        acceptedInputs = limit;
        sentKeys.clear();
        _syncKey.assign(1, 1);
        require(!handleMacro() && sentKeys.size() == limit && _syncKey.empty(),
            "blocked or partial input stops the edit and resets character lengths");
    }
    acceptedInputs = -1;
    seedClipboard(L"OpenKey NASA \u0110\u1eae");
    require(OpenKeyHelper::quickConvert() &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"OpenKey NASA \u0110\u1eae", "default case preservation");
    convertToolToCode = 3;
    seedClipboard(L"Ab\u00c1");
    require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"AbA\u0301",
        "final uppercase letter converts to compound Unicode");
    convertToolToCode = 0;

    convertToolToAllNonCaps = true;
    convertToolRemoveMark = true;
    seedClipboard(L"T\u1ebeST", htmlSample("T\xe1\xba\xbeST"));
    require(OpenKeyHelper::quickConvert() && clipboardText<char>(CF_HTML) == htmlSample("test") &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"test", "HTML markup, URL and byte offsets");
    convertToolRemoveMark = false;
    const std::string invalidHtml = "Version:1.0\r\nStartHTML:99999\r\n";
    seedClipboard(L"TEST", invalidHtml);
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"TEST" &&
        clipboardText<char>(CF_HTML) == invalidHtml, "invalid HTML leaves both formats untouched");
    seedClipboard(L"TEST", "TEXT");
    failWrite = CF_HTML;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"TEST" &&
        clipboardText<char>(CF_HTML) == "TEXT", "partial Quick Convert failure restores both source formats");

    changeOnOpen = openCount + 2;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"TEST",
        "Quick Convert leaves newer clipboard contents alone");
    require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"test" &&
        clipboardText<char>(CF_HTML) == "text" && lacksHistoryExclusion(),
        "Quick Convert publishes both converted formats");

    {
        const Clipboard clipboard(nid.hWnd);
        mockEmptyClipboard();
    }
    require(!OpenKeyHelper::quickConvert() && testClipboard.empty() && !clipboardOpen, "empty clipboard is a no-op");
    require(OpenKeyHelper::setClipboardText(L"ABC") && hasHistoryExclusion() && OpenKeyHelper::quickConvert() &&
        clipboardText<wchar_t>(CF_UNICODETEXT) == L"abc" && hasHistoryExclusion() && testClipboard.size() == 4,
        "Quick Convert keeps typing text out of clipboard history");
    for (UINT format : privacyMarkers) {
        seedClipboard(L"SECRET", "SECRET");
        addMarker(format, 0);
        require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"secret" &&
            clipboardText<char>(CF_HTML) == "secret" && hasMarkers({{format, 0}}) && testClipboard.size() == 3,
            "Quick Convert keeps each privacy marker");
    }
    seedClipboard(L"SECRET");
    addMarker(CF_EXCLUDE_MONITOR, 0);
    addMarker(CF_CAN_INCLUDE_IN_HISTORY, 0);
    addMarker(CF_CAN_UPLOAD_TO_CLOUD, 1);
    addMarker(CF_VIEWER_IGNORE, 0);
    require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"secret" &&
        hasMarkers({{CF_EXCLUDE_MONITOR, 0}, {CF_CAN_INCLUDE_IN_HISTORY, 0}, {CF_CAN_UPLOAD_TO_CLOUD, 1},
            {CF_VIEWER_IGNORE, 0}}), "Quick Convert keeps combined markers and their values");
    seedClipboard(L"SECRET");
    {
        const Clipboard clipboard(nid.hWnd);
        testClipboard[CF_CAN_UPLOAD_TO_CLOUD] = GlobalAlloc(GMEM_MOVEABLE, 0);
    }
    require(OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"secret" &&
        hasMarkers({{CF_CAN_UPLOAD_TO_CLOUD, 0}}), "unreadable privacy marker becomes the most restrictive value");

    seedClipboard(L"SECRET", "SECRET");
    addMarker(CF_CAN_INCLUDE_IN_HISTORY, 0);
    changeOnOpen = openCount + 2;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"SECRET" &&
        hasMarkers({{CF_CAN_INCLUDE_IN_HISTORY, 0}}), "Quick Convert leaves newer protected contents alone");
    failWrite = CF_HTML;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"SECRET" &&
        clipboardText<char>(CF_HTML) == "SECRET" && hasMarkers({{CF_CAN_INCLUDE_IN_HISTORY, 0}}),
        "failed text write restores the source with its markers");
    failWrite = CF_CAN_INCLUDE_IN_HISTORY;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"SECRET" &&
        clipboardText<char>(CF_HTML) == "SECRET" && hasMarkers({{CF_CAN_INCLUDE_IN_HISTORY, 0}}),
        "failed marker write restores the protected source");
    failWrite = CF_HTML;
    failWriteTimes = 2;
    require(!OpenKeyHelper::quickConvert() && clipboardText<wchar_t>(CF_UNICODETEXT) == L"SECRET" &&
        !testClipboard.count(CF_HTML) && hasMarkers({{CF_CAN_INCLUDE_IN_HISTORY, 0}}),
        "partial restore keeps markers with the restored text");
    failWrite = CF_CAN_INCLUDE_IN_HISTORY;
    failWriteTimes = 2;
    require(!OpenKeyHelper::quickConvert() && testClipboard.empty(),
        "failed marker restore clears the clipboard");
    startupValue = L"\"C:\\Old\\OpenKey64.exe\"";
    require(!OpenKeyHelper::isRunOnStartupRegistered(), "obsolete startup path rejected");
    startupValue = L"\"" + OpenKeyHelper::getFullPath() + L"\"";
    require(OpenKeyHelper::isRunOnStartupRegistered(), "current startup command recognized");
    startupValue += L" --restart-after=1";
    require(!OpenKeyHelper::isRunOnStartupRegistered(), "unexpected startup arguments rejected");
    require(OpenKeyHelper::setRunOnStartup(true) && OpenKeyHelper::isRunOnStartupRegistered(),
        "enabling startup replaces stale registration");
    denyRegistry = true;
    require(!OpenKeyHelper::setRunOnStartup(false) && !OpenKeyHelper::setRunOnStartup(true) &&
        OpenKeyHelper::getRegInt(L"test", 17) == 17 && OpenKeyHelper::getRegBinary(L"test").empty(),
        "registry access errors return defaults and report failed startup changes");
    denyRegistry = false;
    require(OpenKeyHelper::setRunOnStartup(false) && OpenKeyHelper::setRunOnStartup(false) &&
        !OpenKeyHelper::isRunOnStartupRegistered(), "disabling startup is idempotent");
    testMacroImport();
    testMacroExport();
    testKeyboardHook();
    testMacroLineBreaks();
    testMacroCodeTable();
    testForegroundReset();
    testPasswordField();
    testShiftReleasedForBackspace();
    testDesktopShortcut();
    testInstanceChecks();
    testElevatedMode(); // reloads settings, so it runs last
}
