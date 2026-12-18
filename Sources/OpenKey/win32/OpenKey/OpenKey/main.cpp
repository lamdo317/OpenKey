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

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
						_In_opt_ HINSTANCE hPrevInstance,
						_In_ LPWSTR    lpCmdLine,
						_In_ int       nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);

	// The linker's /DEPENDENTLOADFLAG covers the static imports. Apply the
	// same System32-only search to DLLs loaded later, by OpenKey or by system
	// code such as the file dialogs, so none come from the executable's
	// folder or the current directory. Looked up at run time because Windows 7
	// has it only with KB2533623.
	using SetDefaultDllDirectoriesFn = BOOL(WINAPI*)(DWORD);
	if (const auto setDefaultDllDirectories = reinterpret_cast<SetDefaultDllDirectoriesFn>(
			GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories")))
		setDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
	else
		SetDllDirectoryW(L""); // Still drops the current directory from the search.

	AppDelegate app;
	return app.run(hInstance, lpCmdLine);
}
