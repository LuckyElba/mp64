//---------------------------------------------------------------------------
#include "OutputForm.h"
#include "AppHost.h"
#include "../res/resource.h"
#include <algorithm>
#include <fstream>
//---------------------------------------------------------------------------
namespace
{
	const wchar_t *kOutputClass = L"mp64_OutputWindow";
}

OutputWindow::OutputWindow()
	: FHwnd(nullptr),
	  FEdit(nullptr),
	  FFont(nullptr),
	  FUiFont(nullptr),
	  FToolbarHeight(0),
	  FDestroying(false)
{
}

//    Function OutputWindow::~OutputWindow
//    Function Purpose: Marks the window destroying, destroys the HWND if valid, and releases GDI font handles
OutputWindow::~OutputWindow()
{
	FDestroying = true;
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::DestroyWindow(FHwnd);
		FHwnd = nullptr;
	}
	if (FFont != nullptr)
	{
		::DeleteObject(FFont);
		FFont = nullptr;
	}
	if (FUiFont != nullptr)
	{
		::DeleteObject(FUiFont);
		FUiFont = nullptr;
	}
}

//    Function OutputWindow::Create
//    Function Purpose: Registers the reusable output window class once, creates the DPI-scaled window, and applies the active theme
//    Function Inputs: owner - parent HWND; title - window caption; width/height - base dimensions at 96 DPI
//    Function Output: true if window creation succeeded
bool OutputWindow::Create(HWND owner, const wchar_t *title, int width, int height)
{
	static bool classRegistered = false;
	if (!classRegistered)
	{
		WNDCLASSEXW wc = {};
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = OutputWindow::WndProc;
		wc.hInstance = AppHost::GetInstance();
		wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
		wc.lpszClassName = kOutputClass;
		wc.hIcon = AppHost::GetAppIconLarge();
		wc.hIconSm = AppHost::GetAppIconSmall();
		::RegisterClassExW(&wc);
		classRegistered = true;
	}

	const int dpi = AppHost::GetWindowDpi(owner);
	const int w = AppHost::ScaleDpi(width, dpi);
	const int h = AppHost::ScaleDpi(height, dpi);

	FHwnd = ::CreateWindowExW(
		0,
		kOutputClass,
		title ? title : L"Output",
		WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, w, h,
		owner, nullptr, AppHost::GetInstance(), this);
	if (FHwnd != nullptr)
	{
		AppHost::ApplyWindowTheme(FHwnd);
	}
	return FHwnd != nullptr;
}

//    Function OutputWindow::WndProc
//    Function Purpose: Static Win32 window procedure binding the OutputWindow pointer on WM_NCCREATE and dispatching messages
//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message arguments
//    Function Output: Message processing result
LRESULT CALLBACK OutputWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	OutputWindow *self = nullptr;
	if (msg == WM_NCCREATE)
	{
		auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
		self = reinterpret_cast<OutputWindow *>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->FHwnd = hwnd;
	}
	else
	{
		self = reinterpret_cast<OutputWindow *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}
	if (self != nullptr)
	{
		return self->HandleMessage(msg, wParam, lParam);
	}
	return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

//    Function OutputWindow::HandleMessage
//    Function Purpose: Manages fonts, read-only edit creation, resizing, theming, toolbar commands, and hide-on-close behavior
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message handling result
LRESULT OutputWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CREATE:
		{
			const int dpi = AppHost::GetWindowDpi(FHwnd);
			FFont = AppHost::CreateScaledFont(L"Consolas", 13, dpi, true, FW_NORMAL, ANSI_CHARSET);
			FUiFont = AppHost::CreateScaledFont(L"Segoe UI", 12, dpi, true);

			OnCreateToolbar(FHwnd);

			FEdit = ::CreateWindowExW(
				WS_EX_CLIENTEDGE,
				L"EDIT",
				L"",
				WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY,
				0, 0, 100, 100,
				FHwnd,
				reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_OUT_EDIT)),
				AppHost::GetInstance(),
				nullptr);
			::SendMessageW(FEdit, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FEdit, EM_SETLIMITTEXT, static_cast<WPARAM>(0), 0);

			RECT rc = {};
			::GetClientRect(FHwnd, &rc);
			const int w = rc.right - rc.left;
			const int h = rc.bottom - rc.top;
			const int tbH = AppHost::ScaleDpi(FToolbarHeight, dpi);
			OnLayoutToolbar(w, dpi);
			::MoveWindow(FEdit, 0, tbH, std::max(1, w), std::max(1, h - tbH), TRUE);
			return 0;
		}
		case WM_SIZE:
		{
			const int w = LOWORD(lParam);
			const int h = HIWORD(lParam);
			const int dpi = AppHost::GetWindowDpi(FHwnd);
			const int tbH = AppHost::ScaleDpi(FToolbarHeight, dpi);
			OnLayoutToolbar(w, dpi);
			if (FEdit != nullptr)
			{
				::MoveWindow(FEdit, 0, tbH, std::max(1, w), std::max(1, h - tbH), TRUE);
			}
			return 0;
		}
		case WM_M64_THEME_CHANGED:
			AppHost::ApplyWindowTheme(FHwnd);
			return 0;
		case WM_ERASEBKGND:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			RECT rc = {};
			::GetClientRect(FHwnd, &rc);
			::FillRect(hdc, &rc, AppHost::GetThemeColors().windowBrush);
			return 1;
		}
		case WM_CTLCOLOREDIT:
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND ctrl = reinterpret_cast<HWND>(lParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			if (ctrl == FEdit)
			{
				::SetTextColor(hdc, tc.text);
				::SetBkColor(hdc, tc.surfaceBg);
				return reinterpret_cast<LRESULT>(tc.surfaceBrush);
			}
			::SetBkMode(hdc, TRANSPARENT);
			::SetTextColor(hdc, tc.text);
			return reinterpret_cast<LRESULT>(tc.windowBrush);
		}
		case WM_COMMAND:
			OnToolbarCommand(LOWORD(wParam));
			return 0;
		case WM_CLOSE:
			if (!FDestroying)
			{
				Hide();
				return 0;
			}
			break;
		case WM_DESTROY:
			FDestroying = true;
			break;
	}
	return ::DefWindowProcW(FHwnd, msg, wParam, lParam);
}

void OutputWindow::OnCreateToolbar(HWND)
{
}

void OutputWindow::OnLayoutToolbar(int, int)
{
}

void OutputWindow::OnToolbarCommand(WORD)
{
}

//    Function OutputWindow::Show
//    Function Purpose: Shows the output window at the top of the Z-order without stealing keyboard focus
void OutputWindow::Show()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::ShowWindow(FHwnd, SW_SHOW);
		::SetWindowPos(FHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
	}
}

void OutputWindow::Hide()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::ShowWindow(FHwnd, SW_HIDE);
	}
}

bool OutputWindow::IsVisible() const
{
	return FHwnd != nullptr && ::IsWindow(FHwnd) && ::IsWindowVisible(FHwnd);
}

void OutputWindow::SetTitle(const wchar_t *title)
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd) && title != nullptr)
	{
		::SetWindowTextW(FHwnd, title);
	}
}

//    Function OutputWindow::Output
//    Function Purpose: Appends a string line to the output edit control if the window is alive
//    Function Inputs: s - narrow UTF-8/ASCII string to append
void OutputWindow::Output(const std::string &s)
{
	if (!IsAlive())
	{
		return;
	}
	AppHost::AppendEditLine(FEdit, AppHost::ToWide(s), false);
}

void OutputWindow::Output(const char *s)
{
	if (s != nullptr)
	{
		Output(std::string(s));
	}
}

void OutputWindow::Output(int i)
{
	Output(std::to_string(i));
}

//    Function OutputWindow::OutputHex
//    Function Purpose: Formats an integer as 4-digit uppercase hex and appends it as a line
//    Function Inputs: i - value to format
void OutputWindow::OutputHex(int i)
{
	Output(AppHost::FormatPrintf("%04X", i));
}

void OutputWindow::ClearOutput()
{
	if (IsAlive())
	{
		::SetWindowTextW(FEdit, L"");
	}
}

//    Function OutputWindow::SaveToFile
//    Function Purpose: Saves the full contents of the output edit control to a UTF-8 file
//    Function Inputs: path - destination file path
//    Function Output: true if file write succeeded; false otherwise
//    Error handling: Returns false if window is not alive, file open fails, or stream reports an error
bool OutputWindow::SaveToFile(const std::wstring &path) const
{
	if (!IsAlive())
	{
		return false;
	}
	const std::wstring content = AppHost::GetWindowTextStr(FEdit);
	const std::string utf8 = AppHost::ToUtf8(content);
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out.is_open())
	{
		return false;
	}
	out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
	return out.good();
}
