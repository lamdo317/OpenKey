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

static BYTE* _regData = 0;

static LPCTSTR sk = TEXT("SOFTWARE\\TuyenMai\\OpenKey");
static HKEY hKey;
static constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t runValue[] = L"OpenKey";
static TCHAR _executePath[MAX_PATH];
static bool _hasGetPath = false;

static DWORD _cacheProcessId = 0, _tempProcessId = 0;
static HWND _tempWnd;
static TCHAR _exePath[1024] = { 0 };
static LPCTSTR _exeName = _exePath;
static HANDLE _proc;
static string _exeNameUtf8 = "TheOpenKeyProject";
static string _unknownProgram = "UnknownProgram";

int CF_RTF = RegisterClipboardFormat(_T("Rich Text Format"));
int CF_HTML = RegisterClipboardFormat(_T("HTML Format"));
int CF_OPENKEY = RegisterClipboardFormat(_T("OpenKey Format"));

void OpenKeyHelper::openKey() {
	LONG nError = RegOpenKeyEx(HKEY_CURRENT_USER, sk, NULL, KEY_ALL_ACCESS, &hKey);
	if (nError == ERROR_FILE_NOT_FOUND) 	{
		nError = RegCreateKeyEx(HKEY_CURRENT_USER, sk, NULL, NULL, REG_OPTION_NON_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &hKey, NULL);
	}
	if (nError) {
		LOG(L"result %d\n", nError);
	}
}

void OpenKeyHelper::setRegInt(LPCTSTR key, const int & val) {
	openKey();
	RegSetValueEx(hKey, key, 0, REG_DWORD, (LPBYTE)&val, sizeof(val));
	RegCloseKey(hKey);
}

int OpenKeyHelper::getRegInt(LPCTSTR key, const int & defaultValue) {
	openKey();
	int val = defaultValue;
	DWORD size = sizeof(val);
	if (ERROR_SUCCESS != RegQueryValueEx(hKey, key, 0, 0, (LPBYTE)&val, &size)) {
		val = defaultValue;
	}
	RegCloseKey(hKey);
	return val;
}

void OpenKeyHelper::setRegBinary(LPCTSTR key, const BYTE * pData, const int & size) {
	openKey();
	RegSetValueEx(hKey, key, 0, REG_BINARY, pData, size);
	RegCloseKey(hKey);
}

BYTE * OpenKeyHelper::getRegBinary(LPCTSTR key, DWORD& outSize) {
	openKey();
	if (_regData) {
		delete[] _regData;
		_regData = NULL;
	}
	DWORD size = 0;
	RegQueryValueEx(hKey, key, 0, 0, 0, &size);
	_regData = new BYTE[size];
	if (ERROR_SUCCESS != RegQueryValueEx(hKey, key, 0, 0, _regData, &size)) {
		delete[] _regData;
		_regData = NULL;
	}
	outSize = size;
	RegCloseKey(hKey);
	return _regData;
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
	_tempWnd = GetForegroundWindow();
	GetWindowThreadProcessId(_tempWnd, &_tempProcessId);
	if (_tempProcessId == _cacheProcessId) {
		return _exeNameUtf8;
	}
	_cacheProcessId = _tempProcessId;
	_proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, _tempProcessId);
	GetProcessImageFileName((HMODULE)_proc, _exePath, 1024);
	CloseHandle(_proc);
	
	if (wcscmp(_exePath, _T("")) == 0) {
		return _unknownProgram;
	}
	_exeName = _tcsrchr(_exePath, '\\') + 1;
	if (wcscmp(_exeName, _T("OpenKey64.exe")) == 0 ||
		wcscmp(_exeName, _T("OpenKey32.exe")) == 0 || 
		wcscmp(_exeName, _T("explorer.exe")) == 0) {
		return _exeNameUtf8;
	}
	int size_needed = WideCharToMultiByte(CP_UTF8, 0, _exeName, (int)lstrlen(_exeName), NULL, 0, NULL, NULL);
	std::string strTo(size_needed, 0);
	WideCharToMultiByte(CP_UTF8, 0, _exeName, (int)lstrlen(_exeName), &strTo[0], size_needed, NULL, NULL);
	_exeNameUtf8 = strTo;
	//LOG(L"%s\n", utf8ToWideString(_exeNameUtf8).c_str());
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

bool OpenKeyHelper::isRunOnStartupRegistered() {
	DWORD bytes = 0;
	return RegGetValueW(HKEY_CURRENT_USER, runKey, runValue, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) == ERROR_SUCCESS
		&& bytes > sizeof(wchar_t);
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

bool OpenKeyHelper::isElevated() {
	HANDLE token;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		return false;

	TOKEN_ELEVATION elevation{};
	DWORD bytes = 0;
	const BOOL success = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes);
	CloseHandle(token);
	return success && elevation.TokenIsElevated != 0;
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

template <typename Char>
ClipboardMemory makeClipboardText(const basic_string<Char>& text) {
	const size_t bytes = (text.size() + 1) * sizeof(Char);
	ClipboardMemory memory(GlobalAlloc(GMEM_MOVEABLE, bytes));
	void* output = memory ? GlobalLock(memory.get()) : nullptr;
	if (!output)
		return {};

	memcpy(output, text.c_str(), bytes);
	GlobalUnlock(memory.get());
	return memory;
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

}

bool OpenKeyHelper::setClipboardText(const wstring& text) {
	auto memory = makeClipboardText(text);
	if (!memory)
		return false;

	const Clipboard clipboard(SystemTrayHelper::getWindow());
	if (!clipboard)
		return false;

	ClipboardMemory savedUnicode, savedHtml;
	if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
		wstring original;
		if (!readClipboardText(CF_UNICODETEXT, original) || !(savedUnicode = makeClipboardText(original)))
			return false;
	}
	if (CF_HTML != 0 && IsClipboardFormatAvailable(CF_HTML)) {
		string original;
		if (!readClipboardText(CF_HTML, original) || !(savedHtml = makeClipboardText(original)))
			return false;
	}
	if (!EmptyClipboard())
		return false;
	if (publishClipboardText(CF_UNICODETEXT, memory))
		return true;

	publishClipboardText(CF_UNICODETEXT, savedUnicode);
	publishClipboardText(CF_HTML, savedHtml);
	return false;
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
	if (convertToolFromCode > 4 || convertToolToCode > 4)
		return false;

	const HWND window = SystemTrayHelper::getWindow();
	string originalHtml;
	wstring originalUnicode;
	bool hasHtml;
	bool hasUnicode;
	DWORD sequence;
	{
		const Clipboard clipboard(window);
		if (!clipboard)
			return false;

		hasHtml = CF_HTML != 0 && IsClipboardFormatAvailable(CF_HTML);
		hasUnicode = IsClipboardFormatAvailable(CF_UNICODETEXT);
		if ((!hasHtml && !hasUnicode) ||
			(hasHtml && !readClipboardText(CF_HTML, originalHtml)) ||
			(hasUnicode && !readClipboardText(CF_UNICODETEXT, originalUnicode)))
			return false;

		sequence = GetClipboardSequenceNumber();
	}

	ClipboardMemory html, unicode, savedHtml, savedUnicode;
	try {
		if (hasHtml) {
			string converted;
			if (!convertClipboardHtml(originalHtml, converted))
				return false;
			html = makeClipboardText(converted);
			savedHtml = makeClipboardText(originalHtml);
		}
		if (hasUnicode) {
			unicode = makeClipboardText(utf8ToWideString(convertUtil(wideStringToUtf8(originalUnicode))));
			savedUnicode = makeClipboardText(originalUnicode);
		}
	} catch (const std::range_error&) {
		return false;
	}
	if ((hasHtml && (!html || !savedHtml)) || (hasUnicode && (!unicode || !savedUnicode)))
		return false;

	const Clipboard clipboard(window);
	if (!clipboard || sequence != GetClipboardSequenceNumber() || !EmptyClipboard())
		return false;

	if (publishClipboardText(CF_UNICODETEXT, unicode) && publishClipboardText(CF_HTML, html))
		return true;

	// Restore the source text formats if Windows rejects a replacement.
	if (EmptyClipboard()) {
		publishClipboardText(CF_UNICODETEXT, savedUnicode);
		publishClipboardText(CF_HTML, savedHtml);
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
