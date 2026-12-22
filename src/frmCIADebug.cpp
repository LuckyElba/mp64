//---------------------------------------------------------------------------
#include "frmCIADebug.h"
#include "AppHost.h"
#include "main.h"
#include "CIAThread.h"
#include "../res/resource.h"
//---------------------------------------------------------------------------
CiaDebugWindow *frmDebug = nullptr;

CiaDebugWindow::CiaDebugWindow()
	: FBtnClear(nullptr)
{
	FToolbarHeight = 36;
}

CiaDebugWindow::~CiaDebugWindow()
{
	if (frmDebug == this)
	{
		frmDebug = nullptr;
	}
}

//    Function CiaDebugWindow::OnCreateToolbar
//    Function Purpose: Creates the Clear button in the CIA debug window toolbar
//    Function Inputs: hwnd - parent CiaDebugWindow HWND
void CiaDebugWindow::OnCreateToolbar(HWND hwnd)
{
	FBtnClear = ::CreateWindowExW(0, L"BUTTON", L"Clear",
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		8, 6, 75, 24, hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_OUT_CLEAR)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FBtnClear, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);
}

//    Function CiaDebugWindow::OnLayoutToolbar
//    Function Purpose: Repositions the Clear button with DPI scaling
//    Function Inputs: dpi - current monitor DPI
void CiaDebugWindow::OnLayoutToolbar(int, int dpi)
{
	if (FBtnClear != nullptr)
	{
		::MoveWindow(FBtnClear, AppHost::ScaleDpi(8, dpi), AppHost::ScaleDpi(6, dpi),
			AppHost::ScaleDpi(75, dpi), AppHost::ScaleDpi(24, dpi), TRUE);
	}
}

//    Function CiaDebugWindow::OnToolbarCommand
//    Function Purpose: Clears the CIA debug log when the Clear button is clicked
//    Function Inputs: id - clicked button control ID
void CiaDebugWindow::OnToolbarCommand(WORD id)
{
	if (id == IDC_OUT_CLEAR)
	{
		ClearOutput();
	}
}

//    Function CiaDebugWindow::HandleMessage
//    Function Purpose: Flushes queued CIA1/CIA2 log messages upon receiving WM_M64_CIA_LOG and delegates all other messages to OutputWindow
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message processing result
LRESULT CiaDebugWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (msg == WM_M64_CIA_LOG)
	{
		if (cia1 != nullptr)
		{
			cia1->UpdateOutput();
		}
		if (cia2 != nullptr)
		{
			cia2->UpdateOutput();
		}
		return 0;
	}
	return OutputWindow::HandleMessage(msg, wParam, lParam);
}
