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
#pragma once
#include "stdafx.h"

constexpr UINT WM_SETTINGS_SAVE_FAILED = WM_APP + 101;
constexpr UINT WM_QUICK_CONVERT = WM_APP + 102;
extern int CF_RTF;
extern int CF_HTML;
extern int CF_OPENKEY;

class OpenKeyHelper {
public:
	static void setRegInt(LPCTSTR key, const int& val);
	static int getRegInt(LPCTSTR key, const int& defaultValue);

	static void setRegBinary(LPCTSTR key, const BYTE* pData, const int& size);
	static vector<BYTE> getRegBinary(LPCTSTR key);


	static LPTSTR getExecutePath();

	static string& getFrontMostAppExecuteName();
	static string& getLastAppExecuteName();

	static wstring getFullPath();

	// The tray window of another running OpenKey: a window of OpenKey's class whose
	// process runs OpenKey32.exe, OpenKey64.exe or an executable of this one's name.
	// Polls for up to waitMilliseconds so a simultaneous launch can finish starting.
	// Null when there is none, including windows of other programs using the name.
	static HWND findRunningInstance(DWORD waitMilliseconds);
	static bool isRunningInstanceWindow(HWND window);
	// For a restart: waits for processId to exit, but only when it runs this same
	// executable file. A PID that exited, or that now belongs to another program,
	// returns true at once. False when OpenKey is still running after the timeout.
	static bool waitForPreviousInstance(DWORD processId, DWORD timeoutMilliseconds);

	static bool isRunOnStartupRegistered();
	static bool setRunOnStartup(bool enabled);
	// Elevated OpenKey types directly, ignores macros and refuses clipboard,
	// file and link actions: unelevated processes of the same user can change
	// its settings and the clipboard. The result is read once per process.
	static bool isElevated();
	// Shows why the feature is off and returns true when elevated.
	static bool refuseWhenElevated(HWND owner);
	static void openLink(HWND owner, LPCWSTR url);

	// True when the focused control is a Win32 edit box that hides its text
	// (ES_PASSWORD). Browsers, XAML and other custom controls are not detected.
	static bool isPasswordFieldFocused();

	static bool ownsTypingClipboard();
	static bool setClipboardText(const wstring& text);

	static bool quickConvert();

	static DWORD getVersionNumber();
	static wstring getVersionString();

};

