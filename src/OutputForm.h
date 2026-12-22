//---------------------------------------------------------------------------

#ifndef OutputFormH
#define OutputFormH
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
//---------------------------------------------------------------------------
//    Data Structure OutputWindow
//    Purpose: Reusable Win32 read-only monospace log window with optional toolbar, theming, and file export
class OutputWindow
{
protected:
	HWND FHwnd;
	HWND FEdit;
	HFONT FFont;
	HFONT FUiFont;
	int FToolbarHeight;
	bool FDestroying;

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	virtual LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
	virtual void OnCreateToolbar(HWND hwnd);
	virtual void OnLayoutToolbar(int width, int dpi);
	virtual void OnToolbarCommand(WORD id);

public:
	OutputWindow();
	virtual ~OutputWindow();

	bool Create(HWND owner, const wchar_t *title, int width = 620, int height = 420);
	HWND GetHwnd() const { return FHwnd; }
	bool IsAlive() const { return !FDestroying && FHwnd != nullptr && ::IsWindow(FHwnd) && FEdit != nullptr; }
	void Show();
	void Hide();
	bool IsVisible() const;
	void SetTitle(const wchar_t *title);

	void Output(const std::string &s);
	void Output(const char *s);
	void Output(int i);
	void OutputHex(int i);
	void ClearOutput();
	bool SaveToFile(const std::wstring &path) const;
};
//---------------------------------------------------------------------------
#endif
