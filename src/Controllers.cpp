//---------------------------------------------------------------------------
#include "Controllers.h"
#include "SonyHidController.h"
#include "AppHost.h"
#include "main.h"
#include "m6502Emulator.h"
#include "CIAThread.h"
#include "m64Screen.h"
#include "../res/resource.h"

#include <commctrl.h>
#include <mmsystem.h>
#include <xinput.h>
#include <winreg.h>
#include <cmath>
#include <cstring>
//---------------------------------------------------------------------------
JoyMappingWindow *frmJoyMapping = nullptr;

namespace
{
	const wchar_t *kJoyMapClass = L"mp64_JoyMappingWindow";

	typedef UINT (WINAPI *PFN_joyGetNumDevs)(void);
	typedef MMRESULT (WINAPI *PFN_joyGetDevCapsW)(UINT_PTR, LPJOYCAPSW, UINT);
	typedef MMRESULT (WINAPI *PFN_joyGetPosEx)(UINT, LPJOYINFOEX);
	typedef DWORD (WINAPI *PFN_XInputGetState)(DWORD, XINPUT_STATE *);

	//    Data Structure ControllerApi
	//    Purpose: Holds dynamically loaded WinMM joystick and XInput DLL handles and entry point pointers
	struct ControllerApi
	{
		bool initialized;
		HMODULE winmmMod;
		HMODULE xinputMod;
		PFN_joyGetNumDevs pJoyGetNumDevs;
		PFN_joyGetDevCapsW pJoyGetDevCapsW;
		PFN_joyGetPosEx pJoyGetPosEx;
		PFN_XInputGetState pXInputGetState;
	};

	ControllerApi gApi = {};
	bool gConfigLoaded = false;
	C64PortMapping gActiveMappings[2] = {};
	JOYCAPSW gCachedWinMMCaps[16] = {};
	bool gCachedWinMMCapsValid[16] = {};

	//    Function EnsureControllerApiLoaded
	//    Function Purpose: Starts SonyHidManager and lazily loads winmm.dll and XInput DLL entry points once
	void EnsureControllerApiLoaded()
	{
		SonyHidManager::Instance().EnsureStarted();
		if (gApi.initialized)
		{
			return;
		}
		gApi.initialized = true;
		gApi.winmmMod = ::LoadLibraryW(L"winmm.dll");
		if (gApi.winmmMod != nullptr)
		{
			gApi.pJoyGetNumDevs = reinterpret_cast<PFN_joyGetNumDevs>(
				::GetProcAddress(gApi.winmmMod, "joyGetNumDevs"));
			gApi.pJoyGetDevCapsW = reinterpret_cast<PFN_joyGetDevCapsW>(
				::GetProcAddress(gApi.winmmMod, "joyGetDevCapsW"));
			gApi.pJoyGetPosEx = reinterpret_cast<PFN_joyGetPosEx>(
				::GetProcAddress(gApi.winmmMod, "joyGetPosEx"));
		}

		const wchar_t *xinputNames[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
		for (int i = 0; i < 3; i++)
		{
			gApi.xinputMod = ::LoadLibraryW(xinputNames[i]);
			if (gApi.xinputMod != nullptr)
			{
				gApi.pXInputGetState = reinterpret_cast<PFN_XInputGetState>(
					::GetProcAddress(gApi.xinputMod, "XInputGetState"));
				if (gApi.pXInputGetState != nullptr)
				{
					break;
				}
				::FreeLibrary(gApi.xinputMod);
				gApi.xinputMod = nullptr;
			}
		}
	}

	//    Function QueryXInputState
	//    Function Purpose: Polls the current state of an XInput controller (indices 0..3)
	//    Function Inputs: userIndex - XInput player index (0..3)
	//    Function Output: state - populated XINPUT_STATE on success; returns true if connected
	//    Error handling: Returns false if XInput is unavailable or userIndex is out of range
	bool QueryXInputState(int userIndex, XINPUT_STATE &state)
	{
		EnsureControllerApiLoaded();
		if (gApi.pXInputGetState == nullptr || userIndex < 0 || userIndex > 3)
		{
			return false;
		}
		std::memset(&state, 0, sizeof(state));
		return gApi.pXInputGetState(static_cast<DWORD>(userIndex), &state) == ERROR_SUCCESS;
	}

	//    Function QueryWinMMState
	//    Function Purpose: Polls a WinMM joystick device via joyGetPosEx and invalidates cached caps on disconnect
	//    Function Inputs: joyId - WinMM joystick index
	//    Function Output: info - populated JOYINFOEX on success; returns true if connected
	//    Error handling: Returns false if WinMM is unavailable, joyId < 0, or poll fails
	bool QueryWinMMState(int joyId, JOYINFOEX &info)
	{
		EnsureControllerApiLoaded();
		if (gApi.pJoyGetPosEx == nullptr || joyId < 0)
		{
			return false;
		}
		std::memset(&info, 0, sizeof(info));
		info.dwSize = sizeof(info);
		info.dwFlags = JOY_RETURNALL;
		const bool ok = (gApi.pJoyGetPosEx(static_cast<UINT>(joyId), &info) == JOYERR_NOERROR);
		if (!ok && joyId < 16)
		{
			gCachedWinMMCapsValid[joyId] = false;
		}
		return ok;
	}

	//    Function QueryWinMMCaps
	//    Function Purpose: Retrieves (and caches) WinMM device capabilities (axis ranges, VID/PID, name)
	//    Function Inputs: joyId - WinMM joystick index; forceRefresh - true to bypass cache
	//    Function Output: caps - populated JOYCAPSW; returns true on success
	//    Error handling: Clears cache entry and returns false on failure or missing API
	bool QueryWinMMCaps(int joyId, JOYCAPSW &caps, bool forceRefresh = false)
	{
		EnsureControllerApiLoaded();
		if (gApi.pJoyGetDevCapsW == nullptr || joyId < 0)
		{
			return false;
		}
		if (!forceRefresh && joyId < 16 && gCachedWinMMCapsValid[joyId])
		{
			caps = gCachedWinMMCaps[joyId];
			return true;
		}
		std::memset(&caps, 0, sizeof(caps));
		if (gApi.pJoyGetDevCapsW(static_cast<UINT_PTR>(joyId), &caps, sizeof(caps)) == JOYERR_NOERROR)
		{
			if (joyId < 16)
			{
				gCachedWinMMCaps[joyId] = caps;
				gCachedWinMMCapsValid[joyId] = true;
			}
			return true;
		}
		if (joyId < 16)
		{
			gCachedWinMMCapsValid[joyId] = false;
		}
		return false;
	}

	//    Function ReadRegOemName
	//    Function Purpose: Looks up a joystick's friendly OEMName string under HKCU/HKLM DirectInput registry keys
	//    Function Inputs: oemKey - VID/PID or driver registry subkey name
	//    Function Output: Friendly OEM name string, or empty if not found
	std::wstring ReadRegOemName(const std::wstring &oemKey)
	{
		const std::wstring regPath = L"System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\" + oemKey;
		const HKEY roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
		for (int r = 0; r < 2; r++)
		{
			HKEY hKey = nullptr;
			if (::RegOpenKeyExW(roots[r], regPath.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS)
			{
				wchar_t buf[256] = {};
				DWORD bufBytes = sizeof(buf);
				DWORD type = 0;
				if (::RegQueryValueExW(hKey, L"OEMName", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bufBytes) == ERROR_SUCCESS &&
				    (type == REG_SZ || type == REG_EXPAND_SZ) && buf[0] != L'\0')
				{
					::RegCloseKey(hKey);
					return std::wstring(buf);
				}
				::RegCloseKey(hKey);
			}
		}
		return {};
	}

	//    Function ReadWinMMFriendlyName
	//    Function Purpose: Determines the best human-readable name for a WinMM joystick via registry OEM lookup, caps name, or fallback index
	//    Function Inputs: joyId - WinMM joystick ID; caps - device capability record
	//    Function Output: Friendly wide display name string
	std::wstring ReadWinMMFriendlyName(int joyId, const JOYCAPSW &caps)
	{
		if (caps.wMid != 0 && caps.wPid != 0)
		{
			const std::wstring vidPidKey = AppHost::FormatWPrintf(L"VID_%04X&PID_%04X", caps.wMid, caps.wPid);
			std::wstring name = ReadRegOemName(vidPidKey);
			if (!name.empty())
			{
				return name;
			}
		}
		if (caps.szRegKey[0] != L'\0')
		{
			std::wstring name = ReadRegOemName(caps.szRegKey);
			if (!name.empty())
			{
				return name;
			}
		}
		if (caps.szPname[0] != L'\0')
		{
			return std::wstring(caps.szPname);
		}
		return L"Controller #" + std::to_wstring(joyId + 1);
	}

	//    Function NameLooksLikeSonyController
	//    Function Purpose: Checks whether a controller name matches known Sony DualSense/DualShock/generic Windows HID labels
	//    Function Inputs: name - device display name string
	//    Function Output: true if the name indicates a likely Sony controller
	bool NameLooksLikeSonyController(const std::wstring &name)
	{
		return name.find(L"Microsoft PC-joystick driver") != std::wstring::npos ||
		       name.find(L"DualSense") != std::wstring::npos ||
		       name.find(L"DualShock") != std::wstring::npos ||
		       name.find(L"Wireless Controller") != std::wstring::npos;
	}

	//    Function ShouldRedirectWinMMToSonyHid
	//    Function Purpose: Detects legacy WinMM mappings that refer to a Sony controller now managed by the native SonyHid backend
	//    Function Inputs: map - port mapping entry to check
	//    Function Output: outSonyIndex - target SonyHid device index; returns true if redirect should occur
	bool ShouldRedirectWinMMToSonyHid(const C64PortMapping &map, int &outSonyIndex)
	{
		if (map.deviceType != ControllerDeviceType::WinMM)
		{
			return false;
		}
		const size_t sonyCount = SonyHidManager::Instance().GetDeviceCount();
		if (sonyCount == 0)
		{
			return false;
		}
		JOYCAPSW caps = {};
		if (QueryWinMMCaps(map.deviceIndex, caps) && caps.wMid == SONY_VID && IsSupportedSonyPid(caps.wPid))
		{
			outSonyIndex = 0;
			return true;
		}
		if (NameLooksLikeSonyController(map.deviceName))
		{
			outSonyIndex = 0;
			return true;
		}
		return false;
	}

	//    Function PopulateDefaultBindings
	//    Function Purpose: Fills all 7 control slots with sensible default bindings for the selected device type and port
	//    Function Inputs: mapping - port mapping to populate; portIndex - C64 port index (0 or 1)
	void PopulateDefaultBindings(C64PortMapping &mapping, int portIndex)
	{
		for (int i = 0; i < SlotCount; i++)
		{
			mapping.bindings[i].kind = InputSourceKind::None;
			mapping.bindings[i].code = 0;
		}

		if (mapping.deviceType == ControllerDeviceType::XInput)
		{
			mapping.bindings[SlotTop]    = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_DPAD_UP };
			mapping.bindings[SlotBottom] = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_DPAD_DOWN };
			mapping.bindings[SlotLeft]   = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_DPAD_LEFT };
			mapping.bindings[SlotRight]  = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_DPAD_RIGHT };
			mapping.bindings[SlotFire1]  = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_A };
			mapping.bindings[SlotFire2]  = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_B };
			mapping.bindings[SlotFire3]  = { InputSourceKind::XInputButton, XINPUT_GAMEPAD_X };
		}
		else if (mapping.deviceType == ControllerDeviceType::SonyHid)
		{
			mapping.bindings[SlotTop]    = { InputSourceKind::WinMMAxisNeg, 1 };
			mapping.bindings[SlotBottom] = { InputSourceKind::WinMMAxisPos, 1 };
			mapping.bindings[SlotLeft]   = { InputSourceKind::WinMMAxisNeg, 0 };
			mapping.bindings[SlotRight]  = { InputSourceKind::WinMMAxisPos, 0 };
			mapping.bindings[SlotFire1]  = { InputSourceKind::WinMMButton, 1 }; // Cross (X)
			mapping.bindings[SlotFire2]  = { InputSourceKind::WinMMButton, 2 }; // Circle (O)
			mapping.bindings[SlotFire3]  = { InputSourceKind::WinMMButton, 0 }; // Square
		}
		else if (mapping.deviceType == ControllerDeviceType::WinMM)
		{
			mapping.bindings[SlotTop]    = { InputSourceKind::WinMMAxisNeg, 1 };
			mapping.bindings[SlotBottom] = { InputSourceKind::WinMMAxisPos, 1 };
			mapping.bindings[SlotLeft]   = { InputSourceKind::WinMMAxisNeg, 0 };
			mapping.bindings[SlotRight]  = { InputSourceKind::WinMMAxisPos, 0 };
			mapping.bindings[SlotFire1]  = { InputSourceKind::WinMMButton, 0 };
			mapping.bindings[SlotFire2]  = { InputSourceKind::WinMMButton, 1 };
			mapping.bindings[SlotFire3]  = { InputSourceKind::WinMMButton, 2 };
		}
		else if (mapping.deviceType == ControllerDeviceType::Keyboard)
		{
			if (portIndex == 0)
			{
				mapping.bindings[SlotTop]    = { InputSourceKind::Key, VK_UP };
				mapping.bindings[SlotBottom] = { InputSourceKind::Key, VK_DOWN };
				mapping.bindings[SlotLeft]   = { InputSourceKind::Key, VK_LEFT };
				mapping.bindings[SlotRight]  = { InputSourceKind::Key, VK_RIGHT };
				mapping.bindings[SlotFire1]  = { InputSourceKind::Key, VK_RCONTROL };
			}
			else
			{
				mapping.bindings[SlotTop]    = { InputSourceKind::Key, VK_NUMPAD8 };
				mapping.bindings[SlotBottom] = { InputSourceKind::Key, VK_NUMPAD2 };
				mapping.bindings[SlotLeft]   = { InputSourceKind::Key, VK_NUMPAD4 };
				mapping.bindings[SlotRight]  = { InputSourceKind::Key, VK_NUMPAD6 };
				mapping.bindings[SlotFire1]  = { InputSourceKind::Key, VK_NUMPAD0 };
			}
		}
	}

	//    Function InitDefaultMappings
	//    Function Purpose: Resets both C64 port mappings to Joystick mode with no device attached
	void InitDefaultMappings()
	{
		for (int p = 0; p < 2; p++)
		{
			gActiveMappings[p].mode = C64PortMode::Joystick;
			gActiveMappings[p].deviceType = ControllerDeviceType::None;
			gActiveMappings[p].deviceIndex = 0;
			gActiveMappings[p].deviceName = L"None";
			PopulateDefaultBindings(gActiveMappings[p], p);
		}
	}

	//    Function GetIniPath
	//    Function Purpose: Builds the path to controllers.ini next to the executable
	//    Function Output: Full wide path to controllers.ini
	std::wstring GetIniPath()
	{
		return (AppHost::GetExeDir() / L"controllers.ini").wstring();
	}

	//    Function LoadMappingsFromIni
	//    Function Purpose: Loads saved controller mappings from controllers.ini once, clamping invalid enum values to defaults
	void LoadMappingsFromIni()
	{
		if (gConfigLoaded)
		{
			return;
		}
		gConfigLoaded = true;
		InitDefaultMappings();

		const std::wstring path = GetIniPath();
		std::error_code ec;
		if (!std::filesystem::exists(path, ec))
		{
			return;
		}

		for (int p = 0; p < 2; p++)
		{
			const std::wstring sec = L"Port" + std::to_wstring(p);
			int modeInt = AppHost::IniReadInt(path, sec.c_str(), L"Mode", static_cast<int>(gActiveMappings[p].mode));
			int devTypeInt = AppHost::IniReadInt(path, sec.c_str(), L"DeviceType", static_cast<int>(gActiveMappings[p].deviceType));
			int devIdx = AppHost::IniReadInt(path, sec.c_str(), L"DeviceIndex", gActiveMappings[p].deviceIndex);
			std::wstring devName = AppHost::IniReadString(path, sec.c_str(), L"DeviceName", gActiveMappings[p].deviceName);

			if (modeInt < 0 || modeInt > 1) modeInt = 0;
			if (devTypeInt < 0 || devTypeInt > static_cast<int>(ControllerDeviceType::SonyHid)) devTypeInt = 0;

			gActiveMappings[p].mode = static_cast<C64PortMode>(modeInt);
			gActiveMappings[p].deviceType = static_cast<ControllerDeviceType>(devTypeInt);
			gActiveMappings[p].deviceIndex = devIdx;
			gActiveMappings[p].deviceName = devName;

			for (int s = 0; s < SlotCount; s++)
			{
				const std::wstring keyPrefix = L"Slot" + std::to_wstring(s);
				const std::wstring kKind = keyPrefix + L"_Kind";
				const std::wstring kCode = keyPrefix + L"_Code";
				int kindInt = AppHost::IniReadInt(path, sec.c_str(), kKind.c_str(), static_cast<int>(gActiveMappings[p].bindings[s].kind));
				int codeInt = AppHost::IniReadInt(path, sec.c_str(), kCode.c_str(), gActiveMappings[p].bindings[s].code);
				if (kindInt < 0 || kindInt > static_cast<int>(InputSourceKind::WinMMPovDir))
				{
					kindInt = 0;
					codeInt = 0;
				}
				gActiveMappings[p].bindings[s].kind = static_cast<InputSourceKind>(kindInt);
				gActiveMappings[p].bindings[s].code = codeInt;
			}
		}
	}

	//    Function SaveMappingsToIni
	//    Function Purpose: Persists both C64 port mappings and all slot bindings to controllers.ini
	void SaveMappingsToIni()
	{
		const std::wstring path = GetIniPath();
		for (int p = 0; p < 2; p++)
		{
			const std::wstring sec = L"Port" + std::to_wstring(p);
			AppHost::IniWriteInt(path, sec.c_str(), L"Mode", static_cast<int>(gActiveMappings[p].mode));
			AppHost::IniWriteInt(path, sec.c_str(), L"DeviceType", static_cast<int>(gActiveMappings[p].deviceType));
			AppHost::IniWriteInt(path, sec.c_str(), L"DeviceIndex", gActiveMappings[p].deviceIndex);
			AppHost::IniWriteString(path, sec.c_str(), L"DeviceName", gActiveMappings[p].deviceName);
			for (int s = 0; s < SlotCount; s++)
			{
				const std::wstring keyPrefix = L"Slot" + std::to_wstring(s);
				AppHost::IniWriteInt(path, sec.c_str(), (keyPrefix + L"_Kind").c_str(), static_cast<int>(gActiveMappings[p].bindings[s].kind));
				AppHost::IniWriteInt(path, sec.c_str(), (keyPrefix + L"_Code").c_str(), gActiveMappings[p].bindings[s].code);
			}
		}
	}

	//    Function FormatKeyShort
	//    Function Purpose: Formats a Windows virtual-key code into a compact label (e.g., Up, RCtl, N8) for edit boxes
	//    Function Inputs: vk - Windows virtual-key code
	//    Function Output: Short wide key label
	std::wstring FormatKeyShort(int vk)
	{
		if (vk >= '0' && vk <= 'Z')
		{
			return std::wstring(1, static_cast<wchar_t>(vk));
		}
		switch (vk)
		{
			case VK_UP:       return L"Up";
			case VK_DOWN:     return L"Dn";
			case VK_LEFT:     return L"Lt";
			case VK_RIGHT:    return L"Rt";
			case VK_SPACE:    return L"Spc";
			case VK_RETURN:   return L"Ent";
			case VK_TAB:      return L"Tab";
			case VK_LCONTROL: return L"LCtl";
			case VK_RCONTROL: return L"RCtl";
			case VK_CONTROL:  return L"Ctrl";
			case VK_LSHIFT:   return L"LShf";
			case VK_RSHIFT:   return L"RShf";
			case VK_SHIFT:    return L"Shft";
			case VK_LMENU:    return L"LAlt";
			case VK_RMENU:    return L"RAlt";
			case VK_INSERT:   return L"Ins";
			case VK_HOME:     return L"Hom";
			case VK_END:      return L"End";
			case VK_PRIOR:    return L"PgU";
			case VK_NEXT:     return L"PgD";
			case VK_NUMPAD0:  return L"N0";
			case VK_NUMPAD1:  return L"N1";
			case VK_NUMPAD2:  return L"N2";
			case VK_NUMPAD3:  return L"N3";
			case VK_NUMPAD4:  return L"N4";
			case VK_NUMPAD5:  return L"N5";
			case VK_NUMPAD6:  return L"N6";
			case VK_NUMPAD7:  return L"N7";
			case VK_NUMPAD8:  return L"N8";
			case VK_NUMPAD9:  return L"N9";
			default:          return AppHost::FormatWPrintf(L"K%02X", vk & 0xFF);
		}
	}

	//    Function DescribeBinding
	//    Function Purpose: Produces both a compact box label and a full tooltip description for a ControlBinding
	//    Function Inputs: b - control binding; devType - owning device backend type
	//    Function Output: shortText - compact label; hintText - descriptive tooltip string
	void DescribeBinding(const ControlBinding &b, ControllerDeviceType devType, std::wstring &shortText, std::wstring &hintText)
	{
		switch (b.kind)
		{
			case InputSourceKind::Key:
				shortText = FormatKeyShort(b.code);
				hintText = AppHost::FormatWPrintf(L"Keyboard key: %s (VK $%02X)", shortText.c_str(), b.code & 0xFF);
				return;
			case InputSourceKind::XInputButton:
				switch (b.code)
				{
					case XINPUT_GAMEPAD_DPAD_UP:        shortText = L"DU"; hintText = L"XInput D-Pad Up"; return;
					case XINPUT_GAMEPAD_DPAD_DOWN:      shortText = L"DD"; hintText = L"XInput D-Pad Down"; return;
					case XINPUT_GAMEPAD_DPAD_LEFT:      shortText = L"DL"; hintText = L"XInput D-Pad Left"; return;
					case XINPUT_GAMEPAD_DPAD_RIGHT:     shortText = L"DR"; hintText = L"XInput D-Pad Right"; return;
					case XINPUT_GAMEPAD_START:          shortText = L"St"; hintText = L"XInput Start"; return;
					case XINPUT_GAMEPAD_BACK:           shortText = L"Bk"; hintText = L"XInput Back"; return;
					case XINPUT_GAMEPAD_LEFT_THUMB:     shortText = L"LS"; hintText = L"XInput Left Stick Click"; return;
					case XINPUT_GAMEPAD_RIGHT_THUMB:    shortText = L"RS"; hintText = L"XInput Right Stick Click"; return;
					case XINPUT_GAMEPAD_LEFT_SHOULDER:  shortText = L"LB"; hintText = L"XInput Left Bumper"; return;
					case XINPUT_GAMEPAD_RIGHT_SHOULDER: shortText = L"RB"; hintText = L"XInput Right Bumper"; return;
					case XINPUT_GAMEPAD_A:              shortText = L"A";  hintText = L"XInput Button A"; return;
					case XINPUT_GAMEPAD_B:              shortText = L"B";  hintText = L"XInput Button B"; return;
					case XINPUT_GAMEPAD_X:              shortText = L"X";  hintText = L"XInput Button X"; return;
					case XINPUT_GAMEPAD_Y:              shortText = L"Y";  hintText = L"XInput Button Y"; return;
					default:                            shortText = L"XB"; hintText = L"XInput Button"; return;
				}
			case InputSourceKind::XInputAxisNeg:
			case InputSourceKind::XInputAxisPos:
			{
				const bool pos = (b.kind == InputSourceKind::XInputAxisPos);
				const wchar_t *names[4] = { L"LX", L"LY", L"RX", L"RY" };
				int idx = (b.code >= 0 && b.code < 4) ? b.code : 0;
				shortText = std::wstring(names[idx]) + (pos ? L"+" : L"-");
				hintText = L"XInput Axis " + shortText;
				return;
			}
			case InputSourceKind::XInputTrigger:
				shortText = (b.code == 0) ? L"LT" : L"RT";
				hintText = (b.code == 0) ? L"XInput Left Trigger" : L"XInput Right Trigger";
				return;
			case InputSourceKind::WinMMButton:
				if (devType == ControllerDeviceType::SonyHid)
				{
					static const wchar_t *kSonyShort[15] = {
						L"Sq", L"X", L"O", L"Tri", L"L1", L"R1", L"L2", L"R2",
						L"Cre", L"Opt", L"L3", L"R3", L"PS", L"Pad", L"Mut"
					};
					static const wchar_t *kSonyLong[15] = {
						L"Square", L"Cross", L"Circle", L"Triangle", L"L1", L"R1", L"L2", L"R2",
						L"Create / Share", L"Options", L"L3 (Left Stick Click)", L"R3 (Right Stick Click)",
						L"PS Button", L"Touchpad Click", L"Mute Button"
					};
					if (b.code >= 0 && b.code < 15)
					{
						shortText = kSonyShort[b.code];
						hintText = std::wstring(L"Sony Controller ") + kSonyLong[b.code];
						return;
					}
				}
				shortText = L"B" + std::to_wstring(b.code + 1);
				hintText = L"Controller Button " + std::to_wstring(b.code + 1);
				return;
			case InputSourceKind::WinMMAxisNeg:
			case InputSourceKind::WinMMAxisPos:
			{
				const bool pos = (b.kind == InputSourceKind::WinMMAxisPos);
				if (devType == ControllerDeviceType::SonyHid)
				{
					static const wchar_t *kSonyAxes[6] = { L"LX", L"LY", L"RX", L"RY", L"L2", L"R2" };
					int idx = (b.code >= 0 && b.code < 6) ? b.code : 0;
					shortText = std::wstring(kSonyAxes[idx]) + (pos ? L"+" : L"-");
					hintText = L"Sony Controller Axis " + shortText;
					return;
				}
				const wchar_t *axes[6] = { L"X", L"Y", L"Z", L"R", L"U", L"V" };
				int idx = (b.code >= 0 && b.code < 6) ? b.code : 0;
				shortText = std::wstring(axes[idx]) + (pos ? L"+" : L"-");
				hintText = L"Controller Axis " + shortText;
				return;
			}
			case InputSourceKind::WinMMPovDir:
				switch (b.code)
				{
					case 0:  shortText = L"PU"; hintText = (devType == ControllerDeviceType::SonyHid) ? L"D-Pad Up" : L"Controller POV Hat Up"; return;
					case 1:  shortText = L"PR"; hintText = (devType == ControllerDeviceType::SonyHid) ? L"D-Pad Right" : L"Controller POV Hat Right"; return;
					case 2:  shortText = L"PD"; hintText = (devType == ControllerDeviceType::SonyHid) ? L"D-Pad Down" : L"Controller POV Hat Down"; return;
					default: shortText = L"PL"; hintText = (devType == ControllerDeviceType::SonyHid) ? L"D-Pad Left" : L"Controller POV Hat Left"; return;
				}
			default:
				shortText = L"---";
				hintText = L"Unassigned (click to map, Del to clear)";
				return;
		}
	}

	//    Function ScaleWinMMAxis
	//    Function Purpose: Normalizes a raw WinMM axis reading within [minVal, maxVal] to [-100, +100]
	//    Function Inputs: raw - raw axis value; minVal/maxVal - axis range limits
	//    Function Output: Clamped integer in [-100, +100]
	//    Error handling: Returns 0 if maxVal <= minVal
	int ScaleWinMMAxis(DWORD raw, DWORD minVal, DWORD maxVal)
	{
		if (maxVal <= minVal)
		{
			return 0;
		}
		const double norm = ((static_cast<double>(raw) - static_cast<double>(minVal)) /
		                     (static_cast<double>(maxVal) - static_cast<double>(minVal))) * 2.0 - 1.0;
		int v = static_cast<int>(std::round(norm * 100.0));
		if (v < -100) v = -100;
		if (v > 100) v = 100;
		return v;
	}

	//    Function ScaleXInputAxis
	//    Function Purpose: Normalizes a signed 16-bit XInput thumbstick value to [-100, +100]
	//    Function Inputs: raw - raw XInput axis value
	//    Function Output: Clamped integer in [-100, +100]
	int ScaleXInputAxis(SHORT raw)
	{
		const int v = static_cast<int>(std::round((static_cast<double>(raw) / 32767.0) * 100.0));
		if (v < -100) return -100;
		if (v > 100) return 100;
		return v;
	}

	//    Function DecodePovDir
	//    Function Purpose: Converts a POV hat angle (hundredths of a degree) into a 4-way cardinal index
	//    Function Inputs: pov - raw POV hat angle value
	//    Function Output: 0=Up, 1=Right, 2=Down, 3=Left, or -1 if centered/invalid
	int DecodePovDir(DWORD pov)
	{
		if (pov == JOY_POVCENTERED || pov > 36000u) return -1;
		if (pov >= 31500u || pov < 4500u)  return 0;
		if (pov >= 4500u  && pov < 13500u) return 1;
		if (pov >= 13500u && pov < 22500u) return 2;
		if (pov >= 22500u && pov < 31500u) return 3;
		return -1;
	}

	//    Function PovMatchesDir
	//    Function Purpose: Tests whether a POV hat reading includes the given cardinal direction (supporting diagonals)
	//    Function Inputs: pov - raw POV angle; dir - cardinal index (0..3)
	//    Function Output: true if pov falls within the cardinal cone
	bool PovMatchesDir(DWORD pov, int dir)
	{
		if (pov == JOY_POVCENTERED || pov > 36000u) return false;
		switch (dir)
		{
			case 0: return (pov >= 31500u || pov <= 4500u);
			case 1: return (pov >= 4500u  && pov <= 13500u);
			case 2: return (pov >= 13500u && pov <= 22500u);
			case 3: return (pov >= 22500u && pov <= 31500u);
			default: return false;
		}
	}

	//    Function GetWinMMAxisValues
	//    Function Purpose: Scales all available WinMM axes (X, Y, Z, R, U, V) into [-100, +100]
	//    Function Inputs: info - polled JOYINFOEX; caps - device capabilities
	//    Function Output: outScaled - 6-element array of scaled axis values
	void GetWinMMAxisValues(const JOYINFOEX &info, const JOYCAPSW &caps, int outScaled[6])
	{
		outScaled[0] = ScaleWinMMAxis(info.dwXpos, caps.wXmin, caps.wXmax);
		outScaled[1] = ScaleWinMMAxis(info.dwYpos, caps.wYmin, caps.wYmax);
		outScaled[2] = (caps.wCaps & JOYCAPS_HASZ) ? ScaleWinMMAxis(info.dwZpos, caps.wZmin, caps.wZmax) : 0;
		outScaled[3] = (caps.wCaps & JOYCAPS_HASR) ? ScaleWinMMAxis(info.dwRpos, caps.wRmin, caps.wRmax) : 0;
		outScaled[4] = (caps.wCaps & JOYCAPS_HASU) ? ScaleWinMMAxis(info.dwUpos, caps.wUmin, caps.wUmax) : 0;
		outScaled[5] = (caps.wCaps & JOYCAPS_HASV) ? ScaleWinMMAxis(info.dwVpos, caps.wVmin, caps.wVmax) : 0;
	}

	//    Function GetXInputAxisValues
	//    Function Purpose: Scales all 4 XInput thumbstick axes (LX, LY, RX, RY) into [-100, +100]
	//    Function Inputs: state - polled XINPUT_STATE
	//    Function Output: outScaled - 4-element array of scaled axis values
	void GetXInputAxisValues(const XINPUT_STATE &state, int outScaled[4])
	{
		outScaled[0] = ScaleXInputAxis(state.Gamepad.sThumbLX);
		outScaled[1] = ScaleXInputAxis(state.Gamepad.sThumbLY);
		outScaled[2] = ScaleXInputAxis(state.Gamepad.sThumbRX);
		outScaled[3] = ScaleXInputAxis(state.Gamepad.sThumbRY);
	}

	//    Function IsDigitalKeyDown
	//    Function Purpose: Checks whether a Windows virtual key is currently pressed via GetAsyncKeyState
	//    Function Inputs: vk - Windows virtual-key code
	//    Function Output: true if key is down and vk is within valid bounds (1..255)
	bool IsDigitalKeyDown(int vk)
	{
		return vk > 0 && vk < 256 && ((::GetAsyncKeyState(vk) & 0x8000) != 0);
	}

	//    Function IsBindingPressed
	//    Function Purpose: Evaluates whether a single control slot binding is currently triggered by keyboard, XInput, WinMM, or SonyHID state
	//    Function Inputs: map - port mapping; slot - slot index; xiState/xiValid - XInput state; joyState/winAxes/winValid - WinMM/SonyHID state; allowKeyboard - focus gate
	//    Function Output: true if the bound input exceeds its press threshold
	bool IsBindingPressed(const C64PortMapping &map, int slot,
		const XINPUT_STATE *xiState, bool xiValid,
		const JOYINFOEX *joyState, const int winAxes[6], bool winValid,
		bool allowKeyboard)
	{
		const ControlBinding &b = map.bindings[slot];
		switch (b.kind)
		{
			case InputSourceKind::Key:
				return allowKeyboard && IsDigitalKeyDown(b.code);
			case InputSourceKind::XInputButton:
				return xiValid && ((xiState->Gamepad.wButtons & static_cast<WORD>(b.code)) != 0);
			case InputSourceKind::XInputAxisNeg:
			case InputSourceKind::XInputAxisPos:
			{
				if (!xiValid || b.code < 0 || b.code >= 4) return false;
				int vals[4];
				GetXInputAxisValues(*xiState, vals);
				return (b.kind == InputSourceKind::XInputAxisNeg) ? (vals[b.code] <= -45) : (vals[b.code] >= 45);
			}
			case InputSourceKind::XInputTrigger:
			{
				if (!xiValid) return false;
				BYTE t = (b.code == 0) ? xiState->Gamepad.bLeftTrigger : xiState->Gamepad.bRightTrigger;
				return t >= 64;
			}
			case InputSourceKind::WinMMButton:
				return winValid && b.code >= 0 && b.code < 32 && ((joyState->dwButtons & (1u << b.code)) != 0);
			case InputSourceKind::WinMMAxisNeg:
				return winValid && b.code >= 0 && b.code < 6 && winAxes[b.code] <= -45;
			case InputSourceKind::WinMMAxisPos:
				return winValid && b.code >= 0 && b.code < 6 && winAxes[b.code] >= 45;
			case InputSourceKind::WinMMPovDir:
				return winValid && PovMatchesDir(joyState->dwPOV, b.code);
			default:
				return false;
		}
	}

	//    Function ReadAnalogPotPair
	//    Function Purpose: Converts an analog axis binding pair into an 8-bit C64 paddle potentiometer reading (0..255)
	//    Function Inputs: negB/posB - opposing slot bindings; xiState/xiValid/winAxes/winValid - device states; invertPolarity - flip axis sign
	//    Function Output: Clamped pot value (0..255, or 128 neutral if no analog axis is bound)
	unsigned char ReadAnalogPotPair(const ControlBinding &negB, const ControlBinding &posB,
		const XINPUT_STATE *xiState, bool xiValid,
		const int winAxes[6], bool winValid,
		bool invertPolarity)
	{
		auto readSingle = [&](const ControlBinding &b, bool &hasAnalog) -> double
		{
			hasAnalog = false;
			if (b.kind == InputSourceKind::XInputAxisNeg || b.kind == InputSourceKind::XInputAxisPos)
			{
				if (!xiValid || b.code < 0 || b.code >= 4) return 0.0;
				int vals[4];
				GetXInputAxisValues(*xiState, vals);
				hasAnalog = true;
				return static_cast<double>(vals[b.code]) / 100.0;
			}
			if (b.kind == InputSourceKind::WinMMAxisNeg || b.kind == InputSourceKind::WinMMAxisPos)
			{
				if (!winValid || b.code < 0 || b.code >= 6) return 0.0;
				hasAnalog = true;
				return static_cast<double>(winAxes[b.code]) / 100.0;
			}
			return 0.0;
		};

		bool hasA = false;
		bool hasB = false;
		double norm = readSingle(negB, hasA);
		if (!hasA)
		{
			norm = readSingle(posB, hasB);
		}
		if (hasA || hasB)
		{
			if (invertPolarity) norm = -norm;
			int val = static_cast<int>(std::round(((norm + 1.0) * 0.5) * 255.0));
			if (val < 0) val = 0;
			if (val > 255) val = 255;
			return static_cast<unsigned char>(val);
		}
		return 128;
	}

	//    Function CaptureKeyMatchesBound
	//    Function Purpose: Matches an incoming virtual key code (including distinguishing left/right Ctrl, Shift, and Alt) against a bound key
	//    Function Inputs: incomingVk - Windows virtual key; boundCode - stored binding key code
	//    Function Output: true if the key matches the bound control
	bool CaptureKeyMatchesBound(WORD incomingVk, int boundCode)
	{
		if (incomingVk == static_cast<WORD>(boundCode)) return true;
		if (incomingVk == VK_CONTROL)
		{
			if (boundCode == VK_LCONTROL) return (::GetKeyState(VK_LCONTROL) & 0x8000) != 0;
			if (boundCode == VK_RCONTROL) return (::GetKeyState(VK_RCONTROL) & 0x8000) != 0;
		}
		if (incomingVk == VK_SHIFT)
		{
			if (boundCode == VK_LSHIFT) return (::GetKeyState(VK_LSHIFT) & 0x8000) != 0;
			if (boundCode == VK_RSHIFT) return (::GetKeyState(VK_RSHIFT) & 0x8000) != 0;
		}
		if (incomingVk == VK_MENU)
		{
			if (boundCode == VK_LMENU) return (::GetKeyState(VK_LMENU) & 0x8000) != 0;
			if (boundCode == VK_RMENU) return (::GetKeyState(VK_RMENU) & 0x8000) != 0;
		}
		return false;
	}
} // namespace

//---------------------------------------------------------------------------
//    Function JoyMappingWindow::JoyMappingWindow
//    Function Purpose: Initializes dialog handles, brushes, capture baselines, and loads saved controller mappings
JoyMappingWindow::JoyMappingWindow()
	: FHwnd(nullptr),
	  FPortList(nullptr),
	  FModeList(nullptr),
	  FDeviceList(nullptr),
	  FBtnOk(nullptr),
	  FBtnCancel(nullptr),
	  FTooltip(nullptr),
	  FFont(nullptr),
	  FLabelFont(nullptr),
	  FTopBrush(nullptr),
	  FPanelBrush(nullptr),
	  FCaptureBrush(nullptr),
	  FWindowBrush(nullptr),
	  FSelectedPort(0),
	  FCapturingSlot(-1),
	  FUpdatingUi(false),
	  FBaseButtons(0),
	  FBasePovDir(-1),
	  FDestroying(false)
{
	std::memset(FSlotEdits, 0, sizeof(FSlotEdits));
	std::memset(FBaseAxisScaled, 0, sizeof(FBaseAxisScaled));
	std::memset(FBaseKeys, 0, sizeof(FBaseKeys));
	LoadMappingsFromIni();
}

//    Function JoyMappingWindow::~JoyMappingWindow
//    Function Purpose: Cancels active capture, destroys the dialog window, and deletes allocated GDI fonts and brushes
JoyMappingWindow::~JoyMappingWindow()
{
	FDestroying = true;
	CancelCapture();
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::DestroyWindow(FHwnd);
		FHwnd = nullptr;
	}
	if (FFont != nullptr) ::DeleteObject(FFont);
	if (FLabelFont != nullptr) ::DeleteObject(FLabelFont);
	if (FTopBrush != nullptr) ::DeleteObject(FTopBrush);
	if (FPanelBrush != nullptr) ::DeleteObject(FPanelBrush);
	if (FCaptureBrush != nullptr) ::DeleteObject(FCaptureBrush);
	if (FWindowBrush != nullptr) ::DeleteObject(FWindowBrush);
}

//    Function JoyMappingWindow::Create
//    Function Purpose: Registers the Joystick Mapping window class, creates the DPI-scaled window, and applies theme
//    Function Inputs: owner - parent window handle
//    Function Output: true if window creation succeeded
bool JoyMappingWindow::Create(HWND owner)
{
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = JoyMappingWindow::WndProc;
	wc.hInstance = AppHost::GetInstance();
	wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = nullptr;
	wc.lpszClassName = kJoyMapClass;
	wc.hIcon = AppHost::GetAppIconLarge();
	wc.hIconSm = AppHost::GetAppIconSmall();
	::RegisterClassExW(&wc);

	const int dpi = AppHost::GetWindowDpi(owner);
	RECT rc = { 0, 0, AppHost::ScaleDpi(624, dpi), AppHost::ScaleDpi(441, dpi) };
	const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
	::AdjustWindowRectEx(&rc, style, FALSE, 0);

	FHwnd = ::CreateWindowExW(
		0, kJoyMapClass, L"Joystick Mapping", style,
		CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
		owner, nullptr, AppHost::GetInstance(), this);
	if (FHwnd != nullptr)
	{
		AppHost::ApplyWindowTheme(FHwnd);
	}
	return FHwnd != nullptr;
}

//    Function JoyMappingWindow::WndProc
//    Function Purpose: Static Win32 window procedure binding the JoyMappingWindow pointer on WM_NCCREATE and dispatching messages
//    Function Inputs: hwnd/msg/wParam/lParam - standard Win32 message arguments
//    Function Output: Message handling result
LRESULT CALLBACK JoyMappingWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	JoyMappingWindow *self = nullptr;
	if (msg == WM_NCCREATE)
	{
		auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
		self = reinterpret_cast<JoyMappingWindow *>(cs->lpCreateParams);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
		self->FHwnd = hwnd;
	}
	else
	{
		self = reinterpret_cast<JoyMappingWindow *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}
	if (self != nullptr)
	{
		return self->HandleMessage(msg, wParam, lParam);
	}
	return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

//    Function JoyMappingWindow::EditSubclassProc
//    Function Purpose: Subclass procedure for slot edit boxes handling click-to-capture, Escape cancel, Delete clear, and left/right modifier capture
//    Function Inputs: hwnd/msg/wParam/lParam - message parameters; uIdSubclass - slot index; dwRefData - JoyMappingWindow pointer
//    Function Output: Message handling result
LRESULT CALLBACK JoyMappingWindow::EditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
	auto *self = reinterpret_cast<JoyMappingWindow *>(dwRefData);
	if (self != nullptr)
	{
		const int slot = static_cast<int>(uIdSubclass);
		if (msg == WM_LBUTTONDOWN)
		{
			self->BeginCapture(slot);
			return 0;
		}
		if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
		{
			WORD key = static_cast<WORD>(wParam);
			if (key == VK_ESCAPE)
			{
				self->CancelCapture();
				return 0;
			}
			if (key == VK_DELETE || key == VK_BACK)
			{
				self->FDraft[self->FSelectedPort].bindings[slot] = { InputSourceKind::None, 0 };
				if (self->FCapturingSlot == slot)
				{
					self->FCapturingSlot = -1;
					::KillTimer(self->FHwnd, IDT_JOY_CAPTURE);
				}
				self->LoadPortToUi();
				return 0;
			}
			if (self->FCapturingSlot == slot && self->FDraft[self->FSelectedPort].deviceType == ControllerDeviceType::Keyboard)
			{
				int capturedVk = static_cast<int>(key);
				if (key == VK_CONTROL)
					capturedVk = ((::GetAsyncKeyState(VK_RCONTROL) & 0x8000) != 0) ? VK_RCONTROL : VK_LCONTROL;
				else if (key == VK_SHIFT)
					capturedVk = ((::GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0) ? VK_RSHIFT : VK_LSHIFT;
				else if (key == VK_MENU)
					capturedVk = ((::GetAsyncKeyState(VK_RMENU) & 0x8000) != 0) ? VK_RMENU : VK_LMENU;
				self->ApplyCapturedBinding({ InputSourceKind::Key, capturedVk });
				return 0;
			}
		}
	}
	return ::DefSubclassProc(hwnd, msg, wParam, lParam);
}

//    Function JoyMappingWindow::CreateControls
//    Function Purpose: Builds DPI-scaled port/mode/device list boxes, subclassed binding edit boxes with tooltips, and Ok/Cancel buttons
//    Function Inputs: hwnd - dialog window handle
void JoyMappingWindow::CreateControls(HWND hwnd)
{
	const int dpi = AppHost::GetWindowDpi(hwnd);
	auto sc = [dpi](int px) { return AppHost::ScaleDpi(px, dpi); };

	FFont = AppHost::CreateScaledFont(L"Segoe UI", 12, dpi, true);
	FLabelFont = AppHost::CreateScaledFont(L"Segoe UI", 16, dpi, true);
	FTopBrush = ::CreateSolidBrush(RGB(0x00, 0x78, 0xD7));
	FPanelBrush = ::CreateSolidBrush(RGB(0x40, 0x40, 0x40));
	FCaptureBrush = ::CreateSolidBrush(RGB(0xFF, 0xFF, 0x00));
	FWindowBrush = ::CreateSolidBrush(::GetSysColor(COLOR_WINDOW));

	FTooltip = ::CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
		WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
		hwnd, nullptr, AppHost::GetInstance(), nullptr);

	auto makeLabel = [&](const wchar_t *text, int x, int y, int w, int h) {
		HWND lbl = ::CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
			sc(x), sc(y), sc(w), sc(h), hwnd, nullptr, AppHost::GetInstance(), nullptr);
		::SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(FLabelFont), TRUE);
		return lbl;
	};

	makeLabel(L"Port:", 130, 17, 42, 22);
	FPortList = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
		WS_CHILD | WS_VISIBLE | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_TABSTOP,
		sc(176), sc(6), sc(121), sc(46), hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_JOY_PORT_LIST)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FPortList, WM_SETFONT, reinterpret_cast<WPARAM>(FLabelFont), TRUE);
	::SendMessageW(FPortList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Port 1 (Joy 0)"));
	::SendMessageW(FPortList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Port 2 (Joy 1)"));

	FModeList = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
		WS_CHILD | WS_VISIBLE | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_TABSTOP,
		sc(24), sc(81), sc(105), sc(46), hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_JOY_MODE_LIST)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FModeList, WM_SETFONT, reinterpret_cast<WPARAM>(FLabelFont), TRUE);
	::SendMessageW(FModeList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Joystick"));
	::SendMessageW(FModeList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Paddles"));

	makeLabel(L"Window Controllers", 24, 177, 170, 22);
	FDeviceList = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
		WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_TABSTOP,
		sc(24), sc(210), sc(188), sc(160), hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_JOY_DEVICE_LIST)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FDeviceList, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);

	makeLabel(L"TOP", 283, 152, 42, 22);
	makeLabel(L"BOTTOM", 250, 268, 72, 22);
	makeLabel(L"LEFT", 224, 209, 44, 22);
	makeLabel(L"RIGHT", 328, 209, 50, 22);
	makeLabel(L"FIRE 1", 436, 121, 52, 22);
	makeLabel(L"FIRE 2", 436, 152, 52, 22);
	makeLabel(L"FIRE 3", 436, 185, 52, 22);

	const struct { int slot; int id; int x; int y; } kEdits[SlotCount] = {
		{ SlotTop,    IDC_JOY_ED_TOP,    328, 153 },
		{ SlotBottom, IDC_JOY_ED_BOTTOM, 328, 266 },
		{ SlotLeft,   IDC_JOY_ED_LEFT,   270, 210 },
		{ SlotRight,  IDC_JOY_ED_RIGHT,  378, 210 },
		{ SlotFire1,  IDC_JOY_ED_FIRE1,  490, 122 },
		{ SlotFire2,  IDC_JOY_ED_FIRE2,  490, 156 },
		{ SlotFire3,  IDC_JOY_ED_FIRE3,  490, 186 },
	};
	for (const auto &e : kEdits)
	{
		HWND ed = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"---",
			WS_CHILD | WS_VISIBLE | ES_READONLY | ES_CENTER | WS_TABSTOP,
			sc(e.x), sc(e.y), sc(48), sc(24), hwnd,
			reinterpret_cast<HMENU>(static_cast<INT_PTR>(e.id)),
			AppHost::GetInstance(), nullptr);
		::SendMessageW(ed, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
		::SetWindowSubclass(ed, JoyMappingWindow::EditSubclassProc, static_cast<UINT_PTR>(e.slot), reinterpret_cast<DWORD_PTR>(this));
		FSlotEdits[e.slot] = ed;

		if (FTooltip != nullptr)
		{
			TOOLINFOW ti = {};
			ti.cbSize = sizeof(ti);
			ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
			ti.hwnd = hwnd;
			ti.uId = reinterpret_cast<UINT_PTR>(ed);
			ti.lpszText = const_cast<LPWSTR>(L"Unassigned");
			::SendMessageW(FTooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
		}
	}

	FBtnOk = ::CreateWindowExW(0, L"BUTTON", L"Okay",
		WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
		sc(392), sc(393), sc(75), sc(26), hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_JOY_OK)),
		AppHost::GetInstance(), nullptr);
	FBtnCancel = ::CreateWindowExW(0, L"BUTTON", L"Cancel",
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
		sc(504), sc(393), sc(75), sc(26), hwnd,
		reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_JOY_CANCEL)),
		AppHost::GetInstance(), nullptr);
	::SendMessageW(FBtnOk, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
	::SendMessageW(FBtnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(FFont), TRUE);
}

//    Function JoyMappingWindow::SetEditTooltip
//    Function Purpose: Updates the tooltip text associated with a slot binding edit control
//    Function Inputs: edit - target edit control handle; hint - tooltip text to display
void JoyMappingWindow::SetEditTooltip(HWND edit, const std::wstring &hint)
{
	if (FTooltip == nullptr || edit == nullptr)
	{
		return;
	}
	TOOLINFOW ti = {};
	ti.cbSize = sizeof(ti);
	ti.hwnd = FHwnd;
	ti.uId = reinterpret_cast<UINT_PTR>(edit);
	ti.lpszText = const_cast<LPWSTR>(hint.c_str());
	::SendMessageW(FTooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
}

//    Function JoyMappingWindow::GetEditForSlot
//    Function Purpose: Returns the edit control HWND corresponding to a control slot index
//    Function Inputs: slot - C64ControlSlot index (0..SlotCount-1)
//    Function Output: Edit control HWND or nullptr if out of range
HWND JoyMappingWindow::GetEditForSlot(int slot) const
{
	if (slot >= 0 && slot < SlotCount)
	{
		return FSlotEdits[slot];
	}
	return nullptr;
}

//    Function JoyMappingWindow::GetSlotForEdit
//    Function Purpose: Looks up the control slot index matching a given edit control HWND
//    Function Inputs: edit - edit control handle
//    Function Output: Matching slot index, or -1 if not found
int JoyMappingWindow::GetSlotForEdit(HWND edit) const
{
	for (int s = 0; s < SlotCount; s++)
	{
		if (FSlotEdits[s] == edit)
		{
			return s;
		}
	}
	return -1;
}

//    Function JoyMappingWindow::HandleMessage
//    Function Purpose: Handles control creation, custom header/slot theming, capture timer ticks, listbox selection changes, and Ok/Cancel
//    Function Inputs: msg/wParam/lParam - Win32 message arguments
//    Function Output: Message processing result
LRESULT JoyMappingWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_CREATE:
			CreateControls(FHwnd);
			return 0;
		case WM_M64_THEME_CHANGED:
			AppHost::ApplyWindowTheme(FHwnd);
			return 0;
		case WM_ERASEBKGND:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			RECT rc = {};
			::GetClientRect(FHwnd, &rc);
			const int splitY = AppHost::ScaleDpi(57, AppHost::GetWindowDpi(FHwnd));
			RECT topRc = { rc.left, rc.top, rc.right, splitY };
			RECT botRc = { rc.left, splitY, rc.right, rc.bottom };
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::FillRect(hdc, &topRc, tc.headerBrush);
			::FillRect(hdc, &botRc, tc.windowBrush);
			return 1;
		}
		case WM_CTLCOLORLISTBOX:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			::SetBkColor(hdc, tc.surfaceBg);
			::SetTextColor(hdc, tc.text);
			return reinterpret_cast<LRESULT>(tc.surfaceBrush);
		}
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = reinterpret_cast<HDC>(wParam);
			HWND ctrl = reinterpret_cast<HWND>(lParam);
			const AppHost::ThemeColors &tc = AppHost::GetThemeColors();
			const int slot = GetSlotForEdit(ctrl);
			if (slot >= 0)
			{
				if (FCapturingSlot == slot)
				{
					::SetBkColor(hdc, RGB(0xFF, 0xFF, 0x00));
					::SetTextColor(hdc, RGB(0x00, 0x00, 0x00));
					return reinterpret_cast<LRESULT>(FCaptureBrush);
				}
				::SetBkColor(hdc, tc.surfaceBg);
				::SetTextColor(hdc, tc.text);
				return reinterpret_cast<LRESULT>(tc.surfaceBrush);
			}

			RECT rc = {};
			::GetWindowRect(ctrl, &rc);
			POINT pt = { rc.left, rc.top };
			::ScreenToClient(FHwnd, &pt);
			const int splitY = AppHost::ScaleDpi(57, AppHost::GetWindowDpi(FHwnd));
			::SetBkMode(hdc, TRANSPARENT);
			if (pt.y < splitY)
			{
				::SetTextColor(hdc, RGB(0xFF, 0xFF, 0xFF));
				return reinterpret_cast<LRESULT>(tc.headerBrush);
			}
			::SetTextColor(hdc, tc.isDark ? RGB(0x7F, 0xFF, 0xD4) : tc.text);
			return reinterpret_cast<LRESULT>(tc.windowBrush);
		}
		case WM_TIMER:
			if (wParam == IDT_JOY_CAPTURE)
			{
				OnCaptureTimerTick();
				return 0;
			}
			break;
		case WM_COMMAND:
		{
			const WORD id = LOWORD(wParam);
			const WORD code = HIWORD(wParam);
			if (id == IDC_JOY_PORT_LIST && code == LBN_SELCHANGE)
			{
				if (!FUpdatingUi)
				{
					const LRESULT sel = ::SendMessageW(FPortList, LB_GETCURSEL, 0, 0);
					if (sel == 0 || sel == 1)
					{
						FSelectedPort = static_cast<int>(sel);
						RefreshWindowsControllers();
						LoadPortToUi();
					}
				}
				return 0;
			}
			if (id == IDC_JOY_MODE_LIST && code == LBN_SELCHANGE)
			{
				if (!FUpdatingUi)
				{
					const LRESULT sel = ::SendMessageW(FModeList, LB_GETCURSEL, 0, 0);
					if (sel == 0 || sel == 1)
					{
						FDraft[FSelectedPort].mode = static_cast<C64PortMode>(sel);
					}
				}
				return 0;
			}
			if (id == IDC_JOY_DEVICE_LIST && code == LBN_SELCHANGE)
			{
				if (!FUpdatingUi)
				{
					const LRESULT sel = ::SendMessageW(FDeviceList, LB_GETCURSEL, 0, 0);
					if (sel >= 0 && static_cast<size_t>(sel) < FDetectedDevices.size())
					{
						const WindowsControllerEntry &chosen = FDetectedDevices[static_cast<size_t>(sel)];
						C64PortMapping &map = FDraft[FSelectedPort];
						if (map.deviceType != chosen.deviceType || map.deviceIndex != chosen.deviceIndex)
						{
							map.deviceType = chosen.deviceType;
							map.deviceIndex = chosen.deviceIndex;
							map.deviceName = chosen.displayName;
							PopulateDefaultBindings(map, FSelectedPort);
							LoadPortToUi();
						}
					}
				}
				return 0;
			}
			if (id == IDC_JOY_OK || id == IDOK)
			{
				OnOk();
				return 0;
			}
			if (id == IDC_JOY_CANCEL || id == IDCANCEL)
			{
				OnCancel();
				return 0;
			}
			break;
		}
		case WM_CLOSE:
			CancelCapture();
			Hide();
			return 0;
	}
	return ::DefWindowProcW(FHwnd, msg, wParam, lParam);
}

//    Function JoyMappingWindow::RefreshWindowsControllers
//    Function Purpose: Enumerates None, Keyboard, connected XInput, Sony HID, and non-duplicated WinMM controllers into the device list box
void JoyMappingWindow::RefreshWindowsControllers()
{
	EnsureControllerApiLoaded();
	FDetectedDevices.clear();
	::SendMessageW(FDeviceList, WM_SETREDRAW, FALSE, 0);
	::SendMessageW(FDeviceList, LB_RESETCONTENT, 0, 0);

	auto addDev = [&](ControllerDeviceType t, int idx, const std::wstring &name) {
		FDetectedDevices.push_back({ t, idx, name });
		::SendMessageW(FDeviceList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
	};

	addDev(ControllerDeviceType::None, 0, L"None");
	addDev(ControllerDeviceType::Keyboard, 0, L"Keyboard");

	for (DWORD i = 0; i < 4; i++)
	{
		XINPUT_STATE xi;
		if (QueryXInputState(static_cast<int>(i), xi))
		{
			addDev(ControllerDeviceType::XInput, static_cast<int>(i), L"XInput " + std::to_wstring(i + 1) + L" (Xbox)");
		}
	}

	const std::vector<SonyHidDeviceInfo> sonyDevs = SonyHidManager::Instance().EnumerateDevices();
	for (const auto &sd : sonyDevs)
	{
		addDev(ControllerDeviceType::SonyHid, sd.index, sd.displayName);
	}

	if (gApi.pJoyGetNumDevs != nullptr)
	{
		UINT maxDevs = gApi.pJoyGetNumDevs();
		for (UINT id = 0; id < maxDevs; id++)
		{
			JOYINFOEX jinfo;
			if (!QueryWinMMState(static_cast<int>(id), jinfo))
			{
				continue;
			}
			JOYCAPSW caps = {};
			QueryWinMMCaps(static_cast<int>(id), caps, true);
			if (caps.wMid == SONY_VID && SonyHidManager::Instance().HasDeviceWithPid(caps.wPid))
			{
				// Handled by native Sony HID backend (supports Bluetooth report 0x31 and avoids WinMM freeze/lag)
				continue;
			}
			std::wstring friendly = ReadWinMMFriendlyName(static_cast<int>(id), caps);
			addDev(ControllerDeviceType::WinMM, static_cast<int>(id), L"Joy #" + std::to_wstring(id) + L": " + friendly);
		}
	}

	::SendMessageW(FDeviceList, WM_SETREDRAW, TRUE, 0);
	::InvalidateRect(FDeviceList, nullptr, TRUE);
}

//    Function JoyMappingWindow::LoadPortToUi
//    Function Purpose: Populates port, mode, device selection (auto-migrating legacy Sony WinMM entries), and slot edit boxes from FDraft
void JoyMappingWindow::LoadPortToUi()
{
	CancelCapture();
	FUpdatingUi = true;

	C64PortMapping &map = FDraft[FSelectedPort];
	::SendMessageW(FPortList, LB_SETCURSEL, static_cast<WPARAM>(FSelectedPort), 0);
	::SendMessageW(FModeList, LB_SETCURSEL, static_cast<WPARAM>(map.mode), 0);

	// Auto-migrate legacy saved WinMM Sony controller entries to the native SonyHid backend
	int migratedSonyIdx = -1;
	if (ShouldRedirectWinMMToSonyHid(map, migratedSonyIdx))
	{
		for (const auto &d : FDetectedDevices)
		{
			if (d.deviceType == ControllerDeviceType::SonyHid && d.deviceIndex == migratedSonyIdx)
			{
				map.deviceType = ControllerDeviceType::SonyHid;
				map.deviceIndex = d.deviceIndex;
				map.deviceName = d.displayName;
				break;
			}
		}
	}

	int matchIdx = -1;
	for (size_t i = 0; i < FDetectedDevices.size(); i++)
	{
		if (FDetectedDevices[i].deviceType == map.deviceType &&
		    FDetectedDevices[i].deviceIndex == map.deviceIndex)
		{
			matchIdx = static_cast<int>(i);
			break;
		}
	}
	if (matchIdx < 0 && map.deviceType != ControllerDeviceType::None)
	{
		std::wstring disp = map.deviceName.empty()
			? (L"Saved Controller (" + std::to_wstring(map.deviceIndex) + L")")
			: map.deviceName;
		disp += L" (Disconnected)";
		FDetectedDevices.push_back({ map.deviceType, map.deviceIndex, disp });
		::SendMessageW(FDeviceList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(disp.c_str()));
		matchIdx = static_cast<int>(FDetectedDevices.size()) - 1;
	}
	if (matchIdx < 0)
	{
		matchIdx = 0;
	}
	::SendMessageW(FDeviceList, LB_SETCURSEL, static_cast<WPARAM>(matchIdx), 0);

	const bool editable = (map.deviceType != ControllerDeviceType::None);
	for (int s = 0; s < SlotCount; s++)
	{
		HWND ed = GetEditForSlot(s);
		if (ed == nullptr) continue;
		std::wstring shortText, hintText;
		DescribeBinding(map.bindings[s], map.deviceType, shortText, hintText);
		AppHost::SetWindowTextStr(ed, shortText);
		SetEditTooltip(ed, hintText);
		::EnableWindow(ed, editable ? TRUE : FALSE);
		::InvalidateRect(ed, nullptr, TRUE);
	}

	FUpdatingUi = false;
}

//    Function JoyMappingWindow::BeginCapture
//    Function Purpose: Snapshots current input state as a baseline and starts the 25ms timer to capture the next button/axis/POV/key for slot
//    Function Inputs: slot - target C64ControlSlot index
void JoyMappingWindow::BeginCapture(int slot)
{
	if (slot < 0 || slot >= SlotCount) return;
	if (FDraft[FSelectedPort].deviceType == ControllerDeviceType::None) return;

	CancelCapture();
	FCapturingSlot = slot;
	FBaseButtons = 0;
	FBasePovDir = -1;
	std::memset(FBaseAxisScaled, 0, sizeof(FBaseAxisScaled));
	std::memset(FBaseKeys, 0, sizeof(FBaseKeys));

	const C64PortMapping &map = FDraft[FSelectedPort];
	if (map.deviceType == ControllerDeviceType::XInput)
	{
		XINPUT_STATE xi;
		if (QueryXInputState(map.deviceIndex, xi))
		{
			FBaseButtons = xi.Gamepad.wButtons;
			GetXInputAxisValues(xi, FBaseAxisScaled);
		}
	}
	else if (map.deviceType == ControllerDeviceType::SonyHid)
	{
		SonyHidState st;
		if (SonyHidManager::Instance().QueryState(map.deviceIndex, st))
		{
			FBaseButtons = st.buttons;
			FBasePovDir = DecodePovDir(st.pov);
			for (int a = 0; a < 6; a++)
			{
				FBaseAxisScaled[a] = st.axes[a];
			}
		}
	}
	else if (map.deviceType == ControllerDeviceType::WinMM)
	{
		JOYINFOEX jinfo;
		JOYCAPSW caps = {};
		if (QueryWinMMState(map.deviceIndex, jinfo))
		{
			FBaseButtons = jinfo.dwButtons;
			FBasePovDir = DecodePovDir(jinfo.dwPOV);
			if (QueryWinMMCaps(map.deviceIndex, caps))
			{
				GetWinMMAxisValues(jinfo, caps, FBaseAxisScaled);
			}
		}
	}
	else if (map.deviceType == ControllerDeviceType::Keyboard)
	{
		for (int vk = 0; vk < 256; vk++)
		{
			FBaseKeys[vk] = ((::GetAsyncKeyState(vk) & 0x8000) != 0);
		}
	}

	HWND ed = GetEditForSlot(slot);
	if (ed != nullptr)
	{
		AppHost::SetWindowTextStr(ed, L"...");
		::SetFocus(ed);
		::InvalidateRect(ed, nullptr, TRUE);
	}
	::SetTimer(FHwnd, IDT_JOY_CAPTURE, 25, nullptr);
}

//    Function JoyMappingWindow::CancelCapture
//    Function Purpose: Stops the capture timer and restores the previous binding label and tooltip on the active edit box
void JoyMappingWindow::CancelCapture()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::KillTimer(FHwnd, IDT_JOY_CAPTURE);
	}
	if (FCapturingSlot >= 0 && FCapturingSlot < SlotCount)
	{
		const int slot = FCapturingSlot;
		FCapturingSlot = -1;
		HWND ed = GetEditForSlot(slot);
		if (ed != nullptr)
		{
			std::wstring shortText, hintText;
			DescribeBinding(FDraft[FSelectedPort].bindings[slot], FDraft[FSelectedPort].deviceType, shortText, hintText);
			AppHost::SetWindowTextStr(ed, shortText);
			SetEditTooltip(ed, hintText);
			::InvalidateRect(ed, nullptr, TRUE);
		}
	}
	FCapturingSlot = -1;
}

//    Function JoyMappingWindow::ApplyCapturedBinding
//    Function Purpose: Commits a newly captured ControlBinding to the draft mapping, stops the capture timer, and refreshes the edit box
//    Function Inputs: binding - captured input binding to store
void JoyMappingWindow::ApplyCapturedBinding(const ControlBinding &binding)
{
	if (FCapturingSlot < 0 || FCapturingSlot >= SlotCount) return;
	const int slot = FCapturingSlot;
	FDraft[FSelectedPort].bindings[slot] = binding;
	FCapturingSlot = -1;
	::KillTimer(FHwnd, IDT_JOY_CAPTURE);

	HWND ed = GetEditForSlot(slot);
	if (ed != nullptr)
	{
		std::wstring shortText, hintText;
		DescribeBinding(binding, FDraft[FSelectedPort].deviceType, shortText, hintText);
		AppHost::SetWindowTextStr(ed, shortText);
		SetEditTooltip(ed, hintText);
		::InvalidateRect(ed, nullptr, TRUE);
	}
}

//    Function JoyMappingWindow::OnCaptureTimerTick
//    Function Purpose: Polls the active device backend for newly pressed buttons, triggers, POV directions, axes, or keys during interactive binding
void JoyMappingWindow::OnCaptureTimerTick()
{
	if (FCapturingSlot < 0 || FCapturingSlot >= SlotCount || !IsVisible())
	{
		CancelCapture();
		return;
	}

	const C64PortMapping &map = FDraft[FSelectedPort];
	if (map.deviceType == ControllerDeviceType::XInput)
	{
		XINPUT_STATE xi;
		if (!QueryXInputState(map.deviceIndex, xi)) return;
		DWORD newlyPressed = static_cast<DWORD>(xi.Gamepad.wButtons) & ~FBaseButtons;
		if (newlyPressed != 0)
		{
			for (int bit = 0; bit < 16; bit++)
			{
				DWORD mask = 1u << bit;
				if ((newlyPressed & mask) != 0)
				{
					ApplyCapturedBinding({ InputSourceKind::XInputButton, static_cast<int>(mask) });
					return;
				}
			}
		}
		if (xi.Gamepad.bLeftTrigger >= 128) { ApplyCapturedBinding({ InputSourceKind::XInputTrigger, 0 }); return; }
		if (xi.Gamepad.bRightTrigger >= 128) { ApplyCapturedBinding({ InputSourceKind::XInputTrigger, 1 }); return; }
		int axes[4];
		GetXInputAxisValues(xi, axes);
		for (int a = 0; a < 4; a++)
		{
			if (axes[a] <= -60 && FBaseAxisScaled[a] > -60) { ApplyCapturedBinding({ InputSourceKind::XInputAxisNeg, a }); return; }
			if (axes[a] >= 60 && FBaseAxisScaled[a] < 60) { ApplyCapturedBinding({ InputSourceKind::XInputAxisPos, a }); return; }
		}
		FBaseButtons = xi.Gamepad.wButtons;
		for (int a = 0; a < 4; a++) FBaseAxisScaled[a] = axes[a];
	}
	else if (map.deviceType == ControllerDeviceType::SonyHid)
	{
		SonyHidState st;
		if (!SonyHidManager::Instance().QueryState(map.deviceIndex, st)) return;
		DWORD newlyPressed = st.buttons & ~FBaseButtons;
		if (newlyPressed != 0)
		{
			for (int b = 0; b < 32; b++)
			{
				if ((newlyPressed & (1u << b)) != 0)
				{
					ApplyCapturedBinding({ InputSourceKind::WinMMButton, b });
					return;
				}
			}
		}
		int povDir = DecodePovDir(st.pov);
		if (povDir >= 0 && povDir != FBasePovDir)
		{
			ApplyCapturedBinding({ InputSourceKind::WinMMPovDir, povDir });
			return;
		}
		for (int a = 0; a < 6; a++)
		{
			const int delta = std::abs(st.axes[a] - FBaseAxisScaled[a]);
			if (delta >= 50)
			{
				if (a >= 4)
				{
					if (st.axes[a] >= 60 && FBaseAxisScaled[a] < 60)
					{
						ApplyCapturedBinding({ InputSourceKind::WinMMAxisPos, a });
						return;
					}
				}
				else
				{
					if (st.axes[a] <= -60 && FBaseAxisScaled[a] > -60) { ApplyCapturedBinding({ InputSourceKind::WinMMAxisNeg, a }); return; }
					if (st.axes[a] >= 60 && FBaseAxisScaled[a] < 60)   { ApplyCapturedBinding({ InputSourceKind::WinMMAxisPos, a }); return; }
				}
			}
			FBaseAxisScaled[a] = st.axes[a];
		}
		FBaseButtons = st.buttons;
		FBasePovDir = povDir;
	}
	else if (map.deviceType == ControllerDeviceType::WinMM)
	{
		JOYINFOEX jinfo;
		JOYCAPSW caps = {};
		if (!QueryWinMMState(map.deviceIndex, jinfo)) return;
		DWORD newlyPressed = jinfo.dwButtons & ~FBaseButtons;
		if (newlyPressed != 0)
		{
			for (int b = 0; b < 32; b++)
			{
				if ((newlyPressed & (1u << b)) != 0)
				{
					ApplyCapturedBinding({ InputSourceKind::WinMMButton, b });
					return;
				}
			}
		}
		int povDir = DecodePovDir(jinfo.dwPOV);
		if (povDir >= 0 && povDir != FBasePovDir)
		{
			ApplyCapturedBinding({ InputSourceKind::WinMMPovDir, povDir });
			return;
		}
		if (QueryWinMMCaps(map.deviceIndex, caps))
		{
			int axes[6];
			GetWinMMAxisValues(jinfo, caps, axes);
			for (int a = 0; a < 6; a++)
			{
				const int delta = std::abs(axes[a] - FBaseAxisScaled[a]);
				if (delta >= 50)
				{
					if (axes[a] <= -60 && FBaseAxisScaled[a] > -60) { ApplyCapturedBinding({ InputSourceKind::WinMMAxisNeg, a }); return; }
					if (axes[a] >= 60 && FBaseAxisScaled[a] < 60)   { ApplyCapturedBinding({ InputSourceKind::WinMMAxisPos, a }); return; }
				}
			}
			for (int a = 0; a < 6; a++) FBaseAxisScaled[a] = axes[a];
		}
		FBaseButtons = jinfo.dwButtons;
		FBasePovDir = povDir;
	}
	else if (map.deviceType == ControllerDeviceType::Keyboard)
	{
		for (int vk = 8; vk < 255; vk++)
		{
			if (vk == VK_ESCAPE || vk == VK_DELETE || vk == VK_BACK ||
			    vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
			    vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL || vk == VK_NUMLOCK)
			{
				continue;
			}
			bool downNow = ((::GetAsyncKeyState(vk) & 0x8000) != 0);
			if (downNow && !FBaseKeys[vk])
			{
				ApplyCapturedBinding({ InputSourceKind::Key, vk });
				return;
			}
			FBaseKeys[vk] = downNow;
		}
	}
}

//    Function JoyMappingWindow::OnShow
//    Function Purpose: Reloads saved mappings into FDraft, refreshes controller lists, updates UI, and reapplies the active theme
void JoyMappingWindow::OnShow()
{
	LoadMappingsFromIni();
	FDraft[0] = gActiveMappings[0];
	FDraft[1] = gActiveMappings[1];
	FSelectedPort = 0;
	RefreshWindowsControllers();
	LoadPortToUi();
	AppHost::ApplyWindowTheme(FHwnd);
}

//    Function JoyMappingWindow::OnOk
//    Function Purpose: Cancels capture, commits FDraft to active mappings, saves controllers.ini, and hides the dialog
void JoyMappingWindow::OnOk()
{
	CancelCapture();
	gActiveMappings[0] = FDraft[0];
	gActiveMappings[1] = FDraft[1];
	SaveMappingsToIni();
	Hide();
}

//    Function JoyMappingWindow::OnCancel
//    Function Purpose: Cancels capture and hides the dialog without saving draft changes
void JoyMappingWindow::OnCancel()
{
	CancelCapture();
	Hide();
}

//    Function JoyMappingWindow::Show
//    Function Purpose: Prepares, shows, and focuses the Joystick Mapping dialog
void JoyMappingWindow::Show()
{
	if (FHwnd == nullptr || !::IsWindow(FHwnd)) return;
	OnShow();
	::ShowWindow(FHwnd, SW_SHOW);
	::SetForegroundWindow(FHwnd);
}

void JoyMappingWindow::Hide()
{
	if (FHwnd != nullptr && ::IsWindow(FHwnd))
	{
		::ShowWindow(FHwnd, SW_HIDE);
	}
}

bool JoyMappingWindow::IsVisible() const
{
	return FHwnd != nullptr && ::IsWindow(FHwnd) && ::IsWindowVisible(FHwnd);
}

//---------------------------------------------------------------------------
//    Function PollC64Controllers
//    Function Purpose: Polls both configured C64 control ports (XInput, Sony HID, WinMM, Keyboard) and updates CIA1 joystick masks and paddle pots
//    Error handling: Clears inputs to neutral when the mapping dialog is open or emulator/CIA1 pointers are null
void PollC64Controllers()
{
	LoadMappingsFromIni();
	if (Emu == nullptr || cia1 == nullptr)
	{
		return;
	}
	if (frmJoyMapping != nullptr && frmJoyMapping->IsVisible())
	{
		cia1->SetJoystickPort1(0xFF);
		cia1->SetJoystickPort2(0xFF);
		Emu->SetPortPots(0, 0xFF, 0xFF);
		Emu->SetPortPots(1, 0xFF, 0xFF);
		return;
	}

	const bool screenFocused = (frmm64Screeen != nullptr && frmm64Screeen->IsVisible() && frmm64Screeen->IsFocused());

	for (int p = 0; p < 2; p++)
	{
		const C64PortMapping &map = gActiveMappings[p];
		unsigned char joyMask = 0xFF;
		unsigned char potX = 0xFF;
		unsigned char potY = 0xFF;

		if (map.deviceType != ControllerDeviceType::None)
		{
			XINPUT_STATE xi = {};
			bool xiValid = false;
			JOYINFOEX jinfo = {};
			JOYCAPSW jcaps = {};
			int winAxes[6] = {};
			bool winValid = false;

			bool usedSonyHid = false;
			int sonyIdx = map.deviceIndex;
			if (map.deviceType == ControllerDeviceType::XInput)
			{
				xiValid = QueryXInputState(map.deviceIndex, xi);
			}
			else if (map.deviceType == ControllerDeviceType::SonyHid)
			{
				usedSonyHid = true;
			}
			else if (ShouldRedirectWinMMToSonyHid(map, sonyIdx))
			{
				usedSonyHid = true;
			}
			else if (map.deviceType == ControllerDeviceType::WinMM)
			{
				winValid = QueryWinMMState(map.deviceIndex, jinfo);
				if (winValid && QueryWinMMCaps(map.deviceIndex, jcaps))
				{
					GetWinMMAxisValues(jinfo, jcaps, winAxes);
				}
			}

			if (usedSonyHid)
			{
				SonyHidState st;
				if (SonyHidManager::Instance().QueryState(sonyIdx, st))
				{
					jinfo.dwButtons = st.buttons;
					jinfo.dwPOV = st.pov;
					for (int a = 0; a < 6; a++) winAxes[a] = st.axes[a];
					winValid = true;
				}
			}

			const bool allowKb = (map.deviceType == ControllerDeviceType::Keyboard) && screenFocused;
			bool top    = IsBindingPressed(map, SlotTop, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			bool bottom = IsBindingPressed(map, SlotBottom, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			bool left   = IsBindingPressed(map, SlotLeft, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			bool right  = IsBindingPressed(map, SlotRight, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			const bool fire1  = IsBindingPressed(map, SlotFire1, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			const bool fire2  = IsBindingPressed(map, SlotFire2, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);
			const bool fire3  = IsBindingPressed(map, SlotFire3, &xi, xiValid, &jinfo, winAxes, winValid, allowKb);

			// For Sony DualSense/DS4 in Joystick mode, also allow D-Pad alongside Left Stick if no explicit POV slot is bound
			if (usedSonyHid && winValid && map.mode == C64PortMode::Joystick)
			{
				bool hasExplicitPov = false;
				for (int s = 0; s < SlotCount; s++)
				{
					if (map.bindings[s].kind == InputSourceKind::WinMMPovDir)
					{
						hasExplicitPov = true;
						break;
					}
				}
				if (!hasExplicitPov)
				{
					if (PovMatchesDir(jinfo.dwPOV, 0)) top = true;
					if (PovMatchesDir(jinfo.dwPOV, 1)) right = true;
					if (PovMatchesDir(jinfo.dwPOV, 2)) bottom = true;
					if (PovMatchesDir(jinfo.dwPOV, 3)) left = true;
				}
			}

			if (map.mode == C64PortMode::Joystick)
			{
				if (top)    joyMask &= static_cast<unsigned char>(~0x01u);
				if (bottom) joyMask &= static_cast<unsigned char>(~0x02u);
				if (left)   joyMask &= static_cast<unsigned char>(~0x04u);
				if (right)  joyMask &= static_cast<unsigned char>(~0x08u);
				if (fire1)  joyMask &= static_cast<unsigned char>(~0x10u);
				potX = fire2 ? 0x00 : 0xFF;
				potY = fire3 ? 0x00 : 0xFF;
			}
			else
			{
				if (fire1) joyMask &= static_cast<unsigned char>(~0x04u);
				if (fire2) joyMask &= static_cast<unsigned char>(~0x08u);
				if (left)       potX = 0x00;
				else if (right) potX = 0xFF;
				else            potX = ReadAnalogPotPair(map.bindings[SlotLeft], map.bindings[SlotRight], &xi, xiValid, winAxes, winValid, false);

				const bool xinputY = (map.bindings[SlotTop].kind == InputSourceKind::XInputAxisPos ||
				                      map.bindings[SlotTop].kind == InputSourceKind::XInputAxisNeg);
				if (top)         potY = 0x00;
				else if (bottom) potY = 0xFF;
				else             potY = ReadAnalogPotPair(map.bindings[SlotTop], map.bindings[SlotBottom], &xi, xiValid, winAxes, winValid, xinputY);
			}
		}

		if (p == 0) cia1->SetJoystickPort1(joyMask);
		else        cia1->SetJoystickPort2(joyMask);
		Emu->SetPortPots(p, potX, potY);
	}
}

//    Function IsKeyBoundToC64Controller
//    Function Purpose: Checks whether a virtual key is currently bound to a keyboard joystick port so keyboard handlers can avoid typing it
//    Function Inputs: vk - Windows virtual-key code
//    Function Output: true if vk is bound to an active keyboard controller mapping (false while mapping dialog is visible)
bool IsKeyBoundToC64Controller(WORD vk)
{
	LoadMappingsFromIni();
	if (frmJoyMapping != nullptr && frmJoyMapping->IsVisible())
	{
		return false;
	}
	for (int p = 0; p < 2; p++)
	{
		const C64PortMapping &map = gActiveMappings[p];
		if (map.deviceType != ControllerDeviceType::Keyboard)
		{
			continue;
		}
		for (int s = 0; s < SlotCount; s++)
		{
			if (map.bindings[s].kind == InputSourceKind::Key &&
			    CaptureKeyMatchesBound(vk, map.bindings[s].code))
			{
				return true;
			}
		}
	}
	return false;
}

//    Function ShutdownControllers
//    Function Purpose: Cleanly stops background Sony HID polling threads on application shutdown
void ShutdownControllers()
{
	SonyHidManager::Instance().Shutdown();
}
