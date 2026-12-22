#include "AppHost.h"
#include "../res/resource.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <richedit.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <vector>

namespace
{
	HINSTANCE gInstance = nullptr;
	std::atomic<bool> gTerminated(false);
}

namespace AppHost
{
	//    Function Initialize
	//    Function Purpose: Stores the application HINSTANCE and resets the global termination flag
	//    Function Inputs: hInst - Win32 module instance handle
	void Initialize(HINSTANCE hInst)
	{
		gInstance = hInst;
		gTerminated.store(false, std::memory_order_release);
	}

	//    Function GetInstance
	//    Function Purpose: Returns the cached application HINSTANCE, falling back to GetModuleHandleW(nullptr) if uninitialized
	//    Function Output: Application HINSTANCE handle
	HINSTANCE GetInstance()
	{
		if (gInstance == nullptr)
		{
			gInstance = ::GetModuleHandleW(nullptr);
		}
		return gInstance;
	}

	//    Function RequestTerminate
	//    Function Purpose: Sets the atomic global termination flag to stop emulation and background loops
	void RequestTerminate()
	{
		gTerminated.store(true, std::memory_order_release);
	}

	//    Function ResetTerminate
	//    Function Purpose: Clears the atomic global termination flag
	void ResetTerminate()
	{
		gTerminated.store(false, std::memory_order_release);
	}

	//    Function IsTerminated
	//    Function Purpose: Reads the atomic global termination flag
	//    Function Output: true if application shutdown has been requested
	bool IsTerminated()
	{
		return gTerminated.load(std::memory_order_acquire);
	}

	//    Function ProcessMessages
	//    Function Purpose: Pumps all queued Win32 messages without blocking and propagates WM_QUIT into the termination flag
	void ProcessMessages()
	{
		MSG msg = {};
		while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				gTerminated.store(true, std::memory_order_release);
				::PostQuitMessage(static_cast<int>(msg.wParam));
				break;
			}
			::TranslateMessage(&msg);
			::DispatchMessageW(&msg);
		}
	}

	//    Function GetExeDir
	//    Function Purpose: Resolves the directory containing the running executable (handling long paths dynamically)
	//    Function Output: Directory path of the executable, or current working directory on failure
	//    Error handling: Falls back to current_path if GetModuleFileNameW returns 0
	std::filesystem::path GetExeDir()
	{
		std::vector<wchar_t> buf(MAX_PATH);
		for (;;)
		{
			const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
			if (len == 0)
			{
				return std::filesystem::current_path();
			}
			if (len < buf.size() - 1)
			{
				return std::filesystem::path(std::wstring(buf.data(), len)).parent_path();
			}
			buf.resize(buf.size() * 2);
		}
	}

	//    Function FindRomsDir
	//    Function Purpose: Searches common relative locations next to the executable and CWD to locate the ROMS folder
	//    Function Output: Canonical path to the first directory containing C64 ROM or test binaries, or exeDir/ROMS fallback
	std::filesystem::path FindRomsDir()
	{
		const std::filesystem::path exeDir = GetExeDir();
		const std::filesystem::path cwd = std::filesystem::current_path();
		const std::filesystem::path candidates[] = {
			exeDir / L"ROMS",
			exeDir / L".." / L"ROMS",
			exeDir / L".." / L".." / L"ROMS",
			exeDir / L".." / L".." / L".." / L"ROMS",
			cwd / L"ROMS",
			cwd / L".." / L"ROMS",
			cwd / L".." / L".." / L"ROMS"
		};

		std::error_code ec;
		for (const auto &cand : candidates)
		{
			if (std::filesystem::exists(cand / L"KERNAL.ROM", ec) ||
			    std::filesystem::exists(cand / L"CHAR.ROM", ec) ||
			    std::filesystem::exists(cand / L"6502_functional_test.bin", ec))
			{
				std::filesystem::path norm = std::filesystem::weakly_canonical(cand, ec);
				return ec ? cand : norm;
			}
		}
		return exeDir / L"ROMS";
	}

	//    Function ToWide
	//    Function Purpose: Converts a UTF-8 (with ACP fallback) string view into a UTF-16 std::wstring
	//    Function Inputs: s - input narrow string view
	//    Function Output: Converted wide string (empty on failure or empty input)
	//    Error handling: Falls back from CP_UTF8 to CP_ACP if UTF-8 conversion fails
	std::wstring ToWide(std::string_view s)
	{
		if (s.empty())
		{
			return {};
		}
		int needed = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
		if (needed <= 0)
		{
			needed = ::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
			if (needed <= 0)
			{
				return {};
			}
			std::wstring out(static_cast<size_t>(needed), L'\0');
			::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
			return out;
		}
		std::wstring out(static_cast<size_t>(needed), L'\0');
		::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
		return out;
	}

	//    Function ToUtf8
	//    Function Purpose: Converts a UTF-16 string view into a UTF-8 std::string
	//    Function Inputs: ws - input wide string view
	//    Function Output: Converted UTF-8 string (empty on failure or empty input)
	std::string ToUtf8(std::wstring_view ws)
	{
		if (ws.empty())
		{
			return {};
		}
		const int needed = ::WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
		if (needed <= 0)
		{
			return {};
		}
		std::string out(static_cast<size_t>(needed), '\0');
		::WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
		return out;
	}

	//    Function FormatPrintf
	//    Function Purpose: Formats a printf-style narrow string into a dynamically sized std::string
	//    Function Inputs: fmt - printf format string and variadic arguments
	//    Function Output: Formatted std::string (empty if fmt is null or formatting fails)
	std::string FormatPrintf(const char *fmt, ...)
	{
		if (fmt == nullptr)
		{
			return {};
		}
		va_list args;
		va_start(args, fmt);
		va_list argsCopy;
		va_copy(argsCopy, args);
		const int len = std::vsnprintf(nullptr, 0, fmt, argsCopy);
		va_end(argsCopy);
		if (len <= 0)
		{
			va_end(args);
			return {};
		}
		std::string out(static_cast<size_t>(len), '\0');
		std::vsnprintf(out.data(), static_cast<size_t>(len) + 1u, fmt, args);
		va_end(args);
		return out;
	}

	//    Function FormatWPrintf
	//    Function Purpose: Formats a printf-style wide string into a dynamically sized std::wstring
	//    Function Inputs: fmt - wide printf format string and variadic arguments
	//    Function Output: Formatted std::wstring (empty if fmt is null or buffer cap exceeded)
	//    Error handling: Falls back to growing buffer loop if vswprintf length query returns negative
	std::wstring FormatWPrintf(const wchar_t *fmt, ...)
	{
		if (fmt == nullptr)
		{
			return {};
		}
		va_list args;
		va_start(args, fmt);
		va_list argsCopy;
		va_copy(argsCopy, args);
		const int len = std::vswprintf(nullptr, 0, fmt, argsCopy);
		va_end(argsCopy);
		if (len < 0)
		{
			va_end(args);
			// Fallback fixed buffer loop for older CRT edge cases
			std::vector<wchar_t> buf(256);
			for (;;)
			{
				va_start(args, fmt);
				const int written = std::vswprintf(buf.data(), buf.size(), fmt, args);
				va_end(args);
				if (written >= 0)
				{
					return std::wstring(buf.data(), static_cast<size_t>(written));
				}
				if (buf.size() >= 65536)
				{
					return {};
				}
				buf.resize(buf.size() * 2);
			}
		}
		std::wstring out(static_cast<size_t>(len), L'\0');
		std::vswprintf(out.data(), static_cast<size_t>(len) + 1u, fmt, args);
		va_end(args);
		return out;
	}

	//    Function ParseHex16
	//    Function Purpose: Parses an optional "$"/"0x"-prefixed hexadecimal string into a 16-bit unsigned integer
	//    Function Inputs: text - input text view; fallback - value returned if empty or unparseable
	//    Function Output: Parsed 16-bit value masked to 0xFFFF, or fallback
	//    Error handling: Returns fallback on blank or non-hex input
	unsigned short ParseHex16(std::wstring_view text, unsigned short fallback)
	{
		while (!text.empty() && std::iswspace(text.front()))
		{
			text.remove_prefix(1);
		}
		while (!text.empty() && std::iswspace(text.back()))
		{
			text.remove_suffix(1);
		}
		if (!text.empty() && text.front() == L'$')
		{
			text.remove_prefix(1);
		}
		else if (text.size() >= 2 && text[0] == L'0' && (text[1] == L'x' || text[1] == L'X'))
		{
			text.remove_prefix(2);
		}
		if (text.empty())
		{
			return fallback;
		}
		std::wstring copy(text);
		wchar_t *endPtr = nullptr;
		const unsigned long val = std::wcstoul(copy.c_str(), &endPtr, 16);
		if (endPtr == copy.c_str())
		{
			return fallback;
		}
		return static_cast<unsigned short>(val & 0xFFFFu);
	}

	//    Function GetWindowTextStr
	//    Function Purpose: Safely retrieves the full text of a Win32 window/control as a std::wstring
	//    Function Inputs: hwnd - target window/control handle
	//    Function Output: Control text string (empty if invalid or blank)
	std::wstring GetWindowTextStr(HWND hwnd)
	{
		if (hwnd == nullptr || !::IsWindow(hwnd))
		{
			return {};
		}
		const int len = ::GetWindowTextLengthW(hwnd);
		if (len <= 0)
		{
			return {};
		}
		std::wstring buf(static_cast<size_t>(len) + 1u, L'\0');
		const int copied = ::GetWindowTextW(hwnd, buf.data(), len + 1);
		buf.resize(copied > 0 ? static_cast<size_t>(copied) : 0u);
		return buf;
	}

	//    Function SetWindowTextStr
	//    Function Purpose: Safely sets the text of a Win32 window/control if the handle is valid
	//    Function Inputs: hwnd - target window/control handle; text - text to assign
	void SetWindowTextStr(HWND hwnd, std::wstring_view text)
	{
		if (hwnd == nullptr || !::IsWindow(hwnd))
		{
			return;
		}
		std::wstring copy(text);
		::SetWindowTextW(hwnd, copy.c_str());
	}

	//    Function AppendEditLine
	//    Function Purpose: Appends a CRLF-terminated line to a standard Edit or RichEdit control and scrolls to the bottom
	//    Function Inputs: hwnd - edit control handle; line - text line to append; isRichEdit - true for RichEdit50W messages
	//    Error handling: Returns immediately if hwnd is null or not a valid window
	void AppendEditLine(HWND hwnd, std::wstring_view line, bool isRichEdit)
	{
		if (hwnd == nullptr || !::IsWindow(hwnd))
		{
			return;
		}
		std::wstring toAdd;
		toAdd.reserve(line.size() + 2);
		toAdd.append(line);
		toAdd.append(L"\r\n");

		if (isRichEdit)
		{
			GETTEXTLENGTHEX gtl = {};
			gtl.flags = GTL_NUMCHARS;
			gtl.codepage = 1200; // Unicode
			const LRESULT endPos = ::SendMessageW(hwnd, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&gtl), 0);
			CHARRANGE cr = { static_cast<LONG>(endPos), static_cast<LONG>(endPos) };
			::SendMessageW(hwnd, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr));
			::SendMessageW(hwnd, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(toAdd.c_str()));
			::SendMessageW(hwnd, WM_VSCROLL, SB_BOTTOM, 0);
		}
		else
		{
			const int endPos = ::GetWindowTextLengthW(hwnd);
			::SendMessageW(hwnd, EM_SETSEL, static_cast<WPARAM>(endPos), static_cast<LPARAM>(endPos));
			::SendMessageW(hwnd, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(toAdd.c_str()));
			::SendMessageW(hwnd, EM_SCROLLCARET, 0, 0);
		}
	}

	//    Function OpenFileDialog
	//    Function Purpose: Displays the standard Win32 Open File dialog and captures the chosen path
	//    Function Inputs: owner - parent HWND; title - dialog title; filter - double-null-terminated filter string
	//    Function Output: outPath - selected file path; returns true if confirmed
	bool OpenFileDialog(HWND owner, const wchar_t *title, const wchar_t *filter, std::wstring &outPath)
	{
		outPath.clear();
		std::vector<wchar_t> fileBuf(32768, L'\0');
		OPENFILENAMEW ofn = {};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = owner;
		ofn.lpstrFilter = filter;
		ofn.lpstrFile = fileBuf.data();
		ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
		ofn.lpstrTitle = title;
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
		if (::GetOpenFileNameW(&ofn))
		{
			outPath = fileBuf.data();
			return true;
		}
		return false;
	}

	//    Function SaveFileDialog
	//    Function Purpose: Displays the standard Win32 Save File dialog with overwrite prompt
	//    Function Inputs: owner - parent HWND; title - dialog title; filter - filter string; defaultExt - default extension
	//    Function Output: outPath - chosen save path; returns true if confirmed
	bool SaveFileDialog(HWND owner, const wchar_t *title, const wchar_t *filter, const wchar_t *defaultExt, std::wstring &outPath)
	{
		outPath.clear();
		std::vector<wchar_t> fileBuf(32768, L'\0');
		OPENFILENAMEW ofn = {};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = owner;
		ofn.lpstrFilter = filter;
		ofn.lpstrFile = fileBuf.data();
		ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
		ofn.lpstrTitle = title;
		ofn.lpstrDefExt = defaultExt;
		ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
		if (::GetSaveFileNameW(&ofn))
		{
			outPath = fileBuf.data();
			return true;
		}
		return false;
	}

	//    Function PickFolderDialog
	//    Function Purpose: Displays the modern COM IFileOpenDialog folder picker rooted at initialDir when available
	//    Function Inputs: owner - parent HWND; title - dialog title; initialDir - starting directory path
	//    Function Output: outFolder - chosen folder path; returns true if confirmed
	//    Error handling: Releases COM interfaces cleanly on all failure/cancel paths
	bool PickFolderDialog(HWND owner, const wchar_t *title, const std::wstring &initialDir, std::wstring &outFolder)
	{
		outFolder.clear();
		IFileOpenDialog *pDialog = nullptr;
		HRESULT hr = ::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDialog));
		if (FAILED(hr) || pDialog == nullptr)
		{
			return false;
		}

		DWORD opts = 0;
		pDialog->GetOptions(&opts);
		pDialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
		if (title != nullptr)
		{
			pDialog->SetTitle(title);
		}

		if (!initialDir.empty())
		{
			std::error_code ec;
			if (std::filesystem::exists(initialDir, ec))
			{
				IShellItem *pFolder = nullptr;
				if (SUCCEEDED(::SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(&pFolder))) && pFolder != nullptr)
				{
					pDialog->SetFolder(pFolder);
					pFolder->Release();
				}
			}
		}

		bool ok = false;
		hr = pDialog->Show(owner);
		if (SUCCEEDED(hr))
		{
			IShellItem *pItem = nullptr;
			if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem != nullptr)
			{
				PWSTR pszPath = nullptr;
				if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath != nullptr)
				{
					outFolder = pszPath;
					::CoTaskMemFree(pszPath);
					ok = true;
				}
				pItem->Release();
			}
		}

		pDialog->Release();
		return ok;
	}

	//    Function IniReadInt
	//    Function Purpose: Reads an integer value from an INI configuration file
	//    Function Inputs: path - INI file path; section/key - INI identifiers; defaultVal - fallback value
	//    Function Output: Integer value from INI or defaultVal
	int IniReadInt(const std::wstring &path, const wchar_t *section, const wchar_t *key, int defaultVal)
	{
		return static_cast<int>(::GetPrivateProfileIntW(section, key, defaultVal, path.c_str()));
	}

	//    Function IniReadString
	//    Function Purpose: Reads a wide string value (up to 1024 chars) from an INI configuration file
	//    Function Inputs: path - INI file path; section/key - INI identifiers; defaultVal - fallback string
	//    Function Output: String value from INI or defaultVal
	std::wstring IniReadString(const std::wstring &path, const wchar_t *section, const wchar_t *key, const std::wstring &defaultVal)
	{
		std::vector<wchar_t> buf(1024, L'\0');
		const DWORD copied = ::GetPrivateProfileStringW(section, key, defaultVal.c_str(), buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
		return std::wstring(buf.data(), copied);
	}

	//    Function IniWriteInt
	//    Function Purpose: Writes an integer value to an INI configuration file
	//    Function Inputs: path - INI file path; section/key - INI identifiers; val - integer to write
	void IniWriteInt(const std::wstring &path, const wchar_t *section, const wchar_t *key, int val)
	{
		const std::wstring s = std::to_wstring(val);
		::WritePrivateProfileStringW(section, key, s.c_str(), path.c_str());
	}

	//    Function IniWriteString
	//    Function Purpose: Writes a wide string value to an INI configuration file
	//    Function Inputs: path - INI file path; section/key - INI identifiers; val - string to write
	void IniWriteString(const std::wstring &path, const wchar_t *section, const wchar_t *key, const std::wstring &val)
	{
		::WritePrivateProfileStringW(section, key, val.c_str(), path.c_str());
	}

	//    Function GetWindowDpi
	//    Function Purpose: Returns the per-monitor DPI for hwnd, falling back to the desktop DC or 96 DPI
	//    Function Inputs: hwnd - target window handle (may be null)
	//    Function Output: DPI value (always > 0)
	int GetWindowDpi(HWND hwnd)
	{
		if (hwnd != nullptr && ::IsWindow(hwnd))
		{
			const UINT dpi = ::GetDpiForWindow(hwnd);
			if (dpi > 0)
			{
				return static_cast<int>(dpi);
			}
		}
		HDC hdc = ::GetDC(nullptr);
		const int dpi = hdc ? ::GetDeviceCaps(hdc, LOGPIXELSY) : 96;
		if (hdc)
		{
			::ReleaseDC(nullptr, hdc);
		}
		return dpi > 0 ? dpi : 96;
	}

	//    Function ScaleDpi
	//    Function Purpose: Scales a logical 96-DPI pixel metric to the target DPI using MulDiv
	//    Function Inputs: px - value at 96 DPI; dpi - target DPI
	//    Function Output: DPI-scaled integer pixel value
	int ScaleDpi(int px, int dpi)
	{
		return ::MulDiv(px, dpi > 0 ? dpi : 96, 96);
	}

	//    Function CreateScaledFont
	//    Function Purpose: Creates a ClearType GDI HFONT scaled for the given DPI from either negative pixel height or point size
	//    Function Inputs: faceName - font family; pointSizeOrNegPx - size; dpi - target DPI; isNegPixelHeight/weight/charset - font attributes
	//    Function Output: Newly created HFONT handle (caller owns and must DeleteObject)
	HFONT CreateScaledFont(const wchar_t *faceName, int pointSizeOrNegPx, int dpi, bool isNegPixelHeight, int weight, BYTE charset)
	{
		int height = 0;
		if (isNegPixelHeight)
		{
			height = -ScaleDpi(std::abs(pointSizeOrNegPx), dpi);
		}
		else
		{
			height = -::MulDiv(pointSizeOrNegPx, dpi > 0 ? dpi : 96, 72);
		}
		return ::CreateFontW(
			height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
			charset, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, faceName);
	}

	//    Function GetAppIconLarge
	//    Function Purpose: Loads the shared large application icon (SM_CXICON x SM_CYICON) from embedded resources
	//    Function Output: HICON handle
	HICON GetAppIconLarge()
	{
		const int w = ::GetSystemMetrics(SM_CXICON);
		const int h = ::GetSystemMetrics(SM_CYICON);
		return static_cast<HICON>(::LoadImageW(
			GetInstance(), MAKEINTRESOURCEW(IDI_MP64), IMAGE_ICON,
			w > 0 ? w : 32, h > 0 ? h : 32, LR_DEFAULTCOLOR | LR_SHARED));
	}

	//    Function GetAppIconSmall
	//    Function Purpose: Loads the shared small application icon (SM_CXSMICON x SM_CYSMICON) from embedded resources
	//    Function Output: HICON handle
	HICON GetAppIconSmall()
	{
		const int w = ::GetSystemMetrics(SM_CXSMICON);
		const int h = ::GetSystemMetrics(SM_CYSMICON);
		return static_cast<HICON>(::LoadImageW(
			GetInstance(), MAKEINTRESOURCEW(IDI_MP64), IMAGE_ICON,
			w > 0 ? w : 16, h > 0 ? h : 16, LR_DEFAULTCOLOR | LR_SHARED));
	}

	//    Function LoadAppIcon
	//    Function Purpose: Loads an arbitrarily sized copy of the application icon using LoadIconWithScaleDown when available
	//    Function Inputs: width/height - desired icon pixel dimensions
	//    Function Output: Newly loaded HICON handle
	HICON LoadAppIcon(int width, int height)
	{
		using LoadIconWithScaleDownFn = HRESULT(WINAPI *)(HINSTANCE, PCWSTR, int, int, HICON *);
		if (HMODULE comctl = ::GetModuleHandleW(L"comctl32.dll"))
		{
			auto fn = reinterpret_cast<LoadIconWithScaleDownFn>(
				::GetProcAddress(comctl, "LoadIconWithScaleDown"));
			if (fn != nullptr)
			{
				HICON hIcon = nullptr;
				if (SUCCEEDED(fn(GetInstance(), MAKEINTRESOURCEW(IDI_MP64), width, height, &hIcon)) && hIcon != nullptr)
				{
					return hIcon;
				}
			}
		}
		return static_cast<HICON>(::LoadImageW(
			GetInstance(), MAKEINTRESOURCEW(IDI_MP64), IMAGE_ICON,
			width, height, LR_DEFAULTCOLOR));
	}

	//    Function ApplyWindowIcons
	//    Function Purpose: Assigns both big and small application icons to a top-level window
	//    Function Inputs: hwnd - target window handle
	void ApplyWindowIcons(HWND hwnd)
	{
		if (hwnd == nullptr || !::IsWindow(hwnd)) return;
		::SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(GetAppIconLarge()));
		::SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(GetAppIconSmall()));
	}

	namespace
	{
		ThemeMode gThemeMode = ThemeMode::Auto;
		bool gThemeInitialized = false;
		ThemeColors gLightColors = {};
		ThemeColors gDarkColors = {};
		bool gColorsInitialized = false;

		using SetPreferredAppModeFn = int(WINAPI *)(int);
		using FlushMenuThemesFn = void(WINAPI *)();
		using SetWindowThemeFn = HRESULT(WINAPI *)(HWND, LPCWSTR, LPCWSTR);
		using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);

		//    Data Structure ThemeApis
		//    Purpose: Holds dynamically resolved uxtheme.dll and dwmapi.dll entry points for dark mode title bars and controls
		struct ThemeApis
		{
			bool loaded = false;
			SetPreferredAppModeFn setPreferredAppMode = nullptr;
			FlushMenuThemesFn flushMenuThemes = nullptr;
			SetWindowThemeFn setWindowTheme = nullptr;
			DwmSetWindowAttributeFn dwmSetWindowAttribute = nullptr;
		};

		//    Function GetThemeApis
		//    Function Purpose: Lazily loads uxtheme.dll and dwmapi.dll dark-mode API pointers once
		//    Function Output: Reference to the cached ThemeApis singleton
		ThemeApis &GetThemeApis()
		{
			static ThemeApis api;
			if (!api.loaded)
			{
				api.loaded = true;
				if (HMODULE ux = ::LoadLibraryW(L"uxtheme.dll"))
				{
					api.setPreferredAppMode = reinterpret_cast<SetPreferredAppModeFn>(
						::GetProcAddress(ux, MAKEINTRESOURCEA(135)));
					api.flushMenuThemes = reinterpret_cast<FlushMenuThemesFn>(
						::GetProcAddress(ux, MAKEINTRESOURCEA(136)));
					api.setWindowTheme = reinterpret_cast<SetWindowThemeFn>(
						::GetProcAddress(ux, "SetWindowTheme"));
				}
				if (HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll"))
				{
					api.dwmSetWindowAttribute = reinterpret_cast<DwmSetWindowAttributeFn>(
						::GetProcAddress(dwm, "DwmSetWindowAttribute"));
				}
			}
			return api;
		}

		//    Function EnsureThemeColors
		//    Function Purpose: Initializes Light and Dark ThemeColors palettes and creates their cached solid GDI brushes once
		void EnsureThemeColors()
		{
			if (gColorsInitialized) return;
			gColorsInitialized = true;

			gLightColors.isDark = false;
			gLightColors.windowBg = RGB(0xF3, 0xF3, 0xF3);
			gLightColors.surfaceBg = RGB(0xFF, 0xFF, 0xFF);
			gLightColors.headerBg = RGB(0x00, 0x78, 0xD7);
			gLightColors.statusBg = RGB(0xE8, 0xE8, 0xE8);
			gLightColors.text = RGB(0x1B, 0x1B, 0x1B);
			gLightColors.mutedText = RGB(0x5F, 0x5F, 0x5F);
			gLightColors.accentText = RGB(0x00, 0x5A, 0x9E);
			gLightColors.border = RGB(0xD4, 0xD4, 0xD4);
			gLightColors.windowBrush = ::CreateSolidBrush(gLightColors.windowBg);
			gLightColors.surfaceBrush = ::CreateSolidBrush(gLightColors.surfaceBg);
			gLightColors.headerBrush = ::CreateSolidBrush(gLightColors.headerBg);
			gLightColors.statusBrush = ::CreateSolidBrush(gLightColors.statusBg);

			gDarkColors.isDark = true;
			gDarkColors.windowBg = RGB(0x20, 0x20, 0x20);
			gDarkColors.surfaceBg = RGB(0x2B, 0x2B, 0x2B);
			gDarkColors.headerBg = RGB(0x14, 0x3A, 0x66);
			gDarkColors.statusBg = RGB(0x28, 0x28, 0x28);
			gDarkColors.text = RGB(0xF3, 0xF3, 0xF3);
			gDarkColors.mutedText = RGB(0xB0, 0xB0, 0xB0);
			gDarkColors.accentText = RGB(0x6C, 0xC6, 0xFF);
			gDarkColors.border = RGB(0x3D, 0x3D, 0x3D);
			gDarkColors.windowBrush = ::CreateSolidBrush(gDarkColors.windowBg);
			gDarkColors.surfaceBrush = ::CreateSolidBrush(gDarkColors.surfaceBg);
			gDarkColors.headerBrush = ::CreateSolidBrush(gDarkColors.headerBg);
			gDarkColors.statusBrush = ::CreateSolidBrush(gDarkColors.statusBg);
		}

		//    Function GetUiIniPath
		//    Function Purpose: Returns the path to mp64.ini where UI theme preferences are stored
		//    Function Output: Full wide path to mp64.ini
		std::wstring GetUiIniPath()
		{
			return (GetExeDir() / L"mp64.ini").wstring();
		}

		//    Function ApplyAppPreferredTheme
		//    Function Purpose: Calls undocumented uxtheme SetPreferredAppMode/FlushMenuThemes to align popup menus with the selected theme
		void ApplyAppPreferredTheme()
		{
			ThemeApis &api = GetThemeApis();
			if (api.setPreferredAppMode != nullptr)
			{
				const int modeVal = (gThemeMode == ThemeMode::Dark) ? 2 :
					(gThemeMode == ThemeMode::Light ? 3 : 1);
				api.setPreferredAppMode(modeVal);
			}
			if (api.flushMenuThemes != nullptr)
			{
				api.flushMenuThemes();
			}
		}

		//    Function BroadcastThemeProc
		//    Function Purpose: EnumThreadWindows callback that sends WM_M64_THEME_CHANGED to every window on the UI thread
		//    Function Inputs: hwnd - enumerated window handle
		//    Function Output: TRUE to continue enumeration
		BOOL CALLBACK BroadcastThemeProc(HWND hwnd, LPARAM)
		{
			::SendMessageW(hwnd, WM_M64_THEME_CHANGED, 0, 0);
			return TRUE;
		}

		//    Function ApplyChildThemeProc
		//    Function Purpose: EnumChildWindows callback applying Explorer/DarkMode_Explorer themes and ListView colors to child controls
		//    Function Inputs: child - child control HWND; lParam - non-zero for dark mode
		//    Function Output: TRUE to continue enumeration
		BOOL CALLBACK ApplyChildThemeProc(HWND child, LPARAM lParam)
		{
			const bool dark = (lParam != 0);
			ThemeApis &api = GetThemeApis();
			const ThemeColors &tc = GetThemeColors();

			wchar_t cls[64] = {};
			if (::GetClassNameW(child, cls, 64) <= 0)
			{
				return TRUE;
			}

			if (_wcsicmp(cls, L"Button") == 0)
			{
				const LONG_PTR style = ::GetWindowLongPtrW(child, GWL_STYLE);
				const LONG_PTR type = style & BS_TYPEMASK;
				const bool isCheckOrRadio = (
					type == BS_CHECKBOX || type == BS_AUTOCHECKBOX ||
					type == BS_3STATE || type == BS_AUTO3STATE ||
					type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON);
				if (api.setWindowTheme != nullptr)
				{
					if (isCheckOrRadio)
					{
						api.setWindowTheme(child, dark ? L"" : L"Explorer", dark ? L"" : nullptr);
					}
					else
					{
						api.setWindowTheme(child, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
					}
				}
			}
			else if (_wcsicmp(cls, L"Edit") == 0 ||
			         _wcsicmp(cls, L"ListBox") == 0 ||
			         _wcsicmp(cls, L"RICHEDIT50W") == 0)
			{
				if (api.setWindowTheme != nullptr)
				{
					api.setWindowTheme(child, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
				}
			}
			else if (_wcsicmp(cls, L"SysListView32") == 0)
			{
				if (api.setWindowTheme != nullptr)
				{
					api.setWindowTheme(child, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
				}
				ListView_SetBkColor(child, tc.surfaceBg);
				ListView_SetTextBkColor(child, tc.surfaceBg);
				ListView_SetTextColor(child, tc.text);
				if (HWND hdr = ListView_GetHeader(child))
				{
					if (api.setWindowTheme != nullptr)
					{
						api.setWindowTheme(hdr, dark ? L"DarkMode_ItemsView" : L"Explorer", nullptr);
					}
				}
			}

			return TRUE;
		}
	}

	//    Function IsSystemDarkMode
	//    Function Purpose: Queries Windows Personalize registry key AppsUseLightTheme to detect system dark mode
	//    Function Output: true if Windows apps are configured to use dark mode (false on read failure)
	bool IsSystemDarkMode()
	{
		DWORD val = 1;
		DWORD cb = sizeof(val);
		const LSTATUS st = ::RegGetValueW(
			HKEY_CURRENT_USER,
			L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
			L"AppsUseLightTheme",
			RRF_RT_REG_DWORD,
			nullptr,
			&val,
			&cb);
		if (st == ERROR_SUCCESS)
		{
			return val == 0;
		}
		return false;
	}

	//    Function InitTheme
	//    Function Purpose: Initializes theme brushes, loads saved Theme preference from mp64.ini, and configures app menu theme
	void InitTheme()
	{
		EnsureThemeColors();
		const std::wstring modeStr = IniReadString(GetUiIniPath(), L"UI", L"Theme", L"Auto");
		if (_wcsicmp(modeStr.c_str(), L"Dark") == 0)
		{
			gThemeMode = ThemeMode::Dark;
		}
		else if (_wcsicmp(modeStr.c_str(), L"Light") == 0)
		{
			gThemeMode = ThemeMode::Light;
		}
		else
		{
			gThemeMode = ThemeMode::Auto;
		}
		gThemeInitialized = true;
		ApplyAppPreferredTheme();
	}

	//    Function GetThemeMode
	//    Function Purpose: Returns the active ThemeMode, initializing from mp64.ini if not yet loaded
	//    Function Output: Current ThemeMode enum value
	ThemeMode GetThemeMode()
	{
		if (!gThemeInitialized)
		{
			InitTheme();
		}
		return gThemeMode;
	}

	//    Function IsDarkTheme
	//    Function Purpose: Resolves whether dark mode is effectively active (considering Auto mode vs. Windows system setting)
	//    Function Output: true when dark palette should be used
	bool IsDarkTheme()
	{
		const ThemeMode mode = GetThemeMode();
		if (mode == ThemeMode::Dark) return true;
		if (mode == ThemeMode::Light) return false;
		return IsSystemDarkMode();
	}

	//    Function GetThemeColors
	//    Function Purpose: Returns the active Light or Dark ThemeColors palette and brush set
	//    Function Output: Const reference to active ThemeColors
	const ThemeColors &GetThemeColors()
	{
		EnsureThemeColors();
		return IsDarkTheme() ? gDarkColors : gLightColors;
	}

	//    Function RefreshTheme
	//    Function Purpose: Reapplies app-level menu theming and broadcasts WM_M64_THEME_CHANGED to all thread windows
	void RefreshTheme()
	{
		EnsureThemeColors();
		ApplyAppPreferredTheme();
		::EnumThreadWindows(::GetCurrentThreadId(), BroadcastThemeProc, 0);
	}

	//    Function SetThemeMode
	//    Function Purpose: Updates the active ThemeMode, saves it to mp64.ini, and refreshes all open windows
	//    Function Inputs: mode - target ThemeMode
	void SetThemeMode(ThemeMode mode)
	{
		gThemeMode = mode;
		gThemeInitialized = true;
		const wchar_t *name = (mode == ThemeMode::Dark) ? L"Dark" :
			(mode == ThemeMode::Light ? L"Light" : L"Auto");
		IniWriteString(GetUiIniPath(), L"UI", L"Theme", name);
		RefreshTheme();
	}

	//    Function ApplyWindowTheme
	//    Function Purpose: Applies DWM dark title bar attributes, themes all child controls, and forces a full window repaint
	//    Function Inputs: hwnd - top-level window handle to theme
	//    Error handling: Tries DWM attribute 20 and falls back to legacy attribute 19 on older Windows 10 builds
	void ApplyWindowTheme(HWND hwnd)
	{
		if (hwnd == nullptr || !::IsWindow(hwnd)) return;
		EnsureThemeColors();
		const bool dark = IsDarkTheme();
		ThemeApis &api = GetThemeApis();

		if (api.dwmSetWindowAttribute != nullptr)
		{
			BOOL useDark = dark ? TRUE : FALSE;
			if (FAILED(api.dwmSetWindowAttribute(hwnd, 20, &useDark, sizeof(useDark))))
			{
				api.dwmSetWindowAttribute(hwnd, 19, &useDark, sizeof(useDark));
			}
		}

		::EnumChildWindows(hwnd, ApplyChildThemeProc, dark ? 1 : 0);

		::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		::RedrawWindow(hwnd, nullptr, nullptr,
			RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
	}

	namespace
	{
		const wchar_t *kPeggSoftRepoUrl = L"https://github.com/LuckyElba/mp64";

		//    Data Structure AboutDialogState
		//    Purpose: Holds GDI icon/fonts, clickable repo link bounds, OK button handle, and modal done flag for the About dialog
		struct AboutDialogState
		{
			HICON hArtwork = nullptr;
			int iconSize = 112;
			int dpi = 96;
			HFONT titleFont = nullptr;
			HFONT subtitleFont = nullptr;
			HFONT detailFont = nullptr;
			HFONT licBoldFont = nullptr;
			HFONT linkFont = nullptr;
			HFONT btnFont = nullptr;
			HWND hOkBtn = nullptr;
			RECT linkRect = {};
			bool done = false;
		};

		//    Function AboutDialogWndProc
		//    Function Purpose: Window procedure for the custom themed About dialog handling painting, hyperlink cursor/click, theme changes, and cleanup
		//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message arguments
		//    Function Output: Message handling result
		LRESULT CALLBACK AboutDialogWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
		{
			auto *st = reinterpret_cast<AboutDialogState *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			switch (msg)
			{
				case WM_NCCREATE:
				{
					auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
					st = reinterpret_cast<AboutDialogState *>(cs->lpCreateParams);
					::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
					return ::DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				case WM_CREATE:
				{
					if (st == nullptr) return -1;
					const int dpi = GetWindowDpi(hwnd);
					st->dpi = dpi;
					st->iconSize = ScaleDpi(112, dpi);
					st->hArtwork = LoadAppIcon(st->iconSize, st->iconSize);
					st->titleFont = CreateScaledFont(L"Segoe UI", 18, dpi, false, FW_BOLD);
					st->subtitleFont = CreateScaledFont(L"Segoe UI", 11, dpi, false, FW_SEMIBOLD);
					st->detailFont = CreateScaledFont(L"Segoe UI", 9, dpi, false, FW_NORMAL);
					st->licBoldFont = CreateScaledFont(L"Segoe UI", 9, dpi, false, FW_SEMIBOLD);
					st->linkFont = ::CreateFontW(
						-::MulDiv(9, dpi > 0 ? dpi : 96, 72), 0, 0, 0, FW_NORMAL,
						FALSE, TRUE, FALSE, DEFAULT_CHARSET,
						OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
						CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
					st->btnFont = CreateScaledFont(L"Segoe UI", 9, dpi, false, FW_NORMAL);

					RECT crc = {};
					::GetClientRect(hwnd, &crc);
					const int pad = ScaleDpi(20, dpi);
					const int btnW = ScaleDpi(88, dpi);
					const int btnH = ScaleDpi(28, dpi);

					st->hOkBtn = ::CreateWindowExW(
						0, L"BUTTON", L"OK",
						WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
						crc.right - pad - btnW,
						crc.bottom - pad - btnH,
						btnW, btnH,
						hwnd,
						reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)),
						GetInstance(),
						nullptr);
					if (st->hOkBtn != nullptr)
					{
						::SendMessageW(st->hOkBtn, WM_SETFONT, reinterpret_cast<WPARAM>(st->btnFont), TRUE);
					}
					return 0;
				}
				case WM_ERASEBKGND:
				{
					HDC hdc = reinterpret_cast<HDC>(wParam);
					RECT rc = {};
					::GetClientRect(hwnd, &rc);
					::FillRect(hdc, &rc, GetThemeColors().windowBrush);
					return 1;
				}
				case WM_M64_THEME_CHANGED:
					ApplyWindowTheme(hwnd);
					::InvalidateRect(hwnd, nullptr, TRUE);
					return 0;
				case WM_SETTINGCHANGE:
					if (lParam != 0 && std::wcscmp(reinterpret_cast<const wchar_t *>(lParam), L"ImmersiveColorSet") == 0)
					{
						if (GetThemeMode() == ThemeMode::Auto)
						{
							RefreshTheme();
						}
						return 0;
					}
					break;
				case WM_SETCURSOR:
				{
					if (st != nullptr && LOWORD(lParam) == HTCLIENT)
					{
						POINT pt = {};
						if (::GetCursorPos(&pt) && ::ScreenToClient(hwnd, &pt))
						{
							if (::PtInRect(&st->linkRect, pt))
							{
								::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
								return TRUE;
							}
						}
					}
					break;
				}
				case WM_LBUTTONDOWN:
				{
					if (st != nullptr)
					{
						POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
						if (::PtInRect(&st->linkRect, pt))
						{
							::ShellExecuteW(hwnd, L"open", kPeggSoftRepoUrl, nullptr, nullptr, SW_SHOWNORMAL);
							return 0;
						}
					}
					break;
				}
				case WM_PAINT:
				{
					PAINTSTRUCT ps = {};
					HDC hdc = ::BeginPaint(hwnd, &ps);
					if (st != nullptr)
					{
						const ThemeColors &tc = GetThemeColors();
						RECT crc = {};
						::GetClientRect(hwnd, &crc);
						const int dpi = st->dpi;
						const int pad = ScaleDpi(20, dpi);
						const int gap = ScaleDpi(20, dpi);
						const int iconSize = st->iconSize;
						const int contentBottom = crc.bottom - pad - ScaleDpi(36, dpi);
						const int iconY = (contentBottom - iconSize) / 2;

						if (st->hArtwork != nullptr)
						{
							::DrawIconEx(hdc, pad, iconY > pad ? iconY : pad, st->hArtwork, iconSize, iconSize, 0, nullptr, DI_NORMAL);
						}

						::SetBkMode(hdc, TRANSPARENT);
						const int textX = pad + iconSize + gap;
						const int textW = (crc.right - pad) - textX;
						int y = pad;

						HGDIOBJ oldFont = nullptr;
						if (st->titleFont != nullptr)
						{
							oldFont = ::SelectObject(hdc, st->titleFont);
						}
						::SetTextColor(hdc, tc.text);
						RECT rTitle = { textX, y, textX + textW, y + ScaleDpi(32, dpi) };
						::DrawTextW(hdc, L"mp64", -1, &rTitle, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
						y += ScaleDpi(32, dpi);

						if (st->subtitleFont != nullptr)
						{
							::SelectObject(hdc, st->subtitleFont);
						}
						RECT rSub = { textX, y, textX + textW, y + ScaleDpi(24, dpi) };
						::DrawTextW(hdc, L"Commodore 64 Emulator", -1, &rSub, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
						y += ScaleDpi(28, dpi);

						if (st->detailFont != nullptr)
						{
							::SelectObject(hdc, st->detailFont);
						}
						::SetTextColor(hdc, tc.mutedText);
						const wchar_t *detailText = L"Version 1.1.0\nMSVC C++NEXT 2026 (/std:c++latest)\nWin32 \u00B7 Direct2D";
						RECT rDetail = { textX, y, textX + textW, y + ScaleDpi(80, dpi) };
						::DrawTextW(hdc, detailText, -1, &rDetail, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
						rDetail.right = textX + textW;
						::DrawTextW(hdc, detailText, -1, &rDetail, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
						y = rDetail.bottom + ScaleDpi(8, dpi);

						// Separator line
						HPEN sepPen = ::CreatePen(PS_SOLID, 1, tc.border);
						HGDIOBJ oldPen = ::SelectObject(hdc, sepPen);
						::MoveToEx(hdc, textX, y, nullptr);
						::LineTo(hdc, crc.right - pad, y);
						::SelectObject(hdc, oldPen);
						::DeleteObject(sepPen);
						y += ScaleDpi(10, dpi);

						// PeggSoft license attribution
						if (st->licBoldFont != nullptr)
						{
							::SelectObject(hdc, st->licBoldFont);
						}
						::SetTextColor(hdc, tc.text);
						RECT rCopy = { textX, y, textX + textW, y + ScaleDpi(20, dpi) };
						::DrawTextW(hdc, L"Copyright (c) 2026 D. Matthew Pegg, PeggSoft",
							-1, &rCopy, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
						y += ScaleDpi(20, dpi);

						if (st->detailFont != nullptr)
						{
							::SelectObject(hdc, st->detailFont);
						}
						::SetTextColor(hdc, tc.mutedText);
						RECT rLic = { textX, y, textX + textW, y + ScaleDpi(20, dpi) };
						::DrawTextW(hdc, L"Licensed under the PeggSoft Permissive Attribution License",
							-1, &rLic, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
						y += ScaleDpi(20, dpi);

						if (st->linkFont != nullptr)
						{
							::SelectObject(hdc, st->linkFont);
						}
						::SetTextColor(hdc, tc.accentText);
						RECT rLinkCalc = { textX, y, textX + textW, y + ScaleDpi(20, dpi) };
						::DrawTextW(hdc, kPeggSoftRepoUrl, -1, &rLinkCalc,
							DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
						::DrawTextW(hdc, kPeggSoftRepoUrl, -1, &rLinkCalc,
							DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
						st->linkRect = rLinkCalc;

						if (oldFont != nullptr)
						{
							::SelectObject(hdc, oldFont);
						}
					}
					::EndPaint(hwnd, &ps);
					return 0;
				}
				case WM_COMMAND:
				{
					const WORD id = LOWORD(wParam);
					if (id == IDOK || id == IDCANCEL)
					{
						if (st != nullptr) st->done = true;
						return 0;
					}
					break;
				}
				case WM_CLOSE:
					if (st != nullptr) st->done = true;
					return 0;
				case WM_DESTROY:
					if (st != nullptr)
					{
						if (st->hArtwork != nullptr) { ::DestroyIcon(st->hArtwork); st->hArtwork = nullptr; }
						if (st->titleFont != nullptr) { ::DeleteObject(st->titleFont); st->titleFont = nullptr; }
						if (st->subtitleFont != nullptr) { ::DeleteObject(st->subtitleFont); st->subtitleFont = nullptr; }
						if (st->detailFont != nullptr) { ::DeleteObject(st->detailFont); st->detailFont = nullptr; }
						if (st->licBoldFont != nullptr) { ::DeleteObject(st->licBoldFont); st->licBoldFont = nullptr; }
						if (st->linkFont != nullptr) { ::DeleteObject(st->linkFont); st->linkFont = nullptr; }
						if (st->btnFont != nullptr) { ::DeleteObject(st->btnFont); st->btnFont = nullptr; }
					}
					return 0;
			}
			return ::DefWindowProcW(hwnd, msg, wParam, lParam);
		}
	}

	//    Function ShowAboutDialog
	//    Function Purpose: Registers, centers, and runs the modal custom-painted About mp64 dialog over owner
	//    Function Inputs: owner - parent window handle (disabled while dialog is open)
	//    Error handling: Always re-enables owner and cleans up dialog window on exit or WM_QUIT
	void ShowAboutDialog(HWND owner)
	{
		static const wchar_t *kAboutClass = L"mp64AboutDialogClass";
		static bool classRegistered = false;
		if (!classRegistered)
		{
			WNDCLASSEXW wc = {};
			wc.cbSize = sizeof(wc);
			wc.lpfnWndProc = AboutDialogWndProc;
			wc.hInstance = GetInstance();
			wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
			wc.hbrBackground = nullptr;
			wc.lpszClassName = kAboutClass;
			wc.hIcon = GetAppIconLarge();
			wc.hIconSm = GetAppIconSmall();
			::RegisterClassExW(&wc);
			classRegistered = true;
		}

		const int dpi = GetWindowDpi(owner);
		const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
		RECT rc = { 0, 0, ScaleDpi(490, dpi), ScaleDpi(258, dpi) };
		::AdjustWindowRectExForDpi(&rc, style, FALSE, 0, static_cast<UINT>(dpi));
		const int w = rc.right - rc.left;
		const int h = rc.bottom - rc.top;

		int x = CW_USEDEFAULT;
		int y = CW_USEDEFAULT;
		if (owner != nullptr && ::IsWindow(owner))
		{
			RECT rcO = {};
			if (::GetWindowRect(owner, &rcO))
			{
				x = rcO.left + ((rcO.right - rcO.left) - w) / 2;
				y = rcO.top + ((rcO.bottom - rcO.top) - h) / 2;
			}
		}
		else
		{
			RECT rcWork = {};
			if (::SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0))
			{
				x = rcWork.left + ((rcWork.right - rcWork.left) - w) / 2;
				y = rcWork.top + ((rcWork.bottom - rcWork.top) - h) / 2;
			}
		}

		AboutDialogState st = {};
		HWND hwnd = ::CreateWindowExW(
			0, kAboutClass, L"About mp64", style,
			x, y, w, h,
			owner, nullptr, GetInstance(), &st);
		if (hwnd == nullptr)
		{
			return;
		}

		ApplyWindowIcons(hwnd);
		ApplyWindowTheme(hwnd);

		const bool wasOwnerEnabled = (owner != nullptr && ::IsWindow(owner) && ::IsWindowEnabled(owner));
		if (wasOwnerEnabled)
		{
			::EnableWindow(owner, FALSE);
		}
		::ShowWindow(hwnd, SW_SHOW);
		::SetForegroundWindow(hwnd);
		if (st.hOkBtn != nullptr)
		{
			::SetFocus(st.hOkBtn);
		}

		MSG msg = {};
		while (!st.done && ::IsWindow(hwnd))
		{
			const BOOL gm = ::GetMessageW(&msg, nullptr, 0, 0);
			if (gm <= 0)
			{
				RequestTerminate();
				if (gm == 0)
				{
					::PostQuitMessage(static_cast<int>(msg.wParam));
				}
				break;
			}
			if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN))
			{
				st.done = true;
				break;
			}
			if (!::IsDialogMessageW(hwnd, &msg))
			{
				::TranslateMessage(&msg);
				::DispatchMessageW(&msg);
			}
		}

		if (wasOwnerEnabled)
		{
			::EnableWindow(owner, TRUE);
		}
		if (::IsWindow(hwnd))
		{
			::DestroyWindow(hwnd);
		}
		if (owner != nullptr && ::IsWindow(owner))
		{
			::SetForegroundWindow(owner);
			::SetFocus(owner);
		}
	}
}
