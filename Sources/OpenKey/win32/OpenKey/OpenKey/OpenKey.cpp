/*----------------------------------------------------------
OpenKey - The Cross platform Open source Vietnamese Keyboard application.

Copyright (C) 2019 Mai Vu Tuyen
Contact: maivutuyen.91@gmail.com
Github: https://github.com/tuyenvm/OpenKey
Fanpage: https://www.facebook.com/OpenKeyVN

This file is belong to the OpenKey project, Win32 version
which is released under GPL license.
You can fork, modify, improve this program. If you
redistribute your new version, it MUST be open source.
-----------------------------------------------------------*/
#include "stdafx.h"
#include "AppDelegate.h"
#include <algorithm>

#pragma comment(lib, "imm32")
#define IMC_GETOPENSTATUS 0x0005

#define MASK_SHIFT				0x01
#define MASK_CONTROL			0x02
#define MASK_ALT				0x04
#define MASK_CAPITAL			0x08
#define MASK_NUMLOCK			0x10
#define MASK_WIN				0x20
#define MASK_SCROLL				0x40

#define OTHER_CONTROL_KEY (_flag & MASK_ALT) || (_flag & MASK_CONTROL)
#define EMPTY_HOTKEY 0xFE0000FE

static vector<string> _chromiumBrowser = {
	"chrome.exe", "brave.exe", "msedge.exe"
};

extern int vSendKeyStepByStep;
extern int vUseGrayIcon;
extern int vShowOnStartUp;

static HHOOK hKeyboardHook;
static HHOOK hMouseHook;
static HWINEVENTHOOK hSystemEvent;
static KBDLLHOOKSTRUCT* keyboardData;
static MSLLHOOKSTRUCT* mouseData;
static vKeyHookState* pData;
static vector<Uint16> _syncKey;
static Uint32 _flag = 0, _lastFlag = 0, _privateFlag;
static Uint8 _heldShift = 0; // physical Shift keys down: 1 left, 2 right
static bool _flagChanged = false, _isFlagKey;
static Uint16 _keycode;

static string macroText, macroContent;
static int _languageTemp = 0; //use for smart switch key
static vector<Byte> savedSmartSwitchKeyData; ////use for smart switch key

static bool _hasJustUsedHotKey = false;

static INPUT backspaceEvent[2];
static INPUT keyEvent[2];

LRESULT CALLBACK keyboardHookProcess(int nCode, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK mouseHookProcess(int nCode, WPARAM wParam, LPARAM lParam);
VOID CALLBACK winEventProcCallback(HWINEVENTHOOK hWinEventHook, DWORD dwEvent, HWND hwnd, LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime);

void OpenKeyFree() {
	if (hMouseHook) UnhookWindowsHookEx(hMouseHook);
	if (hKeyboardHook) UnhookWindowsHookEx(hKeyboardHook);
	if (hSystemEvent) UnhookWinEvent(hSystemEvent);
}

// Reads preferences, macros and per-app settings from the registry.
static void loadSettings() {
	APP_GET_DATA(vLanguage, 1);
	vLanguage &= 1;
	APP_GET_DATA(vInputType, 0);
	if (vInputType < 0 || vInputType > 2) vInputType = 0;
	vFreeMark = 0;
	APP_GET_DATA(vCodeTable, 0);
	if (vCodeTable < 0 || vCodeTable > 4) vCodeTable = 0;
	APP_GET_DATA(vCheckSpelling, 1);
	APP_GET_DATA(vUseModernOrthography, 0);
	APP_GET_DATA(vQuickTelex, 0);
	APP_GET_DATA(vSwitchKeyStatus, 0x7A000206);
	APP_GET_DATA(vRestoreIfWrongSpelling, 1);
	APP_GET_DATA(vFixRecommendBrowser, 1);
	APP_GET_DATA(vUseMacro, 1);
	APP_GET_DATA(vUseMacroInEnglishMode, 0);
	APP_GET_DATA(vAutoCapsMacro, 0);
	APP_GET_DATA(vSendKeyStepByStep, 1);
	APP_GET_DATA(vUseGrayIcon, 0);
	APP_GET_DATA(vShowOnStartUp, 1);
	APP_GET_DATA(vUseSmartSwitchKey, 1);
	APP_GET_DATA(vUpperCaseFirstChar, 0);
	APP_GET_DATA(vAllowConsonantZFWJ, 0);
	APP_GET_DATA(vTempOffSpelling, 0);
	APP_GET_DATA(vQuickStartConsonant, 0);
	APP_GET_DATA(vQuickEndConsonant, 0);
	APP_GET_DATA(vCreateDesktopShortcut, 0);
	APP_GET_DATA(vRememberCode, 1);
	APP_GET_DATA(vOtherLanguage, 1);
	APP_GET_DATA(vTempOffOpenKey, 0);
	APP_GET_DATA(vFixChromiumBrowser, 0);

	//init convert tool
	APP_GET_DATA(convertToolDontAlertWhenCompleted, 0);
	APP_GET_DATA(convertToolToAllCaps, 0);
	APP_GET_DATA(convertToolToAllNonCaps, 0);
	APP_GET_DATA(convertToolToCapsFirstLetter, 0);
	APP_GET_DATA(convertToolToCapsEachWord, 0);
	APP_GET_DATA(convertToolRemoveMark, 0);
	APP_GET_DATA(convertToolFromCode, 0);
	APP_GET_DATA(convertToolToCode, 0);
	APP_GET_DATA(convertToolHotKey, EMPTY_HOTKEY);
	if (convertToolHotKey == 0) {
		convertToolHotKey = EMPTY_HOTKEY;
	}

	// Unelevated processes of the same user can change these settings, so
	// elevated OpenKey ignores macros and types directly. Only the values in
	// memory change; the next normal start uses the stored preferences.
	const bool elevated = OpenKeyHelper::isElevated();
	if (elevated) {
		vUseMacro = 0;
		vSendKeyStepByStep = 1;
	}
	const auto macroData = elevated ? vector<BYTE>() : OpenKeyHelper::getRegBinary(_T("macroData"));
	initMacroMap(macroData.data(), static_cast<int>(macroData.size()));
	const auto data = OpenKeyHelper::getRegBinary(_T("smartSwitchKey"));
	initSmartSwitchKey(data.data(), static_cast<int>(data.size()));
}

bool OpenKeyInit() {
	loadSettings();
	pData = (vKeyHookState*)vKeyInit();

	//pre-create back key
	backspaceEvent[0].type = INPUT_KEYBOARD;
	backspaceEvent[0].ki.dwFlags = 0;
	backspaceEvent[0].ki.wVk = VK_BACK;
	backspaceEvent[0].ki.wScan = 0;
	backspaceEvent[0].ki.time = 0;
	backspaceEvent[0].ki.dwExtraInfo = 1;

	backspaceEvent[1].type = INPUT_KEYBOARD;
	backspaceEvent[1].ki.dwFlags = KEYEVENTF_KEYUP;
	backspaceEvent[1].ki.wVk = VK_BACK;
	backspaceEvent[1].ki.wScan = 0;
	backspaceEvent[1].ki.time = 0;
	backspaceEvent[1].ki.dwExtraInfo = 1;

	//get key state
	_flag = 0;
	_heldShift = (GetKeyState(VK_LSHIFT) < 0 ? 1 : 0) | (GetKeyState(VK_RSHIFT) < 0 ? 2 : 0);
	if (_heldShift) _flag |= MASK_SHIFT;
	if (GetKeyState(VK_LCONTROL) < 0 || GetKeyState(VK_RCONTROL) < 0) _flag |= MASK_CONTROL;
	if (GetKeyState(VK_LMENU) < 0 || GetKeyState(VK_RMENU) < 0) _flag |= MASK_ALT;
	if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) _flag |= MASK_WIN;
	if (GetKeyState(VK_NUMLOCK) < 0) _flag |= MASK_NUMLOCK;
	if (GetKeyState(VK_CAPITAL) == 1) _flag |= MASK_CAPITAL;
	if (GetKeyState(VK_SCROLL) < 0) _flag |= MASK_SCROLL;

	//init hook
	HINSTANCE hInstance = GetModuleHandle(NULL);
	hKeyboardHook = SetWindowsHookEx(WH_KEYBOARD_LL, keyboardHookProcess, hInstance, 0);
	hMouseHook = SetWindowsHookEx(WH_MOUSE_LL, mouseHookProcess, hInstance, 0);
	hSystemEvent = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, winEventProcCallback, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
	if (!hKeyboardHook || !hMouseHook || !hSystemEvent) {
		OpenKeyFree();
		return false;
	}
	return true;
}

void saveSmartSwitchKeyData() {
	getSmartSwitchKeySaveData(savedSmartSwitchKeyData);
	OpenKeyHelper::setRegBinary(_T("smartSwitchKey"), savedSmartSwitchKeyData.data(), (int)savedSmartSwitchKeyData.size());
}

static void InsertKeyLength(const Uint8& len) {
	_syncKey.push_back(len);
}

static inline void prepareKeyEvent(INPUT& input, const Uint16& keycode, const bool& isPress, const DWORD& flag=0) {
	input.type = INPUT_KEYBOARD;
	input.ki.dwFlags = isPress ? flag : flag|KEYEVENTF_KEYUP;
	input.ki.wVk = keycode;
	input.ki.wScan = 0;
	input.ki.time = 0;
	input.ki.dwExtraInfo = 1;
}

static inline void prepareUnicodeEvent(INPUT& input, const Uint16& unicode, const bool& isPress) {
	input.type = INPUT_KEYBOARD;
	input.ki.wVk = 0;
	input.ki.wScan = unicode;
	input.ki.time = 0;
	input.ki.dwFlags = (isPress ? 0 : KEYEVENTF_KEYUP) | KEYEVENTF_UNICODE;
	input.ki.dwExtraInfo = 1;
}

// One physical key can generate multiple edits. Stop on the first short
// write and only pass through the original key if no edit reached Windows.
static bool sentAnyInput = false;
static bool submitKeys(INPUT* events, UINT count) {
	const UINT sent = SendInput(count, events, sizeof(INPUT));
	sentAnyInput |= sent != 0;
	if (sent == count) return true;

	// Release keys from an incomplete down/up pair or Shift chord.
	if (sent != 0) {
		const UINT release = count == 4 && sent == 1 ? 3 : sent;
		SendInput(count - release, events + release, sizeof(INPUT));
	}
	_syncKey.clear();
	startNewSession();
	return false;
}

// A Backspace sent while the user holds Shift for a capital arrives as Shift+Backspace,
// which Firefox's address bar takes as "remove this suggestion" and deletes nothing.
// Releases the held Shift keys for the deleting part of an edit and presses them again
// before the new text, so shifted keys typed after it keep their Shift.
class ShiftReleased {
public:
	explicit ShiftReleased(bool needed) : keys(needed ? _heldShift : 0) {
		ok = keys == 0 || send(false, true);
	}
	~ShiftReleased() { restore(); }
	ShiftReleased(const ShiftReleased&) = delete;
	ShiftReleased& operator=(const ShiftReleased&) = delete;

	// Best effort: a failure here must not undo an edit that reached the target.
	void restore() {
		if (keys) send(true, false);
		keys = 0;
	}
	bool ok;

private:
	bool send(bool isPress, bool checked) {
		INPUT events[2]{};
		UINT count = 0;
		if (keys & 1) prepareKeyEvent(events[count++], VK_LSHIFT, isPress);
		if (keys & 2) prepareKeyEvent(events[count++], VK_RSHIFT, isPress);
		return checked ? submitKeys(events, count) : SendInput(count, events, sizeof(INPUT)) == count;
	}
	Uint8 keys;
};

static bool SendCombineKey(const Uint16& key1, const Uint16& key2, const DWORD& flagKey1=0, const DWORD& flagKey2 = 0) {
	INPUT chord[4]{};
	prepareKeyEvent(chord[0], key1, true, flagKey1);
	prepareKeyEvent(chord[1], key2, true, flagKey2);
	prepareKeyEvent(chord[2], key2, false, flagKey2);
	prepareKeyEvent(chord[3], key1, false, flagKey1);
	return submitKeys(chord, _countof(chord));
}

struct KeyText {
	Uint16 first;
	Uint16 second;
};

static KeyText GetKeyText(Uint32 data) {
	const Uint16 code = static_cast<Uint16>(data);
	if (data & PURE_CHARACTER_MASK)
		return {code, 0};
	if (!(data & CHAR_CODE_MASK))
		return {keyCodeToCharacter(data), 0};

	if (vCodeTable == 3) { // Unicode Compound
		const Uint16 mark = code >> 13;
		return {static_cast<Uint16>(code & 0x1FFF), mark == 0 ? Uint16{0} : _unicodeCompoundMark[mark - 1]};
	}
	if (vCodeTable == 1 || vCodeTable == 2 || vCodeTable == 4) {
		const Uint16 high = HIBYTE(code);
		return {LOBYTE(code), high > 32 ? high : Uint16{0}};
	}
	return {code, 0};
}

// A line break in a macro expansion is typed as Enter, which every target understands.
static const Uint32 MACRO_LINE_BREAK = PURE_CHARACTER_MASK | '\n';

static bool SendKeyCode(Uint32 data) {
	if (data == MACRO_LINE_BREAK) data = KEY_ENTER;
	const KeyText text = GetKeyText(data);
	if (text.first == 0) {
		prepareKeyEvent(keyEvent[0], static_cast<Uint16>(data), true);
		prepareKeyEvent(keyEvent[1], static_cast<Uint16>(data), false);
	} else {
		prepareUnicodeEvent(keyEvent[0], text.first, true);
		prepareUnicodeEvent(keyEvent[1], text.first, false);
	}
	if (!submitKeys(keyEvent, 2)) return false;
	if (text.second != 0) {
		prepareUnicodeEvent(keyEvent[0], text.second, true);
		prepareUnicodeEvent(keyEvent[1], text.second, false);
		if (!submitKeys(keyEvent, 2)) return false;
	}
	if (IS_DOUBLE_CODE(vCodeTable)) InsertKeyLength(text.second == 0 ? 1 : 2);
	return true;
}

static bool SendBackspace() {
	if (!submitKeys(backspaceEvent, 2)) return false;
	if (IS_DOUBLE_CODE(vCodeTable) && !_syncKey.empty()) {
		if (_syncKey.back() > 1) {
			if (!submitKeys(backspaceEvent, 2)) return false;
		}
		_syncKey.pop_back();
	}
	return true;
}

static bool SendEmptyCharacter() {
	if (IS_DOUBLE_CODE(vCodeTable))
		InsertKeyLength(1);

	prepareUnicodeEvent(keyEvent[0], 0x202F, true);
	prepareUnicodeEvent(keyEvent[1], 0x202F, false);
	return submitKeys(keyEvent, 2);
}

static bool PrepareClipboardText(bool fromMacro, vector<Uint16>& lengths, Uint16 restoreCharacter = 0) {
	if (!fromMacro && pData->newCharCount > MAX_BUFF)
		return false;

	const size_t count = fromMacro ? pData->macroData.size() : pData->newCharCount;
	wstring text;
	text.reserve(count + (restoreCharacter != 0));
	if (IS_DOUBLE_CODE(vCodeTable))
		lengths.reserve(count + (restoreCharacter != 0));

	for (size_t i = 0; i < count; ++i) {
		const Uint32 data = fromMacro ? pData->macroData[i] : pData->charData[count - 1 - i];
		const KeyText units = GetKeyText(data);
		if (units.first == 0)
			return false;

		if (data == MACRO_LINE_BREAK)
			text.push_back(L'\r'); // Windows text uses CRLF; it is still one caret position
		text.push_back(units.first);
		if (units.second != 0)
			text.push_back(units.second);
		if (IS_DOUBLE_CODE(vCodeTable))
			lengths.push_back(units.second == 0 ? 1 : 2);
	}
	if (restoreCharacter != 0) {
		text.push_back(restoreCharacter);
		if (IS_DOUBLE_CODE(vCodeTable))
			lengths.push_back(1);
	}
	return !text.empty() && OpenKeyHelper::setClipboardText(text);
}

static bool _inPasswordField = false;

// Elevated OpenKey never pastes: the clipboard can change between the write
// and the paste, and an elevated target would receive the new text. Checked
// here as well as at startup, so no setting can turn clipboard typing on.
static bool useClipboardTyping() {
	return !vSendKeyStepByStep && !OpenKeyHelper::isElevated() && !_inPasswordField;
}

// SEC-17: in a password box the text goes neither to the clipboard nor into the
// words kept for Backspace. Composition is unchanged, so passwords type as before.
static void updatePasswordField() {
	const bool password = OpenKeyHelper::isPasswordFieldFocused();
	if (password == _inPasswordField) return;
	_inPasswordField = password;
	vSetKeepHistory(!password);
	if (password) {
		_syncKey.clear();
		vResetContext();
	}
}

static bool PasteClipboardText(const vector<Uint16>& lengths) {
	if (!SendCombineKey(KEY_LEFT_SHIFT, VK_INSERT, 0, KEYEVENTF_EXTENDEDKEY)) return false;
	_syncKey.insert(_syncKey.end(), lengths.begin(), lengths.end());
	return true;
}

bool checkHotKey(int hotKeyData, bool checkKeyCode = true) {
	if ((hotKeyData & (~0x8000)) == EMPTY_HOTKEY)
		return false;
	if (HAS_CONTROL(hotKeyData) ^ GET_BOOL(_lastFlag & MASK_CONTROL))
		return false;
	if (HAS_OPTION(hotKeyData) ^ GET_BOOL(_lastFlag & MASK_ALT))
		return false;
	if (HAS_COMMAND(hotKeyData) ^ GET_BOOL(_lastFlag & MASK_WIN))
		return false;
	if (HAS_SHIFT(hotKeyData) ^ GET_BOOL(_lastFlag & MASK_SHIFT))
		return false;
	if (checkKeyCode) {
		if (GET_SWITCH_KEY(hotKeyData) != _keycode)
			return false;
	}
	return true;
}

void switchLanguage() {
	if (vLanguage == 0)
		vLanguage = 1;
	else
		vLanguage = 0;
	if (HAS_BEEP(vSwitchKeyStatus))
		MessageBeep(MB_OK);
	AppDelegate::getInstance()->onInputMethodChangedFromHotKey();
	if (vUseSmartSwitchKey) {
		setAppInputMethodStatus(OpenKeyHelper::getFrontMostAppExecuteName(), vLanguage | (vCodeTable << 1));
		saveSmartSwitchKeyData();
	}
	startNewSession();
}

// Returns false without sending anything when elevated, so the hook passes
// the trigger key through instead of typing user macros into an elevated window.
static bool handleMacro() {
	if (OpenKeyHelper::isElevated()) return false;
	vector<Uint16> lengths;
	const bool useClipboard = useClipboardTyping() && PrepareClipboardText(true, lengths);

	ShiftReleased shiftReleased(vFixRecommendBrowser || pData->backspaceCount > 0);
	if (!shiftReleased.ok) return false;

	//fix autocomplete
	if (vFixRecommendBrowser) {
		if (!SendEmptyCharacter()) return false;
		pData->backspaceCount++;
	}

	//send backspace
	if (pData->backspaceCount > 0) {
		for (int i = 0; i < pData->backspaceCount; i++) {
			if (!SendBackspace()) return false;
		}
	}
	shiftReleased.restore();
	//send real data
	if (useClipboard && OpenKeyHelper::ownsTypingClipboard()) {
		if (!PasteClipboardText(lengths)) return false;
	} else {
		for (const auto code : pData->macroData) {
			if (!SendKeyCode(code)) return false;
		}
	}
	return SendKeyCode(_keycode | (_flag & MASK_SHIFT ? CAPS_MASK : 0));
}

// Quick Convert opens the clipboard and may show a message box. Run it on the
// message loop so the hook returns before LowLevelHooksTimeout.
static void postQuickConvert() {
	const HWND window = SystemTrayHelper::getWindow();
	if (window)
		PostMessageW(window, WM_QUICK_CONVERT, 0, 0);
}

static bool SetModifierMask(const Uint16& vkCode) {
	// For caps lock case, toggling the flag isn't enough. We need to check the actual state, which should be done before each key press.
	// Example: the caps lock state can be changed without the key being pressed, or the key toggle is made with admin privilege, making the app not able to detect the change.
	if (GetKeyState(VK_CAPITAL) == 1) _flag |= MASK_CAPITAL;
	else _flag &= ~MASK_CAPITAL;

	if (vkCode == VK_LSHIFT || vkCode == VK_RSHIFT) {
		_flag |= MASK_SHIFT;
		_heldShift |= vkCode == VK_LSHIFT ? 1 : 2;
	}
	else if (vkCode == VK_LCONTROL || vkCode == VK_RCONTROL) _flag |= MASK_CONTROL;
	else if (vkCode == VK_LMENU || vkCode == VK_RMENU) _flag |= MASK_ALT;
	else if (vkCode == VK_LWIN || vkCode == VK_RWIN) _flag |= MASK_WIN;
	else if (vkCode == VK_NUMLOCK) _flag |= MASK_NUMLOCK;
	else if (vkCode == VK_SCROLL) _flag |= MASK_SCROLL;
	else { 
		_isFlagKey = false;
		return false; 
	}
	_isFlagKey = true;
	return true;
}

static bool UnsetModifierMask(const Uint16& vkCode) {
	if (vkCode == VK_LSHIFT || vkCode == VK_RSHIFT) {
		_flag &= ~MASK_SHIFT;
		_heldShift &= vkCode == VK_LSHIFT ? ~1 : ~2;
	}
	else if (vkCode == VK_LCONTROL || vkCode == VK_RCONTROL) _flag &= ~MASK_CONTROL;
	else if (vkCode == VK_LMENU || vkCode == VK_RMENU) _flag &= ~MASK_ALT;
	else if (vkCode == VK_LWIN || vkCode == VK_RWIN) _flag &= ~MASK_WIN;
	else if (vkCode == VK_NUMLOCK) _flag &= ~MASK_NUMLOCK;
	else if (vkCode == VK_SCROLL) _flag &= ~MASK_SCROLL;
	else { 
		_isFlagKey = false;
		return false; 
	}
	_isFlagKey = true;
	return true;
}

LRESULT CALLBACK keyboardHookProcess(int nCode, WPARAM wParam, LPARAM lParam) {
	if (nCode < 0) return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	keyboardData = (KBDLLHOOKSTRUCT *)lParam;
	//ignore my event
	if (keyboardData->dwExtraInfo != 0) {
		return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	}
	
	sentAnyInput = false;
	const auto failedEdit = [&]() -> LRESULT {
		return sentAnyInput ? -1 : CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	};

	//ignore if IME pad is open when typing Japanese/Chinese...
	//the IME window belongs to the foreground app: never block on a hung app,
	//or Windows removes this hook. A timeout or failure counts as IME closed.
	HWND hWnd = GetForegroundWindow();
	HWND hIME = ImmGetDefaultIMEWnd(hWnd);
	DWORD_PTR isImeON = 0;
	if (hIME && !SendMessageTimeoutW(hIME, WM_IME_CONTROL, IMC_GETOPENSTATUS, 0,
		SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &isImeON))
		isImeON = 0;
	if (isImeON) {
		return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	}
	
	//check modifier key
	if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
		//LOG(L"Key down: %d\n", keyboardData->vkCode);
		SetModifierMask((Uint16)keyboardData->vkCode);
	} else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
		//LOG(L"Key up: %d\n", keyboardData->vkCode);
		UnsetModifierMask((Uint16)keyboardData->vkCode);
	}
	if (!_isFlagKey && wParam != WM_KEYUP && wParam != WM_SYSKEYUP)
		_keycode = (Uint16)keyboardData->vkCode;

	//switch language shortcut; convert hotkey
	if ((wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) && !_isFlagKey && _keycode != 0) {
		if (GET_SWITCH_KEY(vSwitchKeyStatus) != _keycode && GET_SWITCH_KEY(convertToolHotKey) != _keycode) {
			_lastFlag = 0;
		} else {
			if (GET_SWITCH_KEY(vSwitchKeyStatus) == _keycode && checkHotKey(vSwitchKeyStatus, GET_SWITCH_KEY(vSwitchKeyStatus) != 0xFE)) {
				switchLanguage();
				_hasJustUsedHotKey = true;
				_keycode = 0;
				return -1;
			}
			if (GET_SWITCH_KEY(convertToolHotKey) == _keycode && checkHotKey(convertToolHotKey, GET_SWITCH_KEY(convertToolHotKey) != 0xFE)) {
				postQuickConvert();
				_hasJustUsedHotKey = true;
				_keycode = 0;
				return -1;
			}
		}
		_hasJustUsedHotKey = _lastFlag != 0;
	} else if (_isFlagKey) {
		if (_lastFlag == 0 || _lastFlag < _flag)
			_lastFlag = _flag;
		else if (_lastFlag > _flag) {
			//check switch
			if (checkHotKey(vSwitchKeyStatus, GET_SWITCH_KEY(vSwitchKeyStatus) != 0xFE)) {
				switchLanguage();
				_hasJustUsedHotKey = true;
			}
			if (checkHotKey(convertToolHotKey, GET_SWITCH_KEY(convertToolHotKey) != 0xFE)) {
				postQuickConvert();
				_hasJustUsedHotKey = true;
			}
			//check temporarily turn off spell checking
			if (vTempOffSpelling && !_hasJustUsedHotKey && _lastFlag & MASK_CONTROL) {
				vTempOffSpellChecking();
			}
			if (vTempOffOpenKey && !_hasJustUsedHotKey && _lastFlag & MASK_ALT) {
				vTempOffEngine();
			}
			_lastFlag = _flag;
			_hasJustUsedHotKey = false;
		}
		_keycode = 0;
		return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	}

	if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)
		updatePasswordField();

	//if is in english mode
	if (vLanguage == 0) {
		if (vUseMacro && vUseMacroInEnglishMode && !OpenKeyHelper::isElevated() &&
			(wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
			vEnglishMode(((wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) ? vKeyEventState::KeyDown : vKeyEventState::MouseDown),
				_keycode,
				(_flag & MASK_SHIFT) || (_flag & MASK_CAPITAL),
				OTHER_CONTROL_KEY);

			if (pData->code == vReplaceMaro) { //handle macro in english mode
				if (!handleMacro()) return failedEdit();
				return -1; //handleMacro already sent the trigger key
			}
		}
		return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
	}

	//handle keyboard
	if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
		//send event signal to Engine
		vKeyHandleEvent(vKeyEvent::Keyboard,
						vKeyEventState::KeyDown,
						_keycode,
						(_flag & MASK_SHIFT && _flag & MASK_CAPITAL) ? 0 : (_flag & MASK_SHIFT ? 1 : (_flag & MASK_CAPITAL ? 2 : 0)),
						OTHER_CONTROL_KEY);
		if (pData->code == vDoNothing) { //do nothing
			if (IS_DOUBLE_CODE(vCodeTable)) { //VNI
				if (pData->extCode == 1) { //break key
					_syncKey.clear();
				} else if (pData->extCode == 2) { //delete key
					if (_syncKey.size() > 0) {
						if (_syncKey.back() > 1 && (vCodeTable == 2 || vCodeTable == 3)) {
							//send one more backspace
							if (!submitKeys(backspaceEvent, 2)) return failedEdit();
						}
						_syncKey.pop_back();
					}
				} else if (pData->extCode == 3) { //normal key
					InsertKeyLength(1);
				}
			}
			return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
		} else if (pData->code == vWillProcess || pData->code == vRestore || pData->code == vRestoreAndStartNewSession) { //handle result signal
			const bool restore = pData->code == vRestore || pData->code == vRestoreAndStartNewSession;
			const Uint32 restoreKey = _keycode | ((_flag & (MASK_CAPITAL | MASK_SHIFT)) ? CAPS_MASK : 0);
			const bool clipboardTyping = useClipboardTyping();
			const Uint16 restoreCharacter = restore && clipboardTyping ? keyCodeToCharacter(restoreKey) : 0;
			vector<Uint16> lengths;
			bool useClipboard = clipboardTyping && PrepareClipboardText(false, lengths, restoreCharacter);

			ShiftReleased shiftReleased((vFixRecommendBrowser && pData->extCode != 4) || pData->backspaceCount > 0);
			if (!shiftReleased.ok) return failedEdit();

			//fix autocomplete
			if (vFixRecommendBrowser && pData->extCode != 4) {
				if (vFixChromiumBrowser && 
					std::find(_chromiumBrowser.begin(), _chromiumBrowser.end(), OpenKeyHelper::getLastAppExecuteName()) != _chromiumBrowser.end()) {
					if (!SendCombineKey(KEY_LEFT_SHIFT, KEY_LEFT, 0, KEYEVENTF_EXTENDEDKEY)) return failedEdit();
					if (pData->backspaceCount == 1)
						pData->backspaceCount--;
				} else {
					if (!SendEmptyCharacter()) return failedEdit();
					pData->backspaceCount++;
				}
			}
			
			//send backspace
			if (pData->backspaceCount > 0 && pData->backspaceCount < MAX_BUFF) {
				for (int i = 0; i < pData->backspaceCount; ++i) {
					if (!SendBackspace()) return failedEdit();
				}
			}
			shiftReleased.restore();

			// Recheck after backspaces, before sending the paste shortcut.
			useClipboard = useClipboard && OpenKeyHelper::ownsTypingClipboard();
			if (useClipboard) {
				if (!PasteClipboardText(lengths)) return failedEdit();
			} else if (pData->newCharCount <= MAX_BUFF) {
				for (int i = pData->newCharCount - 1; i >= 0; --i) {
					if (!SendKeyCode(pData->charData[i])) return failedEdit();
				}
			}
			if (restore && (!useClipboard || restoreCharacter == 0) && !SendKeyCode(restoreKey))
				return failedEdit();
			if (pData->code == vRestoreAndStartNewSession)
				startNewSession();
		} else if (pData->code == vReplaceMaro) { //MACRO
			if (!handleMacro()) return failedEdit();
		}
		return -1; //consume event
	}
	return CallNextHookEx(hKeyboardHook, nCode, wParam, lParam);
}

LRESULT CALLBACK mouseHookProcess(int nCode, WPARAM wParam, LPARAM lParam) {
	if (nCode < 0) return CallNextHookEx(hMouseHook, nCode, wParam, lParam);
	mouseData = (MSLLHOOKSTRUCT *)lParam;
	switch (wParam) {
	case WM_LBUTTONDOWN:
	
	case WM_RBUTTONDOWN:
	case WM_MBUTTONDOWN:
	case WM_XBUTTONDOWN:
	case WM_NCXBUTTONDOWN:
	case WM_LBUTTONUP:
	case WM_RBUTTONUP:
	case WM_MBUTTONUP:
	case WM_XBUTTONUP:
	case WM_NCXBUTTONUP:
		//send event signal to Engine
		vKeyHandleEvent(vKeyEvent::Mouse, vKeyEventState::MouseDown, 0);
		if (IS_DOUBLE_CODE(vCodeTable)) { //VNI
			_syncKey.clear();
		}
		break;
	}
	return CallNextHookEx(hMouseHook, nCode, wParam, lParam);
}

VOID CALLBACK winEventProcCallback(HWINEVENTHOOK hWinEventHook, DWORD dwEvent, HWND hwnd, LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime) {
	// SEC-01: Backspace and tone keys in the new window must not edit or retype
	// words from the previous one, whatever the smart switch settings.
	_syncKey.clear();
	vResetContext();

	//smart switch key
	if (vUseSmartSwitchKey || vRememberCode) {
		string& exe = OpenKeyHelper::getFrontMostAppExecuteName();
		if (exe == "UnknownProgram")
			return;
		if (exe.compare("explorer.exe") == 0) //dont apply with windows explorer
			return;
		_languageTemp = getAppInputMethodStatus(exe, vLanguage | (vCodeTable << 1));
		if (vUseSmartSwitchKey && (_languageTemp & 0x01) != vLanguage) {
			if (_languageTemp != -1) {
				vLanguage = _languageTemp & 1;
				AppDelegate::getInstance()->onInputMethodChangedFromHotKey();
			} else {
				saveSmartSwitchKeyData();
			}
		}
		if (vRememberCode && (_languageTemp >> 1) != vCodeTable) { //for remember table code feature
			if (_languageTemp >= 0 && (_languageTemp >> 1) <= 4) {
				AppDelegate::getInstance()->onTableCode(_languageTemp >> 1);
			} else {
				saveSmartSwitchKeyData();
			}
		}
	}
}
