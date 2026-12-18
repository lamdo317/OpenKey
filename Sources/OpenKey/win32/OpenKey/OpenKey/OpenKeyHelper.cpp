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
#include "OpenKeyHelper.h"
#include <algorithm>
#include <cctype>
#include <memory>
#include <stdarg.h>
#include <stdexcept>
#include <fstream>
#include <sstream>

#pragma comment(lib, "version.lib")

static LPCTSTR sk = TEXT("SOFTWARE\\TuyenMai\\OpenKey");
static constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t runValue[] = L"OpenKey";
static TCHAR _executePath[MAX_PATH];
static bool _hasGetPath = false;

static DWORD _cacheProcessId = 0;
static string _exeNameUtf8 = "TheOpenKeyProject";
static string _unknownProgram = "UnknownProgram";

int CF_RTF = RegisterClipboardFormat(_T("Rich Text Format"));
int CF_HTML = RegisterClipboardFormat(_T("HTML Format"));
int CF_OPENKEY = RegisterClipboardFormat(_T("OpenKey Format"));
// Formats that keep typed syllables out of Win+V history, Cloud Clipboard
// and clipboard monitors. The typing path publishes them; Quick Convert
// copies them, with the older viewer marker, from the source.
static const UINT CF_EXCLUDE_MONITOR = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
static const UINT CF_CAN_INCLUDE_IN_HISTORY = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
static const UINT CF_CAN_UPLOAD_TO_CLOUD = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
static const UINT CF_VIEWER_IGNORE = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");

// Settings can be saved from the keyboard hook. Report errors on the
// tray window's message loop, never in a modal dialog inside the hook.
static void reportSaveFailure(LSTATUS result) {
	static bool notified = false;
	const HWND window = SystemTrayHelper::getWindow();
	if (result != ERROR_SUCCESS && !notified && window)
		notified = PostMessageW(window, WM_SETTINGS_SAVE_FAILED, result, 0) != FALSE;
}

void OpenKeyHelper::setRegInt(LPCTSTR key, const int& val) {
	reportSaveFailure(RegSetKeyValueW(HKEY_CURRENT_USER, sk, key, REG_DWORD, &val, sizeof(val)));
}

int OpenKeyHelper::getRegInt(LPCTSTR key, const int& defaultValue) {
	int value = 0;
	DWORD bytes = sizeof(value);
	return RegGetValueW(HKEY_CURRENT_USER, sk, key, RRF_RT_REG_DWORD, nullptr, &value, &bytes)
		== ERROR_SUCCESS && bytes == sizeof(value) ? value : defaultValue;
}

void OpenKeyHelper::setRegBinary(LPCTSTR key, const BYTE* data, const int& size) {
	reportSaveFailure(RegSetKeyValueW(HKEY_CURRENT_USER, sk, key, REG_BINARY, data, size));
}

vector<BYTE> OpenKeyHelper::getRegBinary(LPCTSTR key) {
	DWORD bytes = 0;
	if (RegGetValueW(HKEY_CURRENT_USER, sk, key, RRF_RT_REG_BINARY, nullptr, nullptr, &bytes)
		!= ERROR_SUCCESS || !bytes || bytes > INT_MAX) return {};
	vector<BYTE> result(bytes);
	if (RegGetValueW(HKEY_CURRENT_USER, sk, key, RRF_RT_REG_BINARY, nullptr, result.data(), &bytes)
		!= ERROR_SUCCESS) return {};
	result.resize(bytes);
	return result;
}

LPTSTR OpenKeyHelper::getExecutePath() {
	if (!_hasGetPath) {
		HMODULE hModule = GetModuleHandleW(NULL);
		GetModuleFileNameW(hModule, _executePath, MAX_PATH);
		_hasGetPath = true;
	}
	return _executePath;
}

string& OpenKeyHelper::getFrontMostAppExecuteName() {
	DWORD pid = 0;
	GetWindowThreadProcessId(GetForegroundWindow(), &pid);
	if (pid && pid == _cacheProcessId) return _exeNameUtf8;

	HANDLE process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
	wchar_t path[1024];
	DWORD size = _countof(path);
	const bool found = process && QueryFullProcessImageNameW(process, 0, path, &size);
	if (process) CloseHandle(process);
	const wchar_t* slash = found ? wcsrchr(path, L'\\') : nullptr;
	if (!slash || !slash[1]) {
		_cacheProcessId = 0;
		_exeNameUtf8 = _unknownProgram;
		return _exeNameUtf8;
	}
	const wchar_t* name = slash + 1;
	if (_wcsicmp(name, L"OpenKey64.exe") && _wcsicmp(name, L"OpenKey32.exe") &&
		_wcsicmp(name, L"explorer.exe")) {
		const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
		string utf8(bytes, '\0');
		if (bytes <= 1 || !WideCharToMultiByte(CP_UTF8, 0, name, -1, &utf8[0], bytes, nullptr, nullptr))
			_exeNameUtf8 = _unknownProgram;
		else
			_exeNameUtf8.assign(utf8, 0, bytes - 1);
	}
	_cacheProcessId = pid;
	return _exeNameUtf8;
}

string & OpenKeyHelper::getLastAppExecuteName() {
	if (!vUseSmartSwitchKey)
		return getFrontMostAppExecuteName();
	return _exeNameUtf8;
}

wstring OpenKeyHelper::getFullPath() {
	wchar_t path[MAX_PATH];
	const DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
	if (length == 0 || length >= _countof(path))
		return {};
	return wstring(path, length);
}

static wstring processImagePath(HANDLE process) {
	wstring path(32768, L'\0');
	DWORD length = (DWORD)path.size();
	if (!QueryFullProcessImageNameW(process, 0, &path[0], &length))
		return {};
	path.resize(length);
	return path;
}

static wstring fileNameOf(const wstring& path) {
	const size_t separator = path.find_last_of(L"\\/");
	return separator == wstring::npos ? path : path.substr(separator + 1);
}

// Same file by volume and file index, whatever path or casing names it.
static bool isSameFile(const wstring& first, const wstring& second) {
	BY_HANDLE_FILE_INFORMATION info[2]{};
	const wstring* paths[2] = { &first, &second };
	for (int i = 0; i < 2; i++) {
		if (paths[i]->empty())
			return false;
		const HANDLE file = CreateFileW(paths[i]->c_str(), FILE_READ_ATTRIBUTES,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return false;
		const BOOL ok = GetFileInformationByHandle(file, &info[i]);
		CloseHandle(file);
		if (!ok)
			return false;
	}
	return info[0].dwVolumeSerialNumber == info[1].dwVolumeSerialNumber &&
		info[0].nFileIndexHigh == info[1].nFileIndexHigh && info[0].nFileIndexLow == info[1].nFileIndexLow;
}

static bool isOpenKeyProcess(DWORD processId) {
	const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
	if (!process)
		return false;
	const wstring name = fileNameOf(processImagePath(process));
	CloseHandle(process);
	const wstring ownName = fileNameOf(OpenKeyHelper::getFullPath());
	return !name.empty() && (_wcsicmp(name.c_str(), L"OpenKey32.exe") == 0 ||
		_wcsicmp(name.c_str(), L"OpenKey64.exe") == 0 || _wcsicmp(name.c_str(), ownName.c_str()) == 0);
}

bool OpenKeyHelper::isRunningInstanceWindow(HWND window) {
	DWORD processId = 0;
	GetWindowThreadProcessId(window, &processId);
	return processId != 0 && processId != GetCurrentProcessId() && isOpenKeyProcess(processId);
}

HWND OpenKeyHelper::findRunningInstance(DWORD waitMilliseconds) {
	const ULONGLONG deadline = GetTickCount64() + waitMilliseconds;
	for (;;) {
		HWND window = nullptr;
		while ((window = FindWindowExW(nullptr, window, APP_CLASS, nullptr)) != nullptr) {
			if (isRunningInstanceWindow(window))
				return window;
		}
		if (GetTickCount64() >= deadline)
			return nullptr;
		Sleep(100);
	}
}

bool OpenKeyHelper::waitForPreviousInstance(DWORD processId, DWORD timeoutMilliseconds) {
	const HANDLE previous = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
	if (!previous) {
		// Exited, or a process this user cannot open, which OpenKey did not start.
		const DWORD error = GetLastError();
		return error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED;
	}
	bool exited = true;
	// The PID may have been reused after OpenKey exited.
	if (isSameFile(processImagePath(previous), getFullPath()))
		exited = WaitForSingleObject(previous, timeoutMilliseconds) == WAIT_OBJECT_0;
	CloseHandle(previous);
	return exited;
}

bool OpenKeyHelper::isRunOnStartupRegistered() {
	const wstring path = getFullPath();
	if (path.empty()) return false;
	wchar_t command[MAX_PATH + 1]{};
	DWORD bytes = sizeof(command);
	if (RegGetValueW(HKEY_CURRENT_USER, runKey, runValue, RRF_RT_REG_SZ,
		nullptr, command, &bytes) != ERROR_SUCCESS || bytes != (wcslen(command) + 1) * sizeof(wchar_t))
		return false;
	const wstring quoted = L"\"" + path + L"\"";
	return _wcsicmp(command, quoted.c_str()) == 0 ||
		(path.find_first_of(L" \t") == wstring::npos && _wcsicmp(command, path.c_str()) == 0);
}

bool OpenKeyHelper::setRunOnStartup(bool enabled) {
	if (!enabled) {
		const LSTATUS result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue);
		return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND;
	}

	const wstring path = getFullPath();
	if (path.empty())
		return false;

	const wstring command = L"\"" + path + L"\"";
	constexpr size_t maxRunCommandLength = 260;
	if (command.size() > maxRunCommandLength)
		return false;

	const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
	return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runValue, REG_SZ, command.c_str(), bytes) == ERROR_SUCCESS;
}

static bool queryElevation() {
	HANDLE token;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		return false;

	TOKEN_ELEVATION elevation{};
	DWORD bytes = 0;
	const BOOL success = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes);
	CloseHandle(token);
	return success && elevation.TokenIsElevated != 0;
}

// -1 until queried. Elevation cannot change while the process runs, and the
// keyboard hook checks it on every edit.
static int elevationState = -1;

bool OpenKeyHelper::isElevated() {
	if (elevationState < 0)
		elevationState = queryElevation() ? 1 : 0;
	return elevationState != 0;
}

// Called from the keyboard hook. None of these calls sends a message to the
// focused window, so a hung application cannot stall the hook.
bool OpenKeyHelper::isPasswordFieldFocused() {
	GUITHREADINFO info{};
	info.cbSize = sizeof(info);
	if (!GetGUIThreadInfo(0, &info) || !info.hwndFocus) // 0: the foreground thread
		return false;
	if (!(GetWindowLongW(info.hwndFocus, GWL_STYLE) & ES_PASSWORD))
		return false;
	// Other window classes use the same style bit for something else.
	wchar_t name[64];
	if (GetClassNameW(info.hwndFocus, name, _countof(name)) <= 0)
		return false;
	return _wcsicmp(name, L"Edit") == 0 || _wcsnicmp(name, L"RichEdit", 8) == 0 ||
		_wcsnicmp(name, L"WindowsForms10.EDIT.", 20) == 0;
}

bool OpenKeyHelper::refuseWhenElevated(HWND owner) {
	if (!isElevated())
		return false;
	MessageBoxW(owner, L"Tính năng này bị tắt khi OpenKey chạy với quyền quản trị. "
		L"Hãy khởi động lại OpenKey bình thường để sử dụng.", L"OpenKey", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
	return true;
}

// An elevated ShellExecute would start the browser or mail client elevated.
void OpenKeyHelper::openLink(HWND owner, LPCWSTR url) {
	if (!refuseWhenElevated(owner))
		ShellExecuteW(owner, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

namespace {

class Clipboard {
public:
	explicit Clipboard(HWND window) : isOpen(window != nullptr && OpenClipboard(window)) {}
	~Clipboard() {
		if (isOpen)
			CloseClipboard();
	}
	explicit operator bool() const { return isOpen; }

	Clipboard(const Clipboard&) = delete;
	Clipboard& operator=(const Clipboard&) = delete;

private:
	const bool isOpen;
};

struct FreeClipboardMemory {
	using pointer = HGLOBAL;

	void operator()(HGLOBAL memory) const { GlobalFree(memory); }
};

using ClipboardMemory = unique_ptr<void, FreeClipboardMemory>;

ClipboardMemory makeClipboardData(const void* data, size_t bytes) {
	ClipboardMemory memory(GlobalAlloc(GMEM_MOVEABLE, bytes));
	void* output = memory ? GlobalLock(memory.get()) : nullptr;
	if (!output)
		return {};

	memcpy(output, data, bytes);
	GlobalUnlock(memory.get());
	return memory;
}

template <typename Char>
ClipboardMemory makeClipboardText(const basic_string<Char>& text) {
	return makeClipboardData(text.c_str(), (text.size() + 1) * sizeof(Char));
}

template <typename Char>
bool readClipboardText(UINT format, basic_string<Char>& text) {
	const HGLOBAL memory = GetClipboardData(format);
	if (!memory)
		return false;

	const size_t count = GlobalSize(memory) / sizeof(Char);
	const auto unlock = [memory](const Char*) { GlobalUnlock(memory); };
	const unique_ptr<const Char, decltype(unlock)> data(static_cast<const Char*>(GlobalLock(memory)), unlock);
	if (!data || count == 0)
		return false;

	const Char* end = data.get() + count;
	const Char* terminator = std::find(data.get(), end, Char{});
	if (terminator == end)
		return false;

	text.assign(data.get(), terminator);
	return true;
}

bool publishClipboardText(UINT format, ClipboardMemory& text) {
	if (!text)
		return true;
	if (!SetClipboardData(format, text.get()))
		return false;

	text.release();
	return true;
}

// Call with the clipboard open and emptied, next to the typing text.
bool publishHistoryExclusion() {
	const BYTE exclude = 0;
	const DWORD disallow = 0;
	const struct {
		UINT format;
		const void* data;
		size_t bytes;
	} formats[] = {
		{CF_EXCLUDE_MONITOR, &exclude, sizeof(exclude)},
		{CF_CAN_INCLUDE_IN_HISTORY, &disallow, sizeof(disallow)},
		{CF_CAN_UPLOAD_TO_CLOUD, &disallow, sizeof(disallow)},
	};
	for (const auto& entry : formats) {
		if (!entry.format)
			return false;
		auto memory = makeClipboardData(entry.data, entry.bytes);
		if (!memory || !publishClipboardText(entry.format, memory))
			return false;
	}
	return true;
}

using PrivacyMarkers = vector<pair<UINT, vector<BYTE>>>;

// Call with the clipboard open. Copies each privacy marker on the clipboard.
// A marker that cannot be read is kept with the most restrictive value.
// Fails if a marker format is unregistered, because it cannot be detected.
bool readPrivacyMarkers(PrivacyMarkers& markers) {
	for (const UINT format : {CF_EXCLUDE_MONITOR, CF_CAN_INCLUDE_IN_HISTORY, CF_CAN_UPLOAD_TO_CLOUD, CF_VIEWER_IGNORE}) {
		if (!format)
			return false;
		if (!IsClipboardFormatAvailable(format))
			continue;
		vector<BYTE> data;
		if (const HGLOBAL memory = GetClipboardData(format)) {
			const SIZE_T bytes = GlobalSize(memory);
			if (const auto source = bytes ? static_cast<const BYTE*>(GlobalLock(memory)) : nullptr) {
				data.assign(source, source + bytes);
				GlobalUnlock(memory);
			}
		}
		if (data.empty())
			data.assign(sizeof(DWORD), 0);
		markers.emplace_back(format, move(data));
	}
	return true;
}

// Text formats for Quick Convert and the privacy markers that go with them.
struct ClipboardContent {
	vector<pair<UINT, ClipboardMemory>> markers;
	ClipboardMemory unicode, html;

	bool prepareMarkers(const PrivacyMarkers& source) {
		for (const auto& marker : source) {
			markers.emplace_back(marker.first, makeClipboardData(marker.second.data(), marker.second.size()));
			if (!markers.back().second)
				return false;
		}
		return true;
	}
	// Call with the clipboard open and emptied. Markers go first, so text is
	// never on the clipboard without all of them.
	bool publishMarkers() {
		for (auto& marker : markers)
			if (!publishClipboardText(marker.first, marker.second))
				return false;
		return true;
	}
	bool publish() {
		return publishMarkers() && publishClipboardText(CF_UNICODETEXT, unicode) && publishClipboardText(CF_HTML, html);
	}
};

}

// Only reuse clipboard data written by the typing path. Quick Convert and
// external copies change the sequence number and must remain untouched.
static DWORD typingSequence = 0;

bool OpenKeyHelper::ownsTypingClipboard() {
	return typingSequence != 0 && GetClipboardSequenceNumber() == typingSequence;
}

bool OpenKeyHelper::setClipboardText(const wstring& text) {
	if (isElevated()) return false;
	const Clipboard clipboard(SystemTrayHelper::getWindow());
	if (!clipboard) return false;
	SetLastError(ERROR_SUCCESS);
	const int formats = CountClipboardFormats();
	if (formats ? !ownsTypingClipboard() : GetLastError() != ERROR_SUCCESS)
		return false;

	auto memory = makeClipboardText(text);
	if (!memory) return false;
	ClipboardMemory saved;
	if (formats) {
		wstring previous;
		if (!readClipboardText(CF_UNICODETEXT, previous) || !(saved = makeClipboardText(previous)))
			return false;
	}
	if (!EmptyClipboard()) return false;
	// Typing text, including the restored previous text, is always published
	// with the exclusion formats. Without them the clipboard is left empty.
	const bool excluded = publishHistoryExclusion();
	const bool published = excluded && publishClipboardText(CF_UNICODETEXT, memory);
	if (!published && !(excluded && saved && publishClipboardText(CF_UNICODETEXT, saved)))
		EmptyClipboard();
	typingSequence = GetClipboardSequenceNumber();
	return published && typingSequence != 0;
}

namespace {
// CF_HTML offsets count UTF-8 bytes from the beginning of the header.
struct HtmlOffset {
	size_t position = 0, width = 0, value = 0;
};

bool readOffset(const string& source, const string& field, HtmlOffset& result) {
	const size_t label = source.find(field);
	if (label == string::npos || (label && source[label - 1] != '\n' && source[label - 1] != '\r'))
		return false;
	size_t pos = source.find_first_not_of(" \t", label + field.size());
	if (pos == string::npos)
		return false;
	result.position = pos;
	if (source.compare(pos, 2, "-1") == 0) {
		result.value = string::npos;
		pos += 2;
	} else {
		while (pos < source.size() && source[pos] >= '0' && source[pos] <= '9') {
			const size_t digit = source[pos++] - '0';
			if (result.value > source.size() / 10 || result.value * 10 + digit > source.size())
				return false;
			result.value = result.value * 10 + digit;
		}
		result.width = pos - result.position;
		if (!result.width) return false;
	}
	return pos < source.size() && (source[pos] == '\r' || source[pos] == '\n');
}

// Copy tags, quoted attributes, comments and entities verbatim. Decline
// unsupported raw-text elements before changing the clipboard.
bool convertFragment(const string& source, size_t start, size_t end, string& output) {
	for (size_t i = start; i < end;) {
		const size_t begin = i;
		if (source.compare(i, 4, "<!--") == 0) {
			const size_t close = source.find("-->", i + 4);
			if (close == string::npos || close + 3 > end) return false;
			i = close + 3;
		} else if (source[i] == '<') {
			if (!_strnicmp(source.c_str() + i, "<script", 7) ||
				!_strnicmp(source.c_str() + i, "<style", 6))
				return false;
			char quote = 0;
			while (++i < end) {
				const char ch = source[i];
				if (quote) {
					if (ch == quote) quote = 0;
				} else if (ch == '\'' || ch == '"') quote = ch;
				else if (ch == '>') break;
			}
			if (i == end) return false;
			++i;
		} else if (source[i] == '&') {
			++i;
			if (i < end && source[i] == '#') ++i;
			while (i < end && std::isalnum(static_cast<unsigned char>(source[i]))) ++i;
			if (i < end && source[i] == ';') ++i;
			else i = begin + 1;
		} else {
			while (i < end && source[i] != '<' && source[i] != '&') ++i;
			output += convertUtil(source.substr(begin, i - begin));
			continue;
		}
		output.append(source, begin, i - begin);
	}
	return true;
}

bool convertClipboardHtml(const string& source, string& output) {
	HtmlOffset html, endHtml, fragment, endFragment, selection, endSelection;
	if (source.find("StartHTML:") == string::npos && source.find("Version:") == string::npos)
		return convertFragment(source, 0, source.size(), output);
	if (!readOffset(source, "StartHTML:", html) || !readOffset(source, "EndHTML:", endHtml) ||
		!readOffset(source, "StartFragment:", fragment) || !readOffset(source, "EndFragment:", endFragment))
		return false;
	const size_t first = fragment.value, last = endFragment.value;
	if (first > last || last > source.size() || (html.value == string::npos) != (endHtml.value == string::npos) ||
		(html.width && (html.value > first || endHtml.value < last))) return false;
	const size_t header = html.width ? html.value : first;
	const bool selected = source.find("StartSelection:") < header || source.find("EndSelection:") < header;
	if (selected && (!readOffset(source, "StartSelection:", selection) ||
		!readOffset(source, "EndSelection:", endSelection) || selection.value < first ||
		endSelection.value > last || selection.value > endSelection.value)) return false;

	output.assign(source, 0, first);
	auto update = [&](const HtmlOffset& field, size_t value) {
		const string digits = to_string(value);
		if (field.position + field.width > header || digits.size() > field.width) return false;
		output.replace(field.position, field.width, string(field.width - digits.size(), '0') + digits);
		return true;
	};
	size_t cursor = first;
	if (selected) {
		if (!convertFragment(source, first, selection.value, output) || !update(selection, output.size()) ||
			!convertFragment(source, selection.value, endSelection.value, output) ||
			!update(endSelection, output.size())) return false;
		cursor = endSelection.value;
	}
	if (!convertFragment(source, cursor, last, output) || !update(endFragment, output.size()) ||
		(endHtml.width && !update(endHtml, output.size() + (endHtml.value - last)))) return false;
	output.append(source, last, string::npos);
	return true;
}
}

bool OpenKeyHelper::quickConvert() {
	if (isElevated() || convertToolFromCode > 4 || convertToolToCode > 4)
		return false;

	const HWND window = SystemTrayHelper::getWindow();
	string originalHtml;
	wstring originalUnicode;
	bool hasHtml;
	bool hasUnicode;
	DWORD sequence;
	PrivacyMarkers markers;
	{
		const Clipboard clipboard(window);
		if (!clipboard)
			return false;

		hasHtml = CF_HTML != 0 && IsClipboardFormatAvailable(CF_HTML);
		hasUnicode = IsClipboardFormatAvailable(CF_UNICODETEXT);
		if ((!hasHtml && !hasUnicode) ||
			(hasHtml && !readClipboardText(CF_HTML, originalHtml)) ||
			(hasUnicode && !readClipboardText(CF_UNICODETEXT, originalUnicode)) ||
			!readPrivacyMarkers(markers))
			return false;

		sequence = GetClipboardSequenceNumber();
	}

	ClipboardContent converted, original;
	try {
		if (hasHtml) {
			string html;
			if (!convertClipboardHtml(originalHtml, html))
				return false;
			converted.html = makeClipboardText(html);
			original.html = makeClipboardText(originalHtml);
		}
		if (hasUnicode) {
			converted.unicode = makeClipboardText(utf8ToWideString(convertUtil(wideStringToUtf8(originalUnicode))));
			original.unicode = makeClipboardText(originalUnicode);
		}
	} catch (const std::range_error&) {
		return false;
	}
	if ((hasHtml && (!converted.html || !original.html)) ||
		(hasUnicode && (!converted.unicode || !original.unicode)) ||
		!converted.prepareMarkers(markers) || !original.prepareMarkers(markers))
		return false;

	// The clipboard stays open through replacement and rollback, so no other
	// window sees text without the source's privacy markers.
	const Clipboard clipboard(window);
	if (!clipboard || sequence != GetClipboardSequenceNumber() || !EmptyClipboard())
		return false;

	if (converted.publish())
		return true;

	// Restore the source if Windows rejects part of the replacement. Text goes
	// back only after all of its markers; otherwise the clipboard is cleared.
	if (EmptyClipboard()) {
		if (original.publishMarkers()) {
			publishClipboardText(CF_UNICODETEXT, original.unicode);
			publishClipboardText(CF_HTML, original.html);
		} else {
			EmptyClipboard();
		}
	}
	return false;
}

DWORD OpenKeyHelper::getVersionNumber() {
	// get the filename of the executable containing the version resource
	TCHAR szFilename[MAX_PATH + 1] = { 0 };
	if (GetModuleFileName(NULL, szFilename, MAX_PATH) == 0) {
		return 0;
	}

	// allocate a block of memory for the version info
	DWORD dummy;
	UINT dwSize = GetFileVersionInfoSize(szFilename, &dummy);
	if (dwSize == 0) {
		return 0;
	}
	std::vector<BYTE> data(dwSize);

	// load the version info
	if (!GetFileVersionInfo(szFilename, NULL, dwSize, &data[0])) {
		return 0;
	}

	LPBYTE lpBuffer = NULL;

	if (VerQueryValue(&data[0], _T("\\"), (VOID FAR * FAR*) & lpBuffer, &dwSize)) {
		if (dwSize) {
			VS_FIXEDFILEINFO* verInfo = (VS_FIXEDFILEINFO*)lpBuffer;
			if (verInfo->dwSignature == 0xfeef04bd) {
				return ((verInfo->dwFileVersionMS >> 16) & 0xffff) |
					(((verInfo->dwFileVersionMS >> 0) & 0xffff) << 8) |
					(((verInfo->dwFileVersionLS >> 16) & 0xffff) << 16);
			}
		}
	}

	return 0;
}

wstring OpenKeyHelper::getVersionString() {
	TCHAR versionBuffer[MAX_PATH];
	DWORD ver = getVersionNumber();
	wsprintfW(versionBuffer, _T("%d.%d.%d"), ver & 0xFF, (ver>>8) & 0xFF, (ver >> 16) & 0xFF);
	return wstring(versionBuffer);

	// get the filename of the executable containing the version resource
	TCHAR szFilename[MAX_PATH + 1] = { 0 };
	if (GetModuleFileName(NULL, szFilename, MAX_PATH) == 0) { 
		return _T("");
	}
}
