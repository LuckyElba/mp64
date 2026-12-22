//---------------------------------------------------------------------------

#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include "Datasette.h"
#include "m6502Emulator.h"
#include "AppHost.h"
//---------------------------------------------------------------------------

//    Function mDatasette::mDatasette
//    Function Purpose: Initializes the datasette to detached, stopped, motor-off state
mDatasette::mDatasette()
	: FAttached(false),
	  FPlayPressed(false),
	  FMotorOn(false),
	  FVersion(0),
	  FPos(0),
	  FCycleCountdown(0)
{
}

//    Function mDatasette::Detach
//    Function Purpose: Ejects the current TAP image, stops playback/motor, and clears tape data and filename
void mDatasette::Detach()
{
	FAttached = false;
	FPlayPressed = false;
	FMotorOn = false;
	FVersion = 0;
	FTapData.clear();
	FPos = 0;
	FCycleCountdown = 0;
	FFileName = L"";
}

//    Function mDatasette::Reset
//    Function Purpose: Rewinds the tape cursor to the start and turns off the motor
void mDatasette::Reset()
{
	FPos = 0;
	FCycleCountdown = 0;
	FMotorOn = false;
	if (!FAttached)
	{
		FPlayPressed = false;
	}
}

//    Function mDatasette::SetPlayPressed
//    Function Purpose: Toggles the PLAY button state and primes the next pulse countdown when starting playback
//    Function Inputs: pressed - true to engage PLAY, false to release
void mDatasette::SetPlayPressed(bool pressed)
{
	if (!FAttached)
	{
		FPlayPressed = false;
		return;
	}
	FPlayPressed = pressed;
	if (pressed && FCycleCountdown <= 0 && FPos < FTapData.size())
	{
		FCycleCountdown = static_cast<int>(DecodeNextPulseCycles());
	}
}

//    Function mDatasette::LoadTap
//    Function Purpose: Reads and validates a C64-TAPE-RAW (.TAP v0/v1) image into memory and attaches it to the datasette
//    Function Inputs: path - filesystem path to the .TAP file
//    Function Output: errOut - descriptive error message on failure; returns true if tape attached
//    Error handling: Validates file open, size bounds (20 B..16 MB), magic signature, version (<= 1), and read completeness
bool mDatasette::LoadTap(const std::wstring &path, std::wstring &errOut)
{
	errOut = L"";
	FILE *fp = _wfopen(path.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open TAP file.";
		return false;
	}

	std::fseek(fp, 0, SEEK_END);
	const long fsize = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (fsize < 20 || fsize > 16 * 1024 * 1024)
	{
		std::fclose(fp);
		errOut = L"Invalid TAP file size.";
		return false;
	}

	std::vector<unsigned char> raw(static_cast<size_t>(fsize));
	if (std::fread(raw.data(), 1, raw.size(), fp) != raw.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read TAP file.";
		return false;
	}
	std::fclose(fp);

	if (std::memcmp(raw.data(), "C64-TAPE-RAW", 12) != 0)
	{
		errOut = L"Not a valid C64-TAPE-RAW (.TAP) file.";
		return false;
	}

	const unsigned char version = raw[12];
	if (version > 1u)
	{
		errOut = L"Unsupported TAP version.";
		return false;
	}

	Detach();
	FVersion = version;
	FTapData.assign(raw.begin() + 20, raw.end());
	FAttached = !FTapData.empty();
	FFileName = std::filesystem::path(path).filename().wstring();
	FPos = 0;
	FCycleCountdown = 0;
	return FAttached;
}

//    Function mDatasette::DecodeNextPulseCycles
//    Function Purpose: Decodes the next pulse duration in PHI2 cycles from TAP v0 or v1 raw data and advances FPos
//    Function Output: Pulse interval in PHI2 cycles (0 at end of tape)
//    Error handling: Clamps FPos to end-of-tape and returns 0 if a v1 24-bit extended pulse is truncated
unsigned int mDatasette::DecodeNextPulseCycles()
{
	if (FPos >= FTapData.size())
	{
		return 0u;
	}
	const unsigned char b = FTapData[FPos++];
	if (b != 0u)
	{
		return static_cast<unsigned int>(b) * 8u;
	}
	if (FVersion == 0u)
	{
		return 2048u;
	}
	if (FPos + 3u > FTapData.size())
	{
		FPos = FTapData.size();
		return 0u;
	}
	const unsigned int cyc =
		static_cast<unsigned int>(FTapData[FPos]) |
		(static_cast<unsigned int>(FTapData[FPos + 1]) << 8) |
		(static_cast<unsigned int>(FTapData[FPos + 2]) << 16);
	FPos += 3u;
	return (cyc > 0u) ? cyc : 2048u;
}

//    Function mDatasette::Clock
//    Function Purpose: Advances tape playback by phi2Cycles when attached, playing, and motor-on; stops automatically at end of tape
//    Function Inputs: phi2Cycles - number of elapsed PHI2 cycles
//    Function Output: true if at least one pulse edge fired during this interval (signals CIA1 FLAG)
bool mDatasette::Clock(int phi2Cycles)
{
	if (!FAttached || !FPlayPressed || !FMotorOn || phi2Cycles <= 0)
	{
		return false;
	}

	bool pulseFired = false;
	int rem = phi2Cycles;
	while (rem > 0 && FPlayPressed)
	{
		if (FCycleCountdown <= 0)
		{
			if (FPos >= FTapData.size())
			{
				FPlayPressed = false;
				break;
			}
			FCycleCountdown = static_cast<int>(DecodeNextPulseCycles());
			if (FCycleCountdown <= 0)
			{
				FPlayPressed = false;
				break;
			}
		}

		if (rem < FCycleCountdown)
		{
			FCycleCountdown -= rem;
			rem = 0;
		}
		else
		{
			rem -= FCycleCountdown;
			FCycleCountdown = 0;
			pulseFired = true;
		}
	}
	return pulseFired;
}

//    Function mDatasette::GetStatusText
//    Function Purpose: Formats a human-readable status string showing the attached filename, PLAY/STOP state, and percent progress
//    Function Output: Wide status string for display in menus or UI
std::wstring mDatasette::GetStatusText() const
{
	if (!FAttached)
	{
		return L"No tape attached";
	}
	int pct = FTapData.empty() ? 0 : static_cast<int>((FPos * 100u) / FTapData.size());
	return FFileName + (FPlayPressed ? L" [PLAY " : L" [STOP ") + std::to_wstring(pct) + L"%]";
}

//    Function LoadPrgBytesIntoMemory
//    Function Purpose: Loads a PRG byte buffer (2-byte little-endian load address + payload) into C64 RAM and updates BASIC end pointers
//    Function Inputs: emu - target emulator; data - raw PRG bytes; size - byte length of data
//    Function Output: outLoadAddr/outEndAddr - loaded address range; errOut - error message on failure; returns true on success
//    Error handling: Rejects null pointers, buffers < 3 bytes, and payloads overflowing 64 KB RAM
bool LoadPrgBytesIntoMemory(mEmulator *emu, const unsigned char *data, size_t size,
	unsigned short &outLoadAddr, unsigned short &outEndAddr, std::wstring &errOut)
{
	errOut = L"";
	if (emu == nullptr || data == nullptr || size < 3)
	{
		errOut = L"Invalid PRG data.";
		return false;
	}

	const unsigned short loadAddr = static_cast<unsigned short>(
		data[0] | (static_cast<unsigned short>(data[1]) << 8));
	const size_t payloadSize = size - 2u;
	if (static_cast<size_t>(loadAddr) + payloadSize > 65536u)
	{
		errOut = L"PRG payload exceeds 64 KB C64 RAM.";
		return false;
	}

	std::memcpy(&emu->mem64[loadAddr], data + 2, payloadSize);
	const unsigned short endAddr = static_cast<unsigned short>(loadAddr + payloadSize);

	emu->mem64[0x00AE] = static_cast<unsigned char>(endAddr & 0xFFu);
	emu->mem64[0x00AF] = static_cast<unsigned char>((endAddr >> 8) & 0xFFu);

	if (loadAddr == 0x0801u)
	{
		const unsigned short ptrs[3] = { 0x002Du, 0x002Fu, 0x0031u };
		for (unsigned short p : ptrs)
		{
			emu->mem64[p] = static_cast<unsigned char>(endAddr & 0xFFu);
			emu->mem64[p + 1] = static_cast<unsigned char>((endAddr >> 8) & 0xFFu);
		}
	}

	outLoadAddr = loadAddr;
	outEndAddr = endAddr;
	return true;
}

//    Function LoadPrgOrT64File
//    Function Purpose: Opens a .PRG or .T64 file, extracts the first runnable PRG entry if T64, and loads it into C64 RAM
//    Function Inputs: emu - target emulator; path - path to the PRG or T64 file
//    Function Output: outLoadAddr/outEndAddr - loaded range; loadedName - filename or T64 entry title; errOut - error message on failure; returns true on success
//    Error handling: Validates file open, size (3 B..4 MB), read completeness, T64 header/entry bounds, and delegates RAM bounds checks
bool LoadPrgOrT64File(mEmulator *emu, const std::wstring &path,
	unsigned short &outLoadAddr, unsigned short &outEndAddr,
	std::wstring &loadedName, std::wstring &errOut)
{
	errOut = L"";
	loadedName = std::filesystem::path(path).filename().wstring();
	FILE *fp = _wfopen(path.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open file.";
		return false;
	}

	std::fseek(fp, 0, SEEK_END);
	const long fsize = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (fsize < 3 || fsize > 4 * 1024 * 1024)
	{
		std::fclose(fp);
		errOut = L"Invalid file size.";
		return false;
	}

	std::vector<unsigned char> raw(static_cast<size_t>(fsize));
	if (std::fread(raw.data(), 1, raw.size(), fp) != raw.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read file.";
		return false;
	}
	std::fclose(fp);

	std::wstring ext = std::filesystem::path(path).extension().wstring();
	for (wchar_t &ch : ext)
	{
		ch = static_cast<wchar_t>(std::towlower(ch));
	}
	if (ext == L".t64" || (raw.size() >= 64 && std::memcmp(raw.data(), "C64", 3) == 0))
	{
		if (raw.size() < 64)
		{
			errOut = L"T64 header too short.";
			return false;
		}
		const unsigned short maxEntries = static_cast<unsigned short>(raw[34] | (raw[35] << 8));
		const unsigned short usedEntries = static_cast<unsigned short>(raw[36] | (raw[37] << 8));
		const int count = static_cast<int>(usedEntries > 0 ? usedEntries : maxEntries);
		for (int i = 0; i < count; i++)
		{
			const size_t off = 64u + static_cast<size_t>(i) * 32u;
			if (off + 32u > raw.size())
			{
				break;
			}
			if (raw[off] != 1u)
			{
				continue;
			}
			const unsigned short startAddr = static_cast<unsigned short>(raw[off + 2] | (raw[off + 3] << 8));
			const unsigned short endAddr = static_cast<unsigned short>(raw[off + 4] | (raw[off + 5] << 8));
			const unsigned int fileOffset =
				static_cast<unsigned int>(raw[off + 8]) |
				(static_cast<unsigned int>(raw[off + 9]) << 8) |
				(static_cast<unsigned int>(raw[off + 10]) << 16) |
				(static_cast<unsigned int>(raw[off + 11]) << 24);
			if (endAddr <= startAddr || fileOffset >= raw.size())
			{
				continue;
			}
			const size_t payloadLen = static_cast<size_t>(endAddr - startAddr);
			if (fileOffset + payloadLen > raw.size())
			{
				continue;
			}
			std::vector<unsigned char> prgBuf(payloadLen + 2u);
			prgBuf[0] = static_cast<unsigned char>(startAddr & 0xFFu);
			prgBuf[1] = static_cast<unsigned char>((startAddr >> 8) & 0xFFu);
			std::memcpy(&prgBuf[2], &raw[fileOffset], payloadLen);
			char nameBuf[17] = {};
			std::memcpy(nameBuf, &raw[off + 16], 16);
			for (int k = 15; k >= 0; k--)
			{
				if (nameBuf[k] == ' ' || nameBuf[k] == '\0') nameBuf[k] = '\0';
				else break;
			}
			if (nameBuf[0] != '\0')
			{
				loadedName = AppHost::ToWide(nameBuf);
			}
			return LoadPrgBytesIntoMemory(emu, prgBuf.data(), prgBuf.size(), outLoadAddr, outEndAddr, errOut);
		}
		errOut = L"No runnable PRG entry found in T64 archive.";
		return false;
	}

	return LoadPrgBytesIntoMemory(emu, raw.data(), raw.size(), outLoadAddr, outEndAddr, errOut);
}


//    Function mDatasette::SaveState
//    Function Purpose: Serializes datasette attachment state, position, countdown, filename, and raw TAP payload into a binary blob
//    Function Output: out - cleared and filled with serialized datasette bytes
void mDatasette::SaveState(std::vector<uint8_t> &out) const
{
	out.clear();
	auto writePod = [&](const auto &v) {
		const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
		out.insert(out.end(), p, p + sizeof(v));
	};
	auto writeBool = [&](bool b) {
		const uint8_t v = b ? 1u : 0u;
		writePod(v);
	};

	writeBool(FAttached);
	if (!FAttached)
	{
		return;
	}

	writeBool(FPlayPressed);
	writeBool(FMotorOn);
	writePod(FVersion);
	const uint64_t tapPos = static_cast<uint64_t>(FPos);
	const int32_t countdown = static_cast<int32_t>(FCycleCountdown);
	writePod(tapPos);
	writePod(countdown);

	const std::string nameUtf8 = AppHost::ToUtf8(FFileName);
	const uint32_t nameLen = static_cast<uint32_t>(nameUtf8.size());
	writePod(nameLen);
	if (nameLen > 0)
	{
		out.insert(out.end(), nameUtf8.begin(), nameUtf8.end());
	}

	const uint32_t dataLen = static_cast<uint32_t>(FTapData.size());
	writePod(dataLen);
	if (dataLen > 0)
	{
		out.insert(out.end(), FTapData.begin(), FTapData.end());
	}
}

//    Function mDatasette::LoadState
//    Function Purpose: Deserializes datasette state and TAP data from a binary blob, validating bounds before committing
//    Function Inputs: data - serialized buffer; size - buffer size in bytes
//    Function Output: true if restored successfully; false on malformed input
//    Error handling: Rejects null, truncated, or oversized name/TAP lengths without mutating live datasette state
bool mDatasette::LoadState(const uint8_t *data, size_t size)
{
	if (data == nullptr || size < 1u)
	{
		return false;
	}
	size_t pos = 0;
	auto readPod = [&](auto &v) -> bool {
		if (pos + sizeof(v) > size) return false;
		std::memcpy(&v, data + pos, sizeof(v));
		pos += sizeof(v);
		return true;
	};
	auto readBool = [&](bool &b) -> bool {
		uint8_t v = 0;
		if (!readPod(v)) return false;
		b = (v != 0);
		return true;
	};

	bool attached = false;
	if (!readBool(attached)) return false;
	if (!attached)
	{
		Detach();
		return true;
	}

	bool playPressed = false, motorOn = false;
	unsigned char version = 0;
	uint64_t tapPos = 0;
	int32_t countdown = 0;
	if (!readBool(playPressed) || !readBool(motorOn) || !readPod(version) ||
	    !readPod(tapPos) || !readPod(countdown))
	{
		return false;
	}

	uint32_t nameLen = 0;
	if (!readPod(nameLen) || nameLen > 4096u || pos + nameLen > size) return false;
	std::string nameUtf8(reinterpret_cast<const char *>(data + pos), nameLen);
	pos += nameLen;

	uint32_t dataLen = 0;
	if (!readPod(dataLen) || dataLen > 64u * 1024u * 1024u || pos + dataLen > size) return false;
	std::vector<unsigned char> tapData(dataLen);
	if (dataLen > 0)
	{
		std::memcpy(tapData.data(), data + pos, dataLen);
		pos += dataLen;
	}

	FAttached = true;
	FPlayPressed = playPressed;
	FMotorOn = motorOn;
	FVersion = version;
	FPos = (tapPos <= tapData.size()) ? static_cast<size_t>(tapPos) : 0u;
	FCycleCountdown = static_cast<int>(countdown);
	FFileName = AppHost::ToWide(nameUtf8);
	FTapData = std::move(tapData);
	return true;
}
