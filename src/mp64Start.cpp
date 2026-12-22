//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

#include "AppHost.h"
#include "m64Screen.h"
#include "main.h"
#include "DisassembleOutput.h"
#include "frmCIADebug.h"
#include "Diskdrive1541.h"
#include "Controllers.h"
//---------------------------------------------------------------------------
//    Function wWinMain
//    Function Purpose: Win32 application entry point initializing COM, common controls, RichEdit, theme, all windows, message loop, and clean shutdown
//    Function Inputs: hInstance - process module instance; nCmdShow - initial window show command
//    Function Output: Process exit code from WM_QUIT (1 if primary screen window creation fails)
//    Error handling: Shows an error MessageBox and releases all allocated windows, RichEdit DLL, and COM if screen window creation fails
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
	::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

	INITCOMMONCONTROLSEX icc = {};
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES | ICC_BAR_CLASSES;
	::InitCommonControlsEx(&icc);

	HMODULE richEditMod = ::LoadLibraryW(L"Msftedit.dll");

	AppHost::Initialize(hInstance);
	AppHost::InitTheme();

	frmm64Screeen = new ScreenWindow();
	mainform = new DebugMainWindow();
	frmDisassemble = new DisassembleWindow();
	frmDebug = new CiaDebugWindow();
	frm1541 = new DiskDriveDialog();
	frmJoyMapping = new JoyMappingWindow();

	if (!frmm64Screeen->Create(nCmdShow))
	{
		::MessageBoxW(nullptr, L"Failed to create main screen window.", L"mp64", MB_OK | MB_ICONERROR);
		delete frmJoyMapping; frmJoyMapping = nullptr;
		delete frm1541; frm1541 = nullptr;
		delete frmDebug; frmDebug = nullptr;
		delete frmDisassemble; frmDisassemble = nullptr;
		delete mainform; mainform = nullptr;
		delete frmm64Screeen; frmm64Screeen = nullptr;
		if (richEditMod != nullptr) ::FreeLibrary(richEditMod);
		::CoUninitialize();
		return 1;
	}

	mainform->Create();
	frmDisassemble->Create(mainform->GetHwnd(), L"Disassembly", 640, 480);
	frmDebug->Create(mainform->GetHwnd(), L"CIA DEBUG", 640, 420);
	frm1541->Create(frmm64Screeen->GetHwnd());
	frmJoyMapping->Create(frmm64Screeen->GetHwnd());

	frmm64Screeen->Show();

	MSG msg = {};
	while (::GetMessageW(&msg, nullptr, 0, 0) > 0)
	{
		::TranslateMessage(&msg);
		::DispatchMessageW(&msg);
	}

	if (mainform != nullptr)
	{
		mainform->ShutdownEmulator();
	}
	ShutdownControllers();

	delete frmJoyMapping; frmJoyMapping = nullptr;
	delete frm1541; frm1541 = nullptr;
	delete frmDebug; frmDebug = nullptr;
	delete frmDisassemble; frmDisassemble = nullptr;
	delete mainform; mainform = nullptr;
	delete frmm64Screeen; frmm64Screeen = nullptr;

	if (richEditMod != nullptr)
	{
		::FreeLibrary(richEditMod);
	}
	::CoUninitialize();
	return static_cast<int>(msg.wParam);
}
