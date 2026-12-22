//---------------------------------------------------------------------------
#include "m64Screen.h"
#include "AppHost.h"
#include "main.h"
#include "CIAThread.h"
#include "VicII.h"
#include "Controllers.h"
#include "Diskdrive1541.h"
#include "SaveState.h"
#include "../res/resource.h"

#include <d2d1.h>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <string>
//---------------------------------------------------------------------------
ScreenWindow *frmm64Screeen = nullptr;

const float PalFrameWidth = 384.0f;
const int C64Width = 320;
const int C64Height = 200;
const int PalFrameWidthInt = 384;
const int PalFrameHeightInt = 288;
const int PalBorderXInt = 32;
const int PalBorderYInt = 44;
int InitialColour = 14;

// Same COLORREF (0x00BBGGRR) palette as m64 VCL TColor ColourMap
static const COLORREF kColourMap[16] = {
	0x192719, // 0: Black
	0xf2f9f2, // 1: White
	0x4c3a93, // 2: Red
	0xfafab6, // 3: Cyan
	0xed7dd2, // 4: Purple
	0x6fcf6a, // 5: Green
	0xd8444f, // 6: Blue
	0x8bfbfb, // 7: Yellow
	0x5b9cd8, // 8: Orange
	0x07537f, // 9: Brown
	0x9f83ef, // 10: Light Red
	0x575357, // 11: Dark Grey
	0xa7a7a3, // 12: Grey
	0xbffbb7, // 13: Light Green
	0xff97a3, // 14: Light Blue
	0xe7e9ef  // 15: Light Grey
};

namespace
{
	const wchar_t *kScreenClass = L"mp64_ScreenWindow";

	const IID kIID_ID2D1Factory =
		{ 0x06152247, 0x6f50, 0x465a, { 0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07 } };

	typedef HRESULT (WINAPI *PFN_D2D1CreateFactory)(
		D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);

	//    Function ColorRefToBgra32
	//    Function Purpose: Converts a Win32 COLORREF (0x00BBGGRR) palette color to Direct2D BGRA32 (0xAARRGGBB)
	//    Function Inputs: c - COLORREF input value
	//    Function Output: Opaque 32-bit BGRA pixel value
	inline unsigned int ColorRefToBgra32(COLORREF c)
	{
		unsigned int rgb = static_cast<unsigned int>(c);
		unsigned int r = rgb & 0xFFu;
		unsigned int g = (rgb >> 8) & 0xFFu;
		unsigned int b = (rgb >> 16) & 0xFFu;
		return 0xFF000000u | (r << 16) | (g << 8) | b;
	}

	//    Function WriteGlyphRow32
	//    Function Purpose: Expands an 8-bit monochrome glyph row into 8 BGRA32 pixels using fg and bg colors
	//    Function Inputs: bits - 8-bit row bitmap; fg/bg - foreground and background colors
	//    Function Output: dst - writes 8 consecutive BGRA32 pixels
	inline void WriteGlyphRow32(unsigned int *dst, unsigned char bits, unsigned int fg, unsigned int bg)
	{
		dst[0] = (bits & 0x80) ? fg : bg;
		dst[1] = (bits & 0x40) ? fg : bg;
		dst[2] = (bits & 0x20) ? fg : bg;
		dst[3] = (bits & 0x10) ? fg : bg;
		dst[4] = (bits & 0x08) ? fg : bg;
		dst[5] = (bits & 0x04) ? fg : bg;
		dst[6] = (bits & 0x02) ? fg : bg;
		dst[7] = (bits & 0x01) ? fg : bg;
	}

	//    Function ReadVicCharByte
	//    Function Purpose: Fetches one character glyph row byte from the active VIC-II bank or character ROM shadow
	//    Function Inputs: emu - emulator instance; vicBankBase - 16KB VIC bank; charOffset - charset offset; glyphIndex - screen code; yy - row (0..7)
	//    Function Output: 8-bit character bitmap row
	inline unsigned char ReadVicCharByte(const mEmulator *emu, unsigned short vicBankBase,
		unsigned short charOffset, unsigned char glyphIndex, int yy)
	{
		const unsigned short bankAddr = static_cast<unsigned short>(
			(charOffset + static_cast<unsigned short>(glyphIndex) * 8u + static_cast<unsigned short>(yy)) & 0x3FFFu);
		if ((vicBankBase == 0x0000u || vicBankBase == 0x8000u) && bankAddr >= 0x1000u && bankAddr < 0x2000u)
		{
			return emu->font[bankAddr - 0x1000u];
		}
		return emu->mem64[static_cast<unsigned short>(vicBankBase + bankAddr)];
	}

	//    Function WriteHiresSpan32
	//    Function Purpose: Draws an 8-pixel high-resolution character/bitmap span into the scanline pixel and foreground collision buffers
	//    Function Inputs: xStart - starting X coordinate; bits - 8-bit pattern; fgCol/bgCol - pixel colors
	//    Function Output: dstRow/fgRow - clipped pixel and foreground mask buffers (320px wide)
	inline void WriteHiresSpan32(unsigned int *dstRow, unsigned char *fgRow, int xStart,
		unsigned char bits, unsigned int fgCol, unsigned int bgCol)
	{
		for (int bit = 0; bit < 8; bit++)
		{
			const int px = xStart + bit;
			if (px < 0 || px >= 320) continue;
			const bool isFg = (bits & (0x80u >> bit)) != 0;
			dstRow[px] = isFg ? fgCol : bgCol;
			fgRow[px] = isFg ? 1u : 0u;
		}
	}

	//    Function WriteMulticolorSpan32
	//    Function Purpose: Draws a 4-double-pixel multicolor span into the scanline pixel and foreground collision buffers
	//    Function Inputs: xStart - starting X coordinate; bits - 8-bit pattern; colors - 4-entry multicolor palette
	//    Function Output: dstRow/fgRow - clipped pixel and foreground mask buffers (320px wide)
	inline void WriteMulticolorSpan32(unsigned int *dstRow, unsigned char *fgRow, int xStart,
		unsigned char bits, const unsigned int colors[4])
	{
		for (int pair = 0; pair < 4; pair++)
		{
			const unsigned char code = static_cast<unsigned char>((bits >> (6 - pair * 2)) & 0x03u);
			const unsigned int col = colors[code];
			const unsigned char isFg = (code >= 2u) ? 1u : 0u;
			const int p0 = xStart + pair * 2;
			if (p0 >= 0 && p0 < 320)
			{
				dstRow[p0] = col;
				fgRow[p0] = isFg;
			}
			const int p1 = p0 + 1;
			if (p1 >= 0 && p1 < 320)
			{
				dstRow[p1] = col;
				fgRow[p1] = isFg;
			}
		}
	}
} // namespace

//---------------------------------------------------------------------------
//    Function ScreenWindow::ScreenWindow
//    Function Purpose: Initializes C64 BGRA palette, fills front/back buffers with default border/screen colors, and initializes Direct2D
ScreenWindow::ScreenWindow()
	: FHwnd(nullptr),
	  FD2dModule(nullptr),
	  FD2dFactory(nullptr),
	  FRenderTarget(nullptr),
	  FBitmap(nullptr),
	  FTargetWidth(0),
	  FTargetHeight(0),
	  FFirstVisibleRaster(VIC_FIRST_VISIBLE_RASTER),
	  FVisibleHeight(VIC_LAST_VISIBLE_RASTER - VIC_FIRST_VISIBLE_RASTER + 1),
	  FBitmapDirty(true),
	  FHasScanlineFrame(false),
	  FAutoStarted(false),
	  FDestroying(false),
	  FTimerEnabled(false),
	  FFullscreen(false),
	  FSavedPlacement{},
	  FSavedStyle(WS_OVERLAPPEDWINDOW),
	  FSavedExStyle(0),
	  pencolour(14),
	  screencolour(6),
	  UpdateCount(0)
{
	FSavedPlacement.length = sizeof(FSavedPlacement);
	InitialColour = 14;
	for (int i = 0; i < 16; i++)
	{
		FPalette[i] = ColorRefToBgra32(kColourMap[i]);
	}
	const unsigned int borderCol = FPalette[InitialColour & 0x0F];
	const unsigned int bg = FPalette[screencolour & 0x0F];
	for (int i = 0; i < PalFrameWidthInt * PalFrameHeightInt; i++)
	{
		FFrameBuffer[i] = borderCol;
		FBackBuffer[i] = borderCol;
	}
	for (int ay = 0; ay < C64Height; ay++)
	{
		unsigned int *dstFront = &FFrameBuffer[(PalBorderYInt + ay) * PalFrameWidthInt + PalBorderXInt];
		unsigned int *dstBack = &FBackBuffer[(PalBorderYInt + ay) * PalFrameWidthInt + PalBorderXInt];
		for (int ax = 0; ax < C64Width; ax++)
		{
			dstFront[ax] = bg;
			dstBack[ax] = bg;
		}
	}
	InitDirect2D();
}

//    Function ScreenWindow::~ScreenWindow
//    Function Purpose: Releases Direct2D device resources, destroys the window, frees factory, and unloads d2d1.dll
ScreenWindow::~ScreenWindow()
{
	FDestroying = true;
	DiscardDeviceResources();
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::DestroyWindow(FHwnd);
		FHwnd = nullptr;
	}
	if (FD2dFactory != nullptr)
	{
		FD2dFactory->Release();
		FD2dFactory = nullptr;
	}
	if (FD2dModule != nullptr)
	{
		::FreeLibrary(FD2dModule);
		FD2dModule = nullptr;
	}
}

//    Function ScreenWindow::Create
//    Function Purpose: Registers the screen window class, creates a centered 768x576 client window, applies theme, and starts the refresh timer
//    Function Inputs: nCmdShow - initial show command (unused)
//    Function Output: true if window creation succeeded
bool ScreenWindow::Create(int nCmdShow)
{
	(void)nCmdShow;
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = ScreenWindow::WndProc;
	wc.hInstance = AppHost::GetInstance();
	wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
	wc.lpszClassName = kScreenClass;
	wc.hIcon = AppHost::GetAppIconLarge();
	wc.hIconSm = AppHost::GetAppIconSmall();
	::RegisterClassExW(&wc);

	const DWORD style = WS_OVERLAPPEDWINDOW;
	RECT rc = { 0, 0, 768, 576 };
	::AdjustWindowRectEx(&rc, style, FALSE, 0);
	const int w = rc.right - rc.left;
	const int h = rc.bottom - rc.top;
	const int sx = ::GetSystemMetrics(SM_CXSCREEN);
	const int sy = ::GetSystemMetrics(SM_CYSCREEN);
	const int x = (sx - w) / 2;
	const int y = (sy - h) / 2;

	FHwnd = ::CreateWindowExW(
		0, kScreenClass, L"mp64 - Commodore 64", style,
		x, y, w, h,
		nullptr, nullptr, AppHost::GetInstance(), this);
	if (FHwnd == nullptr)
	{
		return false;
	}
	AppHost::ApplyWindowTheme(FHwnd);
	SetTimerEnabled(true);
	return true;
}

//    Function ScreenWindow::Show
//    Function Purpose: Displays the screen window and posts WM_M64_AUTOSTART once to launch C64 boot automatically
void ScreenWindow::Show()
{
	if (FHwnd == nullptr || !::IsWindow(FHwnd)) return;
	::ShowWindow(FHwnd, SW_SHOW);
	::UpdateWindow(FHwnd);
	if (!FAutoStarted)
	{
		FAutoStarted = true;
		::PostMessageW(FHwnd, WM_M64_AUTOSTART, 0, 0);
	}
}

void ScreenWindow::BringToFront()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::SetWindowPos(FHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
	}
}

void ScreenWindow::Focus()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd) && ::IsWindowVisible(FHwnd))
	{
		::SetFocus(FHwnd);
	}
}

void ScreenWindow::Close()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::PostMessageW(FHwnd, WM_CLOSE, 0, 0);
	}
}

bool ScreenWindow::IsVisible() const
{
	return FHwnd != nullptr && ::IsWindow(FHwnd) && ::IsWindowVisible(FHwnd);
}

bool ScreenWindow::IsFocused() const
{
	return FHwnd != nullptr && ::GetForegroundWindow() == FHwnd;
}

//    Function ScreenWindow::SetTimerEnabled
//    Function Purpose: Starts or stops the 20ms frame presentation/controller polling timer
//    Function Inputs: enabled - true to enable timer, false to stop it
void ScreenWindow::SetTimerEnabled(bool enabled)
{
	FTimerEnabled = enabled;
	if (FHwnd == nullptr || !::IsWindow(FHwnd)) return;
	if (enabled)
	{
		::SetTimer(FHwnd, IDT_SCREEN_TIMER, 20, nullptr);
	}
	else
	{
		::KillTimer(FHwnd, IDT_SCREEN_TIMER);
	}
}

//    Function ScreenWindow::WndProc
//    Function Purpose: Static Win32 window procedure binding the ScreenWindow pointer on WM_NCCREATE and dispatching messages
//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message arguments
//    Function Output: Message processing result
LRESULT CALLBACK ScreenWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	ScreenWindow *self = nullptr;
	if (msg == WM_NCCREATE)
	{
		auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
		self = reinterpret_cast<ScreenWindow *>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->FHwnd = hwnd;
	}
	else
	{
		self = reinterpret_cast<ScreenWindow *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}
	if (self != nullptr)
	{
		return self->HandleMessage(msg, wParam, lParam);
	}
	return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

//    Function ScreenWindow::HandleMessage
//    Function Purpose: Handles Direct2D paint/resize, frame timer, hotkeys (F9-F12/Alt+Enter), C64 keyboard input, context menu, theme changes, and shutdown
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message handling result
LRESULT ScreenWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_ERASEBKGND:
			return 1;
		case WM_GETDLGCODE:
			return DLGC_WANTALLKEYS;
		case WM_HELP:
			return 1;
		case WM_KILLFOCUS:
			ReleaseAllC64Keys();
			return 0;
		case WM_GETMINMAXINFO:
		{
			auto *mmi = reinterpret_cast<MINMAXINFO *>(lParam);
			const int dpi = AppHost::GetWindowDpi(FHwnd);
			mmi->ptMinTrackSize.x = AppHost::ScaleDpi(320, dpi);
			mmi->ptMinTrackSize.y = AppHost::ScaleDpi(240, dpi);
			return 0;
		}
		case WM_PAINT:
		{
			PAINTSTRUCT ps = {};
			::BeginPaint(FHwnd, &ps);
			PresentFrame();
			::EndPaint(FHwnd, &ps);
			return 0;
		}
		case WM_SIZE:
		{
			const unsigned int w = LOWORD(lParam);
			const unsigned int h = HIWORD(lParam);
			if (FRenderTarget != nullptr && w > 0 && h > 0)
			{
				D2D1_SIZE_U newSize = { w, h };
				if (SUCCEEDED(FRenderTarget->Resize(newSize)))
				{
					FTargetWidth = w;
					FTargetHeight = h;
				}
			}
			::InvalidateRect(FHwnd, nullptr, FALSE);
			return 0;
		}
		case WM_TIMER:
		{
			if (wParam == IDT_SCREEN_TIMER)
			{
				if (AppHost::IsTerminated() || FDestroying)
				{
					SetTimerEnabled(false);
					return 0;
				}
				if (Emu != nullptr && Vic2 == nullptr)
				{
					Vic2 = reinterpret_cast<mVic2 *>(&Emu->ioMem[0x000]);
				}
				if (Emu != nullptr && IsVisible())
				{
					if (Emu->Running)
					{
						PollC64Controllers();
					}
					SetTimerEnabled(false);
					if (FHasScanlineFrame)
					{
						PresentFrame();
					}
					else
					{
						UpdateScreen();
					}
					if (!AppHost::IsTerminated() && !FDestroying)
					{
						SetTimerEnabled(true);
					}
				}
				return 0;
			}
			break;
		}
		case WM_M64_AUTOSTART:
		{
			if (AppHost::IsTerminated() || FDestroying)
			{
				return 0;
			}
			if (mainform != nullptr && (Emu == nullptr || !Emu->Running))
			{
				mainform->Emulate1Click();
			}
			return 0;
		}
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
		{
			const WORD key = static_cast<WORD>(wParam);
			const bool isRepeat = (lParam & 0x40000000) != 0;
			if (key == VK_F12)
			{
				ToggleDebugForm();
				return 0;
			}
			if (key == VK_F11)
			{
				if (!isRepeat) ToggleFullscreen();
				return 0;
			}
			if (msg == WM_SYSKEYDOWN && key == VK_RETURN)
			{
				if (!isRepeat) ToggleFullscreen();
				return 0;
			}
			if (key == VK_F9)
			{
				if (!isRepeat && mainform != nullptr) mainform->MenuQuickSaveClick();
				return 0;
			}
			if (key == VK_F10)
			{
				if (!isRepeat && mainform != nullptr) mainform->MenuQuickLoadClick();
				return 0;
			}
			// Allow Alt+F4 to close normally
			if (msg == WM_SYSKEYDOWN && key == VK_F4)
			{
				break;
			}
			if (IsKeyBoundToC64Controller(key))
			{
				return 0;
			}
			const bool shiftDown = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
			if (HandleC64KeyDown(key, shiftDown))
			{
				return 0;
			}
			break;
		}
		case WM_KEYUP:
		case WM_SYSKEYUP:
		{
			const WORD key = static_cast<WORD>(wParam);
			if (key == VK_F9 || key == VK_F10 || key == VK_F11 || key == VK_F12)
			{
				return 0;
			}
			if (HandleC64KeyUp(key) || IsKeyBoundToC64Controller(key))
			{
				return 0;
			}
			break;
		}
		case WM_CHAR:
		case WM_SYSCHAR:
			return 0;
		case WM_CONTEXTMENU:
		{
			int sx = static_cast<short>(LOWORD(lParam));
			int sy = static_cast<short>(HIWORD(lParam));
			if (sx == -1 && sy == -1)
			{
				RECT rc = {};
				::GetWindowRect(FHwnd, &rc);
				sx = rc.left + 20;
				sy = rc.top + 20;
			}
			ShowContextMenu(sx, sy);
			return 0;
		}
		case WM_M64_THEME_CHANGED:
			AppHost::ApplyWindowTheme(FHwnd);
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
		case WM_COMMAND:
			OnContextCommand(LOWORD(wParam));
			return 0;
		case WM_CLOSE:
		{
			FDestroying = true;
			SetTimerEnabled(false);
			if (mainform != nullptr && !mainform->IsDestroying())
			{
				mainform->ShutdownEmulator();
			}
			AppHost::RequestTerminate();
			DiscardDeviceResources();
			::DestroyWindow(FHwnd);
			return 0;
		}
		case WM_DESTROY:
			FDestroying = true;
			DiscardDeviceResources();
			FHwnd = nullptr;
			::PostQuitMessage(0);
			return 0;
	}
	return ::DefWindowProcW(FHwnd, msg, wParam, lParam);
}

//    Function ScreenWindow::InitDirect2D
//    Function Purpose: Dynamically loads d2d1.dll and creates the single-threaded ID2D1Factory instance
//    Function Output: true if factory is available
bool ScreenWindow::InitDirect2D()
{
	if (FD2dFactory != nullptr) return true;
	if (FD2dModule == nullptr) FD2dModule = ::LoadLibraryW(L"d2d1.dll");
	if (FD2dModule == nullptr) return false;
	PFN_D2D1CreateFactory createFactory = reinterpret_cast<PFN_D2D1CreateFactory>(
		::GetProcAddress(FD2dModule, "D2D1CreateFactory"));
	if (createFactory == nullptr) return false;
	HRESULT hr = createFactory(
		D2D1_FACTORY_TYPE_SINGLE_THREADED,
		kIID_ID2D1Factory,
		nullptr,
		reinterpret_cast<void **>(&FD2dFactory));
	return SUCCEEDED(hr) && FD2dFactory != nullptr;
}

//    Function ScreenWindow::DiscardDeviceResources
//    Function Purpose: Releases the Direct2D bitmap and HWND render target and resets cached target dimensions
void ScreenWindow::DiscardDeviceResources()
{
	if (FBitmap != nullptr) { FBitmap->Release(); FBitmap = nullptr; }
	if (FRenderTarget != nullptr) { FRenderTarget->Release(); FRenderTarget = nullptr; }
	FTargetWidth = 0;
	FTargetHeight = 0;
}

//    Function ScreenWindow::EnsureDeviceResources
//    Function Purpose: Creates the Direct2D HWND render target and BGRA32 staging bitmap on demand when missing or invalidated
//    Function Inputs: width/height - target client area dimensions in pixels
//    Function Output: true if render target and bitmap are ready
//    Error handling: Calls DiscardDeviceResources and returns false on creation failures
bool ScreenWindow::EnsureDeviceResources(unsigned int width, unsigned int height)
{
	if (FD2dFactory == nullptr && !InitDirect2D()) return false;
	if (FHwnd == nullptr || !::IsWindow(FHwnd) || width == 0 || height == 0) return false;
	if (FRenderTarget != nullptr && FRenderTarget->GetHwnd() != FHwnd)
	{
		DiscardDeviceResources();
	}
	if (FRenderTarget == nullptr)
	{
		D2D1_PIXEL_FORMAT pixelFormat;
		pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
		pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;

		D2D1_RENDER_TARGET_PROPERTIES rtProps;
		rtProps.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
		rtProps.pixelFormat = pixelFormat;
		rtProps.dpiX = 96.0f;
		rtProps.dpiY = 96.0f;
		rtProps.usage = D2D1_RENDER_TARGET_USAGE_NONE;
		rtProps.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;

		D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps;
		hwndProps.hwnd = FHwnd;
		hwndProps.pixelSize.width = width;
		hwndProps.pixelSize.height = height;
		hwndProps.presentOptions = D2D1_PRESENT_OPTIONS_IMMEDIATELY;

		HRESULT hr = FD2dFactory->CreateHwndRenderTarget(rtProps, hwndProps, &FRenderTarget);
		if (FAILED(hr) || FRenderTarget == nullptr)
		{
			DiscardDeviceResources();
			return false;
		}
		FTargetWidth = width;
		FTargetHeight = height;
		FRenderTarget->SetDpi(96.0f, 96.0f);

		D2D1_SIZE_U bmpSize = { static_cast<UINT32>(PalFrameWidthInt), static_cast<UINT32>(PalFrameHeightInt) };
		D2D1_BITMAP_PROPERTIES bmpProps;
		bmpProps.pixelFormat = pixelFormat;
		bmpProps.dpiX = 96.0f;
		bmpProps.dpiY = 96.0f;

		hr = FRenderTarget->CreateBitmap(
			bmpSize,
			FFrameBuffer,
			static_cast<UINT32>(PalFrameWidthInt * sizeof(unsigned int)),
			bmpProps,
			&FBitmap);
		if (FAILED(hr) || FBitmap == nullptr)
		{
			DiscardDeviceResources();
			return false;
		}
		FBitmapDirty = false;
	}
	return true;
}

//    Function ScreenWindow::PresentFrame
//    Function Purpose: Uploads dirty framebuffer pixels and draws the aspect-preserving nearest-neighbor scaled C64 image via Direct2D
//    Error handling: Handles render target resizing and discards device resources on D2DERR_RECREATE_TARGET
void ScreenWindow::PresentFrame()
{
	if (!IsVisible() || FDestroying) return;

	RECT rc = {};
	if (!::GetClientRect(FHwnd, &rc)) return;
	unsigned int w = (rc.right > rc.left) ? static_cast<unsigned int>(rc.right - rc.left) : 0u;
	unsigned int h = (rc.bottom > rc.top) ? static_cast<unsigned int>(rc.bottom - rc.top) : 0u;
	if (w == 0 || h == 0) return;

	if (!EnsureDeviceResources(w, h)) return;

	if (FTargetWidth != w || FTargetHeight != h)
	{
		D2D1_SIZE_U newSize = { w, h };
		if (SUCCEEDED(FRenderTarget->Resize(newSize)))
		{
			FTargetWidth = w;
			FTargetHeight = h;
		}
		else
		{
			DiscardDeviceResources();
			if (!EnsureDeviceResources(w, h)) return;
		}
	}

	if (FBitmapDirty)
	{
		FBitmap->CopyFromMemory(nullptr, FFrameBuffer, static_cast<UINT32>(PalFrameWidthInt * sizeof(unsigned int)));
		FBitmapDirty = false;
	}

	const float visH = static_cast<float>(FVisibleHeight);
	float scaleX = static_cast<float>(w) / PalFrameWidth;
	float scaleY = static_cast<float>(h) / visH;
	float scale = (scaleX < scaleY) ? scaleX : scaleY;

	float frameW = std::floor(PalFrameWidth * scale + 0.5f);
	float frameH = std::floor(visH * scale + 0.5f);
	float frameX = std::floor((static_cast<float>(w) - frameW) * 0.5f);
	float frameY = std::floor((static_cast<float>(h) - frameH) * 0.5f);

	D2D1_RECT_F palFrameRect = { frameX, frameY, frameX + frameW, frameY + frameH };
	D2D1_RECT_F srcRect = { 0.0f, 0.0f, PalFrameWidth, visH };

	FRenderTarget->BeginDraw();
	D2D1_COLOR_F black = { 0.0f, 0.0f, 0.0f, 1.0f };
	FRenderTarget->Clear(black);
	FRenderTarget->DrawBitmap(
		FBitmap,
		palFrameRect,
		1.0f,
		D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
		&srcRect);
	HRESULT hr = FRenderTarget->EndDraw();
	if (hr == D2DERR_RECREATE_TARGET)
	{
		DiscardDeviceResources();
	}
}

//    Function ScreenWindow::TestFont
//    Function Purpose: Renders a diagnostic grid of character ROM glyphs across the top rows of the framebuffer
void ScreenWindow::TestFont()
{
	const unsigned int borderCol = FPalette[InitialColour & 0x0F];
	const unsigned int bg = FPalette[screencolour & 0x0F];
	for (int i = 0; i < PalFrameWidthInt * PalFrameHeightInt; i++)
	{
		FFrameBuffer[i] = borderCol;
	}
	for (int ay = 0; ay < C64Height; ay++)
	{
		unsigned int *dstRow = &FFrameBuffer[(PalBorderYInt + ay) * PalFrameWidthInt + PalBorderXInt];
		for (int ax = 0; ax < C64Width; ax++)
		{
			dstRow[ax] = bg;
		}
	}
	FBitmapDirty = true;
	SetScreenInitial();
	if (Emu != nullptr)
	{
		for (int x = 0; x < 40; x++)
		{
			for (int i = 0; i < 8; i++)
			{
				DrawCharToScreen(x, i, Emu->font[x * 8 + i]);
			}
		}
	}
	if (IsVisible()) PresentFrame();
}

//    Function ScreenWindow::RenderScanline
//    Function Purpose: Renders one full C64 scanline (text/bitmap/ECM/MCM, sprites, priority, border, and optional collisions) into FBackBuffer
//    Function Inputs: rasterLine - VIC-II raster line number; detectCollisions - true to update $D01E/$D01F and raise collision IRQs
void ScreenWindow::RenderScanline(int rasterLine, bool detectCollisions)
{
	if (Emu == nullptr) return;
	if (Vic2 == nullptr)
	{
		Vic2 = reinterpret_cast<mVic2 *>(&Emu->ioMem[0x000]);
	}
	const int lastVis = FFirstVisibleRaster + FVisibleHeight - 1;
	if (rasterLine < FFirstVisibleRaster || rasterLine > lastVis) return;

	const int frameY = rasterLine - FFirstVisibleRaster;
	unsigned int *lineDst = &FBackBuffer[frameY * PalFrameWidthInt];

	const unsigned char cr1 = Vic2->CR1;
	const unsigned char cr2 = Vic2->CR2;
	const unsigned char memPtr = Vic2->MemPointers;
	const unsigned int borderCol = FPalette[Vic2->BorderColor & 0x0F];

	for (int x = 0; x < PalFrameWidthInt; x++) lineDst[x] = borderCol;

	const int activeY = rasterLine - VIC_FIRST_ACTIVE_RASTER;
	if (activeY < 0 || activeY >= C64Height) return;
	if ((cr1 & VIC_CR1_DEN) == 0) return;

	const bool rsel = (cr1 & VIC_CR1_RSEL) != 0;
	const bool bmm = (cr1 & VIC_CR1_BMM) != 0;
	const bool ecm = (cr1 & VIC_CR1_ECM) != 0;
	const int yShift = static_cast<int>(cr1 & VIC_CR1_YSCROLL_MASK) - 3;

	const bool csel = (cr2 & VIC_CR2_CSEL) != 0;
	const bool mcm = (cr2 & VIC_CR2_MCM) != 0;
	const int xShift = static_cast<int>(cr2 & VIC_CR2_XSCROLL_MASK);

	const unsigned short vicBankBase = (cia2 != nullptr)
		? cia2->GetVicBankBase()
		: static_cast<unsigned short>((3u - ((Emu->ioMem[0xD00] | static_cast<unsigned char>(~Emu->ioMem[0xD02])) & 0x03u)) * 0x4000u);
	const unsigned short screenOffset = static_cast<unsigned short>(((memPtr >> 4) & 0x0Fu) * 0x0400u);
	const unsigned short screenBase = static_cast<unsigned short>(vicBankBase + screenOffset);
	const unsigned short charOffset = static_cast<unsigned short>(((memPtr >> 1) & 0x07u) * 0x0800u);
	const unsigned short bitmapOffset = ((memPtr & 0x08u) != 0) ? 0x2000u : 0x0000u;

	const unsigned int bg0 = FPalette[Vic2->BgColor[0] & 0x0F];
	const unsigned int bg1 = FPalette[Vic2->BgColor[1] & 0x0F];
	const unsigned int bg2 = FPalette[Vic2->BgColor[2] & 0x0F];
	const bool invalidMode = ecm && (bmm || mcm);

	unsigned int activePixels[C64Width];
	unsigned char fgMask[C64Width];
	const unsigned int clearColor = invalidMode ? FPalette[0] : bg0;
	for (int px = 0; px < C64Width; px++) { activePixels[px] = clearColor; fgMask[px] = 0; }

	const int srcY = activeY - yShift;
	if (!invalidMode && srcY >= 0 && srcY < C64Height)
	{
		const int row = srcY >> 3;
		const int yy = srcY & 7;
		for (int col = 0; col < 40; col++)
		{
			const int cell = row * 40 + col;
			const unsigned char screenByte = Emu->mem64[(screenBase + cell) & 0xFFFF];
			const unsigned char colorByte = Emu->ioMem[0x800 + cell] & 0x0Fu;
			const int xStart = col * 8 + xShift;
			if (bmm)
			{
				const unsigned short bmpAddr = static_cast<unsigned short>(
					vicBankBase + ((bitmapOffset + static_cast<unsigned short>(cell) * 8u + static_cast<unsigned short>(yy)) & 0x3FFFu));
				const unsigned char bits = Emu->mem64[bmpAddr];
				if (mcm)
				{
					const unsigned int colors[4] = { bg0, FPalette[(screenByte >> 4) & 0x0Fu], FPalette[screenByte & 0x0Fu], FPalette[colorByte] };
					WriteMulticolorSpan32(activePixels, fgMask, xStart, bits, colors);
				}
				else
				{
					WriteHiresSpan32(activePixels, fgMask, xStart, bits, FPalette[(screenByte >> 4) & 0x0Fu], FPalette[screenByte & 0x0Fu]);
				}
			}
			else if (ecm)
			{
				const unsigned char bits = ReadVicCharByte(Emu, vicBankBase, charOffset, static_cast<unsigned char>(screenByte & 0x3Fu), yy);
				WriteHiresSpan32(activePixels, fgMask, xStart, bits, FPalette[colorByte], FPalette[Vic2->BgColor[(screenByte >> 6) & 0x03u] & 0x0Fu]);
			}
			else if (mcm && (colorByte & 0x08u) != 0)
			{
				const unsigned char bits = ReadVicCharByte(Emu, vicBankBase, charOffset, screenByte, yy);
				const unsigned int colors[4] = { bg0, bg1, bg2, FPalette[colorByte & 0x07u] };
				WriteMulticolorSpan32(activePixels, fgMask, xStart, bits, colors);
			}
			else
			{
				const unsigned char bits = ReadVicCharByte(Emu, vicBankBase, charOffset, screenByte, yy);
				WriteHiresSpan32(activePixels, fgMask, xStart, bits, FPalette[mcm ? (colorByte & 0x07u) : colorByte], bg0);
			}
		}
	}

	if (Vic2->SpriteEnable != 0)
	{
		unsigned char spriteOwner[C64Width];
		unsigned char spriteMaskLine[C64Width];
		unsigned int spriteColorLine[C64Width];
		std::memset(spriteOwner, 0xFF, sizeof(spriteOwner));
		std::memset(spriteMaskLine, 0x00, sizeof(spriteMaskLine));

		const unsigned int mc0 = FPalette[Vic2->SpriteMColor[0] & 0x0F];
		const unsigned int mc1 = FPalette[Vic2->SpriteMColor[1] & 0x0F];

		for (int s = 0; s < 8; s++)
		{
			const unsigned char mask = static_cast<unsigned char>(1u << s);
			if ((Vic2->SpriteEnable & mask) == 0) continue;
			const int baseY = static_cast<int>(Vic2->Sprite[s].Y) - 50;
			const int scaleY = ((Vic2->SpriteExpandY & mask) != 0) ? 2 : 1;
			const int dyTotal = activeY - baseY;
			if (dyTotal < 0 || dyTotal >= 21 * scaleY) continue;

			const int spriteRow = dyTotal / scaleY;
			const unsigned short ptrAddr = static_cast<unsigned short>((screenBase + 0x03F8u + static_cast<unsigned short>(s)) & 0xFFFFu);
			const unsigned short spriteBase = static_cast<unsigned short>(static_cast<unsigned short>(Emu->mem64[ptrAddr]) * 64u);
			unsigned char rowBytes[3];
			for (int b = 0; b < 3; b++)
			{
				rowBytes[b] = Emu->mem64[static_cast<unsigned short>(
					vicBankBase + ((spriteBase + static_cast<unsigned short>(spriteRow * 3 + b)) & 0x3FFFu))];
			}

			const int rawX = static_cast<int>(Vic2->Sprite[s].X) | (((Vic2->MSBSpriteX & mask) != 0) ? 256 : 0);
			const int baseX = rawX - 24;
			const int scaleX = ((Vic2->SpriteExpandX & mask) != 0) ? 2 : 1;
			const bool multicolor = (Vic2->SpriteMulticolor & mask) != 0;
			const unsigned int spriteColor = FPalette[Vic2->SpriteColor[s] & 0x0F];

			if (!multicolor)
			{
				for (int byteCol = 0; byteCol < 3; byteCol++)
				{
					const unsigned char byteVal = rowBytes[byteCol];
					if (byteVal == 0) continue;
					for (int bit = 7; bit >= 0; bit--)
					{
						if ((byteVal & (1u << bit)) == 0) continue;
						const int pxStart = baseX + (byteCol * 8 + (7 - bit)) * scaleX;
						for (int dx = 0; dx < scaleX; dx++)
						{
							const int px = pxStart + dx;
							if (px >= 0 && px < C64Width)
							{
								spriteMaskLine[px] |= mask;
								if (spriteOwner[px] == 0xFFu)
								{
									spriteOwner[px] = static_cast<unsigned char>(s);
									spriteColorLine[px] = spriteColor;
								}
							}
						}
					}
				}
			}
			else
			{
				for (int byteCol = 0; byteCol < 3; byteCol++)
				{
					const unsigned char byteVal = rowBytes[byteCol];
					if (byteVal == 0) continue;
					for (int pair = 0; pair < 4; pair++)
					{
						const unsigned char code = static_cast<unsigned char>((byteVal >> (6 - pair * 2)) & 0x03u);
						if (code == 0) continue;
						unsigned int pixelColor = (code == 1) ? mc0 : ((code == 3) ? mc1 : spriteColor);
						const int pxStart = baseX + ((byteCol * 4 + pair) * 2) * scaleX;
						for (int dx = 0; dx < 2 * scaleX; dx++)
						{
							const int px = pxStart + dx;
							if (px >= 0 && px < C64Width)
							{
								spriteMaskLine[px] |= mask;
								if (spriteOwner[px] == 0xFFu)
								{
									spriteOwner[px] = static_cast<unsigned char>(s);
									spriteColorLine[px] = pixelColor;
								}
							}
						}
					}
				}
			}
		}

		unsigned char newSS = 0;
		unsigned char newSB = 0;
		for (int px = 0; px < C64Width; px++)
		{
			const unsigned char smask = spriteMaskLine[px];
			if (smask == 0) continue;
			if ((smask & static_cast<unsigned char>(smask - 1u)) != 0) newSS |= smask;
			if (fgMask[px] != 0) newSB |= smask;
			const unsigned char winner = spriteOwner[px];
			if (((Vic2->SpritePriority & (1u << winner)) == 0) || fgMask[px] == 0)
			{
				activePixels[px] = spriteColorLine[px];
			}
		}

		if (detectCollisions)
		{
			if (newSS != 0)
			{
				const bool wasZero = (Emu->ioMem[0x01E] == 0);
				Emu->ioMem[0x01E] |= newSS;
				if (wasZero) Emu->RaiseVicIRQ(VIC_IRQ_SPRITE_SPRITE);
			}
			if (newSB != 0)
			{
				const bool wasZero = (Emu->ioMem[0x01F] == 0);
				Emu->ioMem[0x01F] |= newSB;
				if (wasZero) Emu->RaiseVicIRQ(VIC_IRQ_SPRITE_DATA);
			}
		}
	}

	if (rsel || (activeY >= 4 && activeY < 196))
	{
		const int xMin = csel ? 0 : 7;
		const int xMax = csel ? C64Width : 311;
		std::memcpy(&lineDst[PalBorderXInt + xMin], &activePixels[xMin],
			static_cast<size_t>(xMax - xMin) * sizeof(unsigned int));
	}
}

//    Function ScreenWindow::CommitScanlineFrame
//    Function Purpose: Copies the completed FBackBuffer into FFrameBuffer, marks the Direct2D bitmap dirty, and refreshes cached color values
void ScreenWindow::CommitScanlineFrame()
{
	std::memcpy(FFrameBuffer, FBackBuffer, sizeof(FFrameBuffer));
	FHasScanlineFrame = true;
	FBitmapDirty = true;
	if (Emu != nullptr)
	{
		if (Vic2 == nullptr) Vic2 = reinterpret_cast<mVic2 *>(&Emu->ioMem[0x000]);
		pencolour = Emu->mem64[0x286] & 0x0F;
		screencolour = Vic2->BgColor[0] & 0x0F;
		InitialColour = Vic2->BorderColor;
	}
}

void ScreenWindow::ResetScanlineFrame()
{
	FHasScanlineFrame = false;
}

//    Function ScreenWindow::SetVideoStandard
//    Function Purpose: Updates visible raster range and height for PAL or NTSC display and invalidates the window
//    Function Inputs: mode - target VideoStandard (PAL or NTSC)
void ScreenWindow::SetVideoStandard(VideoStandard mode)
{
	if (mode == VideoStandard::NTSC)
	{
		FFirstVisibleRaster = VIC_NTSC_FIRST_VISIBLE_RASTER;
		FVisibleHeight = VIC_NTSC_LAST_VISIBLE_RASTER - VIC_NTSC_FIRST_VISIBLE_RASTER + 1;
	}
	else
	{
		FFirstVisibleRaster = VIC_FIRST_VISIBLE_RASTER;
		FVisibleHeight = VIC_LAST_VISIBLE_RASTER - VIC_FIRST_VISIBLE_RASTER + 1;
	}
	FBitmapDirty = true;
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::InvalidateRect(FHwnd, nullptr, FALSE);
	}
}

//    Function ScreenWindow::UpdateScreen
//    Function Purpose: Renders all visible scanlines into the framebuffer without collision updates and presents immediately
void ScreenWindow::UpdateScreen()
{
	if (Emu == nullptr) return;
	if (Vic2 == nullptr) Vic2 = reinterpret_cast<mVic2 *>(&Emu->ioMem[0x000]);
	pencolour = Emu->mem64[0x286] & 0x0F;
	screencolour = Vic2->BgColor[0] & 0x0F;
	InitialColour = Vic2->BorderColor;

	const int lastVis = FFirstVisibleRaster + FVisibleHeight - 1;
	for (int r = FFirstVisibleRaster; r <= lastVis; r++)
	{
		RenderScanline(r, false);
	}
	std::memcpy(FFrameBuffer, FBackBuffer, sizeof(FFrameBuffer));
	FBitmapDirty = true;
	PresentFrame();
}

//    Function ScreenWindow::DrawCharToScreen
//    Function Purpose: Draws a single 8-bit character row byte at text column x and pixel line y into FFrameBuffer
//    Function Inputs: x - character column (0..39); y - pixel row (0..199); c - 8-bit glyph row bitmap
void ScreenWindow::DrawCharToScreen(int x, int y, unsigned char c)
{
	if (x < 0 || x >= 40 || y < 0 || y >= C64Height) return;
	WriteGlyphRow32(&FFrameBuffer[(PalBorderYInt + y) * PalFrameWidthInt + PalBorderXInt + (x * 8)],
		c, FPalette[pencolour & 0x0F], FPalette[screencolour & 0x0F]);
	FBitmapDirty = true;
}

//    Function ScreenWindow::SetScreenInitial
//    Function Purpose: Fills the outer PAL border area of FFrameBuffer with the active VIC-II border color and requests redraw
void ScreenWindow::SetScreenInitial()
{
	if (Emu != nullptr)
	{
		Vic2 = reinterpret_cast<mVic2 *>(&Emu->ioMem[0x000]);
		InitialColour = Vic2->BorderColor;
	}
	const unsigned int borderCol = FPalette[InitialColour & 0x0F];
	for (int fy = 0; fy < PalFrameHeightInt; fy++)
	{
		unsigned int *rowPtr = &FFrameBuffer[fy * PalFrameWidthInt];
		if (fy < PalBorderYInt || fy >= PalBorderYInt + C64Height)
		{
			for (int fx = 0; fx < PalFrameWidthInt; fx++) rowPtr[fx] = borderCol;
		}
		else
		{
			for (int fx = 0; fx < PalBorderXInt; fx++) rowPtr[fx] = borderCol;
			for (int fx = PalBorderXInt + C64Width; fx < PalFrameWidthInt; fx++) rowPtr[fx] = borderCol;
		}
	}
	FBitmapDirty = true;
	if (IsVisible()) PresentFrame();
	else if (FHwnd != nullptr && ::IsWindow(FHwnd)) ::InvalidateRect(FHwnd, nullptr, FALSE);
}

void ScreenWindow::RefocusScreen()
{
	if (IsVisible()) Focus();
}

//    Function ScreenWindow::ToggleDebugForm
//    Function Purpose: Shows/focuses or hides the Debug main window while keeping keyboard state clean
void ScreenWindow::ToggleDebugForm()
{
	if (mainform == nullptr) return;
	if (mainform->IsVisible())
	{
		mainform->Hide();
		RefocusScreen();
	}
	else
	{
		ReleaseAllC64Keys();
		mainform->Show();
		mainform->BringToFront();
	}
}

//    Function ScreenWindow::SetFullscreen
//    Function Purpose: Toggles borderless monitor-spanning fullscreen mode, saving and restoring window style and placement
//    Function Inputs: fullscreen - true to enter fullscreen, false to restore windowed mode
void ScreenWindow::SetFullscreen(bool fullscreen)
{
	if (FHwnd == nullptr || !::IsWindow(FHwnd) || FFullscreen == fullscreen)
	{
		return;
	}

	if (fullscreen)
	{
		FSavedPlacement.length = sizeof(FSavedPlacement);
		::GetWindowPlacement(FHwnd, &FSavedPlacement);
		FSavedStyle = static_cast<DWORD>(::GetWindowLongPtrW(FHwnd, GWL_STYLE));
		FSavedExStyle = static_cast<DWORD>(::GetWindowLongPtrW(FHwnd, GWL_EXSTYLE));

		MONITORINFO mi = {};
		mi.cbSize = sizeof(mi);
		HMONITOR hMon = ::MonitorFromWindow(FHwnd, MONITOR_DEFAULTTONEAREST);
		if (!::GetMonitorInfoW(hMon, &mi))
		{
			return;
		}

		const DWORD fsStyle = (FSavedStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU)) | WS_POPUP;
		const DWORD fsExStyle = FSavedExStyle & ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);
		::SetWindowLongPtrW(FHwnd, GWL_STYLE, static_cast<LONG_PTR>(fsStyle));
		::SetWindowLongPtrW(FHwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(fsExStyle));
		::SetWindowPos(
			FHwnd,
			HWND_TOP,
			mi.rcMonitor.left,
			mi.rcMonitor.top,
			mi.rcMonitor.right - mi.rcMonitor.left,
			mi.rcMonitor.bottom - mi.rcMonitor.top,
			SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		FFullscreen = true;
	}
	else
	{
		::SetWindowLongPtrW(FHwnd, GWL_STYLE, static_cast<LONG_PTR>(FSavedStyle));
		::SetWindowLongPtrW(FHwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(FSavedExStyle));
		::SetWindowPlacement(FHwnd, &FSavedPlacement);
		::SetWindowPos(
			FHwnd,
			nullptr,
			0, 0, 0, 0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		FFullscreen = false;
	}

	::InvalidateRect(FHwnd, nullptr, FALSE);
	if (mainform != nullptr)
	{
		mainform->UpdateMenuChecks();
	}
}

//    Function ScreenWindow::ToggleFullscreen
//    Function Purpose: Switches between windowed and borderless fullscreen display modes
void ScreenWindow::ToggleFullscreen()
{
	SetFullscreen(!FFullscreen);
}

//    Function ScreenWindow::ShowContextMenu
//    Function Purpose: Builds and displays the right-click popup menu reflecting current disk, cart, tape, video, SID, theme, and run states
//    Function Inputs: screenX/screenY - screen-space menu anchor coordinates
void ScreenWindow::ShowContextMenu(int screenX, int screenY)
{
	ReleaseAllC64Keys();

	const bool vDiskMounted = (drive1541 != nullptr && drive1541->IsDiskMounted());
	const bool hwDiskMounted = (Emu != nullptr && Emu->Hw1541.IsDiskMounted());
	const bool diskMounted = vDiskMounted || hwDiskMounted;
	const bool cartActive = (Emu != nullptr && Emu->Cart.IsActive());
	const bool tapAttached = (Emu != nullptr && Emu->Datasette.IsAttached());
	const bool tapPlay = tapAttached && Emu->Datasette.IsPlayPressed();
	const bool isNtsc = (Emu != nullptr && Emu->VideoMode == VideoStandard::NTSC);
	const bool is8580 = (Emu != nullptr && Emu->Sid.GetModel() == SidModel::MOS8580);
	const bool muted = (Emu != nullptr && Emu->Sid.IsMuted());
	const bool running = (Emu != nullptr && Emu->Running);
	const bool dbgVisible = (mainform != nullptr && mainform->IsVisible());
	std::error_code ec;
	const bool quickSaveExists = std::filesystem::exists(GetQuickSavePath(), ec);

	HMENU menu = ::CreatePopupMenu();
	::AppendMenuW(menu, MF_STRING, IDM_PM_ATTACH_DISK, L"Attach Disk (1541)...");
	std::wstring ejectCap = L"Eject Disk (1541)";
	if (vDiskMounted)
	{
		ejectCap = L"Eject Disk (" + std::filesystem::path(drive1541->GetMountedFilePath()).filename().wstring() + L")";
	}
	::AppendMenuW(menu, MF_STRING | (diskMounted ? MF_ENABLED : MF_GRAYED), IDM_PM_EJECT_DISK, ejectCap.c_str());
	::AppendMenuW(menu, MF_STRING, IDM_PM_LOAD_PRG, L"Load PRG / T64...");

	HMENU stateMenu = ::CreatePopupMenu();
	::AppendMenuW(stateMenu, MF_STRING, IDM_PM_SAVE_STATE, L"Save State...");
	::AppendMenuW(stateMenu, MF_STRING, IDM_PM_LOAD_STATE, L"Load State...");
	::AppendMenuW(stateMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(stateMenu, MF_STRING, IDM_PM_QUICK_SAVE, L"Quick Save (F9)");
	::AppendMenuW(stateMenu, MF_STRING | (quickSaveExists ? MF_ENABLED : MF_GRAYED), IDM_PM_QUICK_LOAD, L"Quick Load (F10)");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(stateMenu), L"Save State");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

	HMENU cartMenu = ::CreatePopupMenu();
	::AppendMenuW(cartMenu, MF_STRING, IDM_PM_ATTACH_CART, L"Attach Cartridge (.CRT/.BIN)...");
	::AppendMenuW(cartMenu, MF_STRING | (cartActive ? MF_ENABLED : MF_GRAYED), IDM_PM_DETACH_CART, L"Detach Cartridge");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(cartMenu), L"Cartridge");

	HMENU tapeMenu = ::CreatePopupMenu();
	::AppendMenuW(tapeMenu, MF_STRING, IDM_PM_ATTACH_TAP, L"Attach Tape (.TAP)...");
	::AppendMenuW(tapeMenu, MF_STRING | (tapAttached ? MF_ENABLED : MF_GRAYED) | (tapPlay ? MF_CHECKED : MF_UNCHECKED), IDM_PM_TAPE_PLAY, L"Datasette Play");
	::AppendMenuW(tapeMenu, MF_STRING | (tapAttached ? MF_ENABLED : MF_GRAYED), IDM_PM_DETACH_TAP, L"Detach Tape");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(tapeMenu), L"Datasette (Tape)");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

	::AppendMenuW(menu, MF_STRING, IDM_PM_CONTROLLERS, L"Controllers Setup...");

	HMENU videoMenu = ::CreatePopupMenu();
	::AppendMenuW(videoMenu, MF_STRING | (!isNtsc ? MF_CHECKED : MF_UNCHECKED), IDM_PM_VIDEO_PAL, L"PAL (50 Hz)");
	::AppendMenuW(videoMenu, MF_STRING | (isNtsc ? MF_CHECKED : MF_UNCHECKED), IDM_PM_VIDEO_NTSC, L"NTSC (60 Hz)");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(videoMenu), L"Video Standard");

	HMENU audioMenu = ::CreatePopupMenu();
	::AppendMenuW(audioMenu, MF_STRING | (!is8580 ? MF_CHECKED : MF_UNCHECKED), IDM_PM_SID_6581, L"MOS 6581");
	::AppendMenuW(audioMenu, MF_STRING | (is8580 ? MF_CHECKED : MF_UNCHECKED), IDM_PM_SID_8580, L"MOS 8580");
	::AppendMenuW(audioMenu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(audioMenu, MF_STRING | (muted ? MF_CHECKED : MF_UNCHECKED), IDM_PM_MUTE_SID, L"Mute Audio");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(audioMenu), L"Audio (SID)");

	const AppHost::ThemeMode themeMode = AppHost::GetThemeMode();
	HMENU themeMenu = ::CreatePopupMenu();
	::AppendMenuW(themeMenu, MF_STRING | (themeMode == AppHost::ThemeMode::Auto ? MF_CHECKED : MF_UNCHECKED), IDM_PM_THEME_AUTO, L"Auto (System)");
	::AppendMenuW(themeMenu, MF_STRING | (themeMode == AppHost::ThemeMode::Light ? MF_CHECKED : MF_UNCHECKED), IDM_PM_THEME_LIGHT, L"Light");
	::AppendMenuW(themeMenu, MF_STRING | (themeMode == AppHost::ThemeMode::Dark ? MF_CHECKED : MF_UNCHECKED), IDM_PM_THEME_DARK, L"Dark");
	::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themeMenu), L"Theme");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

	::AppendMenuW(menu, MF_STRING, IDM_PM_WARM_RESET, L"Warm Reset");
	::AppendMenuW(menu, MF_STRING, IDM_PM_COLD_RESET, L"Cold Reset");
	::AppendMenuW(menu, MF_STRING, IDM_PM_RUN_STOP, running ? L"Stop Emulation" : L"Start / Resume Emulation");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

	::AppendMenuW(menu, MF_STRING | (FFullscreen ? MF_CHECKED : MF_UNCHECKED), IDM_PM_FULLSCREEN, L"Fullscreen (F11)");
	::AppendMenuW(menu, MF_STRING | (dbgVisible ? MF_CHECKED : MF_UNCHECKED), IDM_PM_DEBUG_WINDOW, L"Debug Window (F12)");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, IDM_PM_ABOUT, L"About mp64...");
	::AppendMenuW(menu, MF_STRING, IDM_PM_EXIT, L"Exit");

	::TrackPopupMenu(menu, TPM_RIGHTBUTTON, screenX, screenY, 0, FHwnd, nullptr);
	::DestroyMenu(menu);
}

//    Function ScreenWindow::OnContextCommand
//    Function Purpose: Dispatches right-click context menu item IDs to the corresponding DebugMainWindow, theme, or window handlers
//    Function Inputs: id - selected popup menu command ID
void ScreenWindow::OnContextCommand(WORD id)
{
	switch (id)
	{
		case IDM_PM_ATTACH_DISK:  if (mainform) mainform->Attach15411Click(); RefocusScreen(); break;
		case IDM_PM_EJECT_DISK:   if (mainform) mainform->EjectDisk1541(); RefocusScreen(); break;
		case IDM_PM_LOAD_PRG:     if (mainform) mainform->MenuLoadPrgT64Click(); RefocusScreen(); break;
		case IDM_PM_SAVE_STATE:   if (mainform) mainform->MenuSaveStateClick(); RefocusScreen(); break;
		case IDM_PM_LOAD_STATE:   if (mainform) mainform->MenuLoadStateClick(); RefocusScreen(); break;
		case IDM_PM_QUICK_SAVE:   if (mainform) mainform->MenuQuickSaveClick(); RefocusScreen(); break;
		case IDM_PM_QUICK_LOAD:   if (mainform) mainform->MenuQuickLoadClick(); RefocusScreen(); break;
		case IDM_PM_ATTACH_CART:  if (mainform) mainform->MenuAttachCartClick(); RefocusScreen(); break;
		case IDM_PM_DETACH_CART:  if (mainform) mainform->MenuDetachCartClick(); RefocusScreen(); break;
		case IDM_PM_ATTACH_TAP:   if (mainform) mainform->MenuAttachTapClick(); RefocusScreen(); break;
		case IDM_PM_TAPE_PLAY:    if (mainform) mainform->MenuToggleTapePlayClick(); RefocusScreen(); break;
		case IDM_PM_DETACH_TAP:   if (mainform) mainform->MenuDetachTapClick(); RefocusScreen(); break;
		case IDM_PM_CONTROLLERS:  if (mainform) mainform->Setup1Click(); break;
		case IDM_PM_VIDEO_PAL:    if (mainform) mainform->MenuVideoPalClick(); RefocusScreen(); break;
		case IDM_PM_VIDEO_NTSC:   if (mainform) mainform->MenuVideoNtscClick(); RefocusScreen(); break;
		case IDM_PM_SID_6581:     if (mainform) mainform->MenuSid6581Click(); RefocusScreen(); break;
		case IDM_PM_SID_8580:     if (mainform) mainform->MenuSid8580Click(); RefocusScreen(); break;
		case IDM_PM_MUTE_SID:     if (mainform) mainform->MenuToggleMuteClick(); RefocusScreen(); break;
		case IDM_PM_THEME_AUTO:   AppHost::SetThemeMode(AppHost::ThemeMode::Auto); if (mainform) mainform->UpdateMenuChecks(); RefocusScreen(); break;
		case IDM_PM_THEME_LIGHT:  AppHost::SetThemeMode(AppHost::ThemeMode::Light); if (mainform) mainform->UpdateMenuChecks(); RefocusScreen(); break;
		case IDM_PM_THEME_DARK:   AppHost::SetThemeMode(AppHost::ThemeMode::Dark); if (mainform) mainform->UpdateMenuChecks(); RefocusScreen(); break;
		case IDM_PM_WARM_RESET:   if (mainform) mainform->btnWormResetClick(); RefocusScreen(); break;
		case IDM_PM_COLD_RESET:   if (mainform) mainform->btnColdResetClick(); RefocusScreen(); break;
		case IDM_PM_RUN_STOP:
			if (mainform != nullptr)
			{
				if (Emu != nullptr && Emu->Running) mainform->Stop1Click();
				else if (Emu != nullptr && Emu->KernalRomLoaded) mainform->btnRunClick();
				else mainform->Emulate1Click();
			}
			RefocusScreen();
			break;
		case IDM_PM_FULLSCREEN:   ToggleFullscreen(); RefocusScreen(); break;
		case IDM_PM_DEBUG_WINDOW: ToggleDebugForm(); break;
		case IDM_PM_ABOUT:        AppHost::ShowAboutDialog(FHwnd); RefocusScreen(); break;
		case IDM_PM_EXIT:         Close(); break;
	}
}
