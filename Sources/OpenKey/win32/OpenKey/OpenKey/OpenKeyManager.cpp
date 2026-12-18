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
#include "OpenKeyManager.h"
#include <shlobj.h>

static vector<LPCTSTR> _inputType = {
	_T("Telex"),
	_T("VNI"),
	_T("Simple Telex"),
};

static vector<LPCTSTR> _tableCode = {
	_T("Unicode"),
	_T("TCVN3 (ABC)"),
	_T("VNI Windows"),
	_T("Unicode Tổ hợp"),
	_T("Vietnamese Locale CP 1258")
};

/*-----------------------------------------------------------------------*/

extern bool OpenKeyInit();
extern void OpenKeyFree();

unsigned short  OpenKeyManager::_lastKeyCode = 0;

vector<LPCTSTR>& OpenKeyManager::getInputType() {
	return _inputType;
}

vector<LPCTSTR>& OpenKeyManager::getTableCode() {
	return _tableCode;
}

bool OpenKeyManager::initEngine() {
	return OpenKeyInit();
}

void OpenKeyManager::freeEngine() {
	OpenKeyFree();
}

static HRESULT saveDesktopShortcut() {
	PWSTR desktop = nullptr;
	HRESULT hr = SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &desktop);
	if (FAILED(hr)) {
		CoTaskMemFree(desktop); // set to null on failure, but freeing null is allowed
		return hr;
	}
	const wstring savePath = wstring(desktop) + L"\\OpenKey.lnk";
	CoTaskMemFree(desktop);
	// IPersistFile::Save cuts a longer path to MAX_PATH - 1 characters, saves under
	// that name and still reports success.
	if (savePath.size() >= MAX_PATH)
		return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
	const wstring target = OpenKeyHelper::getFullPath();
	if (target.empty())
		return E_FAIL;

	IShellLinkW* link = nullptr;
	hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
	if (FAILED(hr))
		return hr;
	hr = link->SetPath(target.c_str());
	if (SUCCEEDED(hr))
		hr = link->SetDescription(L"OpenKey - Bộ gõ Tiếng Việt");
	if (SUCCEEDED(hr))
		hr = link->SetIconLocation(target.c_str(), 0);
	if (SUCCEEDED(hr)) {
		IPersistFile* file = nullptr;
		hr = link->QueryInterface(IID_PPV_ARGS(&file));
		if (SUCCEEDED(hr)) {
			hr = file->Save(savePath.c_str(), TRUE);
			file->Release();
		}
	}
	link->Release();
	return hr;
}

HRESULT OpenKeyManager::createDesktopShortcut() {
	// An elevated write to the user's desktop can be redirected by that user's
	// unelevated processes.
	if (OpenKeyHelper::isElevated())
		return S_FALSE;
	// S_FALSE: COM was already initialized on this thread, which still needs a
	// matching CoUninitialize. RPC_E_CHANGED_MODE: usable, but not ours to release.
	const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	if (FAILED(init) && init != RPC_E_CHANGED_MODE)
		return init;
	const HRESULT hr = saveDesktopShortcut();
	if (SUCCEEDED(init))
		CoUninitialize();
	return hr;
}
