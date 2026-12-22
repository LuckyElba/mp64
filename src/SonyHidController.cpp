//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "SonyHidController.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
//---------------------------------------------------------------------------
namespace
{
	//    Data Structure HidP_Caps_Raw
	//    Purpose: ABI-compatible mirror of Windows HIDP_CAPS for dynamically resolved HidP_GetCaps calls
	struct HidP_Caps_Raw
	{
		USHORT Usage;
		USHORT UsagePage;
		USHORT InputReportByteLength;
		USHORT OutputReportByteLength;
		USHORT FeatureReportByteLength;
		USHORT Reserved[17];
		USHORT NumberLinkCollectionNodes;
		USHORT NumberInputButtonCaps;
		USHORT NumberInputValueCaps;
		USHORT NumberInputDataIndices;
		USHORT NumberOutputButtonCaps;
		USHORT NumberOutputValueCaps;
		USHORT NumberOutputDataIndices;
		USHORT NumberFeatureButtonCaps;
		USHORT NumberFeatureValueCaps;
		USHORT NumberFeatureDataIndices;
	};

	using PFN_HidD_GetProductString = BOOLEAN(WINAPI *)(HANDLE, PVOID, ULONG);
	using PFN_HidD_GetPreparsedData = BOOLEAN(WINAPI *)(HANDLE, void **);
	using PFN_HidD_FreePreparsedData = BOOLEAN(WINAPI *)(void *);
	using PFN_HidD_GetFeature = BOOLEAN(WINAPI *)(HANDLE, PVOID, ULONG);
	using PFN_HidD_SetOutputReport = BOOLEAN(WINAPI *)(HANDLE, PVOID, ULONG);
	using PFN_HidP_GetCaps = LONG(WINAPI *)(void *, HidP_Caps_Raw *);

	//    Data Structure HidApi
	//    Purpose: Holds dynamically loaded hid.dll module handle and function pointers for metadata and report I/O
	struct HidApi
	{
		bool initialized = false;
		HMODULE mod = nullptr;
		PFN_HidD_GetProductString getProductString = nullptr;
		PFN_HidD_GetPreparsedData getPreparsedData = nullptr;
		PFN_HidD_FreePreparsedData freePreparsedData = nullptr;
		PFN_HidD_GetFeature getFeature = nullptr;
		PFN_HidD_SetOutputReport setOutputReport = nullptr;
		PFN_HidP_GetCaps getCaps = nullptr;
	};

	HidApi gHidApi;

	//    Function EnsureHidApiLoaded
	//    Function Purpose: Lazily loads hid.dll and resolves required HidD_*/HidP_* function pointers once
	void EnsureHidApiLoaded()
	{
		if (gHidApi.initialized)
		{
			return;
		}
		gHidApi.initialized = true;
		gHidApi.mod = ::LoadLibraryW(L"hid.dll");
		if (gHidApi.mod != nullptr)
		{
			gHidApi.getProductString = reinterpret_cast<PFN_HidD_GetProductString>(
				::GetProcAddress(gHidApi.mod, "HidD_GetProductString"));
			gHidApi.getPreparsedData = reinterpret_cast<PFN_HidD_GetPreparsedData>(
				::GetProcAddress(gHidApi.mod, "HidD_GetPreparsedData"));
			gHidApi.freePreparsedData = reinterpret_cast<PFN_HidD_FreePreparsedData>(
				::GetProcAddress(gHidApi.mod, "HidD_FreePreparsedData"));
			gHidApi.getFeature = reinterpret_cast<PFN_HidD_GetFeature>(
				::GetProcAddress(gHidApi.mod, "HidD_GetFeature"));
			gHidApi.setOutputReport = reinterpret_cast<PFN_HidD_SetOutputReport>(
				::GetProcAddress(gHidApi.mod, "HidD_SetOutputReport"));
			gHidApi.getCaps = reinterpret_cast<PFN_HidP_GetCaps>(
				::GetProcAddress(gHidApi.mod, "HidP_GetCaps"));
		}
	}

	//    Function ScaleStickByte
	//    Function Purpose: Converts an unsigned 8-bit thumbstick report byte (0..255) into a clamped signed percentage (-100..+100)
	//    Function Inputs: raw - raw thumbstick byte
	//    Function Output: Scaled integer in [-100, +100]
	inline int ScaleStickByte(uint8_t raw)
	{
		// 0 -> -100, 127/128 -> ~0, 255 -> +100
		const double norm = (static_cast<double>(raw) - 127.5) / 127.5;
		int v = static_cast<int>(std::round(norm * 100.0));
		if (v < -100) v = -100;
		if (v > 100) v = 100;
		return v;
	}

	//    Function ScaleTriggerByte
	//    Function Purpose: Converts an unsigned 8-bit analog trigger byte (0..255) into a clamped percentage (0..100)
	//    Function Inputs: raw - raw trigger byte
	//    Function Output: Scaled integer in [0, 100]
	inline int ScaleTriggerByte(uint8_t raw)
	{
		// Resting trigger is 0 -> 0; fully pulled 255 -> 100
		int v = static_cast<int>(std::round((static_cast<double>(raw) / 255.0) * 100.0));
		if (v < 0) v = 0;
		if (v > 100) v = 100;
		return v;
	}

	//    Function DecodeHatPov
	//    Function Purpose: Converts a 4-bit Sony D-Pad hat nibble (0..7) into WinMM POV hundredths of a degree
	//    Function Inputs: hat - raw 4-bit hat value
	//    Function Output: Angle in [0, 31500] or SONY_POV_CENTERED if neutral
	inline uint32_t DecodeHatPov(uint8_t hat)
	{
		if (hat <= 7u)
		{
			return static_cast<uint32_t>(hat) * 4500u;
		}
		return SONY_POV_CENTERED;
	}

	//    Function DecodeSonyButtons
	//    Function Purpose: Unpacks the 3 Sony HID button bytes into a SONY_BTN_* bitmask
	//    Function Inputs: b0/b1/b2 - raw button report bytes; isDualSense - enables Mute button decoding
	//    Function Output: Combined 32-bit SONY_BTN_* flag mask
	inline uint32_t DecodeSonyButtons(uint8_t b0, uint8_t b1, uint8_t b2, bool isDualSense)
	{
		uint32_t btns = 0;
		if (b0 & 0x10u) btns |= SONY_BTN_SQUARE;
		if (b0 & 0x20u) btns |= SONY_BTN_CROSS;
		if (b0 & 0x40u) btns |= SONY_BTN_CIRCLE;
		if (b0 & 0x80u) btns |= SONY_BTN_TRIANGLE;

		if (b1 & 0x01u) btns |= SONY_BTN_L1;
		if (b1 & 0x02u) btns |= SONY_BTN_R1;
		if (b1 & 0x04u) btns |= SONY_BTN_L2;
		if (b1 & 0x08u) btns |= SONY_BTN_R2;
		if (b1 & 0x10u) btns |= SONY_BTN_CREATE;
		if (b1 & 0x20u) btns |= SONY_BTN_OPTIONS;
		if (b1 & 0x40u) btns |= SONY_BTN_L3;
		if (b1 & 0x80u) btns |= SONY_BTN_R3;

		if (b2 & 0x01u) btns |= SONY_BTN_PS;
		if (b2 & 0x02u) btns |= SONY_BTN_TOUCHPAD;
		if (isDualSense && (b2 & 0x04u)) btns |= SONY_BTN_MUTE;
		return btns;
	}

	//    Function DefaultSonyName
	//    Function Purpose: Returns a fallback human-readable controller name for a supported Sony USB PID
	//    Function Inputs: pid - USB product ID
	//    Function Output: Default wide controller display name
	std::wstring DefaultSonyName(uint16_t pid)
	{
		switch (pid)
		{
			case SONY_PID_DUALSENSE:  return L"DualSense Wireless Controller";
			case SONY_PID_DS_EDGE:    return L"DualSense Edge Wireless Controller";
			case SONY_PID_DS4_V1:
			case SONY_PID_DS4_V2:
			case SONY_PID_DS4_DONGLE: return L"DualShock 4 Wireless Controller";
			default:                  return L"Sony Wireless Controller";
		}
	}

	//    Data Structure DiscoveredHidDevice
	//    Purpose: Temporary metadata record gathered for each Sony gamepad found by Raw Input enumeration
	struct DiscoveredHidDevice
	{
		std::wstring path;
		std::wstring productName;
		uint16_t pid = 0;
		uint16_t inputReportLen = 0;
		uint16_t outputReportLen = 0;
		uint16_t featureReportLen = 0;
		bool isBluetooth = false;
		bool metadataQueried = false;
	};

	//    Function ScanSonyHidDevices
	//    Function Purpose: Enumerates supported Sony HID gamepads via Raw Input and queries metadata only for paths not already open
	//    Function Inputs: alreadyOpenPaths - device paths currently streaming (skipped for control requests to protect BT links)
	//    Function Output: Path-sorted list of discovered Sony HID devices
	std::vector<DiscoveredHidDevice> ScanSonyHidDevices(const std::vector<std::wstring> &alreadyOpenPaths)
	{
		EnsureHidApiLoaded();
		std::vector<DiscoveredHidDevice> found;

		UINT numDevices = 0;
		const UINT entrySize = sizeof(RAWINPUTDEVICELIST);
		if (::GetRawInputDeviceList(nullptr, &numDevices, entrySize) != 0 || numDevices == 0)
		{
			return found;
		}
		std::vector<RAWINPUTDEVICELIST> list(numDevices);
		const UINT count = ::GetRawInputDeviceList(list.data(), &numDevices, entrySize);
		if (count == static_cast<UINT>(-1))
		{
			return found;
		}

		for (UINT i = 0; i < count; i++)
		{
			if (list[i].dwType != RIM_TYPEHID)
			{
				continue;
			}
			RID_DEVICE_INFO info = {};
			info.cbSize = sizeof(info);
			UINT infoSize = sizeof(info);
			if (::GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &infoSize) == static_cast<UINT>(-1))
			{
				continue;
			}
			if (info.hid.dwVendorId != SONY_VID ||
			    !IsSupportedSonyPid(static_cast<uint16_t>(info.hid.dwProductId)) ||
			    info.hid.usUsagePage != 0x01u ||
			    info.hid.usUsage != 0x05u)
			{
				continue;
			}

			UINT nameLen = 0;
			if (::GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, nullptr, &nameLen) == static_cast<UINT>(-1) || nameLen == 0)
			{
				continue;
			}
			std::wstring path(nameLen, L'\0');
			if (::GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, path.data(), &nameLen) == static_cast<UINT>(-1))
			{
				continue;
			}
			while (!path.empty() && path.back() == L'\0')
			{
				path.pop_back();
			}
			if (path.empty())
			{
				continue;
			}

			DiscoveredHidDevice dev;
			dev.path = path;
			dev.pid = static_cast<uint16_t>(info.hid.dwProductId);
			dev.productName = DefaultSonyName(dev.pid);
			dev.inputReportLen = 78u;
			dev.outputReportLen = 547u;
			dev.featureReportLen = 547u;
			dev.isBluetooth = true;

			// Never send HID control requests (HidD_GetProductString / CreateFileW) to already-open paths;
			// spamming BT control traffic while streaming can stall or drop Bluetooth HID links.
			const bool isAlreadyOpen = std::find(alreadyOpenPaths.begin(), alreadyOpenPaths.end(), path) != alreadyOpenPaths.end();
			if (!isAlreadyOpen)
			{
				// Query metadata passively (desired access = 0)
				HANDLE hMeta = ::CreateFileW(
					path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
					nullptr, OPEN_EXISTING, 0, nullptr);
				if (hMeta != INVALID_HANDLE_VALUE)
				{
					dev.metadataQueried = true;
					if (gHidApi.getProductString != nullptr)
					{
						wchar_t prodBuf[128] = {};
						if (gHidApi.getProductString(hMeta, prodBuf, sizeof(prodBuf)) && prodBuf[0] != L'\0')
						{
							dev.productName = prodBuf;
						}
					}
					if (gHidApi.getPreparsedData != nullptr && gHidApi.freePreparsedData != nullptr && gHidApi.getCaps != nullptr)
					{
						void *ppd = nullptr;
						if (gHidApi.getPreparsedData(hMeta, &ppd) && ppd != nullptr)
						{
							HidP_Caps_Raw caps = {};
							if (gHidApi.getCaps(ppd, &caps) > 0 && caps.InputReportByteLength > 0)
							{
								dev.inputReportLen = caps.InputReportByteLength;
								dev.isBluetooth = (caps.InputReportByteLength != 64u);
								if (caps.OutputReportByteLength > 0)
								{
									dev.outputReportLen = caps.OutputReportByteLength;
								}
								else
								{
									dev.outputReportLen = dev.isBluetooth ? 547u : 64u;
								}
								if (caps.FeatureReportByteLength > 0)
								{
									dev.featureReportLen = caps.FeatureReportByteLength;
								}
								else
								{
									dev.featureReportLen = dev.isBluetooth ? 547u : 64u;
								}
							}
							gHidApi.freePreparsedData(ppd);
						}
					}
					::CloseHandle(hMeta);
				}
			}

			found.push_back(std::move(dev));
		}

		// Stable ordering by path
		std::sort(found.begin(), found.end(), [](const DiscoveredHidDevice &a, const DiscoveredHidDevice &b) {
			return a.path < b.path;
		});
		return found;
	}
} // namespace

//---------------------------------------------------------------------------
//    Function IsSupportedSonyPid
//    Function Purpose: Checks whether a USB PID belongs to a supported DualSense, DualSense Edge, or DualShock 4 controller
//    Function Inputs: pid - USB product ID
//    Function Output: true if supported
bool IsSupportedSonyPid(uint16_t pid)
{
	switch (pid)
	{
		case SONY_PID_DUALSENSE:
		case SONY_PID_DS_EDGE:
		case SONY_PID_DS4_V1:
		case SONY_PID_DS4_V2:
		case SONY_PID_DS4_DONGLE:
			return true;
		default:
			return false;
	}
}

//    Function IsDualSensePid
//    Function Purpose: Checks whether a USB PID identifies a DualSense or DualSense Edge controller
//    Function Inputs: pid - USB product ID
//    Function Output: true for DualSense family PIDs
bool IsDualSensePid(uint16_t pid)
{
	return pid == SONY_PID_DUALSENSE || pid == SONY_PID_DS_EDGE;
}

//    Function ParseSonyHidReport
//    Function Purpose: Decodes DualSense/DualShock 4 USB and Bluetooth input reports (0x01, 0x11, 0x31) into normalized SonyHidState
//    Function Inputs: pid - device PID; inputReportLen - expected report length; buf/len - raw HID report bytes
//    Function Output: outState - populated controller state; returns true if report was recognized and parsed
//    Error handling: Rejects null pointers, short buffers, and unknown report IDs without mutating outState
bool ParseSonyHidReport(
	uint16_t pid,
	uint16_t inputReportLen,
	const uint8_t *buf,
	size_t len,
	SonyHidState &outState)
{
	if (buf == nullptr || len < 10)
	{
		return false;
	}

	const uint8_t reportId = buf[0];
	const bool isDS = IsDualSensePid(pid);
	uint8_t lx = 128, ly = 128, rx = 128, ry = 128;
	uint8_t l2 = 0, r2 = 0;
	uint8_t b0 = 0, b1 = 0, b2 = 0;
	bool isBT = (inputReportLen != 64u);

	if (isDS)
	{
		if (reportId == 0x31u)
		{
			// DualSense Bluetooth Enhanced Report (78 bytes)
			if (len < 12) return false;
			lx = buf[2]; ly = buf[3]; rx = buf[4]; ry = buf[5];
			l2 = buf[6]; r2 = buf[7];
			b0 = buf[9]; b1 = buf[10]; b2 = buf[11];
			isBT = true;
		}
		else if (reportId == 0x01u && inputReportLen == 64u)
		{
			// DualSense USB Report (64 bytes)
			if (len < 11) return false;
			lx = buf[1]; ly = buf[2]; rx = buf[3]; ry = buf[4];
			l2 = buf[5]; r2 = buf[6];
			b0 = buf[8]; b1 = buf[9]; b2 = buf[10];
			isBT = false;
		}
		else if (reportId == 0x01u)
		{
			// DualSense Bluetooth Basic Report (10 bytes, or 78-byte buffer carrying report 0x01)
			if (len < 10) return false;
			lx = buf[1]; ly = buf[2]; rx = buf[3]; ry = buf[4];
			b0 = buf[5]; b1 = buf[6]; b2 = buf[7];
			l2 = buf[8]; r2 = buf[9];
			isBT = true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		// DualShock 4
		if (reportId == 0x11u)
		{
			// DS4 Bluetooth Enhanced Report (78 bytes)
			if (len < 12) return false;
			lx = buf[3]; ly = buf[4]; rx = buf[5]; ry = buf[6];
			b0 = buf[7]; b1 = buf[8]; b2 = buf[9];
			l2 = buf[10]; r2 = buf[11];
			isBT = true;
		}
		else if (reportId == 0x01u)
		{
			// DS4 USB or Bluetooth Basic Report
			if (len < 10) return false;
			lx = buf[1]; ly = buf[2]; rx = buf[3]; ry = buf[4];
			b0 = buf[5]; b1 = buf[6]; b2 = buf[7];
			l2 = buf[8]; r2 = buf[9];
		}
		else
		{
			return false;
		}
	}

	outState.connected = true;
	outState.isBluetooth = isBT;
	outState.isDualSense = isDS;
	outState.pid = pid;
	outState.axes[0] = ScaleStickByte(lx);
	outState.axes[1] = ScaleStickByte(ly);
	outState.axes[2] = ScaleStickByte(rx);
	outState.axes[3] = ScaleStickByte(ry);
	outState.axes[4] = ScaleTriggerByte(l2);
	outState.axes[5] = ScaleTriggerByte(r2);
	outState.pov = DecodeHatPov(static_cast<uint8_t>(b0 & 0x0Fu));
	outState.buttons = DecodeSonyButtons(b0, b1, b2, isDS);
	return true;
}

//    Function ComputeDualSenseBtCrc32
//    Function Purpose: Computes the DualSense Bluetooth output report CRC-32 seeded with HID transaction header 0xA2
//    Function Inputs: reportBytes - report payload bytes before trailing CRC; len - payload length
//    Function Output: 32-bit CRC-32 value
uint32_t ComputeDualSenseBtCrc32(const uint8_t *reportBytes, size_t len)
{
	auto updateCrc = [](uint32_t crc, uint8_t byte) -> uint32_t {
		crc ^= static_cast<uint32_t>(byte);
		for (int bit = 0; bit < 8; bit++)
		{
			if (crc & 1u)
			{
				crc = (crc >> 1) ^ 0xEDB88320u;
			}
			else
			{
				crc >>= 1;
			}
		}
		return crc;
	};

	uint32_t crc = 0xFFFFFFFFu;
	// DualSense Bluetooth output report CRC-32 is seeded with HID transaction header 0xA2 (DATA | OUTPUT)
	crc = updateCrc(crc, 0xA2u);
	if (reportBytes != nullptr)
	{
		for (size_t i = 0; i < len; i++)
		{
			crc = updateCrc(crc, reportBytes[i]);
		}
	}
	return ~crc;
}

//    Function BuildDualSenseBtOutputReport0x31
//    Function Purpose: Builds a 78-byte DualSense Bluetooth output report (0x31) with sequence tag, LED/lightbar settings, and trailing CRC-32
//    Function Inputs: seq - rolling 4-bit sequence counter; releaseLightbarAnim - true to stop boot pulse; playerLedMask - player LED bits; r/g/b - lightbar color
//    Function Output: out78 - filled 78-byte Bluetooth output report buffer
void BuildDualSenseBtOutputReport0x31(
	uint8_t seq,
	bool releaseLightbarAnim,
	uint8_t playerLedMask,
	uint8_t r,
	uint8_t g,
	uint8_t b,
	uint8_t out78[SONY_DS_BT_OUT_REPORT_LEN])
{
	std::memset(out78, 0, SONY_DS_BT_OUT_REPORT_LEN);
	out78[0] = 0x31u;                                        // report_id (DS_OUTPUT_REPORT_BT)
	out78[1] = static_cast<uint8_t>((seq & 0x0Fu) << 4);     // seq_tag (rolling 4-bit seq in high nibble)
	out78[2] = 0x10u;                                        // tag (DS_OUTPUT_TAG)

	// struct dualsense_output_report_common starts at byte offset 3 (47 bytes: out78[3..49])
	out78[3] = 0x00u;                                        // valid_flag0 (no rumble/trigger changes)
	if (releaseLightbarAnim)
	{
		out78[41] = 0x02u;                                   // common[38] = valid_flag2 (LIGHTBAR_SETUP_CONTROL_ENABLE)
		out78[44] = 0x02u;                                   // common[41] = lightbar_setup (LIGHT_OUT, stop pulse anim)
	}
	else
	{
		out78[4]  = 0x14u;                                   // common[1]  = valid_flag1 (LIGHTBAR 0x04 | PLAYER_LED 0x10)
		out78[45] = 0x00u;                                   // common[42] = led_brightness (high)
		out78[46] = playerLedMask;                           // common[43] = player_leds
		out78[47] = r;                                       // common[44] = lightbar_red
		out78[48] = g;                                       // common[45] = lightbar_green
		out78[49] = b;                                       // common[46] = lightbar_blue
	}

	const uint32_t crc = ComputeDualSenseBtCrc32(out78, 74u);
	out78[74] = static_cast<uint8_t>(crc & 0xFFu);
	out78[75] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
	out78[76] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
	out78[77] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

//---------------------------------------------------------------------------
//    Data Structure SonyHidManager::Impl
//    Purpose: Private implementation owning open overlapped HID handles, device snapshot list, stop event, and background reader thread
struct SonyHidManager::Impl
{
	//    Data Structure DeviceSlot
	//    Purpose: Tracks one connected Sony HID controller's metadata, overlapped I/O handles, read buffer, and latest parsed state
	struct DeviceSlot
	{
		std::wstring path;
		std::wstring displayName;
		uint16_t pid = 0;
		uint16_t inputReportLen = 78;
		uint16_t outputReportLen = 547;
		uint16_t featureReportLen = 547;
		bool isBluetooth = true;
		bool canWrite = false;
		uint8_t outputSeq = 0;
		ULONGLONG lastKeepAliveMs = 0;

		HANDLE handle = INVALID_HANDLE_VALUE;
		HANDLE readEvent = nullptr;
		HANDLE writeEvent = nullptr;
		OVERLAPPED ov = {};
		bool readPending = false;
		std::vector<uint8_t> readBuf;

		SonyHidState state;
	};

	mutable std::mutex mutex;
	std::vector<std::unique_ptr<DeviceSlot>> slots;
	HANDLE stopEvent = nullptr;
	std::thread worker;
	std::atomic<bool> started{ false };
	std::atomic<bool> stopping{ false };

	//    Function CloseSlotHandle
	//    Function Purpose: Cancels any pending overlapped read, waits for completion, and closes device and event handles for a slot
	//    Function Inputs: slot - device slot to tear down
	void CloseSlotHandle(DeviceSlot &slot)
	{
		if (slot.handle != INVALID_HANDLE_VALUE)
		{
			if (slot.readPending)
			{
				::CancelIoEx(slot.handle, &slot.ov);
				DWORD transferred = 0;
				::GetOverlappedResult(slot.handle, &slot.ov, &transferred, TRUE);
				slot.readPending = false;
			}
			::CloseHandle(slot.handle);
			slot.handle = INVALID_HANDLE_VALUE;
		}
		if (slot.readEvent != nullptr)
		{
			::CloseHandle(slot.readEvent);
			slot.readEvent = nullptr;
		}
		if (slot.writeEvent != nullptr)
		{
			::CloseHandle(slot.writeEvent);
			slot.writeEvent = nullptr;
		}
		slot.canWrite = false;
	}

	//    Function SendDualSenseBtOutput
	//    Function Purpose: Transmits a 0x31 Bluetooth output report (lightbar/LED init or keep-alive) to a DualSense controller
	//    Function Inputs: slot - target DualSense slot; releaseLightbarAnim - true to stop default pulse animation
	//    Error handling: Handles async I/O timeouts via CancelIoEx and falls back to HidD_SetOutputReport when WriteFile rejects the buffer
	void SendDualSenseBtOutput(DeviceSlot &slot, bool releaseLightbarAnim)
	{
		if (!slot.isBluetooth || !IsDualSensePid(slot.pid) || !slot.canWrite ||
		    slot.handle == INVALID_HANDLE_VALUE || slot.writeEvent == nullptr)
		{
			return;
		}

		uint8_t report78[SONY_DS_BT_OUT_REPORT_LEN] = {};
		// Player 1 center LED (0x04), C64-ish blue lightbar (0x35, 0x28, 0xC0)
		BuildDualSenseBtOutputReport0x31(
			slot.outputSeq,
			releaseLightbarAnim,
			0x04u,
			0x35u,
			0x28u,
			0xC0u,
			report78);
		slot.outputSeq = static_cast<uint8_t>((slot.outputSeq + 1u) & 0x0Fu);

		const size_t writeLen = std::max<size_t>(slot.outputReportLen, SONY_DS_BT_OUT_REPORT_LEN);
		std::vector<uint8_t> writeBuf(writeLen, 0);
		std::memcpy(writeBuf.data(), report78, SONY_DS_BT_OUT_REPORT_LEN);

		::ResetEvent(slot.writeEvent);
		OVERLAPPED wov = {};
		wov.hEvent = slot.writeEvent;
		DWORD written = 0;
		const BOOL ok = ::WriteFile(
			slot.handle,
			writeBuf.data(),
			static_cast<DWORD>(writeBuf.size()),
			&written,
			&wov);
		if (!ok)
		{
			const DWORD err = ::GetLastError();
			if (err == ERROR_IO_PENDING)
			{
				const DWORD wres = ::WaitForSingleObject(slot.writeEvent, 150u);
				if (wres == WAIT_OBJECT_0)
				{
					::GetOverlappedResult(slot.handle, &wov, &written, FALSE);
				}
				else
				{
					::CancelIoEx(slot.handle, &wov);
					::GetOverlappedResult(slot.handle, &wov, &written, TRUE);
				}
			}
			else if ((err == ERROR_INVALID_USER_BUFFER || err == ERROR_INVALID_PARAMETER) &&
			         gHidApi.setOutputReport != nullptr)
			{
				gHidApi.setOutputReport(slot.handle, report78, static_cast<ULONG>(SONY_DS_BT_OUT_REPORT_LEN));
			}
		}
	}

	//    Function InitDualSenseBluetooth
	//    Function Purpose: Requests Feature Report 0x05 to switch a Bluetooth DualSense into full 0x31 reporting and initializes player/lightbar LEDs
	//    Function Inputs: slot - newly opened Bluetooth DualSense slot
	//    Error handling: Falls back to a 41-byte Feature Report 0x05 read if full-length query fails
	void InitDualSenseBluetooth(DeviceSlot &slot)
	{
		if (!slot.isBluetooth || !IsDualSensePid(slot.pid) || slot.handle == INVALID_HANDLE_VALUE)
		{
			return;
		}

		// Reading calibration Feature Report 0x05 switches the DualSense into full Bluetooth reporting (0x31)
		if (gHidApi.getFeature != nullptr)
		{
			const size_t featLen = std::max<size_t>(slot.featureReportLen, 64u);
			std::vector<uint8_t> featBuf(featLen, 0);
			featBuf[0] = 0x05u;
			if (!gHidApi.getFeature(slot.handle, featBuf.data(), static_cast<ULONG>(featBuf.size())))
			{
				uint8_t feat41[41] = {};
				feat41[0] = 0x05u;
				gHidApi.getFeature(slot.handle, feat41, static_cast<ULONG>(sizeof(feat41)));
			}
		}

		SendDualSenseBtOutput(slot, true);
		SendDualSenseBtOutput(slot, false);
		slot.lastKeepAliveMs = ::GetTickCount64();
	}

	//    Function ResetSlotState
	//    Function Purpose: Marks a device slot disconnected and zeroes its axes/buttons under mutex protection
	//    Function Inputs: slot - device slot to reset
	void ResetSlotState(DeviceSlot &slot)
	{
		std::lock_guard<std::mutex> lock(mutex);
		slot.state = {};
		slot.state.connected = false;
		slot.state.isBluetooth = slot.isBluetooth;
		slot.state.isDualSense = IsDualSensePid(slot.pid);
		slot.state.pid = slot.pid;
	}

	//    Function RescanLocked
	//    Function Purpose: Reconciles active device handles against current Raw Input scan, removing disconnects and opening new devices
	//    Function Inputs: active - worker-thread-owned list of open device slots
	//    Error handling: Falls back from read/write to read-only open when write access is denied
	void RescanLocked(std::vector<std::unique_ptr<DeviceSlot>> &active)
	{
		std::vector<std::wstring> openPaths;
		openPaths.reserve(active.size());
		for (const auto &s : active)
		{
			if (s->handle != INVALID_HANDLE_VALUE)
			{
				openPaths.push_back(s->path);
			}
		}

		const std::vector<DiscoveredHidDevice> found = ScanSonyHidDevices(openPaths);

		// Remove disconnected devices whose path disappeared
		for (auto it = active.begin(); it != active.end(); )
		{
			const bool stillPresent = std::any_of(found.begin(), found.end(),
				[&](const DiscoveredHidDevice &d) { return d.path == (*it)->path; });
			if (!stillPresent || (*it)->handle == INVALID_HANDLE_VALUE)
			{
				CloseSlotHandle(**it);
				it = active.erase(it);
			}
			else
			{
				++it;
			}
		}

		// Open newly discovered devices
		for (const DiscoveredHidDevice &d : found)
		{
			const bool alreadyOpen = std::any_of(active.begin(), active.end(),
				[&](const std::unique_ptr<DeviceSlot> &s) { return s->path == d.path; });
			if (alreadyOpen)
			{
				continue;
			}

			bool canWrite = true;
			HANDLE h = ::CreateFileW(
				d.path.c_str(),
				GENERIC_READ | GENERIC_WRITE,
				FILE_SHARE_READ | FILE_SHARE_WRITE,
				nullptr,
				OPEN_EXISTING,
				FILE_FLAG_OVERLAPPED,
				nullptr);
			if (h == INVALID_HANDLE_VALUE)
			{
				canWrite = false;
				h = ::CreateFileW(
					d.path.c_str(),
					GENERIC_READ,
					FILE_SHARE_READ | FILE_SHARE_WRITE,
					nullptr,
					OPEN_EXISTING,
					FILE_FLAG_OVERLAPPED,
					nullptr);
			}
			if (h == INVALID_HANDLE_VALUE)
			{
				continue;
			}

			auto slot = std::make_unique<DeviceSlot>();
			slot->path = d.path;
			slot->pid = d.pid;
			slot->inputReportLen = d.inputReportLen > 0 ? d.inputReportLen : 78u;
			slot->outputReportLen = d.outputReportLen > 0 ? d.outputReportLen : (d.isBluetooth ? 547u : 64u);
			slot->featureReportLen = d.featureReportLen > 0 ? d.featureReportLen : (d.isBluetooth ? 547u : 64u);
			slot->isBluetooth = d.isBluetooth;
			slot->canWrite = canWrite;
			slot->displayName = d.productName + (d.isBluetooth ? L" (Bluetooth)" : L" (USB)");
			slot->handle = h;
			slot->readEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
			slot->writeEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
			slot->readBuf.resize(std::max<size_t>(slot->inputReportLen, 78u));
			slot->state.connected = true;
			slot->state.isBluetooth = d.isBluetooth;
			slot->state.isDualSense = IsDualSensePid(d.pid);
			slot->state.pid = d.pid;

			if (slot->isBluetooth && IsDualSensePid(slot->pid))
			{
				InitDualSenseBluetooth(*slot);
			}

			active.push_back(std::move(slot));
		}
	}

	//    Function SyncPublicSnapshot
	//    Function Purpose: Copies worker-thread device metadata and latest parsed controller states into the mutex-protected public snapshot list
	//    Function Inputs: active - worker-thread active device list
	void SyncPublicSnapshot(const std::vector<std::unique_ptr<DeviceSlot>> &active)
	{
		std::lock_guard<std::mutex> lock(mutex);
		// Mirror active slots' metadata and keep latest parsed state
		if (slots.size() != active.size())
		{
			slots.resize(active.size());
			for (size_t i = 0; i < active.size(); i++)
			{
				slots[i] = std::make_unique<DeviceSlot>();
			}
		}
		for (size_t i = 0; i < active.size(); i++)
		{
			slots[i]->path = active[i]->path;
			slots[i]->displayName = active[i]->displayName;
			slots[i]->pid = active[i]->pid;
			slots[i]->inputReportLen = active[i]->inputReportLen;
			slots[i]->outputReportLen = active[i]->outputReportLen;
			slots[i]->featureReportLen = active[i]->featureReportLen;
			slots[i]->isBluetooth = active[i]->isBluetooth;
			slots[i]->state = active[i]->state;
		}
	}

	//    Function ThreadMain
	//    Function Purpose: Background worker loop handling periodic rescans, BT keep-alives, burst overlapped HID reads, and clean disconnect/shutdown
	void ThreadMain()
	{
		std::vector<std::unique_ptr<DeviceSlot>> active;
		ULONGLONG lastScanMs = 0;

		while (!stopping.load(std::memory_order_acquire))
		{
			const ULONGLONG nowMs = ::GetTickCount64();
			const ULONGLONG scanIntervalMs = active.empty() ? 500ULL : 2000ULL;
			if (lastScanMs == 0 || (nowMs - lastScanMs) >= scanIntervalMs)
			{
				RescanLocked(active);
				SyncPublicSnapshot(active);
				lastScanMs = nowMs;
			}

			// Periodic gentle keep-alive output report for connected Bluetooth DualSense controllers
			for (auto &slot : active)
			{
				if (slot->handle != INVALID_HANDLE_VALUE &&
				    slot->isBluetooth &&
				    IsDualSensePid(slot->pid) &&
				    slot->canWrite &&
				    (nowMs - slot->lastKeepAliveMs) >= 4000ULL)
				{
					SendDualSenseBtOutput(*slot, false);
					slot->lastKeepAliveMs = nowMs;
				}
			}

			// Issue async reads for any slot without a pending read, draining queued packets in a burst
			// so synchronous ReadFile completions never trigger a 500 ms wait stall.
			bool anyStateUpdated = false;
			bool anyReadReady = false;
			for (auto &slot : active)
			{
				if (slot->handle == INVALID_HANDLE_VALUE || slot->readEvent == nullptr || slot->readPending)
				{
					continue;
				}
				for (int burst = 0; burst < 64 && !stopping.load(std::memory_order_acquire); ++burst)
				{
					::ResetEvent(slot->readEvent);
					std::memset(&slot->ov, 0, sizeof(slot->ov));
					slot->ov.hEvent = slot->readEvent;
					DWORD nRead = 0;
					const BOOL ok = ::ReadFile(
						slot->handle,
						slot->readBuf.data(),
						static_cast<DWORD>(slot->readBuf.size()),
						&nRead,
						&slot->ov);
					if (ok)
					{
						if (nRead > 0)
						{
							SonyHidState parsed = slot->state;
							if (ParseSonyHidReport(slot->pid, slot->inputReportLen, slot->readBuf.data(), nRead, parsed))
							{
								slot->state = parsed;
								anyStateUpdated = true;
							}
						}
					}
					else
					{
						const DWORD err = ::GetLastError();
						if (err == ERROR_IO_PENDING)
						{
							slot->readPending = true;
							break;
						}
						else
						{
							// Disconnect / sleep: clear inputs immediately and close handle
							slot->state = {};
							slot->state.connected = false;
							CloseSlotHandle(*slot);
							anyStateUpdated = true;
							break;
						}
					}
				}
				if (slot->handle != INVALID_HANDLE_VALUE && !slot->readPending)
				{
					anyReadReady = true;
				}
			}

			if (anyStateUpdated)
			{
				SyncPublicSnapshot(active);
			}

			// Build wait array: stopEvent + each pending device readEvent
			std::vector<HANDLE> waits;
			std::vector<size_t> waitSlotIdx;
			waits.push_back(stopEvent);
			for (size_t i = 0; i < active.size() && waits.size() < MAXIMUM_WAIT_OBJECTS; i++)
			{
				if (active[i]->readPending && active[i]->readEvent != nullptr)
				{
					waits.push_back(active[i]->readEvent);
					waitSlotIdx.push_back(i);
				}
			}

			const DWORD waitTimeout = anyReadReady ? 0u : (waits.size() > 1 ? 250u : 500u);
			const DWORD waitRes = ::WaitForMultipleObjects(
				static_cast<DWORD>(waits.size()),
				waits.data(),
				FALSE,
				waitTimeout);

			if (waitRes == WAIT_OBJECT_0 || stopping.load(std::memory_order_acquire))
			{
				break;
			}

			if (waitRes > WAIT_OBJECT_0 && waitRes < WAIT_OBJECT_0 + waits.size())
			{
				const size_t slotIdx = waitSlotIdx[waitRes - WAIT_OBJECT_0 - 1];
				auto &slot = active[slotIdx];
				DWORD nRead = 0;
				const BOOL ok = ::GetOverlappedResult(slot->handle, &slot->ov, &nRead, FALSE);
				slot->readPending = false;
				if (ok && nRead > 0)
				{
					SonyHidState parsed = slot->state;
					if (ParseSonyHidReport(slot->pid, slot->inputReportLen, slot->readBuf.data(), nRead, parsed))
					{
						slot->state = parsed;
						SyncPublicSnapshot(active);
					}
				}
				else if (!ok)
				{
					slot->state = {};
					slot->state.connected = false;
					CloseSlotHandle(*slot);
					SyncPublicSnapshot(active);
				}
			}
		}

		for (auto &slot : active)
		{
			slot->state = {};
			slot->state.connected = false;
			CloseSlotHandle(*slot);
		}
		active.clear();
		SyncPublicSnapshot(active);
	}
};

//---------------------------------------------------------------------------
//    Function SonyHidManager::Instance
//    Function Purpose: Returns the process-wide SonyHidManager singleton instance
//    Function Output: Reference to the singleton SonyHidManager
SonyHidManager &SonyHidManager::Instance()
{
	static SonyHidManager sInstance;
	return sInstance;
}

SonyHidManager::SonyHidManager()
	: FImpl(new Impl())
{
}

SonyHidManager::~SonyHidManager()
{
	Shutdown();
	delete FImpl;
	FImpl = nullptr;
}

//    Function SonyHidManager::EnsureStarted
//    Function Purpose: Performs an initial synchronous device scan and launches the background HID reader thread (idempotent)
void SonyHidManager::EnsureStarted()
{
	if (FImpl->started.exchange(true, std::memory_order_acq_rel))
	{
		return;
	}
	FImpl->stopping.store(false, std::memory_order_release);
	FImpl->stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);

	// Perform one fast synchronous scan so initial device list is immediately populated
	const std::vector<DiscoveredHidDevice> initial = ScanSonyHidDevices({});
	{
		std::lock_guard<std::mutex> lock(FImpl->mutex);
		FImpl->slots.clear();
		for (const auto &d : initial)
		{
			auto s = std::make_unique<Impl::DeviceSlot>();
			s->path = d.path;
			s->pid = d.pid;
			s->inputReportLen = d.inputReportLen > 0 ? d.inputReportLen : 78u;
			s->outputReportLen = d.outputReportLen > 0 ? d.outputReportLen : (d.isBluetooth ? 547u : 64u);
			s->featureReportLen = d.featureReportLen > 0 ? d.featureReportLen : (d.isBluetooth ? 547u : 64u);
			s->isBluetooth = d.isBluetooth;
			s->displayName = d.productName + (d.isBluetooth ? L" (Bluetooth)" : L" (USB)");
			s->state.connected = true;
			s->state.isBluetooth = d.isBluetooth;
			s->state.isDualSense = IsDualSensePid(d.pid);
			s->state.pid = d.pid;
			FImpl->slots.push_back(std::move(s));
		}
	}

	FImpl->worker = std::thread([this]() { FImpl->ThreadMain(); });
}

//    Function SonyHidManager::Shutdown
//    Function Purpose: Signals the stop event, joins the background reader thread, and closes the stop event handle
void SonyHidManager::Shutdown()
{
	if (!FImpl->started.exchange(false, std::memory_order_acq_rel))
	{
		return;
	}
	FImpl->stopping.store(true, std::memory_order_release);
	if (FImpl->stopEvent != nullptr)
	{
		::SetEvent(FImpl->stopEvent);
	}
	if (FImpl->worker.joinable())
	{
		FImpl->worker.join();
	}
	if (FImpl->stopEvent != nullptr)
	{
		::CloseHandle(FImpl->stopEvent);
		FImpl->stopEvent = nullptr;
	}
}

//    Function SonyHidManager::EnumerateDevices
//    Function Purpose: Ensures the manager is running and returns a snapshot list of all detected Sony HID controllers
//    Function Output: Vector of SonyHidDeviceInfo entries
std::vector<SonyHidDeviceInfo> SonyHidManager::EnumerateDevices()
{
	EnsureStarted();
	std::lock_guard<std::mutex> lock(FImpl->mutex);
	std::vector<SonyHidDeviceInfo> out;
	out.reserve(FImpl->slots.size());
	for (size_t i = 0; i < FImpl->slots.size(); i++)
	{
		const auto &s = FImpl->slots[i];
		SonyHidDeviceInfo info;
		info.index = static_cast<int>(i);
		info.pid = s->pid;
		info.isBluetooth = s->isBluetooth;
		info.connected = s->state.connected;
		info.displayName = s->displayName;
		out.push_back(std::move(info));
	}
	return out;
}

//    Function SonyHidManager::QueryState
//    Function Purpose: Copies the latest parsed SonyHidState for a given device index if connected
//    Function Inputs: index - Sony HID device index
//    Function Output: outState - populated state (zeroed on failure); returns true if connected
//    Error handling: Returns false for negative/out-of-range indices or disconnected devices
bool SonyHidManager::QueryState(int index, SonyHidState &outState)
{
	EnsureStarted();
	if (index < 0)
	{
		outState = {};
		return false;
	}
	std::lock_guard<std::mutex> lock(FImpl->mutex);
	if (static_cast<size_t>(index) >= FImpl->slots.size())
	{
		outState = {};
		return false;
	}
	const auto &s = FImpl->slots[static_cast<size_t>(index)];
	if (!s->state.connected)
	{
		outState = {};
		return false;
	}
	outState = s->state;
	return true;
}

//    Function SonyHidManager::HasDeviceWithPid
//    Function Purpose: Tests whether any connected Sony HID device matches the given USB product ID
//    Function Inputs: pid - USB product ID to match
//    Function Output: true if a connected device with pid exists
bool SonyHidManager::HasDeviceWithPid(uint16_t pid) const
{
	std::lock_guard<std::mutex> lock(FImpl->mutex);
	for (const auto &s : FImpl->slots)
	{
		if (s->pid == pid && s->state.connected)
		{
			return true;
		}
	}
	return false;
}

//    Function SonyHidManager::GetDeviceCount
//    Function Purpose: Returns the current number of tracked Sony HID device slots
//    Function Output: Device slot count
size_t SonyHidManager::GetDeviceCount() const
{
	std::lock_guard<std::mutex> lock(FImpl->mutex);
	return FImpl->slots.size();
}
