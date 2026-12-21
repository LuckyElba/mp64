//---------------------------------------------------------------------------
#include "DisassembleOutput.h"
#include "AppHost.h"
#include "../res/resource.h"
//---------------------------------------------------------------------------
DisassembleWindow *frmDisassemble = nullptr;

DisassembleWindow::DisassembleWindow()
	: FBtnClear(nullptr),
	  FBtnSave(nullptr)
{
	FToolbarHeight = 36;
}

DisassembleWindow::~DisassembleWindow()
{
	if (frmDisassemble == this)
	{
		frmDisassemble = nullptr;
	}
}

void DisassembleWindow::OnCreateToolbar(HWND hwnd)
{
	FBtnClear = ::CreateWindowExW(0, L"BUTTON", L"Clear",
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		8, 6, 75, 24, hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_OUT_CLEAR)),
		AppHost::GetInstance(), nullptr);
	FBtnSave = ::CreateWindowExW(0, L"BUTTON", L"Save",
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		90, 6, 75, 24, hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_OUT_SAVE)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FBtnClear, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);
	::SendMessageW(FBtnSave, WM_SETFONT, reinterpret_cast<WPARAM>(FUiFont), TRUE);
}

void DisassembleWindow::OnLayoutToolbar(int, int dpi)
{
	if (FBtnClear != nullptr)
	{
		::MoveWindow(FBtnClear, AppHost::ScaleDpi(8, dpi), AppHost::ScaleDpi(6, dpi),
			AppHost::ScaleDpi(75, dpi), AppHost::ScaleDpi(24, dpi), TRUE);
	}
	if (FBtnSave != nullptr)
	{
		::MoveWindow(FBtnSave, AppHost::ScaleDpi(90, dpi), AppHost::ScaleDpi(6, dpi),
			AppHost::ScaleDpi(75, dpi), AppHost::ScaleDpi(24, dpi), TRUE);
	}
}

void DisassembleWindow::OnToolbarCommand(WORD id)
{
	if (id == IDC_OUT_CLEAR)
	{
		ClearOutput();
	}
	else if (id == IDC_OUT_SAVE)
	{
		SaveToFile(L"disam.txt");
	}
}
