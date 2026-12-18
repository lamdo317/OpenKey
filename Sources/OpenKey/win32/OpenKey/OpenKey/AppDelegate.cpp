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
#include "AppDelegate.h"
#include <cerrno>
#include <memory>

static AppDelegate* _instance;
static constexpr wchar_t restartAfterArgument[] = L"--restart-after=";

//see document in Engine.h
int vLanguage = 1;
int vInputType = 0;
int vFreeMark = 0;
int vCodeTable = 0;
int vCheckSpelling = 1;
int vUseModernOrthography = 1;
int vQuickTelex = 0;
#define DEFAULT_SWITCH_STATUS 0x5A00025A //default option + z
int vSwitchKeyStatus = DEFAULT_SWITCH_STATUS;
int vRestoreIfWrongSpelling = 1;
int vFixRecommendBrowser = 0;
int vUseMacro = 1;
int vUseMacroInEnglishMode = 1;
int vAutoCapsMacro = 0;
int vSendKeyStepByStep = 1;
int vUseSmartSwitchKey = 1;
int vUpperCaseFirstChar = 0;
int vTempOffSpelling = 0;
int vAllowConsonantZFWJ = 0;
int vQuickStartConsonant = 0;
int vQuickEndConsonant = 0;
int vOtherLanguage = 1;
int vRememberCode = 1;
int vTempOffOpenKey = 0;

int vUseGrayIcon = 0;
int vShowOnStartUp = 0;

int vCreateDesktopShortcut = 0;
//beta feature
int vFixChromiumBrowser = 0; //new on version 2.0

bool AppDelegate::isDialogMsg(MSG & msg) const {
	return (mainDialog != NULL && IsDialogMessage(mainDialog->getHwnd(), &msg)) ||
		(macroDialog != NULL && IsDialogMessage(macroDialog->getHwnd(), &msg)) || 
		(convertDialog != NULL && IsDialogMessage(convertDialog->getHwnd(), &msg)) || 
		(aboutDialog != NULL && IsDialogMessage(aboutDialog->getHwnd(), &msg));
}

AppDelegate::AppDelegate() {
	_instance = this;
}

AppDelegate * AppDelegate::getInstance() {
	return _instance;
}

static DWORD getRestartProcessId(const wchar_t* commandLine) {
	const size_t prefixLength = _countof(restartAfterArgument) - 1;
	if (wcsncmp(commandLine, restartAfterArgument, prefixLength) != 0)
		return 0;

	const wchar_t* number = commandLine + prefixLength;
	if (*number < L'0' || *number > L'9')
		return 0;

	wchar_t* end = nullptr;
	errno = 0;
	const DWORD processId = wcstoul(number, &end, 10);
	return errno == 0 && *end == L'\0' ? processId : 0;
}

int AppDelegate::run(HINSTANCE hInstance, const wchar_t* commandLine) {
	this->hInstance = hInstance;

	const DWORD restartProcessId = getRestartProcessId(commandLine);
	// Wait before the single-instance check so the tray window from the old process is gone.
	if (restartProcessId != 0 && !OpenKeyHelper::waitForPreviousInstance(restartProcessId, 10000)) {
		MessageBox(nullptr, L"Không thể chờ phiên bản OpenKey trước thoát.", L"OpenKey", MB_OK | MB_ICONERROR);
		return 1;
	}

	// Serialize simultaneous launches even before the tray window exists.
	// Acquire only after the previous instance exits during elevation.
	HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\OpenKeyVietnameseInputMethod");
	const DWORD status = GetLastError();
	std::unique_ptr<void, decltype(&CloseHandle)> instance(mutex, CloseHandle);
	// Opening can fail with access denied, instead of ERROR_ALREADY_EXISTS, when an elevated
	// OpenKey created the mutex.
	const bool nameTaken = !mutex || status == ERROR_ALREADY_EXISTS;
	// Only a window whose process runs OpenKey counts as a running instance. While
	// the name is taken, wait briefly: a simultaneous launch may still be starting.
	if (const HWND running = OpenKeyHelper::findRunningInstance(nameTaken ? 3000 : 0)) {
		if (!PostMessageW(running, WM_USER + 2019, 0, 0))
			MessageBeep(MB_ICONWARNING);
		return 0;
	}
	if (!mutex) {
		MessageBoxW(nullptr, L"Không thể kiểm tra phiên bản OpenKey đang chạy.", L"OpenKey", MB_ICONERROR);
		return 1;
	}
	if (nameTaken) {
		MessageBoxW(nullptr, L"OpenKey không thể khởi động vì một chương trình khác đang dùng tên của OpenKey.",
			L"OpenKey", MB_ICONERROR);
		return 1;
	}

	if (!OpenKeyManager::initEngine()) {
		MessageBoxW(nullptr, L"Không thể khởi tạo bộ gõ OpenKey.", L"OpenKey", MB_ICONERROR);
		return 1;
	}
	if (!SystemTrayHelper::createSystemTrayIcon(hInstance)) {
		OpenKeyManager::freeEngine();
		MessageBoxW(nullptr, L"Không thể tạo cửa sổ OpenKey.", L"OpenKey", MB_ICONERROR);
		return 1;
	}
	SystemTrayHelper::updateData();

	//create main control
	if (vShowOnStartUp || restartProcessId != 0)
		createMainDialog();
	MessageBeep(MB_OK);


	MSG msg;
	// Main message loop:
	while (GetMessage(&msg, nullptr, 0, 0))	{
		if (msg.message == WM_KEYDOWN) {
			OpenKeyManager::_lastKeyCode = (UINT16)msg.wParam;
		}
		if (!isDialogMsg(msg)) {
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
	}
	return 0;
}

void AppDelegate::createMainDialog() {
	if (mainDialog == NULL) {
		mainDialog = new MainControlDialog(hInstance, IDD_DIALOG_MAIN);
		mainDialog->show();
	} else {
		mainDialog->bringOnTop();
	}
}

void AppDelegate::closeDialog(BaseDialog * dialog) {
	dialog->closeDialog();
	if (mainDialog == dialog) {
		delete mainDialog;
		mainDialog = NULL;
	} else if (aboutDialog == dialog) {
		delete aboutDialog;
		aboutDialog = NULL;
	} else if (macroDialog == dialog) {
		delete macroDialog;
		macroDialog = NULL;
	} else if (convertDialog == dialog) {
		delete convertDialog;
		convertDialog = NULL;
	}
}

void AppDelegate::onInputMethodChangedFromHotKey() {
	APP_SET_DATA(vLanguage, vLanguage);
	if (mainDialog) {
		mainDialog->fillData();
	}
	SystemTrayHelper::updateData();
}

void AppDelegate::onDefaultConfig() {
	APP_SET_DATA(vLanguage, 1);
	APP_SET_DATA(vInputType, 0);
	vFreeMark = 0;
	const bool tableChanged = vCodeTable != 0;
	APP_SET_DATA(vCodeTable, 0);
	if (tableChanged)
		onTableCodeChange();
	APP_SET_DATA(vCheckSpelling, 1);
	APP_SET_DATA(vUseModernOrthography, 0);
	APP_SET_DATA(vQuickTelex, 0);
	APP_SET_DATA(vSwitchKeyStatus, DEFAULT_SWITCH_STATUS);
	APP_SET_DATA(vRestoreIfWrongSpelling, 1);
	APP_SET_DATA(vFixRecommendBrowser, 1);
	APP_SET_DATA(vUseMacro, 0);
	APP_SET_DATA(vUseMacroInEnglishMode, 0);
	APP_SET_DATA(vSendKeyStepByStep, 1);
	APP_SET_DATA(vUseSmartSwitchKey, 1);
	APP_SET_DATA(vUpperCaseFirstChar, 0);
	APP_SET_DATA(vAllowConsonantZFWJ, 0);
	APP_SET_DATA(vTempOffSpelling, 0);

	APP_SET_DATA(vUseGrayIcon, 0);
	APP_SET_DATA(vShowOnStartUp, 1);

	APP_SET_DATA(vRememberCode, 1);
	APP_SET_DATA(vOtherLanguage, 1);
	APP_SET_DATA(vTempOffOpenKey, 0);
	APP_SET_DATA(vFixChromiumBrowser, 0);

	if (mainDialog) {
		mainDialog->fillData();
	}
	SystemTrayHelper::updateData();
}

void AppDelegate::onToggleVietnamese() {
	APP_SET_DATA(vLanguage, vLanguage ? 0 : 1);
	if (mainDialog) {
		mainDialog->fillData();
	}
	
	if (vUseSmartSwitchKey) {
		string& exe = OpenKeyHelper::getLastAppExecuteName();
		setAppInputMethodStatus(exe, vLanguage | (vCodeTable << 1));
		saveSmartSwitchKeyData();
	}
}

void AppDelegate::onToggleCheckSpelling() {
	APP_SET_DATA(vCheckSpelling, vCheckSpelling ? 0 : 1);
	if (mainDialog) {
		mainDialog->fillData();
	}
	vSetCheckSpelling();
}

void AppDelegate::onToggleUseSmartSwitchKey() {
	APP_SET_DATA(vUseSmartSwitchKey, vUseSmartSwitchKey ? 0 : 1);
	if (mainDialog) {
		mainDialog->fillData();
	}
}

void AppDelegate::onToggleUseMacro() {
	if (OpenKeyHelper::refuseWhenElevated(NULL))
		return;
	APP_SET_DATA(vUseMacro, vUseMacro ? 0 : 1);
	if (mainDialog) {
		mainDialog->fillData();
	}
}

void AppDelegate::onMacroTable() {
	// Editing, importing or exporting macros elevated would write the user's
	// settings and files from an elevated process.
	if (OpenKeyHelper::refuseWhenElevated(mainDialog ? mainDialog->getHwnd() : NULL))
		return;
	if (macroDialog == NULL) {
		macroDialog = new MacroDialog(hInstance, IDD_DIALOG_MACRO);
		macroDialog->show();
	} else {
		macroDialog->bringOnTop();
	}
}

void AppDelegate::onConvertTool() {
	if (OpenKeyHelper::refuseWhenElevated(NULL))
		return;
	if (convertDialog == NULL) {
		convertDialog = new ConvertToolDialog(hInstance, IDD_DIALOG_CONVERT_TOOL);
		convertDialog->show();
	} else {
		convertDialog->bringOnTop();
	}
}

void AppDelegate::onQuickConvert() {
	if (OpenKeyHelper::refuseWhenElevated(NULL))
		return;
	if (OpenKeyHelper::quickConvert()) {
		//alert when complete
		if (!convertToolDontAlertWhenCompleted) {
			TCHAR msg[256];
			LoadString(hInstance, IDS_STRING_CONVERT_COMPLETED, msg, 256);
			MessageBox(NULL, msg, _T("OpenKey"), MB_OK | MB_SETFOREGROUND);
		}
	}
}

void AppDelegate::onInputType(const int & type) {
	APP_SET_DATA(vInputType, type);
	if (mainDialog) {
		mainDialog->fillData();
	}
}

void AppDelegate::onTableCode(const int & code) {
	const bool changed = vCodeTable != code;
	APP_SET_DATA(vCodeTable, code);
	if (changed)
		onTableCodeChange(); //macro content is stored in the current code table
	if (mainDialog) {
		mainDialog->fillData();
	}
	if (vRememberCode) {
		setAppInputMethodStatus(OpenKeyHelper::getFrontMostAppExecuteName(), vLanguage | (vCodeTable << 1));
		saveSmartSwitchKeyData();
	}
}

void AppDelegate::onControlPanel() {
	createMainDialog();
}

void AppDelegate::onOpenKeyAbout() {
	if (aboutDialog == NULL) {
		aboutDialog = new AboutDialog(hInstance, IDD_ABOUTBOX);
		aboutDialog->show();
	} else {
		aboutDialog->bringOnTop();
	}
}

void AppDelegate::onRestartAsAdministrator(HWND owner) {
	if (OpenKeyHelper::isElevated())
		return;

	const wstring path = OpenKeyHelper::getFullPath();
	if (!path.empty()) {
		const wstring parameters = restartAfterArgument + std::to_wstring(GetCurrentProcessId());
		SHELLEXECUTEINFOW launch{};
		launch.cbSize = sizeof(launch);
		launch.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
		launch.hwnd = owner;
		launch.lpVerb = L"runas";
		launch.lpFile = path.c_str();
		launch.lpParameters = parameters.c_str();
		launch.nShow = SW_SHOWNORMAL;
		if (ShellExecuteExW(&launch)) {
			onOpenKeyExit();
			return;
		}
		if (GetLastError() == ERROR_CANCELLED)
			return;
	}

	MessageBox(owner, L"Không thể khởi động lại OpenKey với quyền quản trị.", L"OpenKey", MB_OK | MB_ICONERROR);
}

void AppDelegate::onOpenKeyExit() {
	OpenKeyManager::freeEngine();
	SystemTrayHelper::removeSystemTray();
	PostQuitMessage(0);
}
