//---------------------------------------------------------------------------

#ifndef m64ScreenH
#define m64ScreenH
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "VicII.h"
//---------------------------------------------------------------------------
const int KernalMem = 0xE000;
const int BasicMem = 0xA000;
const int FontMem = 0xD000;

struct ID2D1Factory;
struct ID2D1HwndRenderTarget;
struct ID2D1Bitmap;

//    Data Structure ScreenWindow
//    Purpose: Primary Direct2D-accelerated C64 display window owning frame/back buffers, scanline renderer, fullscreen state, keyboard routing, and context menu
class ScreenWindow
{
private:
	HWND FHwnd;
	HMODULE FD2dModule;
	ID2D1Factory *FD2dFactory;
	ID2D1HwndRenderTarget *FRenderTarget;
	ID2D1Bitmap *FBitmap;
	unsigned int FFrameBuffer[384 * 288];
	unsigned int FBackBuffer[384 * 288];
	unsigned int FPalette[16];
	unsigned int FTargetWidth;
	unsigned int FTargetHeight;
	int FFirstVisibleRaster;
	int FVisibleHeight;
	bool FBitmapDirty;
	bool FHasScanlineFrame;
	bool FAutoStarted;
	bool FDestroying;
	bool FTimerEnabled;
	bool FFullscreen;
	WINDOWPLACEMENT FSavedPlacement;
	DWORD FSavedStyle;
	DWORD FSavedExStyle;

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

	bool InitDirect2D();
	bool EnsureDeviceResources(unsigned int width, unsigned int height);
	void DiscardDeviceResources();
	void PresentFrame();
	void ShowContextMenu(int screenX, int screenY);
	void OnContextCommand(WORD id);
	void RefocusScreen();

public:
	ScreenWindow();
	~ScreenWindow();

	bool Create(int nCmdShow);
	HWND GetHwnd() const { return FHwnd; }
	bool IsVisible() const;
	bool IsFocused() const;
	bool IsDestroying() const { return FDestroying; }
	void Show();
	void BringToFront();
	void Focus();
	void Close();
	void SetTimerEnabled(bool enabled);

	unsigned char pencolour;
	unsigned char screencolour;
	unsigned int UpdateCount;
	void TestFont();
	void SetScreenInitial();
	void DrawCharToScreen(int x, int y, unsigned char c);
	void UpdateScreen();
	void RenderScanline(int rasterLine, bool detectCollisions);
	void CommitScanlineFrame();
	void ResetScanlineFrame();
	void SetVideoStandard(VideoStandard mode);
	void ToggleDebugForm();
	bool IsFullscreen() const { return FFullscreen; }
	void SetFullscreen(bool fullscreen);
	void ToggleFullscreen();
	unsigned int *GetBackBuffer() { return FBackBuffer; }
	const unsigned int *GetPalette() const { return FPalette; }
};
//---------------------------------------------------------------------------
extern ScreenWindow *frmm64Screeen;
//---------------------------------------------------------------------------
#endif
