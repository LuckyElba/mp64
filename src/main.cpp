//---------------------------------------------------------------------------
/*
mp64 PeggSoft Permissive Attribution License

Copyright (c) 2026 D. Matthew Pegg, PeggSoft

Original project:
mp64
https://github.com/LuckyElba/mp64

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to use,
copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software for any lawful purpose, subject to the following conditions:

1. The above copyright notice, the name "D. Matthew Pegg", the name
   "PeggSoft", and a reference to the original source repository
   https://github.com/LuckyElba/MCPActivity must be retained in the Software
   or in accompanying documentation distributed with the Software.

2. Modified versions are permitted, provided they retain an attribution
   identifying D. Matthew Pegg / PeggSoft as the original author and include
   a reference to the original MCP Activity source repository.

3. The Software may not be used for any unlawful purpose.
*/
//---------------------------------------------------------------------------
/*
mp64 started life as m64 in 2015/2016
It was written by hand in Embacadero's C++Builder
In 2926 it was converted by Gemma Neon to Microsoft Visual Studio C++23  (2026 Edition)
and made into a Github ready project from a local svn file.

Dark/Light/Auto themes have beeb added as well as a little dialog clean up.
Comments were checked by AI for spelling and neatness.
*/
//---------------------------------------------------------------------------
#include "main.h"
#include "AppHost.h"
#include "m64Screen.h"
#include "m6502Emulator.h"
#include "DisassembleOutput.h"
#include "CIAThread.h"
#include "Diskdrive1541.h"
#include "Controllers.h"
#include "Cartridge.h"
#include "Datasette.h"
#include "Drive1541Hw.h"
#include "frmCIADebug.h"
#include "../res/resource.h"

#include <richedit.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <string>
//---------------------------------------------------------------------------
DebugMainWindow *mainform = nullptr;
mEmulator *Emu = nullptr;
CIA1 *cia1 = nullptr;
CIA2 *cia2 = nullptr;
Virtual1541 *drive1541 = nullptr;
char opcodemap[256][40];

namespace
{
	const wchar_t *kMainClass = L"mp64_DebugMainWindow";
	const char *kTestRom = "6502_functional_test.bin";
	const char *kFontRom = "CHAR.ROM";
	const char *kKernelRom = "KERNAL.ROM";
	const char *kBasicRom = "BASIC.ROM";

	//    Function ToLowerW
	//    Function Purpose: Returns a lowercase copy of a wide string
	//    Function Inputs: s - input wide string
	//    Function Output: Lowercased wide string
	std::wstring ToLowerW(std::wstring s)
	{
		for (wchar_t &c : s)
		{
			c = static_cast<wchar_t>(std::towlower(c));
		}
		return s;
	}

	//    Function ShowErrorMsg
	//    Function Purpose: Displays an error MessageBox owned by owner with the standard mp64 caption
	//    Function Inputs: owner - parent window handle; msg - error message text
	void ShowErrorMsg(HWND owner, const std::wstring &msg)
	{
		::MessageBoxW(owner, msg.c_str(), L"mp64", MB_OK | MB_ICONERROR);
	}
} // namespace

//---------------------------------------------------------------------------
//    Function DebugMainWindow::DebugMainWindow
//    Function Purpose: Initialises control handles and state flags, allocates the queued key buffer, and creates Virtual1541 drive 8
DebugMainWindow::DebugMainWindow()
	: FHwnd(nullptr),
	  FDebugOutput(nullptr),
	  FNote(nullptr),
	  FEdtAddress(nullptr),
	  FEdtStatus(nullptr),
	  FEdtStatusFlag(nullptr),
	  FEdtDumpMemory(nullptr),
	  FEdtBreak(nullptr),
	  FEdtRunFrom(nullptr),
	  FEdtPokeAddress(nullptr),
	  FEdtPokeValue(nullptr),
	  FLblTest(nullptr),
	  FLblRep(nullptr),
	  FBtnDisassemble(nullptr),
	  FBtnUpdate(nullptr),
	  FBtnEmulate(nullptr),
	  FBtnLoadTests(nullptr),
	  FBtnClearMemo(nullptr),
	  FBtnClearRegisters(nullptr),
	  FBtnIrq(nullptr),
	  FBtnColdReset(nullptr),
	  FBtnWarmReset(nullptr),
	  FBtnDumpStack(nullptr),
	  FBtnDumpMemory(nullptr),
	  FBtnPoke(nullptr),
	  FChkBreakIrq(nullptr),
	  FMainMenu(nullptr),
	  FFileMenu(nullptr),
	  FEmulateMenu(nullptr),
	  FDriveMenu(nullptr),
	  FWinMenu(nullptr),
	  FUiFont(nullptr),
	  FDebugFont(nullptr),
	  FNoteFont(nullptr),
	  FBgBrush(nullptr),
	  FStatusBrush(nullptr),
	  FUsingRichEdit(false),
	  FClosing(false),
	  FDestroying(false),

	  FIrqTimerEnabled(false)
{
	InitKeyBuffer(DefaultKeyBufferSize);
	drive1541 = new Virtual1541(8);
}

//    Function DebugMainWindow::~DebugMainWindow
//    Function Purpose: Shuts down emulation, destroys window and GDI fonts/brushes, frees drive1541/Emu, and releases the key buffer
DebugMainWindow::~DebugMainWindow()
{
	FDestroying = true;
	ShutdownEmulator();
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::DestroyWindow(FHwnd);
		FHwnd = nullptr;
	}
	if (FUiFont != nullptr) ::DeleteObject(FUiFont);
	if (FDebugFont != nullptr) ::DeleteObject(FDebugFont);
	if (FNoteFont != nullptr) ::DeleteObject(FNoteFont);
	if (FBgBrush != nullptr) ::DeleteObject(FBgBrush);
	if (FStatusBrush != nullptr) ::DeleteObject(FStatusBrush);

	delete drive1541;
	drive1541 = nullptr;
	delete Emu;
	Emu = nullptr;
	FreeKeyBuffer();
}

//    Function DebugMainWindow::Create
//    Function Purpose: Registers the Debug main window class and creates the main debugger window
//    Function Output: true if window creation succeeded
bool DebugMainWindow::Create()
{
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = DebugMainWindow::WndProc;
	wc.hInstance = AppHost::GetInstance();
	wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = nullptr;
	wc.lpszClassName = kMainClass;
	wc.hIcon = AppHost::GetAppIconLarge();
	wc.hIconSm = AppHost::GetAppIconSmall();
	::RegisterClassExW(&wc);

	const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
	RECT rc = { 0, 0, 940, 580 };
	::AdjustWindowRectEx(&rc, style, TRUE, 0);

	FHwnd = ::CreateWindowExW(
		0, kMainClass, L"mp64 - Debug", style,
		60, 60, rc.right - rc.left, rc.bottom - rc.top,
		nullptr, nullptr, AppHost::GetInstance(), this);
	return FHwnd != nullptr;
}

//    Function DebugMainWindow::CreateMenus
//    Function Purpose: Constructs and attaches the File, Emulate, Drive, Roms, Controllers, Windows, and Help menu bar
//    Function Inputs: hwnd - target DebugMainWindow handle
void DebugMainWindow::CreateMenus(HWND hwnd)
{
	FMainMenu = ::CreateMenu();

	FFileMenu = ::CreatePopupMenu();
	::AppendMenuW(FFileMenu, MF_STRING, IDM_FILE_SAVE_STATE, L"&Save State...");
	::AppendMenuW(FFileMenu, MF_STRING, IDM_FILE_LOAD_STATE, L"&Load State...");
	::AppendMenuW(FFileMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FFileMenu, MF_STRING, IDM_FILE_QUICK_SAVE, L"Quick Save\tF9");
	::AppendMenuW(FFileMenu, MF_STRING, IDM_FILE_QUICK_LOAD, L"Quick Load\tF10");
	::AppendMenuW(FFileMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FFileMenu, MF_STRING, IDM_FILE_EXIT, L"E&xit");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(FFileMenu), L"&File");

	FEmulateMenu = ::CreatePopupMenu();
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_EMULATE, L"&Emulate");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_STOP, L"&Stop");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_STEP, L"Step");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_RESUME, L"&Resume");
	::AppendMenuW(FEmulateMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_COLD_RESET, L"Cold Reset");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_WARM_RESET, L"Warm Reset");
	::AppendMenuW(FEmulateMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FEmulateMenu, MF_STRING | MF_CHECKED, IDM_EMU_VIDEO_PAL, L"Video: PAL (50 Hz)");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_VIDEO_NTSC, L"Video: NTSC (60 Hz)");
	::AppendMenuW(FEmulateMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FEmulateMenu, MF_STRING | MF_CHECKED, IDM_EMU_SID_6581, L"SID: MOS 6581");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_SID_8580, L"SID: MOS 8580");
	::AppendMenuW(FEmulateMenu, MF_STRING, IDM_EMU_MUTE_SID, L"Mute Audio");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(FEmulateMenu), L"&Emulate");

	FDriveMenu = ::CreatePopupMenu();
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_ATTACH_1541, L"Attach 1541...");
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_ATTACH_DISC, L"Attach Disc...");
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_EJECT_DISC, L"Eject Disk");
	::AppendMenuW(FDriveMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_LOAD_PRG, L"Load PRG / T64...");
	::AppendMenuW(FDriveMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_ATTACH_CART, L"Attach Cartridge (.CRT/.BIN)...");
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_DETACH_CART, L"Detach Cartridge");
	::AppendMenuW(FDriveMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_ATTACH_TAP, L"Attach Tape (.TAP)...");
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_TAPE_PLAY, L"Datasette Play");
	::AppendMenuW(FDriveMenu, MF_STRING, IDM_DRIVE_DETACH_TAP, L"Detach Tape");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(FDriveMenu), L"&Drive");

	HMENU romsMenu = ::CreatePopupMenu();
	::AppendMenuW(romsMenu, MF_STRING, IDM_ROMS_LOAD, L"Load Roms");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(romsMenu), L"&Roms");

	HMENU ctrlMenu = ::CreatePopupMenu();
	::AppendMenuW(ctrlMenu, MF_STRING, IDM_CTRL_SETUP, L"Setup...");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(ctrlMenu), L"&Controllers");

	FWinMenu = ::CreatePopupMenu();
	::AppendMenuW(FWinMenu, MF_STRING, IDM_WIN_FULLSCREEN, L"Fullscreen\tF11");
	::AppendMenuW(FWinMenu, MF_SEPARATOR, 0, nullptr);
	HMENU themeMenu = ::CreatePopupMenu();
	::AppendMenuW(themeMenu, MF_STRING, IDM_WIN_THEME_AUTO, L"Auto (System)");
	::AppendMenuW(themeMenu, MF_STRING, IDM_WIN_THEME_LIGHT, L"Light");
	::AppendMenuW(themeMenu, MF_STRING, IDM_WIN_THEME_DARK, L"Dark");
	::AppendMenuW(FWinMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(themeMenu), L"Theme");
	::AppendMenuW(FWinMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(FWinMenu, MF_STRING, IDM_WIN_CIA_DEBUG, L"CIA Debug Log");
	::AppendMenuW(FWinMenu, MF_STRING, IDM_WIN_DISASM, L"Disassembly");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(FWinMenu), L"&Windows");

	HMENU helpMenu = ::CreatePopupMenu();
	::AppendMenuW(helpMenu, MF_STRING, IDM_HELP_ABOUT, L"About mp64");
	::AppendMenuW(FMainMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(helpMenu), L"&Help");

	::SetMenu(hwnd, FMainMenu);
}

//    Function DebugMainWindow::CreateControls
//    Function Purpose: Creates toolbar buttons, register/address inputs, RichEdit (or EDIT fallback) debug/note panels, applies theme, and lays out controls
//    Function Inputs: hwnd - parent DebugMainWindow handle
void DebugMainWindow::CreateControls(HWND hwnd)
{
	const int dpi = AppHost::GetWindowDpi(hwnd);
	FBgBrush = ::CreateSolidBrush(RGB(0x00, 0x78, 0xD7));
	FStatusBrush = ::CreateSolidBrush(::GetSysColor(COLOR_BTNFACE));
	FUiFont = AppHost::CreateScaledFont(L"Segoe UI", 11, dpi, true);
	FDebugFont = AppHost::CreateScaledFont(L"Segoe UI Light", 16, dpi, true, FW_NORMAL, ANSI_CHARSET);
	FNoteFont = AppHost::CreateScaledFont(L"Courier New", 12, dpi, true, FW_NORMAL, ANSI_CHARSET);

	auto makeBtn = [&](const wchar_t *cap, int id, bool enabled = true) -> HWND {
		HWND h = ::CreateWindowExW(0, L"BUTTON", cap,
			WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
			0, 0, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
			AppHost::GetInstance(), nullptr);
		::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);
		if (!enabled) ::EnableWindow(h, FALSE);
		return h;
	};
	auto makeEdit = [&](const wchar_t *text, int id, bool visible = true) -> HWND {
		DWORD st = WS_CHILD | ES_AUTOHSCROLL | WS_TABSTOP | (visible ? WS_VISIBLE : 0);
		HWND h = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text, st,
			0, 0, 60, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
			AppHost::GetInstance(), nullptr);
		::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);
		return h;
	};

	FBtnEmulate = makeBtn(L"Emulate", IDC_MAIN_EMULATE, true);
	FBtnColdReset = makeBtn(L"Cold Reset", IDC_MAIN_COLD_RESET, true);
	FBtnWarmReset = makeBtn(L"Warm Reset", IDC_MAIN_WARM_RESET, true);
	FBtnDisassemble = makeBtn(L"Disassemble", IDC_MAIN_DISASSEMBLE, false);
	FEdtAddress = makeEdit(L"E000", IDC_MAIN_EDT_ADDRESS, true);
	FBtnClearMemo = makeBtn(L"Clear", IDC_MAIN_CLEAR_MEMO, true);
	FBtnClearRegisters = makeBtn(L"Clear Registers", IDC_MAIN_CLEAR_REGS, true);
	FBtnIrq = makeBtn(L"IRQ", IDC_MAIN_IRQ, true);
	FBtnUpdate = makeBtn(L"Update Screen", IDC_MAIN_UPDATE_SCREEN, false);
	FBtnLoadTests = makeBtn(L"Tests", IDC_MAIN_LOAD_TESTS, true);
	FChkBreakIrq = ::CreateWindowExW(0, L"BUTTON", L"Break on IRQ",
		WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
		0, 0, 105, 20, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_CHK_BREAK_IRQ)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FChkBreakIrq, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);

	FEdtRunFrom = makeEdit(L"a000", IDC_MAIN_EDT_RUN_FROM, false);
	FEdtBreak = makeEdit(L"A000", IDC_MAIN_EDT_BREAK, false);
	FLblRep = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
		0, 0, 60, 20, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_LBL_REP)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FLblRep, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);

	FEdtStatus = makeEdit(L"PC:$E000 A:00 X:00 Y:00", IDC_MAIN_EDT_STATUS, true);
	FEdtStatusFlag = makeEdit(L"SP:$FF Status 11011111", IDC_MAIN_EDT_STATUSFLAG, true);
	FBtnDumpStack = makeBtn(L"Dump Stack", IDC_MAIN_DUMP_STACK, true);
	FBtnDumpMemory = makeBtn(L"Memory", IDC_MAIN_DUMP_MEMORY, true);
	FEdtDumpMemory = makeEdit(L"200", IDC_MAIN_EDT_DUMPMEM, true);
	FBtnPoke = makeBtn(L"POKE", IDC_MAIN_POKE, true);
	FEdtPokeAddress = makeEdit(L"BFF0", IDC_MAIN_EDT_POKEADDR, true);
	FEdtPokeValue = makeEdit(L"43", IDC_MAIN_EDT_POKEVAL, true);
	FLblTest = ::CreateWindowExW(0, L"STATIC", L"0000", WS_CHILD | WS_VISIBLE | SS_LEFT,
		0, 0, 80, 18, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_LBL_TEST)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FLblTest, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);

	// Prefer RichEdit50W (MSFTEDIT_CLASS), fallback to multiline EDIT
	const wchar_t *richClass = MSFTEDIT_CLASS;
	FDebugOutput = ::CreateWindowExW(WS_EX_CLIENTEDGE, richClass, L"",
		WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_TABSTOP,
		0, 0, 300, 400, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_EDT_DEBUG)),
		AppHost::GetInstance(), nullptr);
	if (FDebugOutput != nullptr)
	{
		FUsingRichEdit = true;
		FNote = ::CreateWindowExW(WS_EX_CLIENTEDGE, richClass, L"",
			WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_TABSTOP,
			0, 0, 400, 400, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_EDT_NOTE)),
			AppHost::GetInstance(), nullptr);
		::SendMessageW(FDebugOutput, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(AppHost::GetThemeColors().headerBg));
		::SendMessageW(FNote, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(AppHost::GetThemeColors().surfaceBg));
		::SendMessageW(FDebugOutput, EM_SETLIMITTEXT, 0, 0);
		::SendMessageW(FNote, EM_SETLIMITTEXT, 0, 0);
	}
	else
	{
		FUsingRichEdit = false;
		FDebugOutput = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
			WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_TABSTOP,
			0, 0, 300, 400, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_EDT_DEBUG)),
			AppHost::GetInstance(), nullptr);
		FNote = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
			WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_TABSTOP,
			0, 0, 400, 400, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MAIN_EDT_NOTE)),
			AppHost::GetInstance(), nullptr);
	}
	::SendMessageW(FDebugOutput, WM_SETFONT, reinterpret_cast<WPARAM>(FDebugFont), TRUE);
	::SendMessageW(FNote, WM_SETFONT, reinterpret_cast<WPARAM>(FNoteFont), TRUE);

	RefreshDpiControls();
	ApplyTheme();
	UpdateMenuChecks();
	RECT rc = {};
	::GetClientRect(hwnd, &rc);
	LayoutControls(rc.right - rc.left, rc.bottom - rc.top);
}

//    Function DebugMainWindow::ApplyTheme
//    Function Purpose: Updates RichEdit background colors to match the active palette, refreshes fonts/colors, and themes child controls
void DebugMainWindow::ApplyTheme()
{
	const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
	if (FUsingRichEdit)
	{
		if (FDebugOutput != nullptr)
		{
			::SendMessageW(FDebugOutput, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(tc.headerBg));
		}
		if (FNote != nullptr)
		{
			::SendMessageW(FNote, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(tc.surfaceBg));
		}
		RefreshDpiControls();
	}
	AppHost::ApplyWindowTheme(FHwnd);
}

//    Function DebugMainWindow::RefreshDpiControls
//    Function Purpose: Reapplies DPI-scaled CHARFORMAT2W font faces, sizes, and theme text colors to the RichEdit output panes
void DebugMainWindow::RefreshDpiControls()
{
	if (!FUsingRichEdit || FHwnd == nullptr) return;
	const int dpi = AppHost::GetWindowDpi(FHwnd);

	auto syncRichEdit = [dpi](HWND re, const wchar_t *face, int negPx, COLORREF textCol) {
		if (re == nullptr) return;
		CHARFORMAT2W cf = {};
		cf.cbSize = sizeof(cf);
		cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_CHARSET;
		cf.bCharSet = ANSI_CHARSET;
		cf.crTextColor = textCol;
		cf.yHeight = static_cast<LONG>(::MulDiv(negPx, 1440, dpi));
		std::wcsncpy(cf.szFaceName, face, LF_FACESIZE - 1);
		cf.szFaceName[LF_FACESIZE - 1] = L'\0';
		::SendMessageW(re, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&cf));
		::SendMessageW(re, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
	};

	const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
	syncRichEdit(FDebugOutput, L"Segoe UI Light", 16, RGB(0xFF, 0xFF, 0xFF));
	syncRichEdit(FNote, L"Courier New", 12, tc.text);
}

//    Function DebugMainWindow::LayoutControls
//    Function Purpose: Repositions and resizes toolbar rows, left debug pane, right status header, and note/memory pane for the client dimensions
//    Function Inputs: width/height - client area size in pixels
void DebugMainWindow::LayoutControls(int width, int height)
{
	if (width <= 0 || height <= 0) return;
	const int dpi = AppHost::GetWindowDpi(FHwnd);
	auto sc = [dpi](int px) { return AppHost::ScaleDpi(px, dpi); };

	const int topH = sc(73);
	const int leftW = std::max(sc(220), (width * 37) / 100);
	const int gap = sc(8);
	const int rightX = leftW + gap;
	const int rightW = std::max(sc(200), width - rightX);
	const int statusH = sc(64);

	// Top toolbar row 1 & 2
	::MoveWindow(FBtnEmulate, sc(10), sc(8), sc(74), sc(24), TRUE);
	::MoveWindow(FBtnColdReset, sc(200), sc(8), sc(96), sc(24), TRUE);
	::MoveWindow(FBtnWarmReset, sc(200), sc(37), sc(96), sc(24), TRUE);
	::MoveWindow(FBtnDisassemble, sc(320), sc(36), sc(86), sc(24), TRUE);
	::MoveWindow(FEdtAddress, sc(412), sc(37), sc(50), sc(22), TRUE);
	::MoveWindow(FBtnClearMemo, sc(468), sc(36), sc(52), sc(24), TRUE);
	::MoveWindow(FBtnClearRegisters, sc(526), sc(36), sc(98), sc(24), TRUE);
	::MoveWindow(FBtnIrq, sc(630), sc(36), sc(50), sc(24), TRUE);
	::MoveWindow(FBtnUpdate, sc(696), sc(8), sc(104), sc(24), TRUE);
	::MoveWindow(FBtnLoadTests, sc(820), sc(8), sc(74), sc(24), TRUE);
	::MoveWindow(FChkBreakIrq, sc(820), sc(38), sc(108), sc(20), TRUE);
	::MoveWindow(FLblRep, sc(696), sc(38), sc(90), sc(20), TRUE);

	// Left debug output
	::MoveWindow(FDebugOutput, 0, topH, leftW, std::max(40, height - topH), TRUE);

	// Right status panel controls
	const int sx = rightX + sc(10);
	::MoveWindow(FEdtStatus, sx, topH + sc(6), sc(178), sc(23), TRUE);
	::MoveWindow(FEdtStatusFlag, sx, topH + sc(35), sc(196), sc(23), TRUE);
	::MoveWindow(FBtnDumpStack, sx + sc(186), topH + sc(5), sc(80), sc(24), TRUE);
	::MoveWindow(FBtnDumpMemory, sx + sc(204), topH + sc(34), sc(64), sc(24), TRUE);
	::MoveWindow(FEdtDumpMemory, sx + sc(274), topH + sc(35), sc(48), sc(22), TRUE);
	::MoveWindow(FBtnPoke, sx + sc(274), topH + sc(5), sc(60), sc(24), TRUE);
	::MoveWindow(FEdtPokeAddress, sx + sc(340), topH + sc(6), sc(48), sc(22), TRUE);
	::MoveWindow(FEdtPokeValue, sx + sc(394), topH + sc(6), sc(36), sc(22), TRUE);
	::MoveWindow(FLblTest, sx + sc(330), topH + sc(38), sc(96), sc(18), TRUE);

	// Right note panel
	::MoveWindow(FNote, rightX, topH + statusH, rightW, std::max(40, height - topH - statusH), TRUE);
}

//    Function DebugMainWindow::UpdateMenuChecks
//    Function Purpose: Synchronizes menu checkmarks and enabled states for PAL/NTSC, SID model, mute, tape play, quick-load, fullscreen, and theme
void DebugMainWindow::UpdateMenuChecks()
{
	if (FEmulateMenu == nullptr) return;
	const bool isNtsc = (Emu != nullptr && Emu->VideoMode == VideoStandard::NTSC);
	::CheckMenuItem(FEmulateMenu, IDM_EMU_VIDEO_PAL, MF_BYCOMMAND | (!isNtsc ? MF_CHECKED : MF_UNCHECKED));
	::CheckMenuItem(FEmulateMenu, IDM_EMU_VIDEO_NTSC, MF_BYCOMMAND | (isNtsc ? MF_CHECKED : MF_UNCHECKED));
	const bool is8580 = (Emu != nullptr && Emu->Sid.GetModel() == SidModel::MOS8580);
	::CheckMenuItem(FEmulateMenu, IDM_EMU_SID_6581, MF_BYCOMMAND | (!is8580 ? MF_CHECKED : MF_UNCHECKED));
	::CheckMenuItem(FEmulateMenu, IDM_EMU_SID_8580, MF_BYCOMMAND | (is8580 ? MF_CHECKED : MF_UNCHECKED));
	const bool muted = (Emu != nullptr && Emu->Sid.IsMuted());
	::CheckMenuItem(FEmulateMenu, IDM_EMU_MUTE_SID, MF_BYCOMMAND | (muted ? MF_CHECKED : MF_UNCHECKED));

	if (FDriveMenu != nullptr)
	{
		const bool tapPlay = (Emu != nullptr && Emu->Datasette.IsAttached() && Emu->Datasette.IsPlayPressed());
		::CheckMenuItem(FDriveMenu, IDM_DRIVE_TAPE_PLAY, MF_BYCOMMAND | (tapPlay ? MF_CHECKED : MF_UNCHECKED));
	}
	if (FFileMenu != nullptr)
	{
		std::error_code ec;
		const bool qsExists = std::filesystem::exists(GetQuickSavePath(), ec);
		::EnableMenuItem(FFileMenu, IDM_FILE_QUICK_LOAD, MF_BYCOMMAND | (qsExists ? MF_ENABLED : MF_GRAYED));
	}
	if (FWinMenu != nullptr)
	{
		const bool isFs = (frmm64Screeen != nullptr && frmm64Screeen->IsFullscreen());
		::CheckMenuItem(FWinMenu, IDM_WIN_FULLSCREEN, MF_BYCOMMAND | (isFs ? MF_CHECKED : MF_UNCHECKED));
		const AppHost::ThemeMode tm = AppHost::GetThemeMode();
		::CheckMenuItem(FWinMenu, IDM_WIN_THEME_AUTO, MF_BYCOMMAND | (tm == AppHost::ThemeMode::Auto ? MF_CHECKED : MF_UNCHECKED));
		::CheckMenuItem(FWinMenu, IDM_WIN_THEME_LIGHT, MF_BYCOMMAND | (tm == AppHost::ThemeMode::Light ? MF_CHECKED : MF_UNCHECKED));
		::CheckMenuItem(FWinMenu, IDM_WIN_THEME_DARK, MF_BYCOMMAND | (tm == AppHost::ThemeMode::Dark ? MF_CHECKED : MF_UNCHECKED));
	}
}

//    Function DebugMainWindow::SetIrqTimerEnabled
//    Function Purpose: Starts or stops the fallback 20ms IRQ timer used when running without CIA1
//    Function Inputs: enabled - true to enable timer, false to kill it
void DebugMainWindow::SetIrqTimerEnabled(bool enabled)
{
	FIrqTimerEnabled = enabled;
	if (FHwnd == nullptr || !::IsWindow(FHwnd)) return;
	if (enabled) ::SetTimer(FHwnd, IDT_MAIN_IRQ_TIMER, 20, nullptr);
	else         ::KillTimer(FHwnd, IDT_MAIN_IRQ_TIMER);
}

//    Function DebugMainWindow::WndProc
//    Function Purpose: Static Win32 window procedure binding the DebugMainWindow pointer on WM_NCCREATE and dispatching messages
//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message arguments
//    Function Output: Message processing result
LRESULT CALLBACK DebugMainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	DebugMainWindow *self = nullptr;
	if (msg == WM_NCCREATE)
	{
		auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
		self = reinterpret_cast<DebugMainWindow *>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->FHwnd = hwnd;
	}
	else
	{
		self = reinterpret_cast<DebugMainWindow *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}
	if (self != nullptr)
	{
		return self->HandleMessage(msg, wParam, lParam);
	}
	return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

//    Function DebugMainWindow::HandleMessage
//    Function Purpose: Handles window lifecycle, DPI changes, themed painting, hotkeys (F9-F12), buttons, menus, and hide-on-close
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message handling result
LRESULT DebugMainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CREATE:
			CreateMenus(FHwnd);
			CreateControls(FHwnd);
			return 0;
		case WM_SIZE:
			LayoutControls(LOWORD(lParam), HIWORD(lParam));
			return 0;
		case WM_DPICHANGED:
		{
			auto *suggested = reinterpret_cast<RECT *>(lParam);
			::SetWindowPos(FHwnd, nullptr, suggested->left, suggested->top,
				suggested->right - suggested->left, suggested->bottom - suggested->top,
				SWP_NOZORDER | SWP_NOACTIVATE);
			RefreshDpiControls();
			return 0;
		}
		case WM_ERASEBKGND:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			RECT rc = {};
			::GetClientRect(FHwnd, &rc);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::FillRect(hdc, &rc, tc.headerBrush);
			const int dpi = AppHost::GetWindowDpi(FHwnd);
			const int topH = AppHost::ScaleDpi(73, dpi);
			const int leftW = std::max<int>(AppHost::ScaleDpi(220, dpi), static_cast<int>(((rc.right - rc.left) * 37) / 100));
			const int rightX = leftW + AppHost::ScaleDpi(8, dpi);
			RECT stRc = { rightX, topH, rc.right, topH + AppHost::ScaleDpi(64, dpi) };
			::FillRect(hdc, &stRc, tc.statusBrush);
			return 1;
		}
		case WM_M64_THEME_CHANGED:
			ApplyTheme();
			return 0;
		case WM_SETTINGCHANGE:
			if (lParam != 0 && std::wcscmp(reinterpret_cast<const wchar_t *>(lParam), L"ImmersiveColorSet") == 0)
			{
				if (AppHost::GetThemeMode() == AppHost::ThemeMode::Auto)
				{
					AppHost::RefreshTheme();
				}
				return 0;
			}
			break;
		case WM_CTLCOLOREDIT:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::SetTextColor(hdc, tc.text);
			::SetBkColor(hdc, tc.surfaceBg);
			return reinterpret_cast<LRESULT>(tc.surfaceBrush);
		}
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND ctrl = reinterpret_cast<HWND>(lParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			if (ctrl == FChkBreakIrq || ctrl == FLblRep)
			{
				::SetBkMode(hdc, TRANSPARENT);
				::SetTextColor(hdc, RGB(0xEE, 0xEE, 0xEE));
				return reinterpret_cast<LRESULT>(tc.headerBrush);
			}
			if (ctrl == FLblTest)
			{
				::SetBkMode(hdc, TRANSPARENT);
				::SetTextColor(hdc, tc.text);
				return reinterpret_cast<LRESULT>(tc.statusBrush);
			}
			break;
		}
		case WM_TIMER:
			if (wParam == IDT_MAIN_IRQ_TIMER)
			{
				OnIrqTimer();
				return 0;
			}
			break;
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
		{
			const bool isRepeat = (lParam & 0x40000000) != 0;
			if (wParam == VK_F12)
			{
				Hide();
				if (frmm64Screeen != nullptr && frmm64Screeen->IsVisible())
				{
					frmm64Screeen->Focus();
				}
				return 0;
			}
			if (wParam == VK_F11 && !isRepeat)
			{
				MenuToggleFullscreenClick();
				return 0;
			}
			if (wParam == VK_F9 && !isRepeat)
			{
				MenuQuickSaveClick();
				return 0;
			}
			if (wParam == VK_F10 && !isRepeat)
			{
				MenuQuickLoadClick();
				return 0;
			}
			break;
		}
		case WM_COMMAND:
		{
			switch (LOWORD(wParam))
			{
				case IDC_MAIN_EMULATE:        Emulate1Click(); break;
				case IDC_MAIN_COLD_RESET:     btnColdResetClick(); break;
				case IDC_MAIN_WARM_RESET:     btnWormResetClick(); break;
				case IDC_MAIN_DISASSEMBLE:    btnDisassembleClick(); break;
				case IDC_MAIN_CLEAR_MEMO:     bntClearMemoClick(); break;
				case IDC_MAIN_CLEAR_REGS:     btnClearRegistersClick(); break;
				case IDC_MAIN_IRQ:            btnIRQTriggerClick(); break;
				case IDC_MAIN_UPDATE_SCREEN:  btnUdateClick(); break;
				case IDC_MAIN_LOAD_TESTS:     btnLoadTestsClick(); break;
				case IDC_MAIN_CHK_BREAK_IRQ:  cbxBreakIRQClick(); break;
				case IDC_MAIN_DUMP_STACK:     btnDumpStackClick(); break;
				case IDC_MAIN_DUMP_MEMORY:    btnDumpMemoryClick(); break;
				case IDC_MAIN_POKE:           btnPokeClick(); break;

				case IDM_FILE_SAVE_STATE:     MenuSaveStateClick(); break;
				case IDM_FILE_LOAD_STATE:     MenuLoadStateClick(); break;
				case IDM_FILE_QUICK_SAVE:     MenuQuickSaveClick(); break;
				case IDM_FILE_QUICK_LOAD:     MenuQuickLoadClick(); break;
				case IDM_FILE_EXIT:           N2Click(); break;
				case IDM_EMU_EMULATE:         Emulate1Click(); break;
				case IDM_EMU_STOP:            Stop1Click(); break;
				case IDM_EMU_STEP:            btnStepClick(); break;
				case IDM_EMU_RESUME:          btnRunClick(); break;
				case IDM_EMU_COLD_RESET:      btnColdResetClick(); break;
				case IDM_EMU_WARM_RESET:      btnWormResetClick(); break;
				case IDM_EMU_VIDEO_PAL:       MenuVideoPalClick(); break;
				case IDM_EMU_VIDEO_NTSC:      MenuVideoNtscClick(); break;
				case IDM_EMU_SID_6581:        MenuSid6581Click(); break;
				case IDM_EMU_SID_8580:        MenuSid8580Click(); break;
				case IDM_EMU_MUTE_SID:        MenuToggleMuteClick(); break;
				case IDM_DRIVE_ATTACH_1541:   Attach15411Click(); break;
				case IDM_DRIVE_ATTACH_DISC:   AttachDisc1Click(); break;
				case IDM_DRIVE_EJECT_DISC:    EjectDisk1541(); break;
				case IDM_DRIVE_LOAD_PRG:      MenuLoadPrgT64Click(); break;
				case IDM_DRIVE_ATTACH_CART:   MenuAttachCartClick(); break;
				case IDM_DRIVE_DETACH_CART:   MenuDetachCartClick(); break;
				case IDM_DRIVE_ATTACH_TAP:    MenuAttachTapClick(); break;
				case IDM_DRIVE_TAPE_PLAY:     MenuToggleTapePlayClick(); break;
				case IDM_DRIVE_DETACH_TAP:    MenuDetachTapClick(); break;
				case IDM_ROMS_LOAD:           btnLoadRomsClick(); break;
				case IDM_CTRL_SETUP:          Setup1Click(); break;
				case IDM_WIN_FULLSCREEN:      MenuToggleFullscreenClick(); break;
				case IDM_WIN_THEME_AUTO:      AppHost::SetThemeMode(AppHost::ThemeMode::Auto); UpdateMenuChecks(); break;
				case IDM_WIN_THEME_LIGHT:     AppHost::SetThemeMode(AppHost::ThemeMode::Light); UpdateMenuChecks(); break;
				case IDM_WIN_THEME_DARK:      AppHost::SetThemeMode(AppHost::ThemeMode::Dark); UpdateMenuChecks(); break;
				case IDM_WIN_CIA_DEBUG:       if (frmDebug) frmDebug->Show(); break;
				case IDM_WIN_DISASM:          if (frmDisassemble) frmDisassemble->Show(); break;
				case IDM_HELP_ABOUT:
					AppHost::ShowAboutDialog(FHwnd);
					break;
			}
			return 0;
		}
		case WM_CLOSE:
			if (!FDestroying)
			{
				Hide();
				if (!FClosing && !AppHost::IsTerminated() && frmm64Screeen != nullptr && frmm64Screeen->IsVisible())
				{
					frmm64Screeen->Focus();
				}
				return 0;
			}
			break;
	}
	return ::DefWindowProcW(FHwnd, msg, wParam, lParam);
}

//    Function DebugMainWindow::Show
//    Function Purpose: Refreshes DPI formatting and menu check states, then shows the debug window
void DebugMainWindow::Show()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		RefreshDpiControls();
		UpdateMenuChecks();
		::ShowWindow(FHwnd, SW_SHOW);
	}
}

void DebugMainWindow::Hide()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::ShowWindow(FHwnd, SW_HIDE);
	}
}

void DebugMainWindow::BringToFront()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::SetForegroundWindow(FHwnd);
	}
}

bool DebugMainWindow::IsVisible() const
{
	return FHwnd != nullptr && ::IsWindow(FHwnd) && ::IsWindowVisible(FHwnd);
}

//    Function DebugMainWindow::StopCiaThreads
//    Function Purpose: Releases live keyboard inputs, stops CIA1/CIA2 instances, and deletes them safely
void DebugMainWindow::StopCiaThreads()
{
	ReleaseAllC64Keys();
	CIA1 *oldCia1 = cia1;
	CIA2 *oldCia2 = cia2;
	cia1 = nullptr;
	cia2 = nullptr;
	if (oldCia1 != nullptr) oldCia1->RequestStop();
	if (oldCia2 != nullptr) oldCia2->RequestStop();
	if (oldCia1 != nullptr) { oldCia1->StopThread(); delete oldCia1; }
	if (oldCia2 != nullptr) { oldCia2->StopThread(); delete oldCia2; }
}

//    Function DebugMainWindow::ShutdownEmulator
//    Function Purpose: Stops timers, signals emulation break/stop, and tears down CIA1/CIA2 instances during shutdown
void DebugMainWindow::ShutdownEmulator()
{
	FClosing = true;
	SetIrqTimerEnabled(false);
	if (frmm64Screeen != nullptr && !frmm64Screeen->IsDestroying())
	{
		frmm64Screeen->SetTimerEnabled(false);
	}
	if (Emu != nullptr)
	{
		Emu->BreakNow = true;
		Emu->Stop = true;
		Emu->Running = false;
	}
	StopCiaThreads();
}

//    Function DebugMainWindow::LoadRoms
//    Function Purpose: Locates and loads CHAR.ROM, KERNAL.ROM, BASIC.ROM, and optional 1541.ROM/DOS1541.ROM from the ROMS directory
//    Error handling: Logs missing or unreadable ROM files without crashing and falls back to Virtual1541 if 1541 ROM is absent
void DebugMainWindow::LoadRoms()
{
	if (!Emu) Emu = new mEmulator();
	Emu->ThrottleEnabled = true;
	Emu->BasicRomLoaded = false;
	Emu->KernalRomLoaded = false;

	const std::filesystem::path romDir = AppHost::FindRomsDir();
	const std::filesystem::path fontPath = romDir / kFontRom;
	const std::filesystem::path kernalPath = romDir / kKernelRom;
	const std::filesystem::path basicPath = romDir / kBasicRom;

	ClearOutput();
	Output("Loading Font");
	std::error_code ec;
	if (std::filesystem::exists(fontPath, ec))
	{
		Output(std::string(kFontRom) + " Found");
		FILE *filein = _wfopen(fontPath.c_str(), L"rb");
		if (filein == nullptr)
		{
			Output(std::string(kFontRom) + " error Opening");
		}
		else
		{
			size_t n = std::fread(Emu->font, 4096, 1, filein);
			Output(AppHost::FormatPrintf("%d bytes read from %s", static_cast<int>(n * 4096), kFontRom));
			std::fclose(filein);
			if (frmm64Screeen != nullptr) frmm64Screeen->TestFont();
			for (int i = 0; i < 1000; i++) Emu->mem64[1024 + i] = 32;
			for (int i = 0; i < 25; i++) Emu->mem64[1024 + i * 40] = static_cast<unsigned char>(((i + 1) % 10) + 48);
			if (frmm64Screeen != nullptr) frmm64Screeen->UpdateScreen();
		}
	}
	else
	{
		Output(std::string(kFontRom) + " error Not Found");
	}

	Output("Loading Kernel");
	if (std::filesystem::exists(kernalPath, ec))
	{
		Output(std::string(kKernelRom) + " Found");
		FILE *filein = _wfopen(kernalPath.c_str(), L"rb");
		if (filein == nullptr)
		{
			Output(std::string(kKernelRom) + " error Opening");
		}
		else
		{
			size_t n = std::fread(Emu->kernalRom, 8192, 1, filein);
			Emu->KernalRomLoaded = (n == 1);
			Output(AppHost::FormatPrintf("%d bytes read from %s", static_cast<int>(n * 8192), kKernelRom));
			std::fclose(filein);
		}
	}
	else
	{
		Output(std::string(kKernelRom) + " error Not Found");
	}

	Output("Loading Basic");
	if (std::filesystem::exists(basicPath, ec))
	{
		Output(std::string(kBasicRom) + " Found");
		FILE *filein = _wfopen(basicPath.c_str(), L"rb");
		if (filein == nullptr)
		{
			Output(std::string(kBasicRom) + " error Opening");
		}
		else
		{
			size_t n = std::fread(Emu->basicRom, 8192, 1, filein);
			Emu->BasicRomLoaded = (n == 1);
			Output(AppHost::FormatPrintf("%d bytes read from %s", static_cast<int>(n * 8192), kBasicRom));
			std::fclose(filein);
		}
		Output(" ");
	}
	else
	{
		Output(std::string(kBasicRom) + " error Not Found");
	}

	const std::filesystem::path rom1541 = std::filesystem::exists(romDir / L"1541.ROM", ec)
		? (romDir / L"1541.ROM")
		: (romDir / L"DOS1541.ROM");
	if (std::filesystem::exists(rom1541, ec) && Emu->Hw1541.LoadRom(rom1541.wstring()))
	{
		Output("1541 DOS ROM Found (True 1541 hardware drive active)");
	}
	else
	{
		Output("1541.ROM not found - using built-in virtual 1541 drive");
	}
}

//    Function DebugMainWindow::Output
//    Function Purpose: Appends a narrow string line to the main debug output pane if alive
//    Function Inputs: s - message string to append
void DebugMainWindow::Output(const std::string &s)
{
	if (!IsAlive()) return;
	AppHost::AppendEditLine(FDebugOutput, AppHost::ToWide(s), FUsingRichEdit);
}

void DebugMainWindow::Output(const char *s)
{
	if (s != nullptr) Output(std::string(s));
}

void DebugMainWindow::Output(int val)
{
	Output(std::to_string(val));
}

void DebugMainWindow::OutputHex(int val)
{
	Output(AppHost::FormatPrintf("%04X", val));
}

void DebugMainWindow::OutputNote(const char *s)
{
	if (s != nullptr) OutputNote(std::string(s));
}

//    Function DebugMainWindow::OutputNote
//    Function Purpose: Appends a narrow string line to the right-hand memory/note output pane
//    Function Inputs: s - message string to append
void DebugMainWindow::OutputNote(const std::string &s)
{
	if (FNote == nullptr || !::IsWindow(FNote)) return;
	AppHost::AppendEditLine(FNote, AppHost::ToWide(s), FUsingRichEdit);
}

//    Function DebugMainWindow::ClearOutput
//    Function Purpose: Clears both the left debug log pane and the right note/memory pane
void DebugMainWindow::ClearOutput()
{
	if (FDebugOutput != nullptr) ::SetWindowTextW(FDebugOutput, L"");
	ClearNoteOutput();
}

void DebugMainWindow::ClearNoteOutput()
{
	if (FNote != nullptr) ::SetWindowTextW(FNote, L"");
}

//    Function DebugMainWindow::SetRegisterStatusText
//    Function Purpose: Updates the CPU register, status flag, and test counter UI controls
//    Function Inputs: status - PC/A/X/Y text; flags - SP/NV-BDIZC text; test - test number label
void DebugMainWindow::SetRegisterStatusText(const std::string &status, const std::string &flags, const std::string &test)
{
	AppHost::SetWindowTextStr(FEdtStatus, AppHost::ToWide(status));
	AppHost::SetWindowTextStr(FEdtStatusFlag, AppHost::ToWide(flags));
	AppHost::SetWindowTextStr(FLblTest, AppHost::ToWide(test));
}

void DebugMainWindow::ScrollDebugOutputToEnd()
{
	if (FDebugOutput == nullptr || !::IsWindow(FDebugOutput)) return;
	::SendMessageW(FDebugOutput, WM_VSCROLL, SB_BOTTOM, 0);
}

//    Function DebugMainWindow::GetDumpLocation
//    Function Purpose: Parses the hex start address from the memory dump edit box (defaults to $0200)
//    Function Output: 16-bit memory dump starting address
unsigned short DebugMainWindow::GetDumpLocation()
{
	return AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtDumpMemory), 0x0200);
}

//    Function DebugMainWindow::btnDisassembleClick
//    Function Purpose: Disassembles memory starting at the hex address entered in FEdtAddress
void DebugMainWindow::btnDisassembleClick()
{
	if (Emu == nullptr) return;
	Emu->Disassemble(AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtAddress), 0xE000));
}

//    Function DebugMainWindow::btnUdateClick
//    Function Purpose: Redraws the border and full C64 display on the screen window
void DebugMainWindow::btnUdateClick()
{
	if (frmm64Screeen != nullptr)
	{
		frmm64Screeen->SetScreenInitial();
		frmm64Screeen->UpdateScreen();
	}
}

//    Function DebugMainWindow::btnDumpMemoryClick
//    Function Purpose: Clears the note pane and dumps 2048 bytes of memory starting at GetDumpLocation()
void DebugMainWindow::btnDumpMemoryClick()
{
	if (Emu == nullptr) return;
	ClearNoteOutput();
	Emu->DumpMemory(GetDumpLocation(), 2048);
}

//    Function DebugMainWindow::btnEmulateClick
//    Function Purpose: Loads ROMs, resets CPU port, reads the $FFFC/$FFFD reset vector, and prepares FEdtRunFrom

void DebugMainWindow::btnEmulateClick()
{
	LoadRoms();
	Emu->ResetCpuPort();
	const unsigned char al = Emu->PeekMem(0xFFFC);
	const unsigned char ah = Emu->PeekMem(0xFFFD);
	Output(AppHost::FormatPrintf("Cold Reset at $%02X%02X", ah, al));
	AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", ah * 256 + al));
	if (FBtnUpdate != nullptr) ::EnableWindow(FBtnUpdate, TRUE);
}

//    Function DebugMainWindow::btnDumpStackClick
//    Function Purpose: Displays the configured memory/stack dump and refreshes CPU register status controls
void DebugMainWindow::btnDumpStackClick()
{
	if (Emu == nullptr) return;
	Emu->MonitorStack();
	Emu->UpdateRegisterStatus();
}

void DebugMainWindow::btnLoadRomsClick()
{
	LoadRoms();
}

//    Function DebugMainWindow::btnStepClick
//    Function Purpose: Executes a single 6502 instruction at FEdtRunFrom and updates the address box with the new PC
void DebugMainWindow::btnStepClick()
{
	if (Emu == nullptr || FClosing) return;
	const unsigned short ss = AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtRunFrom), Emu->PC);
	Emu->Stop = false;
	Emu->BreakNow = true;
	Emu->Emulate(ss, 0);
	Emu->BreakNow = false;
	if (FClosing || AppHost::IsTerminated()) return;
	AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", Emu->PC));
	if (FBtnEmulate != nullptr) ::EnableWindow(FBtnEmulate, TRUE);
}

//    Function DebugMainWindow::btnStopClick
//    Function Purpose: Requests emulation to break at the next instruction and stops CIA threads if idle
void DebugMainWindow::btnStopClick()
{
	if (Emu == nullptr) return;
	Emu->BreakNow = true;
	AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", Emu->PC));
	if (!Emu->Running)
	{
		SetIrqTimerEnabled(false);
		Emu->Stop = true;
		StopCiaThreads();
	}
}

//    Function DebugMainWindow::btnRunClick
//    Function Purpose: Creates CIA1/CIA2, applies any deferred save-state CIA snapshot, focuses the screen window, and runs the Emulate loop until stopped
void DebugMainWindow::btnRunClick()
{
	if (Emu == nullptr || FClosing || Emu->Running) return;
	if (FBtnDisassemble != nullptr) ::EnableWindow(FBtnDisassemble, TRUE);
	Emu->IRQTriggered = false;
	Emu->repeatcount = 0;

	const unsigned short ss = AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtBreak), 0xA000);
	const unsigned short sa = AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtRunFrom), 0xFCE2);
	Output(AppHost::FormatPrintf("Emulation starting at:$%04X", sa));
	AppHost::ProcessMessages();
	if (FClosing || AppHost::IsTerminated()) return;

	Emu->BreakNow = false;
	Emu->Stop = false;
	Emu->Running = true;
	StopCiaThreads();
	ReleaseAllC64Keys();
	cia1 = new CIA1(false);
	cia2 = new CIA2(false, drive1541);
	cia1->SetPhi2Hz(Emu->Phi2Hz);
	cia2->SetPhi2Hz(Emu->Phi2Hz);
	cia2->SetTrue1541(&Emu->Hw1541);
	if (FPendingCiaState.valid)
	{
		if (!FPendingCiaState.cia1.empty())
		{
			cia1->LoadState(FPendingCiaState.cia1.data(), FPendingCiaState.cia1.size());
		}
		if (!FPendingCiaState.cia2.empty())
		{
			cia2->LoadState(FPendingCiaState.cia2.data(), FPendingCiaState.cia2.size());
		}
		FPendingCiaState.valid = false;
		FPendingCiaState.cia1.clear();
		FPendingCiaState.cia2.clear();
	}
	SetIrqTimerEnabled(true);

	if (frmm64Screeen != nullptr)
	{
		frmm64Screeen->Show();
		frmm64Screeen->BringToFront();
		frmm64Screeen->Focus();
	}

	Emu->Emulate(sa, ss);

	SetIrqTimerEnabled(false);
	Emu->Running = false;
	Emu->Stop = true;
	StopCiaThreads();
	if (FClosing || AppHost::IsTerminated()) return;

	AppHost::SetWindowTextStr(FLblRep, std::to_wstring(Emu->repeatcount));
	AppHost::ProcessMessages();
	if (FClosing || AppHost::IsTerminated()) return;

	Output(AppHost::FormatPrintf("Program Counter: %04X", Emu->PC));
	AppHost::SetWindowTextStr(FEdtBreak, AppHost::FormatWPrintf(L"%04X", Emu->PC));
	Emu->BraekAtAddress = false;
	Emu->BreakNow = false;
}

//    Function DebugMainWindow::btnPokeClick
//    Function Purpose: Writes a single hex byte from FEdtPokeValue into the hex address from FEdtPokeAddress
void DebugMainWindow::btnPokeClick()
{
	if (Emu == nullptr) return;
	const unsigned short addr = AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtPokeAddress), 0);
	const unsigned char val = static_cast<unsigned char>(AppHost::ParseHex16(AppHost::GetWindowTextStr(FEdtPokeValue), 0) & 0xFFu);
	Emu->WriteMem(addr, val);
}

//    Function DebugMainWindow::btnLoadTestsClick
//    Function Purpose: Loads 6502_functional_test.bin into RAM at offset +10 without ROMs and sets start address to $0800
//    Error handling: Logs missing or unreadable test binary without crashing
void DebugMainWindow::btnLoadTestsClick()
{
	ClearOutput();
	if (!Emu) Emu = new mEmulator();
	Emu->ThrottleEnabled = false;
	Emu->BasicRomLoaded = false;
	Emu->KernalRomLoaded = false;
	Emu->CpuPortDdr = 0x07;
	Emu->CpuPortData = 0x00;

	const std::filesystem::path testPath = AppHost::FindRomsDir() / kTestRom;
	Output("Loading Tests");
	std::error_code ec;
	if (std::filesystem::exists(testPath, ec))
	{
		Output(std::string(kTestRom) + " Found");
		FILE *filein = _wfopen(testPath.c_str(), L"rb");
		if (filein == nullptr)
		{
			Output(std::string(kTestRom) + " error Opening");
		}
		else
		{
			size_t n = std::fread(Emu->mem64 + 10, 4096, 15, filein);
			Output(AppHost::FormatPrintf("%d bytes read from %s", static_cast<int>(n * 4096), kTestRom));
			std::fclose(filein);
		}
	}
	else
	{
		Output(std::string(kTestRom) + " error Not Found");
	}

	const unsigned short ax = 0x0800;
	Emu->mem64[0xFFFE] = 0x55;
	Emu->mem64[0xFFFF] = 0x47;
	Output(AppHost::FormatPrintf("Cold Reset at $%04X", ax));
	AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", ax));
	if (FBtnUpdate != nullptr) ::EnableWindow(FBtnUpdate, TRUE);
	if (FBtnDisassemble != nullptr) ::EnableWindow(FBtnDisassemble, TRUE);
}

void DebugMainWindow::bntClearMemoClick()
{
	if (FDebugOutput != nullptr) ::SetWindowTextW(FDebugOutput, L"");
}

//    Function DebugMainWindow::btnClearRegistersClick
//    Function Purpose: Zeroes CPU registers PC, A, X, Y, SP, and all status flags
void DebugMainWindow::btnClearRegistersClick()
{
	if (Emu == nullptr) return;
	Emu->PC = 0;
	Emu->A = 0;
	Emu->X = 0;
	Emu->Y = 0;
	Emu->SP = 0;
	Emu->SF.SetFlag(0);
}

void DebugMainWindow::btnIRQTriggerClick()
{
	if (Emu != nullptr) Emu->TriggerIRQ();
}

//    Function DebugMainWindow::OnIrqTimer
//    Function Purpose: Fallback periodic IRQ trigger used only when emulation runs without a live CIA1 instance
void DebugMainWindow::OnIrqTimer()
{
	if (FClosing || AppHost::IsTerminated() || Emu == nullptr || !Emu->Running || Emu->Stop)
	{
		SetIrqTimerEnabled(false);
		return;
	}
	if (frmm64Screeen != nullptr && frmm64Screeen->IsVisible() && cia1 == nullptr)
	{
		if (Emu->SF.I == 0)
		{
			SetIrqTimerEnabled(false);
			Emu->TriggerIRQ();
			if (!FClosing && Emu != nullptr && Emu->Running && !Emu->Stop)
			{
				SetIrqTimerEnabled(true);
			}
		}
	}
}

void DebugMainWindow::cbxBreakIRQClick()
{
	if (Emu != nullptr)
	{
		Emu->BraekAtAddress = !Emu->BraekAtAddress;
	}
}

//    Function DebugMainWindow::ResetCiaMemDefaults
//    Function Purpose: Restores CIA1 ($DC00) and CIA2 ($DD00) shadow register bytes in Emu->ioMem to power-on defaults
void DebugMainWindow::ResetCiaMemDefaults()
{
	if (Emu == nullptr) return;
	for (int reg = 0; reg <= 0x0F; reg++)
	{
		Emu->ioMem[0xC00 + reg] = 0x00;
		Emu->ioMem[0xD00 + reg] = 0x00;
	}
	Emu->ioMem[0xC00] = 0xFF; Emu->ioMem[0xC01] = 0xFF;
	Emu->ioMem[0xC04] = 0xFF; Emu->ioMem[0xC05] = 0xFF;
	Emu->ioMem[0xC06] = 0xFF; Emu->ioMem[0xC07] = 0xFF;
	Emu->ioMem[0xC0B] = 0x01;
	Emu->ioMem[0xD00] = 0xFF; Emu->ioMem[0xD01] = 0xFF;
	Emu->ioMem[0xD04] = 0xFF; Emu->ioMem[0xD05] = 0xFF;
	Emu->ioMem[0xD06] = 0xFF; Emu->ioMem[0xD07] = 0xFF;
	Emu->ioMem[0xD0B] = 0x01;
}

//    Function DebugMainWindow::PerformReset
//    Function Purpose: Executes a cold reset (clears RAM and reloads ROMs) or warm reset (preserves RAM, jumps to $FE66 if valid), re-creating CIAs if running
//    Function Inputs: coldReset - true for power-on cold reset, false for warm reset
void DebugMainWindow::PerformReset(bool coldReset)
{
	if (FClosing) return;
	FPendingCiaState.valid = false;
	FPendingCiaState.cia1.clear();
	FPendingCiaState.cia2.clear();
	const bool wasRunning = (Emu != nullptr && Emu->Running);
	if (Emu == nullptr) Emu = new mEmulator();

	ReleaseAllC64Keys();
	if (wasRunning) StopCiaThreads();

	if (coldReset)
	{
		std::memset(Emu->mem64, 0, sizeof(Emu->mem64));
		Emu->ResetCpuPort();
		ResetCiaMemDefaults();
		Emu->ResetVicState();
		LoadRoms();
		Emu->A = 0; Emu->X = 0; Emu->Y = 0;
		Emu->SP = 0xFF;
		Emu->SF.SetFlag(0x24);
	}
	else
	{
		Emu->ResetCpuPort();
		if (!Emu->KernalRomLoaded) LoadRoms();
		Emu->SP = 0xFF;
		Emu->SF.I = 1; Emu->SF.D = 0; Emu->SF.B = 0; Emu->SF.Unused = 1;
		ResetCiaMemDefaults();
		Emu->ResetVicState();
	}

	Emu->IRQTriggered = false;
	Emu->BreakNow = false;
	if (frmm64Screeen != nullptr) frmm64Screeen->ResetScanlineFrame();

	const unsigned short hwReset = static_cast<unsigned short>(Emu->PeekMem(0xFFFC) | (Emu->PeekMem(0xFFFD) << 8));
	unsigned short resetAddr = hwReset;
	if (!coldReset &&
	    Emu->PeekMem(0xFE66) == 0x20 &&
	    Emu->PeekMem(0xFE67) == 0x15 &&
	    Emu->PeekMem(0xFE68) == 0xFD &&
	    Emu->mem64[0x0301] != 0x00)
	{
		resetAddr = 0xFE66;
	}
	Emu->PC = resetAddr;

	Output(AppHost::FormatPrintf("%s Reset at $%04X", coldReset ? "Cold" : "Warm", resetAddr));
	AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", resetAddr));
	if (FBtnUpdate != nullptr) ::EnableWindow(FBtnUpdate, TRUE);
	if (FBtnDisassemble != nullptr) ::EnableWindow(FBtnDisassemble, TRUE);

	if (wasRunning)
	{
		cia1 = new CIA1(false);
		cia2 = new CIA2(false, drive1541);
		cia1->SetPhi2Hz(Emu->Phi2Hz);
		cia2->SetPhi2Hz(Emu->Phi2Hz);
		cia2->SetTrue1541(&Emu->Hw1541);
		if (frmm64Screeen != nullptr)
		{
			frmm64Screeen->Show();
			frmm64Screeen->BringToFront();
			frmm64Screeen->Focus();
		}
	}
	else
	{
		Emu->UpdateRegisterStatus();
		if (frmm64Screeen != nullptr)
		{
			frmm64Screeen->SetScreenInitial();
			frmm64Screeen->UpdateScreen();
		}
	}
}

void DebugMainWindow::btnColdResetClick() { PerformReset(true); }
void DebugMainWindow::btnWormResetClick() { PerformReset(false); }

//    Function DebugMainWindow::btn1541Click
//    Function Purpose: Opens the DiskDriveDialog modal browser and mounts the selected .D64 (Virtual + True1541) or .G64 (True1541 only) disk image
//    Error handling: Reports missing 1541.ROM for G64 images and shows error dialogs on mount failures
void DebugMainWindow::btn1541Click()
{
	if (frm1541 == nullptr) return;
	frm1541->EnsureDefaultFolder();
	frm1541->SelectedFile.clear();
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	if (frm1541->ShowModal(owner) == IDOK && !frm1541->SelectedFile.empty())
	{
		const std::wstring file = frm1541->SelectedFile;
		if (drive1541 == nullptr) drive1541 = new Virtual1541(8);
		const std::wstring ext = ToLowerW(std::filesystem::path(file).extension().wstring());
		std::wstring errMsg;
		if (ext == L".g64")
		{
			if (Emu == nullptr) Emu = new mEmulator();
			if (!Emu->Hw1541.IsRomLoaded())
			{
				Output("G64 requires 1541.ROM in ROMS folder for true 1541 hardware emulation");
				ShowErrorMsg(owner, L"G64 images require a 16 KB 1541.ROM (or DOS1541.ROM) in the ROMS folder.");
				return;
			}
			if (Emu->Hw1541.MountG64(file, errMsg))
			{
				Output("1541 G64 mounted: " + std::filesystem::path(file).filename().string());
			}
			else
			{
				Output("1541 G64 error: " + AppHost::ToUtf8(errMsg));
				ShowErrorMsg(owner, L"Failed to mount G64 disk image:\n" + errMsg);
			}
			return;
		}
		if (drive1541->MountImage(file, errMsg))
		{
			if (Emu != nullptr)
			{
				std::wstring hwErr;
				Emu->Hw1541.MountD64(file, hwErr);
			}
			const std::string logMsg = AppHost::FormatPrintf(
				"1541 mounted: %s (\"%s\", %d entries, %u blocks free)",
				std::filesystem::path(file).filename().string().c_str(),
				drive1541->GetDiskNameAscii().c_str(),
				drive1541->GetDirectoryEntryCount(),
				static_cast<unsigned int>(drive1541->GetFreeBlocks()));
			Output(logMsg);
			if (frmDebug != nullptr && frmDebug->IsAlive()) frmDebug->Output(logMsg);
		}
		else
		{
			Output("1541 mount error: " + AppHost::ToUtf8(errMsg));
			ShowErrorMsg(owner, L"Failed to mount 1541 disk image:\n" + errMsg);
		}
	}
}

//    Function DebugMainWindow::EjectDisk1541
//    Function Purpose: Unmounts any disk image currently loaded in Virtual1541 and/or True1541 and logs the ejection
void DebugMainWindow::EjectDisk1541()
{
	bool ejected = false;
	if (drive1541 != nullptr && drive1541->IsDiskMounted()) { drive1541->EjectImage(); ejected = true; }
	if (Emu != nullptr && Emu->Hw1541.IsDiskMounted()) { Emu->Hw1541.Unmount(); ejected = true; }
	if (ejected) Output("1541 disk ejected");
}

void DebugMainWindow::N2Click()
{
	if (frmm64Screeen != nullptr) frmm64Screeen->Close();
	else AppHost::RequestTerminate();
}

//    Function DebugMainWindow::Emulate1Click
//    Function Purpose: Loads ROMs/reset vector and immediately starts continuous C64 emulation
void DebugMainWindow::Emulate1Click()
{
	btnEmulateClick();
	btnRunClick();
}

void DebugMainWindow::Stop1Click() { btnStopClick(); }
void DebugMainWindow::Attach15411Click() { btn1541Click(); }
void DebugMainWindow::AttachDisc1Click() { btn1541Click(); }
void DebugMainWindow::Setup1Click() { if (frmJoyMapping != nullptr) frmJoyMapping->Show(); }

//    Function DebugMainWindow::MenuLoadPrgT64Click
//    Function Purpose: Prompts for a .PRG or .T64 file, loads it into C64 RAM, and queues "RUN\r" when loaded at BASIC start ($0801)
//    Error handling: Shows an error dialog if loading fails
void DebugMainWindow::MenuLoadPrgT64Click()
{
	if (Emu == nullptr) btnEmulateClick();
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring path;
	if (!AppHost::OpenFileDialog(owner, L"Load PRG or T64",
		L"C64 Program / T64 (*.prg;*.t64)\0*.prg;*.t64\0All files (*.*)\0*.*\0", path))
	{
		return;
	}
	unsigned short loadAddr = 0, endAddr = 0;
	std::wstring loadedName, err;
	if (LoadPrgOrT64File(Emu, path, loadAddr, endAddr, loadedName, err))
	{
		Output(AppHost::FormatPrintf("Loaded %s ($%04X-$%04X)", AppHost::ToUtf8(loadedName).c_str(), loadAddr, endAddr));
		if (loadAddr == 0x0801u)
		{
			SendKeypress(L'R');
			SendKeypress(L'U');
			SendKeypress(L'N');
			SendKeypress(L'\r');
		}
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to load PRG/T64:\n" + err);
	}
}

//    Function DebugMainWindow::MenuAttachCartClick
//    Function Purpose: Prompts for a .CRT/.BIN cartridge image, attaches it, performs a cold reset, and refocuses the screen window
//    Error handling: Shows an error dialog if loading fails
void DebugMainWindow::MenuAttachCartClick()
{
	if (Emu == nullptr) Emu = new mEmulator();
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring path;
	if (!AppHost::OpenFileDialog(owner, L"Attach C64 Cartridge (.CRT / .BIN)",
		L"C64 Cartridges (*.crt;*.bin)\0*.crt;*.bin\0All files (*.*)\0*.*\0", path))
	{
		return;
	}
	std::wstring err;
	if (Emu->Cart.LoadFile(path, err))
	{
		Output(AppHost::FormatPrintf("Cartridge attached: %s (type %u)", Emu->Cart.GetName().c_str(), Emu->Cart.GetHardwareType()));
		PerformReset(true);
		if (Emu->Running && frmm64Screeen != nullptr && frmm64Screeen->IsVisible())
		{
			frmm64Screeen->Show();
			frmm64Screeen->BringToFront();
			::SetForegroundWindow(frmm64Screeen->GetHwnd());
			frmm64Screeen->Focus();
		}
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to attach cartridge:\n" + err);
	}
}

//    Function DebugMainWindow::MenuDetachCartClick
//    Function Purpose: Detaches any active cartridge and triggers a cold reset
void DebugMainWindow::MenuDetachCartClick()
{
	if (Emu != nullptr && Emu->Cart.IsActive())
	{
		Emu->Cart.Detach();
		Output("Cartridge detached");
		PerformReset(true);
	}
}

//    Function DebugMainWindow::MenuAttachTapClick
//    Function Purpose: Prompts for a .TAP tape image, loads it into the datasette, presses PLAY, and updates menu state
//    Error handling: Shows an error dialog if TAP loading fails
void DebugMainWindow::MenuAttachTapClick()
{
	if (Emu == nullptr) Emu = new mEmulator();
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring path;
	if (!AppHost::OpenFileDialog(owner, L"Attach Datasette Tape (.TAP)",
		L"C64 Tape Images (*.tap)\0*.tap\0All files (*.*)\0*.*\0", path))
	{
		return;
	}
	std::wstring err;
	if (Emu->Datasette.LoadTap(path, err))
	{
		Emu->Datasette.SetPlayPressed(true);
		UpdateMenuChecks();
		Output("Tape attached (PLAY): " + AppHost::ToUtf8(Emu->Datasette.GetStatusText()));
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to attach tape:\n" + err);
	}
}

//    Function DebugMainWindow::MenuToggleTapePlayClick
//    Function Purpose: Toggles the datasette PLAY button when a tape is attached and refreshes menu checkmarks
void DebugMainWindow::MenuToggleTapePlayClick()
{
	if (Emu == nullptr || !Emu->Datasette.IsAttached()) return;
	Emu->Datasette.SetPlayPressed(!Emu->Datasette.IsPlayPressed());
	UpdateMenuChecks();
	Output("Datasette: " + AppHost::ToUtf8(Emu->Datasette.GetStatusText()));
}

//    Function DebugMainWindow::MenuDetachTapClick
//    Function Purpose: Ejects the attached .TAP tape image from the datasette and refreshes menu state
void DebugMainWindow::MenuDetachTapClick()
{
	if (Emu != nullptr && Emu->Datasette.IsAttached())
	{
		Emu->Datasette.Detach();
		UpdateMenuChecks();
		Output("Datasette tape detached");
	}
}

void DebugMainWindow::MenuVideoPalClick()
{
	if (Emu != nullptr) Emu->SetVideoStandard(VideoStandard::PAL);
	UpdateMenuChecks();
	Output("Video standard: PAL (312 lines x 63 cycles @ 985,248 Hz)");
}

void DebugMainWindow::MenuVideoNtscClick()
{
	if (Emu != nullptr) Emu->SetVideoStandard(VideoStandard::NTSC);
	UpdateMenuChecks();
	Output("Video standard: NTSC (263 lines x 65 cycles @ 1,022,727 Hz)");
}

void DebugMainWindow::MenuSid6581Click()
{
	if (Emu != nullptr) Emu->Sid.SetModel(SidModel::MOS6581);
	UpdateMenuChecks();
	Output("SID model: MOS 6581");
}

void DebugMainWindow::MenuSid8580Click()
{
	if (Emu != nullptr) Emu->Sid.SetModel(SidModel::MOS8580);
	UpdateMenuChecks();
	Output("SID model: MOS 8580");
}

//    Function DebugMainWindow::MenuToggleMuteClick
//    Function Purpose: Toggles SID audio muting and refreshes menu checkmarks
void DebugMainWindow::MenuToggleMuteClick()
{
	if (Emu == nullptr) return;
	const bool nextMuted = !Emu->Sid.IsMuted();
	Emu->Sid.SetMuted(nextMuted);
	UpdateMenuChecks();
	Output(nextMuted ? "SID Audio: Muted" : "SID Audio: Unmuted");
}

//    Function DebugMainWindow::MenuSaveStateClick
//    Function Purpose: Prompts for a destination .m64s path and saves the full emulator state snapshot
//    Error handling: Shows an error dialog if saving fails
void DebugMainWindow::MenuSaveStateClick()
{
	if (Emu == nullptr)
	{
		btnEmulateClick();
	}
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring path;
	if (!AppHost::SaveFileDialog(
		owner,
		L"Save Emulator State",
		L"mp64 Save State (*.m64s)\0*.m64s\0All files (*.*)\0*.*\0",
		L"m64s",
		path))
	{
		return;
	}

	std::wstring err;
	if (SaveEmulatorState(path, Emu, cia1, cia2, drive1541, err))
	{
		Output("State saved: " + AppHost::ToUtf8(std::filesystem::path(path).filename().wstring()));
		UpdateMenuChecks();
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to save state:\n" + err);
	}
}

//    Function DebugMainWindow::MenuLoadStateClick
//    Function Purpose: Prompts for a .m64s save state file, loads it (loading ROMs if needed), and refreshes registers, menus, and display
//    Error handling: Shows an error dialog if loading or CRC validation fails
void DebugMainWindow::MenuLoadStateClick()
{
	if (Emu == nullptr)
	{
		Emu = new mEmulator();
	}
	if (!Emu->KernalRomLoaded)
	{
		LoadRoms();
	}
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring path;
	if (!AppHost::OpenFileDialog(
		owner,
		L"Load Emulator State",
		L"mp64 Save State (*.m64s)\0*.m64s\0All files (*.*)\0*.*\0",
		path))
	{
		return;
	}

	std::wstring err;
	if (LoadEmulatorState(path, Emu, cia1, cia2, drive1541, &FPendingCiaState, err))
	{
		AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", Emu->PC));
		Emu->UpdateRegisterStatus();
		UpdateMenuChecks();
		if (frmm64Screeen != nullptr)
		{
			frmm64Screeen->ResetScanlineFrame();
			frmm64Screeen->UpdateScreen();
		}
		Output("State loaded: " + AppHost::ToUtf8(std::filesystem::path(path).filename().wstring()));
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to load state:\n" + err);
	}
}

//    Function DebugMainWindow::MenuQuickSaveClick
//    Function Purpose: Saves the current emulator state directly to the default quicksave.m64s file
//    Error handling: Shows an error dialog if saving fails
void DebugMainWindow::MenuQuickSaveClick()
{
	if (Emu == nullptr)
	{
		btnEmulateClick();
	}
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	const std::wstring path = GetQuickSavePath();
	std::wstring err;
	if (SaveEmulatorState(path, Emu, cia1, cia2, drive1541, err))
	{
		Output("Quick state saved: " + AppHost::ToUtf8(std::filesystem::path(path).filename().wstring()));
		UpdateMenuChecks();
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to quick save state:\n" + err);
	}
}

//    Function DebugMainWindow::MenuQuickLoadClick
//    Function Purpose: Loads the default quicksave.m64s file if present and refreshes registers, menus, and display
//    Error handling: Logs if quicksave does not exist and shows an error dialog if loading fails
void DebugMainWindow::MenuQuickLoadClick()
{
	const std::wstring path = GetQuickSavePath();
	std::error_code ec;
	if (!std::filesystem::exists(path, ec))
	{
		Output("Quick save state not found");
		return;
	}
	if (Emu == nullptr)
	{
		Emu = new mEmulator();
	}
	if (!Emu->KernalRomLoaded)
	{
		LoadRoms();
	}
	HWND owner = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible()) ? frmm64Screeen->GetHwnd() : FHwnd;
	std::wstring err;
	if (LoadEmulatorState(path, Emu, cia1, cia2, drive1541, &FPendingCiaState, err))
	{
		AppHost::SetWindowTextStr(FEdtRunFrom, AppHost::FormatWPrintf(L"%04X", Emu->PC));
		Emu->UpdateRegisterStatus();
		UpdateMenuChecks();
		if (frmm64Screeen != nullptr)
		{
			frmm64Screeen->ResetScanlineFrame();
			frmm64Screeen->UpdateScreen();
		}
		Output("Quick state loaded: " + AppHost::ToUtf8(std::filesystem::path(path).filename().wstring()));
	}
	else
	{
		ShowErrorMsg(owner, L"Failed to quick load state:\n" + err);
	}
}

void DebugMainWindow::MenuToggleFullscreenClick()
{
	if (frmm64Screeen != nullptr)
	{
		frmm64Screeen->ToggleFullscreen();
	}
}
