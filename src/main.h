//---------------------------------------------------------------------------

#ifndef mainH
#define mainH
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
#include "m6502Emulator.h"
#include "SaveState.h"
//---------------------------------------------------------------------------
class CIA1;
class CIA2;
class Virtual1541;

//    Data Structure DebugMainWindow
//    Purpose: Main debugger and control window managing menus, register/memory panels, ROM/media loading, resets, save states, and emulation lifecycle
class DebugMainWindow
{
private:
	HWND FHwnd;
	HWND FDebugOutput;
	HWND FNote;
	HWND FEdtAddress;
	HWND FEdtStatus;
	HWND FEdtStatusFlag;
	HWND FEdtDumpMemory;
	HWND FEdtBreak;
	HWND FEdtRunFrom;
	HWND FEdtPokeAddress;
	HWND FEdtPokeValue;
	HWND FLblTest;
	HWND FLblRep;
	HWND FBtnDisassemble;
	HWND FBtnUpdate;
	HWND FBtnEmulate;
	HWND FBtnLoadTests;
	HWND FBtnClearMemo;
	HWND FBtnClearRegisters;
	HWND FBtnIrq;
	HWND FBtnColdReset;
	HWND FBtnWarmReset;
	HWND FBtnDumpStack;
	HWND FBtnDumpMemory;
	HWND FBtnPoke;
	HWND FChkBreakIrq;

	HMENU FMainMenu;
	HMENU FFileMenu;
	HMENU FEmulateMenu;
	HMENU FDriveMenu;
	HMENU FWinMenu;
	PendingCiaSnapshot FPendingCiaState;
	HFONT FUiFont;
	HFONT FDebugFont;
	HFONT FNoteFont;
	HBRUSH FBgBrush;
	HBRUSH FStatusBrush;
	bool FUsingRichEdit;
	bool FClosing;
	bool FDestroying;
	bool FIrqTimerEnabled;

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
	void CreateMenus(HWND hwnd);
	void CreateControls(HWND hwnd);
	void LayoutControls(int width, int height);
	void RefreshDpiControls();
	void ApplyTheme();
	void StopCiaThreads();
	void ResetCiaMemDefaults();
	void PerformReset(bool coldReset);
	void SetIrqTimerEnabled(bool enabled);
	void OnIrqTimer();

public:
	DebugMainWindow();
	~DebugMainWindow();

	bool Create();
	HWND GetHwnd() const { return FHwnd; }
	bool IsVisible() const;
	bool IsDestroying() const { return FDestroying; }
	bool IsAlive() const { return !FDestroying && FHwnd != nullptr && ::IsWindow(FHwnd) && FDebugOutput != nullptr; }
	void Show();
	void Hide();
	void BringToFront();
	void UpdateMenuChecks();

	void ShutdownEmulator();
	void EjectDisk1541();
	void LoadRoms();
	void Output(const std::string &s);
	void Output(const char *s);
	void OutputHex(int val);
	void Output(int val);
	void ClearOutput();
	void ClearNoteOutput();
	void OutputNote(const char *s);
	void OutputNote(const std::string &s);
	void SetRegisterStatusText(const std::string &status, const std::string &flags, const std::string &test);
	void ScrollDebugOutputToEnd();
	unsigned short GetDumpLocation();

	void btnDisassembleClick();
	void btnUdateClick();
	void btnDumpMemoryClick();
	void btnEmulateClick();
	void btnDumpStackClick();
	void btnLoadRomsClick();
	void btnStepClick();
	void btnStopClick();
	void btnRunClick();
	void btnPokeClick();
	void btnLoadTestsClick();
	void bntClearMemoClick();
	void btnClearRegistersClick();
	void btnIRQTriggerClick();
	void cbxBreakIRQClick();
	void btn1541Click();
	void btnColdResetClick();
	void btnWormResetClick();
	void N2Click();
	void Emulate1Click();
	void Stop1Click();
	void Attach15411Click();
	void AttachDisc1Click();
	void Setup1Click();
	void MenuLoadPrgT64Click();
	void MenuAttachCartClick();
	void MenuDetachCartClick();
	void MenuAttachTapClick();
	void MenuToggleTapePlayClick();
	void MenuDetachTapClick();
	void MenuVideoPalClick();
	void MenuVideoNtscClick();
	void MenuSid6581Click();
	void MenuSid8580Click();
	void MenuToggleMuteClick();
	void MenuSaveStateClick();
	void MenuLoadStateClick();
	void MenuQuickSaveClick();
	void MenuQuickLoadClick();
	void MenuToggleFullscreenClick();
};

extern mEmulator *Emu;
extern CIA1 *cia1;
extern CIA2 *cia2;
extern Virtual1541 *drive1541;
extern char opcodemap[256][40];
extern DebugMainWindow *mainform;
//---------------------------------------------------------------------------
#endif
