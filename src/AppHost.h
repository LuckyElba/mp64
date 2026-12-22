#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include <string>
#include <string_view>

namespace AppHost
{
	void Initialize(HINSTANCE hInst);
	HINSTANCE GetInstance();

	void RequestTerminate();
	void ResetTerminate();
	bool IsTerminated();
	void ProcessMessages();

	std::filesystem::path GetExeDir();
	std::filesystem::path FindRomsDir();

	std::wstring ToWide(std::string_view s);
	std::string ToUtf8(std::wstring_view ws);
	std::string FormatPrintf(const char *fmt, ...);
	std::wstring FormatWPrintf(const wchar_t *fmt, ...);
	unsigned short ParseHex16(std::wstring_view text, unsigned short fallback = 0);

	std::wstring GetWindowTextStr(HWND hwnd);
	void SetWindowTextStr(HWND hwnd, std::wstring_view text);
	void AppendEditLine(HWND hwnd, std::wstring_view line, bool isRichEdit = false);

	bool OpenFileDialog(HWND owner, const wchar_t *title, const wchar_t *filter, std::wstring &outPath);
	bool SaveFileDialog(HWND owner, const wchar_t *title, const wchar_t *filter, const wchar_t *defaultExt, std::wstring &outPath);
	bool PickFolderDialog(HWND owner, const wchar_t *title, const std::wstring &initialDir, std::wstring &outFolder);

	int IniReadInt(const std::wstring &path, const wchar_t *section, const wchar_t *key, int defaultVal);
	std::wstring IniReadString(const std::wstring &path, const wchar_t *section, const wchar_t *key, const std::wstring &defaultVal);
	void IniWriteInt(const std::wstring &path, const wchar_t *section, const wchar_t *key, int val);
	void IniWriteString(const std::wstring &path, const wchar_t *section, const wchar_t *key, const std::wstring &val);

	int GetWindowDpi(HWND hwnd);
	int ScaleDpi(int px, int dpi);
	HFONT CreateScaledFont(const wchar_t *faceName, int pointSizeOrNegPx, int dpi, bool isNegPixelHeight = true, int weight = FW_NORMAL, BYTE charset = DEFAULT_CHARSET);

	HICON GetAppIconLarge();
	HICON GetAppIconSmall();
	HICON LoadAppIcon(int width, int height);
	void ApplyWindowIcons(HWND hwnd);
	void ShowAboutDialog(HWND owner);

	//    Data Structure ThemeMode
	//    Purpose: Selects automatic system-matched, forced Light, or forced Dark application UI theme
	enum class ThemeMode : int
	{
		Auto = 0,
		Light = 1,
		Dark = 2
	};

	//    Data Structure ThemeColors
	//    Purpose: Bundles the active UI palette COLORREFs and cached GDI brushes for the current theme
	struct ThemeColors
	{
		bool isDark = false;
		COLORREF windowBg = 0;
		COLORREF surfaceBg = 0;
		COLORREF headerBg = 0;
		COLORREF statusBg = 0;
		COLORREF text = 0;
		COLORREF mutedText = 0;
		COLORREF accentText = 0;
		COLORREF border = 0;
		HBRUSH windowBrush = nullptr;
		HBRUSH surfaceBrush = nullptr;
		HBRUSH headerBrush = nullptr;
		HBRUSH statusBrush = nullptr;
	};

	void InitTheme();
	ThemeMode GetThemeMode();
	void SetThemeMode(ThemeMode mode);
	bool IsSystemDarkMode();
	bool IsDarkTheme();
	const ThemeColors &GetThemeColors();
	void RefreshTheme();
	void ApplyWindowTheme(HWND hwnd);
}
