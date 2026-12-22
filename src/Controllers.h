//---------------------------------------------------------------------------

#ifndef ControllersH
#define ControllersH
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
//    Data Structure ControllerDeviceType
//    Purpose: Identifies the backend input API or device class assigned to a C64 control port
enum class ControllerDeviceType : int
{
	None = 0,
	Keyboard = 1,
	XInput = 2,
	WinMM = 3,
	SonyHid = 4
};

//    Data Structure C64PortMode
//    Purpose: Selects whether a C64 control port behaves as a digital joystick or analog paddles
enum class C64PortMode : int
{
	Joystick = 0,
	Paddles = 1
};

//    Data Structure InputSourceKind
//    Purpose: Classifies the host input event bound to a C64 control slot (key, XInput, WinMM/SonyHID)
enum class InputSourceKind : int
{
	None = 0,
	Key = 1,
	XInputButton = 2,
	XInputAxisNeg = 3,
	XInputAxisPos = 4,
	XInputTrigger = 5,
	WinMMButton = 6,
	WinMMAxisNeg = 7,
	WinMMAxisPos = 8,
	WinMMPovDir = 9
};

//    Data Structure ControlBinding
//    Purpose: Pairs an InputSourceKind with its backend-specific key, button, axis, or POV code
struct ControlBinding
{
	InputSourceKind kind;
	int code;
};

//    Data Structure C64ControlSlot
//    Purpose: Enumerates the 7 mappable C64 control actions per port (4 directions + 3 fire buttons)
enum C64ControlSlot
{
	SlotTop = 0,
	SlotBottom = 1,
	SlotLeft = 2,
	SlotRight = 3,
	SlotFire1 = 4,
	SlotFire2 = 5,
	SlotFire3 = 6,
	SlotCount = 7
};

//    Data Structure C64PortMapping
//    Purpose: Stores the complete mode, device identity, and slot bindings for one C64 control port
struct C64PortMapping
{
	C64PortMode mode;
	ControllerDeviceType deviceType;
	int deviceIndex;
	std::wstring deviceName;
	ControlBinding bindings[SlotCount];
};

//    Data Structure WindowsControllerEntry
//    Purpose: Represents a selectable controller device listed in the Joystick Mapping dialog
struct WindowsControllerEntry
{
	ControllerDeviceType deviceType;
	int deviceIndex;
	std::wstring displayName;
};

//    Data Structure JoyMappingWindow
//    Purpose: Win32 configuration dialog for mapping keyboard, XInput, WinMM, and Sony HID devices to C64 ports 1 and 2
class JoyMappingWindow
{
private:
	HWND FHwnd;
	HWND FPortList;
	HWND FModeList;
	HWND FDeviceList;
	HWND FSlotEdits[SlotCount];
	HWND FBtnOk;
	HWND FBtnCancel;
	HWND FTooltip;
	HFONT FFont;
	HFONT FLabelFont;
	HBRUSH FTopBrush;
	HBRUSH FPanelBrush;
	HBRUSH FCaptureBrush;
	HBRUSH FWindowBrush;

	int FSelectedPort;
	int FCapturingSlot;
	bool FUpdatingUi;
	C64PortMapping FDraft[2];
	std::vector<WindowsControllerEntry> FDetectedDevices;
	unsigned long FBaseButtons;
	int FBaseAxisScaled[6];
	int FBasePovDir;
	bool FBaseKeys[256];
	bool FDestroying;

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	static LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
	LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

	void CreateControls(HWND hwnd);
	void RefreshWindowsControllers();
	void LoadPortToUi();
	void BeginCapture(int slot);
	void CancelCapture();
	void ApplyCapturedBinding(const ControlBinding &binding);
	void SetEditTooltip(HWND edit, const std::wstring &hint);
	HWND GetEditForSlot(int slot) const;
	int GetSlotForEdit(HWND edit) const;
	void OnCaptureTimerTick();
	void OnShow();
	void OnOk();
	void OnCancel();

public:
	JoyMappingWindow();
	~JoyMappingWindow();

	bool Create(HWND owner);
	void Show();
	void Hide();
	bool IsVisible() const;
	HWND GetHwnd() const { return FHwnd; }
};

void PollC64Controllers();
bool IsKeyBoundToC64Controller(WORD vk);
void ShutdownControllers();

//---------------------------------------------------------------------------
extern JoyMappingWindow *frmJoyMapping;
//---------------------------------------------------------------------------
#endif
