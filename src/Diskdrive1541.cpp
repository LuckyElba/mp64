//---------------------------------------------------------------------------
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <vector>
#include "AppHost.h"
#include "Diskdrive1541.h"
#include "../res/resource.h"
#include <commctrl.h>
#include <shellapi.h>
//---------------------------------------------------------------------------
DiskDriveDialog *frm1541 = nullptr;

namespace
{
	const wchar_t *kDiskDlgClass = L"mp64_DiskDrive1541Dlg";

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

	//    Function ToUpperW
	//    Function Purpose: Returns an uppercase copy of a wide string
	//    Function Inputs: s - input wide string
	//    Function Output: Uppercased wide string
	std::wstring ToUpperW(std::wstring s)
	{
		for (wchar_t &c : s)
		{
			c = static_cast<wchar_t>(std::towupper(c));
		}
		return s;
	}

	//    Function TrimPathInput
	//    Function Purpose: Strips leading/trailing whitespace and surrounding double quotes from a typed path string
	//    Function Inputs: s - raw path text from the edit box
	//    Function Output: Trimmed path string
	std::wstring TrimPathInput(std::wstring s)
	{
		auto isTrim = [](wchar_t c) { return std::iswspace(c) != 0; };
		while (!s.empty() && isTrim(s.front())) s.erase(s.begin());
		while (!s.empty() && isTrim(s.back())) s.pop_back();
		if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"')
		{
			s = s.substr(1, s.size() - 2);
		}
		while (!s.empty() && isTrim(s.front())) s.erase(s.begin());
		while (!s.empty() && isTrim(s.back())) s.pop_back();
		return s;
	}

	//    Function FormatFileSize
	//    Function Purpose: Formats a byte count into a human-readable KB/MB/GB size label
	//    Function Inputs: bytes - file size in bytes
	//    Function Output: Formatted wide size string
	std::wstring FormatFileSize(unsigned long long bytes)
	{
		if (bytes < 1024ull)
		{
			return bytes == 0 ? L"0 KB" : L"<1 KB";
		}
		if (bytes < 1024ull * 1024ull)
		{
			const unsigned long long kb = (bytes + 512ull) / 1024ull;
			return AppHost::FormatWPrintf(L"%llu KB", kb);
		}
		if (bytes < 1024ull * 1024ull * 1024ull)
		{
			const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
			return AppHost::FormatWPrintf(L"%.1f MB", mb);
		}
		const double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
		return AppHost::FormatWPrintf(L"%.2f GB", gb);
	}

	//    Function GetShellIconIndex
	//    Function Purpose: Retrieves the Windows shell small icon index for a folder or filename extension
	//    Function Inputs: name - filename; isDir - true if directory
	//    Function Output: System image list icon index (0 on lookup failure)
	int GetShellIconIndex(const std::wstring &name, bool isDir)
	{
		SHFILEINFOW sfi = {};
		const DWORD attrs = isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
		const std::wstring query = isDir ? L"folder" : name;
		if (::SHGetFileInfoW(query.c_str(), attrs, &sfi, sizeof(sfi),
			SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) != 0)
		{
			return sfi.iIcon;
		}
		return 0;
	}

	//    Function GetTypeLabel
	//    Function Purpose: Generates a friendly display label for the ListView Type column (Folder, D64/G64 Disk Image, etc.)
	//    Function Inputs: name - item filename; isDir/isParent - item classification flags
	//    Function Output: Wide display label string
	std::wstring GetTypeLabel(const std::wstring &name, bool isDir, bool isParent)
	{
		if (isParent) return L"Parent Folder";
		if (isDir) return L"Folder";
		std::wstring ext = std::filesystem::path(name).extension().wstring();
		if (ext.empty()) return L"File";
		const std::wstring lower = ToLowerW(ext);
		if (lower == L".d64") return L"D64 Disk Image";
		if (lower == L".g64") return L"G64 Disk Image";
		if (ext.front() == L'.') ext.erase(ext.begin());
		return ToUpperW(ext) + L" File";
	}
}

//    Function DiskDriveDialog::DiskDriveDialog
//    Function Purpose: Initializes all dialog control handles, fonts, and modal result state to defaults
DiskDriveDialog::DiskDriveDialog()
	: FParent(nullptr),
	  FHwnd(nullptr),
	  FListView(nullptr),
	  FPathEdit(nullptr),
	  FBtnFolder(nullptr),
	  FBtnUp(nullptr),
	  FBtnGo(nullptr),
	  FChkShowAll(nullptr),
	  FStatusLabel(nullptr),
	  FBtnAttach(nullptr),
	  FBtnCancel(nullptr),
	  FFont(nullptr),
	  FListFont(nullptr),
	  FSmallFont(nullptr),
	  FShowAllFiles(false),
	  FDone(false),
	  FResult(IDCANCEL)
{
}

//    Function DiskDriveDialog::~DiskDriveDialog
//    Function Purpose: Destroys the dialog window if still valid and frees all allocated GDI font objects
DiskDriveDialog::~DiskDriveDialog()
{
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
	if (FListFont != nullptr)
	{
		::DeleteObject(FListFont);
		FListFont = nullptr;
	}
	if (FSmallFont != nullptr)
	{
		::DeleteObject(FSmallFont);
		FSmallFont = nullptr;
	}
}

//    Function DiskDriveDialog::GetSettingsIniPath
//    Function Purpose: Computes the path to mp64.ini next to the executable for persisting the last disk folder
//    Function Output: Full wide path to mp64.ini
std::wstring DiskDriveDialog::GetSettingsIniPath() const
{
	return (AppHost::GetExeDir() / L"mp64.ini").wstring();
}

//    Function DiskDriveDialog::Create
//    Function Purpose: Registers the dialog window class, creates the DPI-scaled browser window, and applies icons and theme
//    Function Inputs: owner - parent window handle
void DiskDriveDialog::Create(HWND owner)
{
	FParent = owner;
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = DiskDriveDialog::WndProc;
	wc.hInstance = AppHost::GetInstance();
	wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
	wc.lpszClassName = kDiskDlgClass;
	wc.hIcon = AppHost::GetAppIconLarge();
	wc.hIconSm = AppHost::GetAppIconSmall();
	::RegisterClassExW(&wc);

	const int dpi = AppHost::GetWindowDpi(owner);
	const int w = AppHost::ScaleDpi(760, dpi);
	const int h = AppHost::ScaleDpi(540, dpi);

	FHwnd = ::CreateWindowExW(
		WS_EX_DLGMODALFRAME,
		kDiskDlgClass,
		L"Attach 1541 Disk Image",
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, w, h,
		owner, nullptr, AppHost::GetInstance(), this);
	AppHost::ApplyWindowIcons(FHwnd);
	AppHost::ApplyWindowTheme(FHwnd);
}

//    Function DiskDriveDialog::WndProc
//    Function Purpose: Static Win32 window procedure that binds the DiskDriveDialog pointer on WM_NCCREATE and dispatches messages
//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message parameters
//    Function Output: Message processing result
LRESULT CALLBACK DiskDriveDialog::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	DiskDriveDialog *self = nullptr;
	if (msg == WM_NCCREATE)
	{
		auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
		self = reinterpret_cast<DiskDriveDialog *>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->FHwnd = hwnd;
	}
	else
	{
		self = reinterpret_cast<DiskDriveDialog *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}
	if (self != nullptr)
	{
		return self->HandleMessage(msg, wParam, lParam);
	}
	return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

//    Function DiskDriveDialog::HandleMessage
//    Function Purpose: Handles child control creation, resizing, theming, ListView notifications, and command buttons for the disk browser
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message handling result
LRESULT DiskDriveDialog::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CREATE:
		{
			const int dpi = AppHost::GetWindowDpi(FHwnd);
			FFont = AppHost::CreateScaledFont(L"Segoe UI", 15, dpi, true);
			FListFont = AppHost::CreateScaledFont(L"Segoe UI", 15, dpi, true);
			FSmallFont = AppHost::CreateScaledFont(L"Segoe UI", 13, dpi, true);

			FBtnFolder = ::CreateWindowExW(0, L"BUTTON", L"Folder...",
				WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
				0, 0, 92, 30, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_FOLDER_BTN)),
				AppHost::GetInstance(), nullptr);
			FBtnUp = ::CreateWindowExW(0, L"BUTTON", L"Up",
				WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
				0, 0, 52, 30, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_UP_BTN)),
				AppHost::GetInstance(), nullptr);
			FPathEdit = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
				WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
				0, 0, 400, 28, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_FOLDER_EDIT)),
				AppHost::GetInstance(), nullptr);
			FBtnGo = ::CreateWindowExW(0, L"BUTTON", L"Go",
				WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
				0, 0, 52, 30, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_GO_BTN)),
				AppHost::GetInstance(), nullptr);

			FListView = ::CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, nullptr,
				WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
				LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
				0, 0, 400, 300, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_LIST)),
				AppHost::GetInstance(), nullptr);

			if (FListView != nullptr)
			{
				ListView_SetExtendedListViewStyle(FListView, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

				SHFILEINFOW sfi = {};
				HIMAGELIST himl = reinterpret_cast<HIMAGELIST>(::SHGetFileInfoW(
					L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
					SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES));
				if (himl != nullptr)
				{
					ListView_SetImageList(FListView, himl, LVSIL_SMALL);
				}

				LVCOLUMNW col = {};
				col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;

				col.fmt = LVCFMT_LEFT;
				col.pszText = const_cast<wchar_t *>(L"Name");
				col.cx = AppHost::ScaleDpi(460, dpi);
				ListView_InsertColumn(FListView, 0, &col);

				col.fmt = LVCFMT_LEFT;
				col.pszText = const_cast<wchar_t *>(L"Type");
				col.cx = AppHost::ScaleDpi(135, dpi);
				ListView_InsertColumn(FListView, 1, &col);

				col.fmt = LVCFMT_RIGHT;
				col.pszText = const_cast<wchar_t *>(L"Size");
				col.cx = AppHost::ScaleDpi(90, dpi);
				ListView_InsertColumn(FListView, 2, &col);
			}

			FStatusLabel = ::CreateWindowExW(0, L"STATIC", L"",
				WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS,
				0, 0, 300, 22, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_STATUS)),
				AppHost::GetInstance(), nullptr);
			FChkShowAll = ::CreateWindowExW(0, L"BUTTON", L"Show all files",
				WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
				0, 0, 130, 22, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_SHOW_ALL)),
				AppHost::GetInstance(), nullptr);

			FBtnAttach = ::CreateWindowExW(0, L"BUTTON", L"Attach Disc",
				WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
				0, 0, 145, 36, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_ATTACH)),
				AppHost::GetInstance(), nullptr);
			FBtnCancel = ::CreateWindowExW(0, L"BUTTON", L"Cancel",
				WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
				0, 0, 145, 36, FHwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_D1541_CANCEL)),
				AppHost::GetInstance(), nullptr);

			::SendMessageW(FBtnFolder, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FBtnUp, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FPathEdit, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FBtnGo, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FListView, WM_SETFONT, reinterpret_cast<WPARAM>(FListFont), TRUE);
			::SendMessageW(FStatusLabel, WM_SETFONT, reinterpret_cast<WPARAM>(FSmallFont), TRUE);
			::SendMessageW(FChkShowAll, WM_SETFONT, reinterpret_cast<WPARAM>(FSmallFont), TRUE);
			::SendMessageW(FBtnAttach, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
			::SendMessageW(FBtnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);

			RECT rc = {};
			::GetClientRect(FHwnd, &rc);
			LayoutControls(rc.right - rc.left, rc.bottom - rc.top);
			UpdateSelectionUi();
			return 0;
		}
		case WM_GETMINMAXINFO:
		{
			auto *mmi = reinterpret_cast<MINMAXINFO *>(lParam);
			if (mmi != nullptr)
			{
				const int dpi = AppHost::GetWindowDpi(FHwnd);
				mmi->ptMinTrackSize.x = AppHost::ScaleDpi(520, dpi);
				mmi->ptMinTrackSize.y = AppHost::ScaleDpi(360, dpi);
			}
			return 0;
		}
		case WM_SIZE:
			LayoutControls(LOWORD(lParam), HIWORD(lParam));
			return 0;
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
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND ctrl = reinterpret_cast<HWND>(lParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::SetBkMode(hdc, TRANSPARENT);
			::SetTextColor(hdc, (ctrl == FStatusLabel) ? tc.mutedText : tc.text);
			return reinterpret_cast<LRESULT>(tc.windowBrush);
		}
		case WM_CTLCOLOREDIT:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::SetTextColor(hdc, tc.text);
			::SetBkColor(hdc, tc.surfaceBg);
			return reinterpret_cast<LRESULT>(tc.surfaceBrush);
		}
		case WM_NOTIFY:
		{
			auto *nmh = reinterpret_cast<NMHDR *>(lParam);
			if (nmh != nullptr && nmh->idFrom == IDC_D1541_LIST)
			{
				if (nmh->code == NM_DBLCLK)
				{
					auto *nmia = reinterpret_cast<NMITEMACTIVATE *>(lParam);
					if (nmia != nullptr && nmia->iItem >= 0)
					{
						OnActivateSelected();
					}
					return 0;
				}
				if (nmh->code == LVN_ITEMCHANGED)
				{
					auto *nmlv = reinterpret_cast<NMLISTVIEW *>(lParam);
					if (nmlv != nullptr && (nmlv->uChanged & LVIF_STATE) != 0)
					{
						UpdateSelectionUi();
					}
					return 0;
				}
				if (nmh->code == LVN_KEYDOWN)
				{
					auto *nmkd = reinterpret_cast<NMLVKEYDOWN *>(lParam);
					if (nmkd != nullptr && nmkd->wVKey == VK_BACK)
					{
						OnGoUp();
						return 0;
					}
				}
			}
			break;
		}
		case WM_COMMAND:
		{
			const WORD id = LOWORD(wParam);
			const WORD code = HIWORD(wParam);
			if (id == IDC_D1541_FOLDER_BTN)
			{
				OnPickFolder();
				return 0;
			}
			if (id == IDC_D1541_UP_BTN)
			{
				OnGoUp();
				return 0;
			}
			if (id == IDC_D1541_GO_BTN)
			{
				OnNavigateFromPathEdit();
				return 0;
			}
			if (id == IDC_D1541_SHOW_ALL && code == BN_CLICKED)
			{
				FShowAllFiles = (::SendMessageW(FChkShowAll, BM_GETCHECK, 0, 0) == BST_CHECKED);
				PopulateFiles(FSelectedFolder);
				return 0;
			}
			if (id == IDC_D1541_ATTACH)
			{
				OnActivateSelected();
				return 0;
			}
			if (id == IDC_D1541_CANCEL || id == IDCANCEL)
			{
				SelectedFile.clear();
				FResult = IDCANCEL;
				FDone = true;
				return 0;
			}
			break;
		}
		case WM_CLOSE:
			SelectedFile.clear();
			FResult = IDCANCEL;
			FDone = true;
			return 0;
	}
	return ::DefWindowProcW(FHwnd, msg, wParam, lParam);
}

//    Function DiskDriveDialog::UpdateColumnWidths
//    Function Purpose: Resizes the Name, Type, and Size columns proportionally to fit the ListView client width
//    Function Inputs: listWidth - current ListView pixel width
void DiskDriveDialog::UpdateColumnWidths(int listWidth)
{
	if (FListView == nullptr || listWidth <= 0)
	{
		return;
	}
	const int dpi = AppHost::GetWindowDpi(FHwnd);
	const int sbW = ::GetSystemMetrics(SM_CXVSCROLL);
	const int avail = std::max(180, listWidth - sbW - AppHost::ScaleDpi(6, dpi));
	const int typeW = AppHost::ScaleDpi(135, dpi);
	const int sizeW = AppHost::ScaleDpi(90, dpi);
	const int nameW = std::max(AppHost::ScaleDpi(180, dpi), avail - typeW - sizeW);

	ListView_SetColumnWidth(FListView, 0, nameW);
	ListView_SetColumnWidth(FListView, 1, typeW);
	ListView_SetColumnWidth(FListView, 2, sizeW);
}

//    Function DiskDriveDialog::LayoutControls
//    Function Purpose: Positions and resizes toolbar buttons, path edit box, ListView, status label, checkbox, and action buttons for the client size
//    Function Inputs: width/height - client area dimensions in pixels
void DiskDriveDialog::LayoutControls(int width, int height)
{
	if (width <= 0 || height <= 0)
	{
		return;
	}
	const int dpi = AppHost::GetWindowDpi(FHwnd);
	const int pad = AppHost::ScaleDpi(10, dpi);
	const int gap = AppHost::ScaleDpi(6, dpi);
	const int topH = AppHost::ScaleDpi(48, dpi);
	const int statusH = AppHost::ScaleDpi(28, dpi);
	const int botH = AppHost::ScaleDpi(56, dpi);
	const int btnFolderW = AppHost::ScaleDpi(92, dpi);
	const int btnUpW = AppHost::ScaleDpi(52, dpi);
	const int btnGoW = AppHost::ScaleDpi(52, dpi);
	const int btnTopH = AppHost::ScaleDpi(30, dpi);
	const int editH = AppHost::ScaleDpi(28, dpi);
	const int chkW = AppHost::ScaleDpi(130, dpi);
	const int chkH = AppHost::ScaleDpi(22, dpi);
	const int btnActW = AppHost::ScaleDpi(145, dpi);
	const int btnActH = AppHost::ScaleDpi(36, dpi);

	const int topY = (topH - btnTopH) / 2;
	int x = pad;
	::MoveWindow(FBtnFolder, x, topY, btnFolderW, btnTopH, TRUE);
	x += btnFolderW + gap;
	::MoveWindow(FBtnUp, x, topY, btnUpW, btnTopH, TRUE);
	x += btnUpW + gap;
	const int editW = std::max(80, width - x - gap - btnGoW - pad);
	::MoveWindow(FPathEdit, x, (topH - editH) / 2, editW, editH, TRUE);
	::MoveWindow(FBtnGo, x + editW + gap, topY, btnGoW, btnTopH, TRUE);

	const int listW = std::max(80, width - pad * 2);
	const int listH = std::max(60, height - topH - statusH - botH);
	::MoveWindow(FListView, pad, topH, listW, listH, TRUE);
	UpdateColumnWidths(listW);

	const int statusY = topH + listH + (statusH - chkH) / 2;
	const int statusW = std::max(60, width - pad * 2 - chkW - gap);
	::MoveWindow(FStatusLabel, pad, statusY + AppHost::ScaleDpi(2, dpi), statusW, chkH, TRUE);
	::MoveWindow(FChkShowAll, width - pad - chkW, statusY, chkW, chkH, TRUE);

	const int botY = height - botH + (botH - btnActH) / 2;
	::MoveWindow(FBtnAttach, pad, botY, btnActW, btnActH, TRUE);
	::MoveWindow(FBtnCancel, std::max(pad + btnActW + pad, width - pad - btnActW), botY, btnActW, btnActH, TRUE);
}

//    Function DiskDriveDialog::OnPickFolder
//    Function Purpose: Opens the system folder picker dialog and populates the browser with the chosen folder
void DiskDriveDialog::OnPickFolder()
{
	std::wstring initDir = FSelectedFolder;
	if (initDir.empty())
	{
		std::error_code ec;
		if (std::filesystem::exists(L"E:\\Emulators\\Games\\C64", ec))
		{
			initDir = L"E:\\Emulators\\Games\\C64";
		}
	}
	std::wstring chosen;
	if (AppHost::PickFolderDialog(FHwnd, L"Select a Folder", initDir, chosen))
	{
		PopulateFiles(chosen);
	}
}

//    Function DiskDriveDialog::OnGoUp
//    Function Purpose: Navigates the disk browser up one directory level from FSelectedFolder
void DiskDriveDialog::OnGoUp()
{
	if (FSelectedFolder.empty())
	{
		return;
	}
	std::filesystem::path p = std::filesystem::path(FSelectedFolder).lexically_normal();
	if (p.has_filename() == false && p.has_parent_path())
	{
		// Strip trailing slash so parent_path() moves up one directory
		p = p.parent_path();
	}
	if (p.has_parent_path() && p.parent_path() != p)
	{
		PopulateFiles(p.parent_path().wstring());
	}
}

//    Function DiskDriveDialog::OnNavigateFromPathEdit
//    Function Purpose: Navigates to the directory or selects the .D64/.G64 image typed into the path edit box
//    Error handling: Beeps and shows a status message if the path is empty or does not exist
void DiskDriveDialog::OnNavigateFromPathEdit()
{
	if (FPathEdit == nullptr)
	{
		return;
	}
	const std::wstring typed = TrimPathInput(AppHost::GetWindowTextStr(FPathEdit));
	if (typed.empty())
	{
		::MessageBeep(MB_ICONWARNING);
		if (FStatusLabel != nullptr)
		{
			AppHost::SetWindowTextStr(FStatusLabel, L"Enter a valid folder path.");
		}
		return;
	}

	std::error_code ec;
	const std::filesystem::path p(typed);
	if (std::filesystem::is_directory(p, ec))
	{
		PopulateFiles(p.wstring());
		return;
	}
	if (std::filesystem::is_regular_file(p, ec))
	{
		const std::wstring ext = ToLowerW(p.extension().wstring());
		if (ext == L".d64" || ext == L".g64")
		{
			const std::wstring targetName = ToLowerW(p.filename().wstring());
			PopulateFiles(p.parent_path().wstring());
			if (FListView != nullptr)
			{
				for (size_t i = 0; i < FEntries.size(); i++)
				{
					if (!FEntries[i].isDir && ToLowerW(FEntries[i].name) == targetName)
					{
						const int idx = static_cast<int>(i);
						ListView_SetItemState(FListView, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
						ListView_EnsureVisible(FListView, idx, FALSE);
						UpdateSelectionUi();
						break;
					}
				}
			}
			return;
		}
	}

	::MessageBeep(MB_ICONWARNING);
	if (FStatusLabel != nullptr)
	{
		AppHost::SetWindowTextStr(FStatusLabel, L"Folder not found: " + typed);
	}
}

//    Function DiskDriveDialog::EnsureDefaultFolder
//    Function Purpose: Resolves and populates the initial folder from current selection, mp64.ini, default games path, CWD, or executable directory
void DiskDriveDialog::EnsureDefaultFolder()
{
	std::error_code ec;
	if (!FSelectedFolder.empty() && std::filesystem::is_directory(FSelectedFolder, ec))
	{
		PopulateFiles(FSelectedFolder);
		return;
	}

	const std::wstring saved = AppHost::IniReadString(GetSettingsIniPath(), L"Disk1541", L"LastFolder", L"");
	if (!saved.empty() && std::filesystem::is_directory(saved, ec))
	{
		PopulateFiles(saved);
		return;
	}

	if (std::filesystem::is_directory(L"E:\\Emulators\\Games\\C64", ec))
	{
		PopulateFiles(L"E:\\Emulators\\Games\\C64");
		return;
	}

	const std::filesystem::path cwd = std::filesystem::current_path(ec);
	if (!ec && !cwd.empty() && std::filesystem::is_directory(cwd, ec))
	{
		PopulateFiles(cwd.wstring());
		return;
	}

	const std::filesystem::path exeDir = AppHost::GetExeDir();
	if (!exeDir.empty())
	{
		PopulateFiles(exeDir.wstring());
	}
}

//    Function DiskDriveDialog::PopulateFiles
//    Function Purpose: Scans folderPath for subdirectories and disk images (or all files), sorts them, populates the ListView, and updates status text
//    Function Inputs: folderPath - directory path to enumerate
//    Error handling: Uses std::error_code and skip_permission_denied; displays status notice if folder is missing or empty
void DiskDriveDialog::PopulateFiles(const std::wstring &folderPath)
{
	std::error_code ec;
	std::filesystem::path normPath = std::filesystem::path(folderPath).lexically_normal();
	if (normPath.has_filename() == false && normPath.parent_path() != normPath && normPath.wstring().size() > 3)
	{
		normPath = normPath.parent_path();
	}
	const std::wstring displayPath = normPath.wstring();
	FSelectedFolder = displayPath;
	SelectedFile.clear();
	FEntries.clear();

	if (FPathEdit != nullptr)
	{
		AppHost::SetWindowTextStr(FPathEdit, displayPath);
	}

	const bool validDir = !displayPath.empty() && std::filesystem::is_directory(normPath, ec);
	if (validDir)
	{
		AppHost::IniWriteString(GetSettingsIniPath(), L"Disk1541", L"LastFolder", displayPath);
	}

	if (FBtnUp != nullptr)
	{
		const bool hasParent = validDir && normPath.has_parent_path() && (normPath.parent_path() != normPath);
		::EnableWindow(FBtnUp, hasParent ? TRUE : FALSE);
	}

	if (FListView == nullptr)
	{
		return;
	}

	::SendMessageW(FListView, WM_SETREDRAW, FALSE, 0);
	ListView_DeleteAllItems(FListView);

	size_t dirCount = 0;
	size_t diskCount = 0;
	size_t otherCount = 0;
	int firstDiskIdx = -1;

	if (validDir)
	{
		if (normPath.has_parent_path() && normPath.parent_path() != normPath)
		{
			Entry parentEntry;
			parentEntry.name = L"..";
			parentEntry.fullPath = normPath.parent_path().wstring();
			parentEntry.isDir = true;
			parentEntry.isParent = true;
			FEntries.push_back(parentEntry);
		}

		std::vector<Entry> dirs;
		std::vector<Entry> files;

		for (const auto &entry : std::filesystem::directory_iterator(
			normPath, std::filesystem::directory_options::skip_permission_denied, ec))
		{
			std::error_code entryEc;
			const std::wstring fname = entry.path().filename().wstring();
			if (entry.is_directory(entryEc))
			{
				Entry e;
				e.name = fname;
				e.fullPath = entry.path().wstring();
				e.isDir = true;
				dirs.push_back(std::move(e));
			}
			else if (entry.is_regular_file(entryEc))
			{
				const std::wstring ext = ToLowerW(entry.path().extension().wstring());
				const bool isDisk = (ext == L".d64" || ext == L".g64");
				if (isDisk)
				{
					diskCount++;
				}
				else
				{
					otherCount++;
				}
				if (isDisk || FShowAllFiles)
				{
					Entry e;
					e.name = fname;
					e.fullPath = entry.path().wstring();
					e.isDiskImage = isDisk;
					std::error_code szEc;
					const auto sz = entry.file_size(szEc);
					e.sizeBytes = szEc ? 0ull : static_cast<unsigned long long>(sz);
					files.push_back(std::move(e));
				}
			}
		}

		auto sortByName = [](const Entry &a, const Entry &b) {
			return ToLowerW(a.name) < ToLowerW(b.name);
		};
		std::sort(dirs.begin(), dirs.end(), sortByName);
		std::sort(files.begin(), files.end(), sortByName);

		dirCount = dirs.size();
		for (auto &d : dirs)
		{
			FEntries.push_back(std::move(d));
		}
		for (auto &f : files)
		{
			if (f.isDiskImage && firstDiskIdx < 0)
			{
				firstDiskIdx = static_cast<int>(FEntries.size());
			}
			FEntries.push_back(std::move(f));
		}

		for (size_t i = 0; i < FEntries.size(); i++)
		{
			const Entry &e = FEntries[i];
			LVITEMW item = {};
			item.mask = LVIF_TEXT | LVIF_IMAGE;
			item.iItem = static_cast<int>(i);
			item.iSubItem = 0;
			item.pszText = const_cast<wchar_t *>(e.name.c_str());
			item.iImage = GetShellIconIndex(e.name, e.isDir);
			const int inserted = ListView_InsertItem(FListView, &item);
			if (inserted >= 0)
			{
				const std::wstring typeStr = GetTypeLabel(e.name, e.isDir, e.isParent);
				ListView_SetItemText(FListView, inserted, 1, const_cast<wchar_t *>(typeStr.c_str()));
				if (!e.isDir)
				{
					const std::wstring sizeStr = FormatFileSize(e.sizeBytes);
					ListView_SetItemText(FListView, inserted, 2, const_cast<wchar_t *>(sizeStr.c_str()));
				}
			}
		}

		if (!FEntries.empty())
		{
			const int selIdx = (firstDiskIdx >= 0) ? firstDiskIdx : 0;
			ListView_SetItemState(FListView, selIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
			ListView_EnsureVisible(FListView, selIdx, FALSE);
		}
	}

	::SendMessageW(FListView, WM_SETREDRAW, TRUE, 0);
	::InvalidateRect(FListView, nullptr, TRUE);

	if (FStatusLabel != nullptr)
	{
		std::wstring status;
		if (!validDir)
		{
			status = displayPath.empty() ? L"Select a folder." : (L"Folder not found: " + displayPath);
		}
		else if (dirCount == 0 && diskCount == 0 && otherCount == 0)
		{
			status = L"This folder is empty.";
		}
		else if (FShowAllFiles)
		{
			const size_t totalFiles = diskCount + otherCount;
			status = AppHost::FormatWPrintf(L"%zu folder%s, %zu file%s",
				dirCount, dirCount == 1 ? L"" : L"s",
				totalFiles, totalFiles == 1 ? L"" : L"s");
		}
		else if (diskCount == 0 && otherCount > 0)
		{
			status = AppHost::FormatWPrintf(L"%zu folder%s, 0 disk images (%zu other file%s \u2014 check 'Show all files' to view)",
				dirCount, dirCount == 1 ? L"" : L"s",
				otherCount, otherCount == 1 ? L"" : L"s");
		}
		else
		{
			status = AppHost::FormatWPrintf(L"%zu folder%s, %zu disk image%s",
				dirCount, dirCount == 1 ? L"" : L"s",
				diskCount, diskCount == 1 ? L"" : L"s");
		}
		AppHost::SetWindowTextStr(FStatusLabel, status);
	}

	UpdateSelectionUi();
}

//    Function DiskDriveDialog::UpdateSelectionUi
//    Function Purpose: Updates the primary button text ("Open Folder" / "Attach Disc") and enabled state based on the selected ListView item
void DiskDriveDialog::UpdateSelectionUi()
{
	if (FBtnAttach == nullptr)
	{
		return;
	}
	int sel = -1;
	if (FListView != nullptr)
	{
		sel = ListView_GetNextItem(FListView, -1, LVNI_SELECTED);
	}
	if (sel >= 0 && static_cast<size_t>(sel) < FEntries.size())
	{
		const Entry &e = FEntries[static_cast<size_t>(sel)];
		if (e.isDir)
		{
			AppHost::SetWindowTextStr(FBtnAttach, L"Open Folder");
			::EnableWindow(FBtnAttach, TRUE);
			return;
		}
		if (e.isDiskImage)
		{
			AppHost::SetWindowTextStr(FBtnAttach, L"Attach Disc");
			::EnableWindow(FBtnAttach, TRUE);
			return;
		}
	}
	AppHost::SetWindowTextStr(FBtnAttach, L"Attach Disc");
	::EnableWindow(FBtnAttach, FALSE);
}

//    Function DiskDriveDialog::OnActivateSelected
//    Function Purpose: Opens the selected directory or confirms selection of the selected disk image and closes the modal loop
void DiskDriveDialog::OnActivateSelected()
{
	if (FListView == nullptr)
	{
		return;
	}
	const int sel = ListView_GetNextItem(FListView, -1, LVNI_SELECTED);
	if (sel < 0 || static_cast<size_t>(sel) >= FEntries.size())
	{
		return;
	}
	const Entry e = FEntries[static_cast<size_t>(sel)];
	if (e.isDir)
	{
		PopulateFiles(e.fullPath);
		return;
	}
	if (e.isDiskImage)
	{
		SelectedFile = e.fullPath;
		FResult = IDOK;
		FDone = true;
	}
}

//    Function DiskDriveDialog::ShowModal
//    Function Purpose: Centers and shows the disk browser modally over owner, running a nested message loop until Attach or Cancel
//    Function Inputs: owner - parent window handle to disable while modal
//    Function Output: IDOK if a disk image was selected (stored in SelectedFile), or IDCANCEL
//    Error handling: Creates the window if needed, requests app termination on WM_QUIT, and always re-enables owner on exit
int DiskDriveDialog::ShowModal(HWND owner)
{
	if (FHwnd == nullptr || !::IsWindow(FHwnd))
	{
		Create(owner);
	}
	if (FHwnd == nullptr)
	{
		return IDCANCEL;
	}
	SelectedFile.clear();
	FDone = false;
	FResult = IDCANCEL;

	RECT crc = {};
	::GetClientRect(FHwnd, &crc);
	LayoutControls(crc.right - crc.left, crc.bottom - crc.top);

	// Center over owner
	if (owner != nullptr && ::IsWindow(owner))
	{
		RECT rcO = {}, rcD = {};
		::GetWindowRect(owner, &rcO);
		::GetWindowRect(FHwnd, &rcD);
		const int dw = rcD.right - rcD.left;
		const int dh = rcD.bottom - rcD.top;
		const int x = rcO.left + ((rcO.right - rcO.left) - dw) / 2;
		const int y = rcO.top + ((rcO.bottom - rcO.top) - dh) / 2;
		::SetWindowPos(FHwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
	}

	const bool wasOwnerEnabled = (owner != nullptr && ::IsWindowEnabled(owner));
	if (wasOwnerEnabled)
	{
		::EnableWindow(owner, FALSE);
	}
	AppHost::ApplyWindowTheme(FHwnd);
	::ShowWindow(FHwnd, SW_SHOW);
	::SetForegroundWindow(FHwnd);
	if (FListView != nullptr)
	{
		::SetFocus(FListView);
	}

	MSG msg = {};
	while (!FDone)
	{
		const BOOL gm = ::GetMessageW(&msg, nullptr, 0, 0);
		if (gm <= 0)
		{
			AppHost::RequestTerminate();
			if (gm == 0)
			{
				::PostQuitMessage(static_cast<int>(msg.wParam));
			}
			break;
		}
		if (msg.message == WM_KEYDOWN)
		{
			if (msg.wParam == VK_ESCAPE)
			{
				SelectedFile.clear();
				FResult = IDCANCEL;
				FDone = true;
				break;
			}
			if (msg.wParam == VK_RETURN)
			{
				const HWND focused = ::GetFocus();
				if (focused == FPathEdit)
				{
					OnNavigateFromPathEdit();
					continue;
				}
				if (focused == FListView)
				{
					OnActivateSelected();
					continue;
				}
			}
		}
		if (!::IsDialogMessageW(FHwnd, &msg))
		{
			::TranslateMessage(&msg);
			::DispatchMessageW(&msg);
		}
	}

	::ShowWindow(FHwnd, SW_HIDE);
	if (wasOwnerEnabled)
	{
		::EnableWindow(owner, TRUE);
		::SetForegroundWindow(owner);
	}
	return FResult;
}
//---------------------------------------------------------------------------
namespace
{
//    Function SanitizeDisplayChar
//    Function Purpose: Replaces null bytes (and optionally shifted spaces 0xA0) with ASCII space (0x20) for directory listing display
//    Function Inputs: ch - PETSCII byte; mapA0ToSpace - true to convert 0xA0 padding to space
//    Function Output: Sanitized display character byte
inline unsigned char SanitizeDisplayChar(unsigned char ch, bool mapA0ToSpace)
{
	if (ch == 0x00 || (mapA0ToSpace && ch == 0xA0))
	{
		return 0x20;
	}
	return ch;
}

//    Function UpperAscii
//    Function Purpose: Returns an ASCII-uppercased copy of a string
//    Function Inputs: s - source string
//    Function Output: Uppercased string
std::string UpperAscii(const std::string &s)
{
	std::string out = s;
	for (size_t i = 0; i < out.size(); i++)
	{
		out[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[i])));
	}
	return out;
}

//    Function StripDrivePrefix
//    Function Purpose: Strips optional CBM DOS drive prefixes ("0:", "1:", or ":") from a filename or pattern
//    Function Inputs: s - raw filename/pattern string
//    Function Output: Filename without leading drive specifier
std::string StripDrivePrefix(const std::string &s)
{
	std::string out = s;
	if (out.size() >= 2 && (out[0] == '0' || out[0] == '1') && out[1] == ':')
	{
		out.erase(0, 2);
	}
	else if (!out.empty() && out[0] == ':')
	{
		out.erase(0, 1);
	}
	return out;
}

//    Function ExactPetsciiMatch
//    Function Purpose: Performs an exact byte-for-byte comparison between a D64 directory entry name and a candidate name
//    Function Inputs: entry - D64 directory entry; name - candidate PETSCII filename
//    Function Output: true if lengths (capped at 16) and all bytes match
bool ExactPetsciiMatch(const D64DirEntry &entry, const std::string &name)
{
	int cmpLen = static_cast<int>(std::min<size_t>(name.size(), 16u));
	if (cmpLen != entry.nameLen)
	{
		return false;
	}
	for (int i = 0; i < cmpLen; i++)
	{
		if (static_cast<unsigned char>(name[static_cast<size_t>(i)]) != entry.rawName[i])
		{
			return false;
		}
	}
	return true;
}
} // namespace
//---------------------------------------------------------------------------
//    Function Virtual1541::Virtual1541
//    Function Purpose: Initializes the virtual 1541 drive with device number, idle IEC bus state, and default CBM DOS status string
//    Function Inputs: deviceNumber - IEC bus device number (default 8)
Virtual1541::Virtual1541(unsigned char deviceNumber)
	: FDeviceNumber(deviceNumber),
	  FDevClk(false),
	  FDevData(false),
	  FLastAtn(false),
	  FLastClk(false),
	  FLastData(false),
	  FAtAttention(false),
	  FRecvEoi(false),
	  FOpenPending(false),
	  FTalkEoi(false),
	  FRole(RoleIdle),
	  FBusState(BusIdle),
	  FCurrentSa(0),
	  FBitIndex(0),
	  FReadCount(0),
	  FRecvByte(0),
	  FTalkByte(0),
	  FStatusMsg("73,CBM DOS V2.6 1541,00,00\r"),
	  FDiskMounted(false),
	  FMaxTracks(35),
	  FFreeBlocks(664)
{
	std::memset(FDiskNameRaw, 0xA0, sizeof(FDiskNameRaw));
	std::memset(FDiskIdRaw, 0xA0, sizeof(FDiskIdRaw));
	std::memset(FDosTypeRaw, 0xA0, sizeof(FDosTypeRaw));
}
//---------------------------------------------------------------------------
//    Function Virtual1541::SectorsPerTrack
//    Function Purpose: Returns the number of 256-byte sectors on a given 1-based D64 track (1..40)
//    Function Inputs: track - 1-based track number
//    Function Output: Sector count (21, 19, 18, 17, or 0 if invalid)
int Virtual1541::SectorsPerTrack(int track)
{
	if (track >= 1 && track <= 17)
	{
		return 21;
	}
	if (track >= 18 && track <= 24)
	{
		return 19;
	}
	if (track >= 25 && track <= 30)
	{
		return 18;
	}
	if (track >= 31 && track <= 40)
	{
		return 17;
	}
	return 0;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::SectorOffset
//    Function Purpose: Computes the linear byte offset inside FImageData for a track/sector pair
//    Function Inputs: track - 1-based track number; sector - 0-based sector number
//    Function Output: Byte offset in FImageData, or -1 if out of bounds
//    Error handling: Validates track, sector, and image buffer boundaries
int Virtual1541::SectorOffset(int track, int sector) const
{
	if (track < 1 || track > FMaxTracks)
	{
		return -1;
	}
	int secCount = SectorsPerTrack(track);
	if (sector < 0 || sector >= secCount)
	{
		return -1;
	}
	int linearSector = 0;
	for (int t = 1; t < track; t++)
	{
		linearSector += SectorsPerTrack(t);
	}
	linearSector += sector;
	int byteOffset = linearSector * 256;
	if (byteOffset < 0 || static_cast<size_t>(byteOffset + 256) > FImageData.size())
	{
		return -1;
	}
	return byteOffset;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::ParseD64Locked
//    Function Purpose: Parses D64 image geometry, BAM disk metadata/free block count, and directory chain into FEntries (caller holds FMutex)
//    Function Output: errorOut - error description on failure; returns true if parsed successfully
//    Error handling: Rejects unsupported image sizes, missing BAM sector, and guards against cyclic track/sector links
bool Virtual1541::ParseD64Locked(std::wstring &errorOut)
{
	size_t sz = FImageData.size();
	if (sz == 174848u || sz == 175531u)
	{
		FMaxTracks = 35;
	}
	else if (sz == 196608u || sz == 197376u)
	{
		FMaxTracks = 40;
	}
	else
	{
		errorOut = AppHost::FormatWPrintf(L"Unsupported D64 image size (%u bytes).", static_cast<unsigned int>(sz));
		return false;
	}

	int bamOff = SectorOffset(18, 0);
	if (bamOff < 0)
	{
		errorOut = L"Missing BAM sector (track 18 sector 0).";
		return false;
	}

	std::memcpy(FDiskNameRaw, &FImageData[static_cast<size_t>(bamOff + 0x90)], 16);
	std::memcpy(FDiskIdRaw, &FImageData[static_cast<size_t>(bamOff + 0xA2)], 2);
	std::memcpy(FDosTypeRaw, &FImageData[static_cast<size_t>(bamOff + 0xA5)], 2);

	unsigned int freeSum = 0;
	for (int t = 1; t <= 35; t++)
	{
		if (t == 18)
		{
			continue;
		}
		freeSum += FImageData[static_cast<size_t>(bamOff + 4 * t)];
	}
	FFreeBlocks = static_cast<unsigned short>(std::min(freeSum, 65535u));

	FEntries.clear();
	bool visited[41][22] = {};
	int track = FImageData[static_cast<size_t>(bamOff)];
	int sector = FImageData[static_cast<size_t>(bamOff + 1)];
	if (track == 0)
	{
		track = 18;
		sector = 1;
	}

	while (track >= 1 && track <= FMaxTracks)
	{
		int maxSec = SectorsPerTrack(track);
		if (sector < 0 || sector >= maxSec || visited[track][sector])
		{
			break;
		}
		visited[track][sector] = true;

		int off = SectorOffset(track, sector);
		if (off < 0)
		{
			break;
		}

		for (int e = 0; e < 8; e++)
		{
			size_t eo = static_cast<size_t>(off + e * 32);
			unsigned char ft = FImageData[eo + 2];
			if (ft == 0)
			{
				continue;
			}
			D64DirEntry entry = {};
			entry.fileType = ft;
			entry.startTrack = FImageData[eo + 3];
			entry.startSector = FImageData[eo + 4];
			std::memcpy(entry.rawName, &FImageData[eo + 5], 16);
			int len = 0;
			while (len < 16 && entry.rawName[len] != 0xA0)
			{
				len++;
			}
			entry.nameLen = len;
			entry.blocks = static_cast<unsigned short>(
				FImageData[eo + 30] | (static_cast<unsigned short>(FImageData[eo + 31]) << 8));
			entry.dirEntryOffset = static_cast<int>(eo);
			FEntries.push_back(entry);
		}

		unsigned char nt = FImageData[static_cast<size_t>(off)];
		unsigned char ns = FImageData[static_cast<size_t>(off + 1)];
		if (nt == 0)
		{
			break;
		}
		track = nt;
		sector = ns;
	}

	return true;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::MountImage
//    Function Purpose: Loads a .D64 file from disk into memory and parses it atomically, preserving the prior image if parsing fails
//    Function Inputs: filePath - path to the .D64 image
//    Function Output: errorOut - descriptive error message on failure; returns true on success
//    Error handling: Validates existence, open, size, read completeness, and rolls back prior disk state if ParseD64Locked fails
bool Virtual1541::MountImage(const std::wstring &filePath, std::wstring &errorOut)
{
	errorOut = L"";
	std::error_code ec;
	if (filePath.empty() || !std::filesystem::exists(filePath, ec))
	{
		errorOut = L"Disk image file does not exist.";
		return false;
	}

	std::ifstream in(std::filesystem::path(filePath), std::ios::binary | std::ios::ate);
	if (!in.is_open())
	{
		errorOut = L"Failed to open disk image file.";
		return false;
	}
	const std::streamoff size = in.tellg();
	if (size < 0)
	{
		errorOut = L"Failed to read disk image size.";
		return false;
	}
	in.seekg(0, std::ios::beg);
	std::vector<unsigned char> fileBytes(static_cast<size_t>(size));
	if (size > 0 && !in.read(reinterpret_cast<char *>(fileBytes.data()), size))
	{
		errorOut = L"Failed to read disk image file.";
		return false;
	}

	std::lock_guard<std::mutex> lock(FMutex);
	std::vector<unsigned char> prevImage = std::move(FImageData);
	bool prevMounted = FDiskMounted;
	std::wstring prevPath = FMountedPath;
	int prevMaxTracks = FMaxTracks;
	unsigned short prevFree = FFreeBlocks;
	std::vector<D64DirEntry> prevEntries = std::move(FEntries);
	unsigned char prevName[16];
	unsigned char prevId[2];
	unsigned char prevDos[2];
	std::memcpy(prevName, FDiskNameRaw, sizeof(prevName));
	std::memcpy(prevId, FDiskIdRaw, sizeof(prevId));
	std::memcpy(prevDos, FDosTypeRaw, sizeof(prevDos));

	FImageData = std::move(fileBytes);

	if (!ParseD64Locked(errorOut))
	{
		FImageData = std::move(prevImage);
		FDiskMounted = prevMounted;
		FMountedPath = prevPath;
		FMaxTracks = prevMaxTracks;
		FFreeBlocks = prevFree;
		FEntries = std::move(prevEntries);
		std::memcpy(FDiskNameRaw, prevName, sizeof(FDiskNameRaw));
		std::memcpy(FDiskIdRaw, prevId, sizeof(FDiskIdRaw));
		std::memcpy(FDosTypeRaw, prevDos, sizeof(FDosTypeRaw));
		return false;
	}

	FDiskMounted = true;
	FMountedPath = filePath;
	for (int i = 0; i < 16; i++)
	{
		FChannels[i] = ChannelState();
	}
	FStatusMsg = "73,CBM DOS V2.6 1541,00,00\r";
	return true;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::EjectImage
//    Function Purpose: Unmounts the current D64 image, resets all 16 channels, and sets status to 74 DRIVE NOT READY
void Virtual1541::EjectImage()
{
	std::lock_guard<std::mutex> lock(FMutex);
	FDiskMounted = false;
	FMountedPath = L"";
	FImageData.clear();
	FEntries.clear();
	FFreeBlocks = 0;
	std::memset(FDiskNameRaw, 0xA0, sizeof(FDiskNameRaw));
	std::memset(FDiskIdRaw, 0xA0, sizeof(FDiskIdRaw));
	std::memset(FDosTypeRaw, 0xA0, sizeof(FDosTypeRaw));
	for (int i = 0; i < 16; i++)
	{
		FChannels[i] = ChannelState();
	}
	FStatusMsg = "74,DRIVE NOT READY,00,00\r";
}
//---------------------------------------------------------------------------
bool Virtual1541::IsDiskMounted() const
{
	std::lock_guard<std::mutex> lock(FMutex);
	return FDiskMounted;
}
//---------------------------------------------------------------------------
std::wstring Virtual1541::GetMountedFilePath() const
{
	std::lock_guard<std::mutex> lock(FMutex);
	return FMountedPath;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::GetDiskNameAscii
//    Function Purpose: Converts the 16-byte raw PETSCII disk name to a trimmed printable ASCII string
//    Function Output: Trimmed disk name string
std::string Virtual1541::GetDiskNameAscii() const
{
	std::lock_guard<std::mutex> lock(FMutex);
	char buf[17];
	for (int i = 0; i < 16; i++)
	{
		unsigned char c = FDiskNameRaw[i];
		if (c == 0xA0 || c < 0x20 || c >= 0x7F)
		{
			buf[i] = ' ';
		}
		else
		{
			buf[i] = static_cast<char>(c);
		}
	}
	buf[16] = '\0';
	int len = 16;
	while (len > 0 && buf[len - 1] == ' ')
	{
		buf[--len] = '\0';
	}
	return std::string(buf);
}
//---------------------------------------------------------------------------
int Virtual1541::GetDirectoryEntryCount() const
{
	std::lock_guard<std::mutex> lock(FMutex);
	return static_cast<int>(FEntries.size());
}
//---------------------------------------------------------------------------
unsigned short Virtual1541::GetFreeBlocks() const
{
	std::lock_guard<std::mutex> lock(FMutex);
	return FFreeBlocks;
}
//---------------------------------------------------------------------------
unsigned char Virtual1541::GetDeviceNumber() const
{
	return FDeviceNumber;
}
//---------------------------------------------------------------------------
bool Virtual1541::IsClkLow() const
{
	return FDevClk.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
bool Virtual1541::IsDataLow() const
{
	return FDevData.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
void Virtual1541::SetBusOutputs(bool clkLow, bool dataLow)
{
	FDevClk.store(clkLow, std::memory_order_release);
	FDevData.store(dataLow, std::memory_order_release);
}
//---------------------------------------------------------------------------
//    Function Virtual1541::ResetBus
//    Function Purpose: Resets IEC bus state machine, open channels, pending filename/command buffers, and releases CLK/DATA outputs
void Virtual1541::ResetBus()
{
	std::lock_guard<std::mutex> lock(FMutex);
	FAtAttention = false;
	FRecvEoi = false;
	FOpenPending = false;
	FTalkEoi = false;
	FRole = RoleIdle;
	FBusState = BusIdle;
	FCurrentSa = 0;
	FBitIndex = 0;
	FReadCount = 0;
	FRecvByte = 0;
	FTalkByte = 0;
	FPendingFilename.clear();
	FCommandBuffer.clear();
	for (int i = 0; i < 16; i++)
	{
		FChannels[i] = ChannelState();
	}
	FStatusMsg = FDiskMounted ? "73,CBM DOS V2.6 1541,00,00\r" : "74,DRIVE NOT READY,00,00\r";
	SetBusOutputs(false, false);
}
//---------------------------------------------------------------------------
//    Function Virtual1541::InitBusLines
//    Function Purpose: Initializes cached C64 ATN/CLK/DATA line states and resets the IEC protocol and channels
//    Function Inputs: c64Atn/c64Clk/c64Data - initial C64 IEC bus line states
void Virtual1541::InitBusLines(bool c64Atn, bool c64Clk, bool c64Data)
{
	std::lock_guard<std::mutex> lock(FMutex);
	FLastAtn = c64Atn;
	FLastClk = c64Clk;
	FLastData = c64Data;
	FAtAttention = false;
	FRecvEoi = false;
	FOpenPending = false;
	FTalkEoi = false;
	FRole = RoleIdle;
	FBusState = BusIdle;
	FCurrentSa = 0;
	FBitIndex = 0;
	FReadCount = 0;
	FRecvByte = 0;
	FTalkByte = 0;
	FPendingFilename.clear();
	FCommandBuffer.clear();
	for (int i = 0; i < 16; i++)
	{
		FChannels[i] = ChannelState();
	}
	FStatusMsg = FDiskMounted ? "73,CBM DOS V2.6 1541,00,00\r" : "74,DRIVE NOT READY,00,00\r";
	SetBusOutputs(false, false);
}
//---------------------------------------------------------------------------
//    Function Virtual1541::MatchPetsciiWildcard
//    Function Purpose: Matches a raw PETSCII filename against a CBM DOS pattern supporting '*' and '?' wildcards
//    Function Inputs: rawName - entry PETSCII bytes; nameLen - length of rawName; pattern - wildcard pattern
//    Function Output: true if the filename matches pattern
bool Virtual1541::MatchPetsciiWildcard(const unsigned char *rawName, int nameLen, const std::string &pattern)
{
	size_t pi = 0;
	int ni = 0;
	while (pi < pattern.size())
	{
		unsigned char pc = static_cast<unsigned char>(pattern[pi]);
		if (pc == '*')
		{
			return true;
		}
		if (ni >= nameLen)
		{
			return false;
		}
		if (pc != '?' && pc != rawName[ni])
		{
			return false;
		}
		pi++;
		ni++;
	}
	return ni == nameLen;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::BuildDirectoryProgramLocked
//    Function Purpose: Synthesizes a BASIC-loadable "$"" directory program listing (load address $0401) matching pattern (caller holds FMutex)
//    Function Inputs: pattern - optional wildcard filter (empty lists all entries)
//    Function Output: Byte vector containing the formatted directory PRG stream
std::vector<unsigned char> Virtual1541::BuildDirectoryProgramLocked(const std::string &pattern) const
{
	std::vector<unsigned char> out;
	out.reserve(512);

	// Authentic 1541 directory load address ($0401): LOAD "$",8 relocates to BASIC ($0801),
	// whereas LOAD "$",8,1 loads directly to $0401 (C64 screen memory).
	out.push_back(0x01);
	out.push_back(0x04);

	// Header line: link ($0101), line 0 ($0000), RVS ON, "DISK NAME       " ID DOS
	out.push_back(0x01);
	out.push_back(0x01);
	out.push_back(0x00);
	out.push_back(0x00);
	out.push_back(0x12);
	out.push_back(0x22);
	for (int i = 0; i < 16; i++)
	{
		out.push_back(SanitizeDisplayChar(FDiskNameRaw[i], true));
	}
	out.push_back(0x22);
	out.push_back(0x20);
	out.push_back(SanitizeDisplayChar(FDiskIdRaw[0], true));
	out.push_back(SanitizeDisplayChar(FDiskIdRaw[1], true));
	out.push_back(0x20);
	out.push_back(SanitizeDisplayChar(FDosTypeRaw[0], true));
	out.push_back(SanitizeDisplayChar(FDosTypeRaw[1], true));
	out.push_back(0x00);

	static const char kTypeNames[5][4] = { "DEL", "SEQ", "PRG", "USR", "REL" };
	for (size_t i = 0; i < FEntries.size(); i++)
	{
		const D64DirEntry &entry = FEntries[i];
		if (!pattern.empty() && !MatchPetsciiWildcard(entry.rawName, entry.nameLen, pattern))
		{
			continue;
		}

		out.push_back(0x01);
		out.push_back(0x01);
		out.push_back(static_cast<unsigned char>(entry.blocks & 0xFF));
		out.push_back(static_cast<unsigned char>((entry.blocks >> 8) & 0xFF));

		int spaces = 0;
		if (entry.blocks < 10)
		{
			spaces = 3;
		}
		else if (entry.blocks < 100)
		{
			spaces = 2;
		}
		else if (entry.blocks < 1000)
		{
			spaces = 1;
		}
		for (int s = 0; s < spaces; s++)
		{
			out.push_back(0x20);
		}

		out.push_back(0x22);
		for (int c = 0; c < entry.nameLen; c++)
		{
			out.push_back(SanitizeDisplayChar(entry.rawName[c], false));
		}
		out.push_back(0x22);
		for (int p = entry.nameLen; p < 16; p++)
		{
			out.push_back(0x20);
		}

		out.push_back((entry.fileType & 0x80) == 0 ? '*' : ' ');
		unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
		const char *typeStr = (kind < 5) ? kTypeNames[kind] : "???";
		out.push_back(static_cast<unsigned char>(typeStr[0]));
		out.push_back(static_cast<unsigned char>(typeStr[1]));
		out.push_back(static_cast<unsigned char>(typeStr[2]));
		out.push_back((entry.fileType & 0x40) != 0 ? '<' : ' ');
		out.push_back(0x00);
	}

	// Footer line: link ($0101), free blocks, "BLOCKS FREE."
	out.push_back(0x01);
	out.push_back(0x01);
	out.push_back(static_cast<unsigned char>(FFreeBlocks & 0xFF));
	out.push_back(static_cast<unsigned char>((FFreeBlocks >> 8) & 0xFF));
	static const char kBlocksFree[] = "BLOCKS FREE.";
	for (size_t i = 0; i < sizeof(kBlocksFree) - 1; i++)
	{
		out.push_back(static_cast<unsigned char>(kBlocksFree[i]));
	}
	out.push_back(0x00);

	// End of BASIC program marker
	out.push_back(0x00);
	out.push_back(0x00);
	return out;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::ReadFileChainLocked
//    Function Purpose: Follows track/sector links starting at startTrack/startSector to extract a file's payload bytes (caller holds FMutex)
//    Function Inputs: startTrack/startSector - starting sector of the file chain
//    Function Output: Concatenated file payload bytes
//    Error handling: Stops safely on out-of-range sectors or cyclic links
std::vector<unsigned char> Virtual1541::ReadFileChainLocked(unsigned char startTrack, unsigned char startSector) const
{
	std::vector<unsigned char> data;
	bool visited[41][22] = {};
	int track = startTrack;
	int sector = startSector;

	while (track >= 1 && track <= FMaxTracks)
	{
		int maxSec = SectorsPerTrack(track);
		if (sector < 0 || sector >= maxSec || visited[track][sector])
		{
			break;
		}
		visited[track][sector] = true;

		int off = SectorOffset(track, sector);
		if (off < 0)
		{
			break;
		}

		unsigned char nt = FImageData[static_cast<size_t>(off)];
		unsigned char ns = FImageData[static_cast<size_t>(off + 1)];
		if (nt != 0)
		{
			data.insert(
				data.end(),
				FImageData.begin() + off + 2,
				FImageData.begin() + off + 256);
			track = nt;
			sector = ns;
		}
		else
		{
			int count = (ns >= 2) ? (static_cast<int>(ns) - 1) : 0;
			data.insert(
				data.end(),
				FImageData.begin() + off + 2,
				FImageData.begin() + off + 2 + count);
			break;
		}
	}
	return data;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::IsSectorFreeLocked
//    Function Purpose: Checks the D64 Block Availability Map (track 18 sector 0) to test whether a sector is free (caller holds FMutex)
//    Function Inputs: track/sector - target sector coordinates
//    Function Output: true if the sector is marked free in the BAM
//    Error handling: Returns false for invalid track/sector or missing BAM
bool Virtual1541::IsSectorFreeLocked(int track, int sector) const
{
	if (track < 1 || track > 35)
	{
		return false;
	}
	int maxSec = SectorsPerTrack(track);
	if (sector < 0 || sector >= maxSec)
	{
		return false;
	}
	int bamOff = SectorOffset(18, 0);
	if (bamOff < 0)
	{
		return false;
	}
	size_t bamEntry = static_cast<size_t>(bamOff + 4 * track);
	size_t byteIdx = bamEntry + 1u + static_cast<size_t>(sector / 8);
	unsigned char mask = static_cast<unsigned char>(1u << (sector % 8));
	return (FImageData[byteIdx] & mask) != 0;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::SetSectorAllocatedLocked
//    Function Purpose: Marks a sector allocated or free in the D64 BAM bitmap and updates the track free-sector counter (caller holds FMutex)
//    Function Inputs: track/sector - target sector; allocated - true to allocate, false to free
void Virtual1541::SetSectorAllocatedLocked(int track, int sector, bool allocated)
{
	if (track < 1 || track > 35)
	{
		return;
	}
	int maxSec = SectorsPerTrack(track);
	if (sector < 0 || sector >= maxSec)
	{
		return;
	}
	int bamOff = SectorOffset(18, 0);
	if (bamOff < 0)
	{
		return;
	}
	size_t bamEntry = static_cast<size_t>(bamOff + 4 * track);
	size_t byteIdx = bamEntry + 1u + static_cast<size_t>(sector / 8);
	unsigned char mask = static_cast<unsigned char>(1u << (sector % 8));
	bool wasFree = (FImageData[byteIdx] & mask) != 0;
	if (allocated && wasFree)
	{
		FImageData[byteIdx] = static_cast<unsigned char>(FImageData[byteIdx] & ~mask);
		if (FImageData[bamEntry] > 0)
		{
			FImageData[bamEntry] = static_cast<unsigned char>(FImageData[bamEntry] - 1);
		}
	}
	else if (!allocated && !wasFree)
	{
		FImageData[byteIdx] = static_cast<unsigned char>(FImageData[byteIdx] | mask);
		FImageData[bamEntry] = static_cast<unsigned char>(FImageData[bamEntry] + 1);
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::AllocateDataSectorLocked
//    Function Purpose: Finds and allocates the next free data sector using 1541 interleave (+10) or expanding outward from track 18 (caller holds FMutex)
//    Function Inputs: lastTrack/lastSector - previous allocation hint (updated on success)
//    Function Output: outTrack/outSector - allocated coordinates; returns true if a sector was allocated
bool Virtual1541::AllocateDataSectorLocked(int &lastTrack, int &lastSector, int &outTrack, int &outSector)
{
	int bamOff = SectorOffset(18, 0);
	if (bamOff < 0)
	{
		return false;
	}

	auto tryTrack = [&](int track, int startSec) -> bool
	{
		if (track < 1 || track > 35 || track == 18)
		{
			return false;
		}
		if (FImageData[static_cast<size_t>(bamOff + 4 * track)] == 0)
		{
			return false;
		}
		int maxSec = SectorsPerTrack(track);
		for (int i = 0; i < maxSec; i++)
		{
			int s = (startSec + i) % maxSec;
			if (IsSectorFreeLocked(track, s))
			{
				SetSectorAllocatedLocked(track, s, true);
				outTrack = track;
				outSector = s;
				lastTrack = track;
				lastSector = s;
				return true;
			}
		}
		return false;
	};

	if (lastTrack >= 1 && lastTrack <= 35 && lastTrack != 18)
	{
		int maxSec = SectorsPerTrack(lastTrack);
		if (tryTrack(lastTrack, (lastSector + 10) % maxSec))
		{
			return true;
		}
	}

	for (int dist = 1; dist <= 17; dist++)
	{
		if (18 - dist >= 1 && tryTrack(18 - dist, 0))
		{
			return true;
		}
		if (18 + dist <= 35 && tryTrack(18 + dist, 0))
		{
			return true;
		}
	}
	return false;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::FreeFileChainLocked
//    Function Purpose: Walks a file's track/sector chain and marks every sector free in the BAM (caller holds FMutex)
//    Function Inputs: startTrack/startSector - first sector of the chain to free
//    Error handling: Guards against out-of-range sectors and link cycles
void Virtual1541::FreeFileChainLocked(unsigned char startTrack, unsigned char startSector)
{
	bool visited[41][22] = {};
	int track = startTrack;
	int sector = startSector;
	while (track >= 1 && track <= 35 && track <= FMaxTracks)
	{
		int maxSec = SectorsPerTrack(track);
		if (sector < 0 || sector >= maxSec || visited[track][sector])
		{
			break;
		}
		visited[track][sector] = true;

		int off = SectorOffset(track, sector);
		if (off < 0)
		{
			break;
		}
		unsigned char nt = FImageData[static_cast<size_t>(off)];
		unsigned char ns = FImageData[static_cast<size_t>(off + 1)];
		SetSectorAllocatedLocked(track, sector, false);
		if (nt == 0)
		{
			break;
		}
		track = nt;
		sector = ns;
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::FindOrAllocDirSlotLocked
//    Function Purpose: Finds a free 32-byte directory entry slot on track 18, allocating and linking a new directory sector if needed (caller holds FMutex)
//    Function Output: Byte offset in FImageData of the free entry slot, or -1 if directory is full
int Virtual1541::FindOrAllocDirSlotLocked()
{
	int bamOff = SectorOffset(18, 0);
	if (bamOff < 0)
	{
		return -1;
	}

	int lastOff = -1;
	int lastSec = 0;
	bool visited[41][22] = {};
	int track = FImageData[static_cast<size_t>(bamOff)];
	int sector = FImageData[static_cast<size_t>(bamOff + 1)];

	while (track == 18 && sector >= 1 && sector < 19 && !visited[track][sector])
	{
		visited[track][sector] = true;
		int off = SectorOffset(track, sector);
		if (off < 0)
		{
			break;
		}
		for (int e = 0; e < 8; e++)
		{
			if (FImageData[static_cast<size_t>(off + e * 32 + 2)] == 0x00)
			{
				return off + e * 32;
			}
		}
		lastOff = off;
		lastSec = sector;
		unsigned char nt = FImageData[static_cast<size_t>(off)];
		unsigned char ns = FImageData[static_cast<size_t>(off + 1)];
		if (nt == 0)
		{
			break;
		}
		track = nt;
		sector = ns;
	}

	for (int step = 0; step < 19; step++)
	{
		int cand = (lastSec + 3 + step) % 19;
		if (cand == 0 || !IsSectorFreeLocked(18, cand))
		{
			continue;
		}
		int newOff = SectorOffset(18, cand);
		if (newOff < 0)
		{
			continue;
		}
		SetSectorAllocatedLocked(18, cand, true);
		std::memset(&FImageData[static_cast<size_t>(newOff)], 0, 256);
		FImageData[static_cast<size_t>(newOff)] = 0x00;
		FImageData[static_cast<size_t>(newOff + 1)] = 0xFF;
		if (lastOff >= 0)
		{
			FImageData[static_cast<size_t>(lastOff)] = 18;
			FImageData[static_cast<size_t>(lastOff + 1)] = static_cast<unsigned char>(cand);
		}
		else
		{
			FImageData[static_cast<size_t>(bamOff)] = 18;
			FImageData[static_cast<size_t>(bamOff + 1)] = static_cast<unsigned char>(cand);
		}
		return newOff;
	}
	return -1;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::SaveImageToDiskLocked
//    Function Purpose: Writes the in-memory FImageData back to the mounted .D64 file on disk (caller holds FMutex)
//    Function Output: errorOut - error description on failure; returns true on success
//    Error handling: Checks empty path/buffer, stream open, and write status
bool Virtual1541::SaveImageToDiskLocked(std::wstring &errorOut) const
{
	errorOut = L"";
	if (FMountedPath.empty() || FImageData.empty())
	{
		errorOut = L"No mounted disk path.";
		return false;
	}
	std::ofstream out(std::filesystem::path(FMountedPath), std::ios::binary | std::ios::trunc);
	if (!out.is_open())
	{
		errorOut = L"Unable to open disk image for writing.";
		return false;
	}
	out.write(reinterpret_cast<const char *>(FImageData.data()), static_cast<std::streamsize>(FImageData.size()));
	if (!out.good())
	{
		errorOut = L"Failed to write disk image to disk.";
		return false;
	}
	return true;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::CommitWriteChannelLocked
//    Function Purpose: Writes a buffered write-channel file into the D64 image (handling @: replace), updates directory/BAM, and saves to disk (caller holds FMutex)
//    Function Inputs: ch - open write ChannelState
//    Function Output: logMsg - status log message; returns true if saved successfully
//    Error handling: Backs up FImageData and rolls back on disk full, directory full, file exists, or write-protect errors
bool Virtual1541::CommitWriteChannelLocked(ChannelState &ch, std::string &logMsg)
{
	if (!FDiskMounted)
	{
		FStatusMsg = "74,DRIVE NOT READY,00,00\r";
		logMsg = "1541 SAVE failed: no disk mounted";
		return false;
	}

	std::vector<unsigned char> backup = FImageData;
	int targetDirOffset = -1;

	for (size_t i = 0; i < FEntries.size(); i++)
	{
		const D64DirEntry &entry = FEntries[i];
		unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
		if (kind == 0)
		{
			continue;
		}
		if (ExactPetsciiMatch(entry, ch.filename))
		{
			if (!ch.replaceExisting)
			{
				FStatusMsg = "63,FILE EXISTS,00,00\r";
				logMsg = AppHost::FormatPrintf("1541 SAVE rejected (file exists): \"%s\"", ch.filename.c_str());
				return false;
			}
			targetDirOffset = entry.dirEntryOffset;
			FreeFileChainLocked(entry.startTrack, entry.startSector);
			break;
		}
	}

	size_t total = ch.buffer.size();
	size_t numSectors = (total == 0) ? 1u : ((total + 253u) / 254u);
	std::vector<std::pair<int, int> > chain;
	chain.reserve(numSectors);

	int lastTrack = 0;
	int lastSector = 0;
	for (size_t i = 0; i < numSectors; i++)
	{
		int outT = 0;
		int outS = 0;
		if (!AllocateDataSectorLocked(lastTrack, lastSector, outT, outS))
		{
			FImageData = std::move(backup);
			std::wstring dummy;
			ParseD64Locked(dummy);
			FStatusMsg = "72,DISK FULL,00,00\r";
			logMsg = AppHost::FormatPrintf("1541 SAVE failed (disk full): \"%s\"", ch.filename.c_str());
			return false;
		}
		chain.push_back(std::make_pair(outT, outS));
	}

	for (size_t i = 0; i < numSectors; i++)
	{
		int off = SectorOffset(chain[i].first, chain[i].second);
		if (off < 0)
		{
			FImageData = std::move(backup);
			std::wstring dummy;
			ParseD64Locked(dummy);
			FStatusMsg = "72,DISK FULL,00,00\r";
			return false;
		}
		size_t uoff = static_cast<size_t>(off);
		if (i + 1 < numSectors)
		{
			FImageData[uoff] = static_cast<unsigned char>(chain[i + 1].first);
			FImageData[uoff + 1] = static_cast<unsigned char>(chain[i + 1].second);
			std::memcpy(&FImageData[uoff + 2], &ch.buffer[i * 254u], 254u);
		}
		else
		{
			std::memset(&FImageData[uoff], 0, 256);
			size_t rem = (total == 0) ? 0u : (total - i * 254u);
			FImageData[uoff] = 0x00;
			FImageData[uoff + 1] = static_cast<unsigned char>(rem + 1u);
			if (rem > 0)
			{
				std::memcpy(&FImageData[uoff + 2], &ch.buffer[i * 254u], rem);
			}
		}
	}

	if (targetDirOffset < 0)
	{
		targetDirOffset = FindOrAllocDirSlotLocked();
	}
	if (targetDirOffset < 0)
	{
		FImageData = std::move(backup);
		std::wstring dummy;
		ParseD64Locked(dummy);
		FStatusMsg = "72,DISK FULL,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 SAVE failed (directory full): \"%s\"", ch.filename.c_str());
		return false;
	}

	size_t eo = static_cast<size_t>(targetDirOffset);
	// Preserve bytes +0 and +1 (slot 0 carries the directory sector chain link).
	FImageData[eo + 2] = ch.fileType;
	FImageData[eo + 3] = static_cast<unsigned char>(chain[0].first);
	FImageData[eo + 4] = static_cast<unsigned char>(chain[0].second);
	std::memset(&FImageData[eo + 5], 0xA0, 16);
	size_t copyLen = std::min<size_t>(ch.filename.size(), 16u);
	if (copyLen > 0)
	{
		std::memcpy(&FImageData[eo + 5], ch.filename.data(), copyLen);
	}
	std::memset(&FImageData[eo + 21], 0, 9);
	unsigned short blk = static_cast<unsigned short>(std::min<size_t>(numSectors, 65535u));
	FImageData[eo + 30] = static_cast<unsigned char>(blk & 0xFF);
	FImageData[eo + 31] = static_cast<unsigned char>((blk >> 8) & 0xFF);

	std::wstring saveErr;
	if (!SaveImageToDiskLocked(saveErr))
	{
		FImageData = std::move(backup);
		std::wstring dummy;
		ParseD64Locked(dummy);
		FStatusMsg = "26,WRITE PROTECT ON,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 SAVE write failed for \"%s\": %s",
			ch.filename.c_str(), AppHost::ToUtf8(saveErr).c_str());
		return false;
	}

	std::wstring dummy;
	ParseD64Locked(dummy);
	FStatusMsg = "00, OK,00,00\r";
	logMsg = AppHost::FormatPrintf("1541 SAVED \"%s\" (%u bytes, %u blocks) -> %s",
		ch.filename.c_str(),
		static_cast<unsigned int>(total),
		static_cast<unsigned int>(blk),
		std::filesystem::path(FMountedPath).filename().string().c_str());
	return true;
}
//---------------------------------------------------------------------------
//    Function Virtual1541::ScratchFilesLocked
//    Function Purpose: Implements CBM DOS SCRATCH (S:): frees chains and marks matching unlocked directory entries deleted, then persists to disk (caller holds FMutex)
//    Function Inputs: pattern - wildcard filename pattern
//    Function Output: logMsg - operation log message
//    Error handling: Sets DOS error status and rolls back image on write failure
void Virtual1541::ScratchFilesLocked(const std::string &pattern, std::string &logMsg)
{
	if (!FDiskMounted)
	{
		FStatusMsg = "74,DRIVE NOT READY,00,00\r";
		logMsg = "1541 SCRATCH failed: no disk mounted";
		return;
	}

	std::string pat = StripDrivePrefix(pattern);
	if (pat.empty())
	{
		FStatusMsg = "34,SYNTAX ERROR,00,00\r";
		return;
	}

	std::vector<unsigned char> backup = FImageData;
	int scratched = 0;
	for (size_t i = 0; i < FEntries.size(); i++)
	{
		const D64DirEntry &entry = FEntries[i];
		unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
		if (kind == 0 || (entry.fileType & 0x40) != 0)
		{
			continue;
		}
		if (MatchPetsciiWildcard(entry.rawName, entry.nameLen, pat))
		{
			FreeFileChainLocked(entry.startTrack, entry.startSector);
			if (entry.dirEntryOffset >= 0 &&
			    static_cast<size_t>(entry.dirEntryOffset + 2) < FImageData.size())
			{
				FImageData[static_cast<size_t>(entry.dirEntryOffset + 2)] = 0x00;
			}
			scratched++;
		}
	}

	if (scratched > 0)
	{
		std::wstring saveErr;
		if (!SaveImageToDiskLocked(saveErr))
		{
			FImageData = std::move(backup);
			std::wstring dummy;
			ParseD64Locked(dummy);
			FStatusMsg = "26,WRITE PROTECT ON,00,00\r";
			logMsg = AppHost::FormatPrintf("1541 SCRATCH write failed: %s", AppHost::ToUtf8(saveErr).c_str());
			return;
		}
		std::wstring dummy;
		ParseD64Locked(dummy);
	}

	char statusBuf[48];
	std::snprintf(statusBuf, sizeof(statusBuf), "01,FILES SCRATCHED,%02d,00\r", scratched);
	FStatusMsg = statusBuf;
	logMsg = AppHost::FormatPrintf("1541 SCRATCH \"%s\" -> %d file(s)", pat.c_str(), scratched);
}
//---------------------------------------------------------------------------
//    Function Virtual1541::RenameFileLocked
//    Function Purpose: Implements CBM DOS RENAME (R:new=old): validates names, updates directory entry bytes, and persists to disk (caller holds FMutex)
//    Function Inputs: spec - "new=old" rename specification string
//    Function Output: logMsg - operation log message
//    Error handling: Rejects syntax errors, wildcards, existing targets, missing sources, and rolls back on disk write error
void Virtual1541::RenameFileLocked(const std::string &spec, std::string &logMsg)
{
	if (!FDiskMounted)
	{
		FStatusMsg = "74,DRIVE NOT READY,00,00\r";
		logMsg = "1541 RENAME failed: no disk mounted";
		return;
	}

	size_t eq = spec.find('=');
	if (eq == std::string::npos)
	{
		FStatusMsg = "34,SYNTAX ERROR,00,00\r";
		return;
	}
	std::string newName = StripDrivePrefix(spec.substr(0, eq));
	std::string oldName = StripDrivePrefix(spec.substr(eq + 1));
	if (newName.empty() || oldName.empty() || newName.size() > 16 ||
	    newName.find('*') != std::string::npos || newName.find('?') != std::string::npos ||
	    oldName.find('*') != std::string::npos || oldName.find('?') != std::string::npos)
	{
		FStatusMsg = "33,SYNTAX ERROR,00,00\r";
		return;
	}

	const D64DirEntry *target = nullptr;
	for (size_t i = 0; i < FEntries.size(); i++)
	{
		const D64DirEntry &entry = FEntries[i];
		unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
		if (kind == 0)
		{
			continue;
		}
		if (ExactPetsciiMatch(entry, newName))
		{
			FStatusMsg = "63,FILE EXISTS,00,00\r";
			return;
		}
		if (target == nullptr && ExactPetsciiMatch(entry, oldName))
		{
			target = &entry;
		}
	}

	if (target == nullptr || target->dirEntryOffset < 0)
	{
		FStatusMsg = "62, FILE NOT FOUND,00,00\r";
		return;
	}

	std::vector<unsigned char> backup = FImageData;
	size_t eo = static_cast<size_t>(target->dirEntryOffset);
	std::memset(&FImageData[eo + 5], 0xA0, 16);
	std::memcpy(&FImageData[eo + 5], newName.data(), newName.size());

	std::wstring saveErr;
	if (!SaveImageToDiskLocked(saveErr))
	{
		FImageData = std::move(backup);
		std::wstring dummy;
		ParseD64Locked(dummy);
		FStatusMsg = "26,WRITE PROTECT ON,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 RENAME write failed: %s", AppHost::ToUtf8(saveErr).c_str());
		return;
	}

	std::wstring dummy;
	ParseD64Locked(dummy);
	FStatusMsg = "00, OK,00,00\r";
	logMsg = AppHost::FormatPrintf("1541 RENAME \"%s\" -> \"%s\"", oldName.c_str(), newName.c_str());
}
//---------------------------------------------------------------------------
//    Function Virtual1541::ExecuteCommandLocked
//    Function Purpose: Parses and dispatches CBM DOS command channel 15 commands (I, UI/UJ, S/SCRATCH, R/RENAME) (caller holds FMutex)
//    Function Inputs: cmd - raw command string received on channel 15
//    Function Output: logMsg - receives command execution log message
void Virtual1541::ExecuteCommandLocked(const std::string &cmd, std::string &logMsg)
{
	std::string trimmed = cmd;
	while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == '\n'))
	{
		trimmed.pop_back();
	}
	if (trimmed.empty())
	{
		return;
	}

	std::string up = UpperAscii(trimmed);
	size_t colon = up.find(':');
	std::string verb = (colon != std::string::npos) ? up.substr(0, colon) : up;

	if (up[0] == 'I' && colon == std::string::npos)
	{
		if (FDiskMounted)
		{
			std::wstring dummy;
			ParseD64Locked(dummy);
			FStatusMsg = "00, OK,00,00\r";
		}
		else
		{
			FStatusMsg = "74,DRIVE NOT READY,00,00\r";
		}
	}
	else if (up.rfind("UI", 0) == 0 || up.rfind("UJ", 0) == 0)
	{
		FStatusMsg = FDiskMounted ? "73,CBM DOS V2.6 1541,00,00\r" : "74,DRIVE NOT READY,00,00\r";
	}
	else if (colon != std::string::npos &&
	         (verb == "S" || verb == "S0" || verb == "S1" ||
	          verb == "SCRATCH" || verb == "SCRATCH0" || verb == "SCRATCH1"))
	{
		ScratchFilesLocked(trimmed.substr(colon + 1), logMsg);
	}
	else if (colon != std::string::npos &&
	         (verb == "R" || verb == "R0" || verb == "R1" ||
	          verb == "RENAME" || verb == "RENAME0" || verb == "RENAME1"))
	{
		RenameFileLocked(trimmed.substr(colon + 1), logMsg);
	}
	else
	{
		FStatusMsg = "31,SYNTAX ERROR,00,00\r";
	}
	FChannels[15].buffer.clear();
	FChannels[15].pos = 0;
	if (logMsg.empty())
	{
		logMsg = AppHost::FormatPrintf("1541 CMD: \"%s\" -> %s", trimmed.c_str(), FStatusMsg.c_str());
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::OpenChannelLocked
//    Function Purpose: Opens a CBM DOS channel (command ch15, directory "$", write/save channel, or file read channel) and sets DOS status (caller holds FMutex)
//    Function Inputs: sa - secondary address (0..15); rawName - filename/command string
//    Function Output: logMsg - receives open/error log message
//    Error handling: Sets appropriate 1541 DOS errors (74, 33, 63, 62) on invalid state, syntax, duplicate, or missing files
void Virtual1541::OpenChannelLocked(int sa, const std::string &rawName, std::string &logMsg)
{
	if (sa < 0 || sa > 15)
	{
		return;
	}
	if (sa == 15)
	{
		FChannels[15] = ChannelState();
		FChannels[15].open = true;
		if (!rawName.empty())
		{
			ExecuteCommandLocked(rawName, logMsg);
		}
		return;
	}

	FChannels[sa] = ChannelState();

	if (!FDiskMounted)
	{
		FStatusMsg = "74,DRIVE NOT READY,00,00\r";
		logMsg = "1541 OPEN failed: no disk mounted";
		return;
	}

	std::string work = rawName;
	bool replaceMode = (!work.empty() && work[0] == '@');
	if (replaceMode)
	{
		work.erase(0, 1);
	}
	work = StripDrivePrefix(work);

	if (sa != 1 && !work.empty() && work[0] == '$')
	{
		std::string pattern;
		size_t colon = work.find(':');
		if (colon != std::string::npos)
		{
			pattern = work.substr(colon + 1);
		}
		else if (work != "$" && work != "$0" && work != "$1")
		{
			pattern = work.substr(1);
		}
		FChannels[sa].buffer = BuildDirectoryProgramLocked(pattern);
		FChannels[sa].pos = 0;
		FChannels[sa].open = true;
		FStatusMsg = "00, OK,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 OPEN ch%d: directory \"%s\" (%u bytes)",
			sa, rawName.c_str(), static_cast<unsigned int>(FChannels[sa].buffer.size()));
		return;
	}

	// Parse optional ",TYPE,MODE" suffix
	std::string namePart = work;
	int explicitType = -1;
	bool writeMode = (sa == 1);
	size_t comma1 = work.find(',');
	if (comma1 != std::string::npos)
	{
		namePart = work.substr(0, comma1);
		std::string rest = work.substr(comma1 + 1);
		size_t comma2 = rest.find(',');
		std::string tok1 = UpperAscii(comma2 != std::string::npos ? rest.substr(0, comma2) : rest);
		std::string tok2 = UpperAscii(comma2 != std::string::npos ? rest.substr(comma2 + 1) : std::string());

		auto parseToken = [&](const std::string &tok)
		{
			if (tok.empty())
			{
				return;
			}
			if (tok == "W" || tok == "WRITE" || tok == "A" || tok == "APPEND")
			{
				writeMode = true;
			}
			else if (tok == "P" || tok == "PRG")
			{
				explicitType = 2;
			}
			else if (tok == "S" || tok == "SEQ")
			{
				explicitType = 1;
			}
			else if (tok == "U" || tok == "USR")
			{
				explicitType = 3;
			}
			else if (tok == "L" || tok == "REL")
			{
				explicitType = 4;
			}
		};
		parseToken(tok1);
		parseToken(tok2);
	}

	if (writeMode)
	{
		if (namePart.empty() ||
		    namePart.find('*') != std::string::npos ||
		    namePart.find('?') != std::string::npos)
		{
			FStatusMsg = "33,SYNTAX ERROR,00,00\r";
			logMsg = AppHost::FormatPrintf("1541 OPEN write invalid name: \"%s\"", rawName.c_str());
			return;
		}

		std::string truncatedName = namePart.substr(0, 16);
		unsigned char ftype = static_cast<unsigned char>(
			0x80u | static_cast<unsigned char>(explicitType >= 0 ? explicitType : ((sa == 1) ? 2 : 1)));

		for (size_t i = 0; i < FEntries.size(); i++)
		{
			const D64DirEntry &entry = FEntries[i];
			unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
			if (kind == 0)
			{
				continue;
			}
			if (ExactPetsciiMatch(entry, truncatedName) && !replaceMode)
			{
				FStatusMsg = "63,FILE EXISTS,00,00\r";
				logMsg = AppHost::FormatPrintf("1541 FILE EXISTS: \"%s\" (use @0: to replace)", truncatedName.c_str());
				return;
			}
		}

		FChannels[sa].open = true;
		FChannels[sa].isWrite = true;
		FChannels[sa].replaceExisting = replaceMode;
		FChannels[sa].fileType = ftype;
		FChannels[sa].filename = truncatedName;
		FChannels[sa].buffer.clear();
		FChannels[sa].pos = 0;
		FStatusMsg = "00, OK,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 OPEN WRITE ch%d: \"%s\"", sa, truncatedName.c_str());
		return;
	}

	const D64DirEntry *matched = nullptr;
	if (!namePart.empty())
	{
		int requiredType = (explicitType >= 0) ? explicitType : ((sa == 0) ? 2 : -1);
		for (size_t i = 0; i < FEntries.size(); i++)
		{
			const D64DirEntry &entry = FEntries[i];
			if ((entry.fileType & 0x80) == 0)
			{
				continue;
			}
			unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
			if (requiredType >= 0)
			{
				if (kind != static_cast<unsigned char>(requiredType))
				{
					continue;
				}
			}
			else if (kind == 0)
			{
				continue;
			}
			if (MatchPetsciiWildcard(entry.rawName, entry.nameLen, namePart))
			{
				matched = &entry;
				break;
			}
		}

		// For LOAD without explicit type and exact name, fall back to closed SEQ/USR if no PRG matched.
		bool hasWildcard = (namePart.find('*') != std::string::npos || namePart.find('?') != std::string::npos);
		if (matched == nullptr && explicitType < 0 && sa == 0 && !hasWildcard)
		{
			for (size_t i = 0; i < FEntries.size(); i++)
			{
				const D64DirEntry &entry = FEntries[i];
				unsigned char kind = static_cast<unsigned char>(entry.fileType & 0x07);
				if ((entry.fileType & 0x80) == 0 || kind == 0)
				{
					continue;
				}
				if (MatchPetsciiWildcard(entry.rawName, entry.nameLen, namePart))
				{
					matched = &entry;
					break;
				}
			}
		}
	}

	if (matched == nullptr)
	{
		FStatusMsg = "62, FILE NOT FOUND,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 FILE NOT FOUND: \"%s\"", rawName.c_str());
		return;
	}

	std::vector<unsigned char> fileData = ReadFileChainLocked(matched->startTrack, matched->startSector);
	if (fileData.empty())
	{
		FStatusMsg = "62, FILE NOT FOUND,00,00\r";
		logMsg = AppHost::FormatPrintf("1541 empty/corrupt chain for \"%s\"", rawName.c_str());
		return;
	}

	FChannels[sa].buffer = std::move(fileData);
	FChannels[sa].pos = 0;
	FChannels[sa].open = true;
	FStatusMsg = "00, OK,00,00\r";
	logMsg = AppHost::FormatPrintf("1541 OPEN ch%d: \"%s\" (%u bytes)",
		sa, rawName.c_str(), static_cast<unsigned int>(FChannels[sa].buffer.size()));
}
//---------------------------------------------------------------------------
//    Function Virtual1541::CloseChannelLocked
//    Function Purpose: Closes a secondary address channel (or all channels on sa==15), committing any open write buffers to disk (caller holds FMutex)
//    Function Inputs: sa - secondary address (0..15)
//    Function Output: logMsg - receives close/save log message
void Virtual1541::CloseChannelLocked(int sa, std::string &logMsg)
{
	if (sa < 0 || sa > 15)
	{
		return;
	}
	if (sa == 15)
	{
		for (int i = 0; i < 15; i++)
		{
			if (FChannels[i].open && FChannels[i].isWrite)
			{
				CommitWriteChannelLocked(FChannels[i], logMsg);
			}
		}
		for (int i = 0; i < 16; i++)
		{
			FChannels[i] = ChannelState();
		}
		if (logMsg.empty())
		{
			logMsg = "1541 CLOSE ch15 (all channels closed)";
		}
	}
	else if (FChannels[sa].open || !FChannels[sa].buffer.empty())
	{
		if (FChannels[sa].open && FChannels[sa].isWrite)
		{
			CommitWriteChannelLocked(FChannels[sa], logMsg);
		}
		else
		{
			logMsg = AppHost::FormatPrintf("1541 CLOSE ch%d", sa);
		}
		FChannels[sa] = ChannelState();
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::PrepareTalkByteLocked
//    Function Purpose: Loads the next byte (and EOI flag) from the current channel or DOS status buffer for IEC talk transmission (caller holds FMutex)
//    Function Inputs: afterAck - reserved flag indicating post-ack continuation
void Virtual1541::PrepareTalkByteLocked(bool afterAck)
{
	(void)afterAck;
	ChannelState &ch = FChannels[FCurrentSa];
	if (FCurrentSa == 15 && ch.pos >= ch.buffer.size())
	{
		ch.buffer.assign(FStatusMsg.begin(), FStatusMsg.end());
		ch.pos = 0;
		ch.open = true;
	}

	if (ch.pos < ch.buffer.size())
	{
		FTalkByte = ch.buffer[ch.pos];
		FTalkEoi = (ch.pos + 1 >= ch.buffer.size());
		FBusState = TalkReadyToSend;
		FReadCount = 0;
		SetBusOutputs(false, false);
	}
	else
	{
		FBusState = BusIdle;
		FReadCount = 0;
		SetBusOutputs(false, false);
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::BeginSendBitLocked
//    Function Purpose: Drives CLK low and DATA to the inverted current bit value to begin transmitting one bit on the IEC bus (caller holds FMutex)
void Virtual1541::BeginSendBitLocked()
{
	bool bitOne = ((FTalkByte >> FBitIndex) & 0x01) != 0;
	FBusState = TalkBitLow;
	FReadCount = 0;
	// DATA LOW = bit 0, DATA HIGH = bit 1 while CLK is pulled LOW
	SetBusOutputs(true, !bitOne);
}
//---------------------------------------------------------------------------
//    Function Virtual1541::OnByteReceivedLocked
//    Function Purpose: Processes a fully received IEC byte (ATN commands: LISTEN/UNLISTEN/TALK/UNTALK/DATA/OPEN/CLOSE, or data payload) (caller holds FMutex)
//    Function Inputs: byte - received byte; underAtn - true if received under ATN; eoi - EOI indicator
//    Function Output: logMsg - receives DOS operation log messages
void Virtual1541::OnByteReceivedLocked(unsigned char byte, bool underAtn, bool eoi, std::string &logMsg)
{
	(void)eoi;
	if (underAtn)
	{
		unsigned char cmd = static_cast<unsigned char>(byte & 0xF0);
		if (byte == static_cast<unsigned char>(0x20u + FDeviceNumber))
		{
			FRole = RoleListener;
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (byte == 0x3F) // UNLISTEN
		{
			if (FRole == RoleListener)
			{
				if (FOpenPending)
				{
					OpenChannelLocked(FCurrentSa, FPendingFilename, logMsg);
					FOpenPending = false;
					FPendingFilename.clear();
				}
				else if (!FCommandBuffer.empty())
				{
					ExecuteCommandLocked(FCommandBuffer, logMsg);
					FCommandBuffer.clear();
				}
			}
			FRole = RoleIdle;
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if ((byte & 0xE0) == 0x20) // LISTEN other device
		{
			FRole = RoleOtherDevice;
			FBusState = RecvRejectAck;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (byte == static_cast<unsigned char>(0x40u + FDeviceNumber))
		{
			FRole = RoleTalker;
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (byte == 0x5F) // UNTALK
		{
			FRole = RoleIdle;
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if ((byte & 0xE0) == 0x40) // TALK other device
		{
			FRole = RoleOtherDevice;
			FBusState = RecvRejectAck;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (cmd == 0x60) // DATA (secondary address)
		{
			if (FRole == RoleListener || FRole == RoleTalker)
			{
				FCurrentSa = byte & 0x0F;
				FOpenPending = false;
			}
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (cmd == 0xE0) // CLOSE
		{
			if (FRole == RoleListener)
			{
				CloseChannelLocked(byte & 0x0F, logMsg);
			}
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else if (cmd == 0xF0) // OPEN
		{
			if (FRole == RoleListener)
			{
				FCurrentSa = byte & 0x0F;
				FOpenPending = true;
				FPendingFilename.clear();
			}
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		else
		{
			FBusState = RecvWaitClkHigh;
			FReadCount = 0;
			SetBusOutputs(false, true);
		}
		return;
	}

	// Non-ATN data byte
	if (FRole == RoleListener)
	{
		if (FOpenPending)
		{
			FPendingFilename.push_back(static_cast<char>(byte));
		}
		else if (FCurrentSa == 15)
		{
			FCommandBuffer.push_back(static_cast<char>(byte));
		}
		else if (FCurrentSa >= 0 && FCurrentSa < 15 &&
		         FChannels[FCurrentSa].open && FChannels[FCurrentSa].isWrite)
		{
			FChannels[FCurrentSa].buffer.push_back(byte);
		}
		FBusState = RecvWaitClkHigh;
		FReadCount = 0;
		SetBusOutputs(false, true);
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::UpdateBusLines
//    Function Purpose: Detects edges on C64 ATN/CLK/DATA IEC lines and advances the virtual 1541 receive/talk handshake state machine
//    Function Inputs: c64Atn/c64Clk/c64Data - current active-low C64 IEC output states
//    Function Output: logMsg - receives DOS/IEC log text
void Virtual1541::UpdateBusLines(bool c64Atn, bool c64Clk, bool c64Data, std::string &logMsg)
{
	std::lock_guard<std::mutex> lock(FMutex);

	bool atnRose = !FLastAtn && c64Atn;
	bool atnFell = FLastAtn && !c64Atn;
	bool clkFell = !FLastClk && c64Clk;  // bus CLK went HIGH -> LOW
	bool clkRose = FLastClk && !c64Clk;  // bus CLK went LOW -> HIGH
	bool dataFell = !FLastData && c64Data; // bus DATA went HIGH -> LOW
	bool dataRose = FLastData && !c64Data; // bus DATA went LOW -> HIGH

	FLastAtn = c64Atn;
	FLastClk = c64Clk;
	FLastData = c64Data;

	if (atnRose)
	{
		FAtAttention = true;
		FRecvEoi = false;
		FBitIndex = 0;
		FRecvByte = 0;
		FReadCount = 0;
		SetBusOutputs(false, true);
		FBusState = c64Clk ? RecvWaitClkHigh : RecvWaitClkLowBeforeReady;
		return;
	}

	if (atnFell)
	{
		FAtAttention = false;
		if (FRole == RoleListener)
		{
			SetBusOutputs(false, true);
			FBusState = c64Clk ? RecvWaitClkHigh : RecvWaitClkLowBeforeReady;
		}
		else if (FRole == RoleTalker)
		{
			if (c64Clk)
			{
				FBusState = TalkWaitTurnaround;
				FReadCount = 0;
				SetBusOutputs(false, true);
			}
			else
			{
				FBusState = TalkHoldClkLow;
				FReadCount = 0;
				SetBusOutputs(true, false);
			}
		}
		else
		{
			FRole = RoleIdle;
			FBusState = BusIdle;
			FReadCount = 0;
			SetBusOutputs(false, false);
		}
		return;
	}

	switch (FBusState)
	{
		case BusIdle:
		case RecvRejectAck:
			break;

		case RecvWaitClkLowBeforeReady:
			if (clkFell)
			{
				FBusState = RecvWaitClkHigh;
				SetBusOutputs(false, true);
			}
			break;

		case RecvWaitClkHigh:
			if (clkRose)
			{
				FBusState = RecvWaitClkLowOrEoi;
				FRecvEoi = false;
				FReadCount = 0;
				SetBusOutputs(false, false);
			}
			break;

		case RecvWaitClkLowOrEoi:
		case RecvEoiAck:
		case RecvWaitClkLowAfterEoi:
			if (clkFell)
			{
				FBusState = RecvBits;
				FBitIndex = 0;
				FRecvByte = 0;
				FReadCount = 0;
				SetBusOutputs(false, false);
			}
			break;

		case RecvBits:
			if (clkRose)
			{
				bool bitOne = !c64Data;
				FRecvByte = static_cast<unsigned char>((FRecvByte >> 1) | (bitOne ? 0x80 : 0x00));
				FBitIndex++;
			}
			if (clkFell && FBitIndex >= 8)
			{
				OnByteReceivedLocked(FRecvByte, FAtAttention, FRecvEoi, logMsg);
			}
			break;

		case TalkWaitTurnaround:
			if (clkRose)
			{
				FBusState = TalkHoldClkLow;
				FReadCount = 0;
				SetBusOutputs(true, false);
			}
			break;

		case TalkHoldClkLow:
			break;

		case TalkReadyToSend:
			if (dataRose)
			{
				if (FTalkEoi)
				{
					FBusState = TalkWaitEoiAck;
					FReadCount = 0;
					SetBusOutputs(false, false);
				}
				else
				{
					FBitIndex = 0;
					BeginSendBitLocked();
				}
			}
			break;

		case TalkWaitEoiAck:
			if (dataFell)
			{
				FBusState = TalkWaitDataHighAfterEoi;
				FReadCount = 0;
				SetBusOutputs(false, false);
			}
			break;

		case TalkWaitDataHighAfterEoi:
			if (dataRose)
			{
				FBitIndex = 0;
				BeginSendBitLocked();
			}
			break;

		case TalkBitLow:
		case TalkBitHigh:
			break;

		case TalkWaitAck:
			if (dataFell)
			{
				FChannels[FCurrentSa].pos++;
				if (FTalkEoi)
				{
					if (FCurrentSa == 15)
					{
						FStatusMsg = "00, OK,00,00\r";
						FChannels[15].buffer.clear();
						FChannels[15].pos = 0;
					}
					FBusState = BusIdle;
					FReadCount = 0;
					SetBusOutputs(false, false);
				}
				else
				{
					PrepareTalkByteLocked(true);
				}
			}
			break;
	}
}
//---------------------------------------------------------------------------
//    Function Virtual1541::OnCpuPortARead
//    Function Purpose: Steps timing-driven IEC handshake phases (EOI ack, reject ack, talk bit clock) counted by CPU polls of CIA2 Port A
//    Function Output: logMsg - unused log buffer
void Virtual1541::OnCpuPortARead(std::string &logMsg)
{
	(void)logMsg;
	std::lock_guard<std::mutex> lock(FMutex);

	switch (FBusState)
	{
		case RecvWaitClkLowOrEoi:
			FReadCount++;
			if (FReadCount >= 8)
			{
				FRecvEoi = true;
				FBusState = RecvEoiAck;
				FReadCount = 0;
				SetBusOutputs(false, true);
			}
			break;

		case RecvEoiAck:
			FReadCount++;
			if (FReadCount >= 5)
			{
				FBusState = RecvWaitClkLowAfterEoi;
				FReadCount = 0;
				SetBusOutputs(false, false);
			}
			break;

		case RecvRejectAck:
			FReadCount++;
			if (FReadCount >= 3)
			{
				FBusState = BusIdle;
				FReadCount = 0;
				SetBusOutputs(false, false);
			}
			break;

		case TalkHoldClkLow:
			FReadCount++;
			if (FReadCount >= 3)
			{
				PrepareTalkByteLocked(false);
			}
			break;

		case TalkBitLow:
			FReadCount++;
			if (FReadCount >= 4)
			{
				bool bitOne = ((FTalkByte >> FBitIndex) & 0x01) != 0;
				FBusState = TalkBitHigh;
				FReadCount = 0;
				SetBusOutputs(false, !bitOne);
			}
			break;

		case TalkBitHigh:
			FReadCount++;
			if (FReadCount >= 4)
			{
				FBitIndex++;
				if (FBitIndex < 8)
				{
					BeginSendBitLocked();
				}
				else
				{
					FBusState = TalkWaitAck;
					FReadCount = 0;
					SetBusOutputs(true, false);
				}
			}
			break;

		default:
			break;
	}
}
//---------------------------------------------------------------------------
