//---------------------------------------------------------------------------

#ifndef SonyHidControllerH
#define SonyHidControllerH
//---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
constexpr uint16_t SONY_VID            = 0x054Cu;
constexpr uint16_t SONY_PID_DUALSENSE  = 0x0CE6u;
constexpr uint16_t SONY_PID_DS_EDGE    = 0x0DF2u;
constexpr uint16_t SONY_PID_DS4_V1     = 0x05C4u;
constexpr uint16_t SONY_PID_DS4_V2     = 0x09CCu;
constexpr uint16_t SONY_PID_DS4_DONGLE = 0x0BA0u;

constexpr uint32_t SONY_BTN_SQUARE   = (1u << 0);
constexpr uint32_t SONY_BTN_CROSS    = (1u << 1);
constexpr uint32_t SONY_BTN_CIRCLE   = (1u << 2);
constexpr uint32_t SONY_BTN_TRIANGLE = (1u << 3);
constexpr uint32_t SONY_BTN_L1       = (1u << 4);
constexpr uint32_t SONY_BTN_R1       = (1u << 5);
constexpr uint32_t SONY_BTN_L2       = (1u << 6);
constexpr uint32_t SONY_BTN_R2       = (1u << 7);
constexpr uint32_t SONY_BTN_CREATE   = (1u << 8);
constexpr uint32_t SONY_BTN_OPTIONS  = (1u << 9);
constexpr uint32_t SONY_BTN_L3       = (1u << 10);
constexpr uint32_t SONY_BTN_R3       = (1u << 11);
constexpr uint32_t SONY_BTN_PS       = (1u << 12);
constexpr uint32_t SONY_BTN_TOUCHPAD = (1u << 13);
constexpr uint32_t SONY_BTN_MUTE     = (1u << 14);

constexpr uint32_t SONY_POV_CENTERED = 65535u;
constexpr size_t SONY_DS_BT_OUT_REPORT_LEN = 78u;

//    Data Structure SonyHidState
//    Purpose: Normalized snapshot of a Sony DualSense/DualShock 4 controller's connection, sticks, triggers, buttons, and POV hat
struct SonyHidState
{
	bool connected = false;
	bool isBluetooth = false;
	bool isDualSense = false;
	uint16_t pid = 0;
	int axes[6] = {};        // 0=LX, 1=LY, 2=RX, 3=RY (-100..+100); 4=L2, 5=R2 (0..+100 resting at 0)
	uint32_t buttons = 0;    // SONY_BTN_* bitmask
	uint32_t pov = SONY_POV_CENTERED;
};

//    Data Structure SonyHidDeviceInfo
//    Purpose: Public metadata entry describing an enumerated Sony HID controller for selection menus
struct SonyHidDeviceInfo
{
	int index = 0;
	uint16_t pid = 0;
	bool isBluetooth = false;
	bool connected = false;
	std::wstring displayName;
};

bool IsSupportedSonyPid(uint16_t pid);
bool IsDualSensePid(uint16_t pid);

// Pure report parser & Bluetooth output report helpers (also used directly by headless unit tests).
bool ParseSonyHidReport(
	uint16_t pid,
	uint16_t inputReportLen,
	const uint8_t *buf,
	size_t len,
	SonyHidState &outState);

uint32_t ComputeDualSenseBtCrc32(const uint8_t *reportBytes, size_t len);

void BuildDualSenseBtOutputReport0x31(
	uint8_t seq,
	bool releaseLightbarAnim,
	uint8_t playerLedMask,
	uint8_t r,
	uint8_t g,
	uint8_t b,
	uint8_t out78[SONY_DS_BT_OUT_REPORT_LEN]);

//    Data Structure SonyHidManager
//    Purpose: Singleton background manager handling native Windows HID discovery, Bluetooth init/keep-alive, and async reading of Sony controllers
class SonyHidManager
{
public:
	static SonyHidManager &Instance();

	void EnsureStarted();
	void Shutdown();

	std::vector<SonyHidDeviceInfo> EnumerateDevices();
	bool QueryState(int index, SonyHidState &outState);
	bool HasDeviceWithPid(uint16_t pid) const;
	size_t GetDeviceCount() const;

private:
	SonyHidManager();
	~SonyHidManager();

	SonyHidManager(const SonyHidManager &) = delete;
	SonyHidManager &operator=(const SonyHidManager &) = delete;

	struct Impl;
	Impl *FImpl;
};
//---------------------------------------------------------------------------
#endif
