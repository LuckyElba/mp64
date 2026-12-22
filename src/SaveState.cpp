//---------------------------------------------------------------------------
#include "SaveState.h"

#include "AppHost.h"
#include "CIAThread.h"
#include "Diskdrive1541.h"
#include "m6502Emulator.h"

#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <vector>
//---------------------------------------------------------------------------
namespace
{
	constexpr char kStateMagic[8] = { 'M', 'P', '6', '4', 'S', 'T', '0', '1' };
	constexpr char kLegacyStateMagic[8] = { 'M', 'V', '6', '4', 'S', 'T', '0', '1' };
	constexpr uint32_t kStateVersion = 1u;
	constexpr size_t kHeaderSize = 20u; // 8 magic + 4 version + 4 flags + 4 crc32

	//    Function ComputeCrc32
	//    Function Purpose: Computes a standard IEEE CRC-32 checksum over a byte buffer for save-state integrity verification
	//    Function Inputs: data - input byte pointer; len - number of bytes to hash
	//    Function Output: 32-bit CRC-32 checksum
	//    Error handling: Returns CRC of empty input (~0xFFFFFFFF == 0) if data is null
	uint32_t ComputeCrc32(const uint8_t *data, size_t len)
	{
		uint32_t crc = 0xFFFFFFFFu;
		if (data != nullptr)
		{
			for (size_t i = 0; i < len; i++)
			{
				crc ^= static_cast<uint32_t>(data[i]);
				for (int bit = 0; bit < 8; bit++)
				{
					crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
				}
			}
		}
		return ~crc;
	}

	//    Function WritePod
	//    Function Purpose: Appends the raw bytes of a trivially copyable value to a serialization buffer
	//    Function Inputs: buf - destination byte vector; val - value to serialize
	template <typename T>
	void WritePod(std::vector<uint8_t> &buf, const T &val)
	{
		const uint8_t *p = reinterpret_cast<const uint8_t *>(&val);
		buf.insert(buf.end(), p, p + sizeof(T));
	}

	//    Function WriteBool
	//    Function Purpose: Serializes a boolean as a single byte (0 or 1)
	//    Function Inputs: buf - destination byte vector; b - boolean value
	inline void WriteBool(std::vector<uint8_t> &buf, bool b)
	{
		const uint8_t v = b ? 1u : 0u;
		WritePod(buf, v);
	}

	//    Function WriteBlob
	//    Function Purpose: Serializes a length-prefixed binary byte vector (32-bit length + raw bytes)
	//    Function Inputs: buf - destination buffer; blob - bytes to append
	inline void WriteBlob(std::vector<uint8_t> &buf, const std::vector<uint8_t> &blob)
	{
		const uint32_t len = static_cast<uint32_t>(blob.size());
		WritePod(buf, len);
		if (len > 0)
		{
			buf.insert(buf.end(), blob.begin(), blob.end());
		}
	}

	//    Function WriteString
	//    Function Purpose: Serializes a length-prefixed UTF-8/ASCII string (32-bit length + characters)
	//    Function Inputs: buf - destination buffer; s - string to append
	inline void WriteString(std::vector<uint8_t> &buf, const std::string &s)
	{
		const uint32_t len = static_cast<uint32_t>(s.size());
		WritePod(buf, len);
		if (len > 0)
		{
			buf.insert(buf.end(), s.begin(), s.end());
		}
	}

	//    Function ReadPod
	//    Function Purpose: Safely deserializes a trivially copyable value from a buffer and advances the read cursor
	//    Function Inputs: data - source buffer; total - buffer size; pos - mutable read offset
	//    Function Output: val - decoded value; returns true if enough bytes remain
	//    Error handling: Returns false without modifying pos or val on buffer underrun
	template <typename T>
	bool ReadPod(const uint8_t *data, size_t total, size_t &pos, T &val)
	{
		if (pos + sizeof(T) > total)
		{
			return false;
		}
		std::memcpy(&val, data + pos, sizeof(T));
		pos += sizeof(T);
		return true;
	}

	//    Function ReadBool
	//    Function Purpose: Safely reads a 1-byte boolean from a serialized buffer
	//    Function Inputs: data - source buffer; total - buffer size; pos - mutable read offset
	//    Function Output: outVal - decoded boolean; returns true on success
	//    Error handling: Returns false if insufficient bytes remain
	bool ReadBool(const uint8_t *data, size_t total, size_t &pos, bool &outVal)
	{
		uint8_t v = 0;
		if (!ReadPod(data, total, pos, v))
		{
			return false;
		}
		outVal = (v != 0);
		return true;
	}

	//    Function ReadBlob
	//    Function Purpose: Safely reads a length-prefixed binary blob from a serialized buffer
	//    Function Inputs: data - source buffer; total - buffer size; pos - mutable read offset; maxLen - maximum allowed blob size
	//    Function Output: outBlob - extracted bytes; returns true on success
	//    Error handling: Returns false if length exceeds maxLen or buffer bounds
	bool ReadBlob(const uint8_t *data, size_t total, size_t &pos, std::vector<uint8_t> &outBlob, uint32_t maxLen = 64u * 1024u * 1024u)
	{
		uint32_t len = 0;
		if (!ReadPod(data, total, pos, len) || len > maxLen || pos + len > total)
		{
			return false;
		}
		outBlob.assign(data + pos, data + pos + len);
		pos += len;
		return true;
	}

	//    Function ReadString
	//    Function Purpose: Safely reads a length-prefixed string (max 32 KB) from a serialized buffer
	//    Function Inputs: data - source buffer; total - buffer size; pos - mutable read offset
	//    Function Output: outStr - decoded string; returns true on success
	//    Error handling: Returns false if length exceeds 32768 bytes or buffer bounds
	bool ReadString(const uint8_t *data, size_t total, size_t &pos, std::string &outStr)
	{
		uint32_t len = 0;
		if (!ReadPod(data, total, pos, len) || len > 32768u || pos + len > total)
		{
			return false;
		}
		outStr.assign(reinterpret_cast<const char *>(data + pos), len);
		pos += len;
		return true;
	}

	//    Function ToLowerW
	//    Function Purpose: Returns a lowercase copy of a wide string using towlower
	//    Function Inputs: s - input wide string
	//    Function Output: Lowercased wide string
	std::wstring ToLowerW(std::wstring s)
	{
		for (wchar_t &c : s)
		{
			c = static_cast<wchar_t>(std::towlower(c));
		}
		return s;
	}
} // namespace

//---------------------------------------------------------------------------
//    Function GetQuickSavePath
//    Function Purpose: Builds the default quicksave.m64s file path next to the executable
//    Function Output: Full path to the quicksave file
std::wstring GetQuickSavePath()
{
	return (AppHost::GetExeDir() / L"quicksave.m64s").wstring();
}

//    Function SaveEmulatorState
//    Function Purpose: Captures CPU, memory, VIC-II, SID, CIA1/CIA2, cartridge, datasette, and 1541 state into a CRC-protected MP64ST01 file written atomically via temp file
//    Function Inputs: filePath - destination path; emu/c1/c2/v1541 - emulator and peripheral instances
//    Function Output: errOut - descriptive error message on failure; returns true on success
//    Error handling: Validates emu pointer and path, handles I/O/close errors, cleans up temp files, and falls back to copy+remove if atomic rename fails
bool SaveEmulatorState(
	const std::wstring &filePath,
	mEmulator *emu,
	CIA1 *c1,
	CIA2 *c2,
	Virtual1541 *v1541,
	std::wstring &errOut)
{
	errOut.clear();
	if (emu == nullptr)
	{
		errOut = L"Emulator is not initialized.";
		return false;
	}
	if (filePath.empty())
	{
		errOut = L"Invalid save state file path.";
		return false;
	}

	emu->Sid.FlushCycles();

	std::vector<uint8_t> payload;
	payload.reserve(80u * 1024u);

	// CPU registers & port
	WritePod(payload, emu->PC);
	WritePod(payload, emu->SP);
	WritePod(payload, emu->A);
	WritePod(payload, emu->X);
	WritePod(payload, emu->Y);
	const uint8_t statusFlag = emu->SF.GetFlag();
	WritePod(payload, statusFlag);
	WritePod(payload, emu->CpuPortDdr);
	WritePod(payload, emu->CpuPortData);
	WritePod(payload, emu->PortPotX[0]);
	WritePod(payload, emu->PortPotX[1]);
	WritePod(payload, emu->PortPotY[0]);
	WritePod(payload, emu->PortPotY[1]);

	// Video & timing
	const uint8_t videoMode = static_cast<uint8_t>(emu->VideoMode);
	WritePod(payload, videoMode);
	WritePod(payload, emu->VicRasterCompare);
	WritePod(payload, emu->VicRasterLine);
	WritePod(payload, emu->VicCycleAccum);
	WriteBool(payload, emu->VicBadlineEnable);
	WritePod(payload, emu->VicIrqFlags);
	WritePod(payload, emu->VicIrqEnable);
	WritePod(payload, emu->TotalCycles);
	WritePod(payload, emu->LastInstructionCycles);
	WritePod(payload, emu->PendingPeriphCycles);
	WriteBool(payload, emu->IrqSampledBeforeLastTick);
	WriteBool(payload, emu->IRQTriggered);
	const int64_t jifClock = static_cast<int64_t>(JifClock);
	WritePod(payload, jifClock);

	// Memory & VIC state
	payload.insert(payload.end(), emu->mem64, emu->mem64 + 65536u);
	payload.insert(payload.end(), emu->ioMem, emu->ioMem + 4096u);
	WritePod(payload, emu->VicState);

	// Peripheral sub-blobs
	std::vector<uint8_t> sidBlob, cia1Blob, cia2Blob, cartBlob, tapeBlob, hw1541Blob;
	emu->Sid.SaveState(sidBlob);
	if (c1 != nullptr) c1->SaveState(cia1Blob);
	if (c2 != nullptr) c2->SaveState(cia2Blob);
	emu->Cart.SaveState(cartBlob);
	emu->Datasette.SaveState(tapeBlob);
	emu->Hw1541.SaveState(hw1541Blob);

	WriteBlob(payload, sidBlob);
	WriteBlob(payload, cia1Blob);
	WriteBlob(payload, cia2Blob);
	WriteBlob(payload, cartBlob);
	WriteBlob(payload, tapeBlob);
	WriteBlob(payload, hw1541Blob);

	std::string mountedDiskUtf8;
	if (v1541 != nullptr && v1541->IsDiskMounted())
	{
		mountedDiskUtf8 = AppHost::ToUtf8(v1541->GetMountedFilePath());
	}
	WriteString(payload, mountedDiskUtf8);

	// Header + payload
	const uint32_t flags = 0u;
	const uint32_t crc = ComputeCrc32(payload.data(), payload.size());
	std::vector<uint8_t> fileData;
	fileData.reserve(kHeaderSize + payload.size());
	fileData.insert(fileData.end(), kStateMagic, kStateMagic + sizeof(kStateMagic));
	WritePod(fileData, kStateVersion);
	WritePod(fileData, flags);
	WritePod(fileData, crc);
	fileData.insert(fileData.end(), payload.begin(), payload.end());

	// Write atomically via temp file
	const std::wstring tempPath = filePath + L".tmp";
	FILE *fp = _wfopen(tempPath.c_str(), L"wb");
	if (fp == nullptr)
	{
		fp = _wfopen(filePath.c_str(), L"wb");
		if (fp == nullptr)
		{
			errOut = L"Unable to open save state file for writing.";
			return false;
		}
		const bool writeOk = (std::fwrite(fileData.data(), 1, fileData.size(), fp) == fileData.size());
		const bool closeOk = (std::fclose(fp) == 0);
		if (!writeOk || !closeOk)
		{
			errOut = L"Failed writing save state data.";
			return false;
		}
		return true;
	}

	const bool writeOk = (std::fwrite(fileData.data(), 1, fileData.size(), fp) == fileData.size());
	const bool closeOk = (std::fclose(fp) == 0);
	if (!writeOk || !closeOk)
	{
		std::error_code ec;
		std::filesystem::remove(tempPath, ec);
		errOut = L"Failed writing save state data.";
		return false;
	}

	std::error_code ec;
	std::filesystem::rename(tempPath, filePath, ec);
	if (ec)
	{
		std::filesystem::remove(filePath, ec);
		ec.clear();
		std::filesystem::rename(tempPath, filePath, ec);
		if (ec)
		{
			std::filesystem::copy_file(tempPath, filePath, std::filesystem::copy_options::overwrite_existing, ec);
			std::error_code rmEc;
			std::filesystem::remove(tempPath, rmEc);
			if (ec)
			{
				errOut = L"Failed to finalize save state file.";
				return false;
			}
		}
	}

	return true;
}

//    Function LoadEmulatorState
//    Function Purpose: Validates header, version, and CRC-32 of a save state file, parses all sections into temporaries, and atomically commits them to the live emulator
//    Function Inputs: filePath - source save file; emu/c1/c2/v1541 - target emulator and peripheral instances
//    Function Output: outPendingCia - receives CIA blobs if c1/c2 are null; errOut - error message on failure; returns true on success
//    Error handling: Rejects null emu, bad magic/version, CRC mismatch, or truncated sections without mutating live emulator state
bool LoadEmulatorState(
	const std::wstring &filePath,
	mEmulator *emu,
	CIA1 *c1,
	CIA2 *c2,
	Virtual1541 *v1541,
	PendingCiaSnapshot *outPendingCia,
	std::wstring &errOut)
{
	errOut.clear();
	if (emu == nullptr)
	{
		errOut = L"Emulator is not initialized.";
		return false;
	}

	FILE *fp = _wfopen(filePath.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open save state file.";
		return false;
	}

	std::fseek(fp, 0, SEEK_END);
	const long fileSizeLong = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (fileSizeLong < static_cast<long>(kHeaderSize) || fileSizeLong > 128L * 1024L * 1024L)
	{
		std::fclose(fp);
		errOut = L"Invalid save state file size.";
		return false;
	}

	std::vector<uint8_t> fileData(static_cast<size_t>(fileSizeLong));
	if (std::fread(fileData.data(), 1, fileData.size(), fp) != fileData.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read save state file.";
		return false;
	}
	std::fclose(fp);

	if (std::memcmp(fileData.data(), kStateMagic, sizeof(kStateMagic)) != 0 &&
	    std::memcmp(fileData.data(), kLegacyStateMagic, sizeof(kLegacyStateMagic)) != 0)
	{
		errOut = L"Not a valid mp64 save state file (bad header).";
		return false;
	}

	size_t hpos = sizeof(kStateMagic);
	uint32_t version = 0;
	uint32_t flags = 0;
	uint32_t expectedCrc = 0;
	if (!ReadPod(fileData.data(), fileData.size(), hpos, version) ||
	    !ReadPod(fileData.data(), fileData.size(), hpos, flags) ||
	    !ReadPod(fileData.data(), fileData.size(), hpos, expectedCrc))
	{
		errOut = L"Save state header is truncated.";
		return false;
	}
	(void)flags;
	if (version != kStateVersion)
	{
		errOut = L"Unsupported save state format version.";
		return false;
	}

	const uint8_t *payload = fileData.data() + kHeaderSize;
	const size_t payloadSize = fileData.size() - kHeaderSize;
	const uint32_t actualCrc = ComputeCrc32(payload, payloadSize);
	if (actualCrc != expectedCrc)
	{
		errOut = L"Save state checksum mismatch (file is corrupted).";
		return false;
	}

	// Parse everything into temporaries before mutating live emulator state
	size_t pos = 0;
	unsigned short pc = 0;
	unsigned char sp = 0, a = 0, x = 0, y = 0, statusFlag = 0;
	unsigned char cpuPortDdr = 0, cpuPortData = 0;
	unsigned char potX0 = 0, potX1 = 0, potY0 = 0, potY1 = 0;
	if (!ReadPod(payload, payloadSize, pos, pc) ||
	    !ReadPod(payload, payloadSize, pos, sp) ||
	    !ReadPod(payload, payloadSize, pos, a) ||
	    !ReadPod(payload, payloadSize, pos, x) ||
	    !ReadPod(payload, payloadSize, pos, y) ||
	    !ReadPod(payload, payloadSize, pos, statusFlag) ||
	    !ReadPod(payload, payloadSize, pos, cpuPortDdr) ||
	    !ReadPod(payload, payloadSize, pos, cpuPortData) ||
	    !ReadPod(payload, payloadSize, pos, potX0) ||
	    !ReadPod(payload, payloadSize, pos, potX1) ||
	    !ReadPod(payload, payloadSize, pos, potY0) ||
	    !ReadPod(payload, payloadSize, pos, potY1))
	{
		errOut = L"Save state CPU section is truncated.";
		return false;
	}

	uint8_t videoModeByte = 0;
	unsigned short vicRasterCompare = 0, vicRasterLine = 0;
	int vicCycleAccum = 0;
	bool vicBadlineEnable = false;
	unsigned char vicIrqFlags = 0, vicIrqEnable = 0;
	unsigned long long totalCycles = 0;
	int lastInstrCycles = 0, pendingPeriphCycles = 0;
	bool irqSampledBeforeLastTick = false, irqTriggered = false;
	int64_t jifClock = 0;
	if (!ReadPod(payload, payloadSize, pos, videoModeByte) ||
	    !ReadPod(payload, payloadSize, pos, vicRasterCompare) ||
	    !ReadPod(payload, payloadSize, pos, vicRasterLine) ||
	    !ReadPod(payload, payloadSize, pos, vicCycleAccum) ||
	    !ReadBool(payload, payloadSize, pos, vicBadlineEnable) ||
	    !ReadPod(payload, payloadSize, pos, vicIrqFlags) ||
	    !ReadPod(payload, payloadSize, pos, vicIrqEnable) ||
	    !ReadPod(payload, payloadSize, pos, totalCycles) ||
	    !ReadPod(payload, payloadSize, pos, lastInstrCycles) ||
	    !ReadPod(payload, payloadSize, pos, pendingPeriphCycles) ||
	    !ReadBool(payload, payloadSize, pos, irqSampledBeforeLastTick) ||
	    !ReadBool(payload, payloadSize, pos, irqTriggered) ||
	    !ReadPod(payload, payloadSize, pos, jifClock))
	{
		errOut = L"Save state timing/video section is truncated.";
		return false;
	}

	if (pos + 65536u + 4096u + sizeof(mVicState) > payloadSize)
	{
		errOut = L"Save state memory section is truncated.";
		return false;
	}
	const uint8_t *mem64Src = payload + pos; pos += 65536u;
	const uint8_t *ioMemSrc = payload + pos; pos += 4096u;
	mVicState vicState = {};
	std::memcpy(&vicState, payload + pos, sizeof(mVicState));
	pos += sizeof(mVicState);

	std::vector<uint8_t> sidBlob, cia1Blob, cia2Blob, cartBlob, tapeBlob, hw1541Blob;
	std::string mountedDiskUtf8;
	if (!ReadBlob(payload, payloadSize, pos, sidBlob) ||
	    !ReadBlob(payload, payloadSize, pos, cia1Blob) ||
	    !ReadBlob(payload, payloadSize, pos, cia2Blob) ||
	    !ReadBlob(payload, payloadSize, pos, cartBlob) ||
	    !ReadBlob(payload, payloadSize, pos, tapeBlob) ||
	    !ReadBlob(payload, payloadSize, pos, hw1541Blob) ||
	    !ReadString(payload, payloadSize, pos, mountedDiskUtf8))
	{
		errOut = L"Save state peripheral section is truncated or invalid.";
		return false;
	}

	// Commit parsed state to live emulator
	ReleaseAllC64Keys();

	emu->PC = pc;
	emu->SP = sp;
	emu->A = a;
	emu->X = x;
	emu->Y = y;
	emu->SF.SetFlag(statusFlag);
	emu->CpuPortDdr = cpuPortDdr;
	emu->CpuPortData = cpuPortData;
	emu->PortPotX[0] = potX0;
	emu->PortPotX[1] = potX1;
	emu->PortPotY[0] = potY0;
	emu->PortPotY[1] = potY1;

	std::memcpy(emu->mem64, mem64Src, 65536u);
	std::memcpy(emu->ioMem, ioMemSrc, 4096u);
	emu->VicState = vicState;
	emu->VicRasterCompare = vicRasterCompare;
	emu->VicRasterLine = vicRasterLine;
	emu->VicCycleAccum = vicCycleAccum;
	emu->VicBadlineEnable = vicBadlineEnable;
	emu->VicIrqFlags = vicIrqFlags;
	emu->VicIrqEnable = vicIrqEnable;
	emu->TotalCycles = totalCycles;
	emu->LastInstructionCycles = lastInstrCycles;
	emu->PendingPeriphCycles = pendingPeriphCycles;
	emu->IrqSampledBeforeLastTick = irqSampledBeforeLastTick;
	emu->IRQTriggered = irqTriggered;
	JifClock = static_cast<long long>(jifClock);

	const VideoStandard mode = (videoModeByte == static_cast<uint8_t>(VideoStandard::NTSC))
		? VideoStandard::NTSC
		: VideoStandard::PAL;
	emu->SetVideoStandard(mode);

	if (!sidBlob.empty()) emu->Sid.LoadState(sidBlob.data(), sidBlob.size());
	if (!cartBlob.empty()) emu->Cart.LoadState(cartBlob.data(), cartBlob.size());
	if (!tapeBlob.empty()) emu->Datasette.LoadState(tapeBlob.data(), tapeBlob.size());

	if (v1541 != nullptr)
	{
		if (!mountedDiskUtf8.empty())
		{
			const std::wstring diskPath = AppHost::ToWide(mountedDiskUtf8);
			std::error_code ec;
			if (std::filesystem::exists(diskPath, ec))
			{
				const std::wstring ext = ToLowerW(std::filesystem::path(diskPath).extension().wstring());
				std::wstring diskErr;
				if (ext == L".g64")
				{
					if (emu->Hw1541.IsRomLoaded())
					{
						emu->Hw1541.MountG64(diskPath, diskErr);
					}
				}
				else
				{
					v1541->MountImage(diskPath, diskErr);
					std::wstring hwErr;
					emu->Hw1541.MountD64(diskPath, hwErr);
				}
			}
		}
		else
		{
			if (v1541->IsDiskMounted()) v1541->EjectImage();
			if (emu->Hw1541.IsDiskMounted()) emu->Hw1541.Unmount();
		}
	}

	if (!hw1541Blob.empty()) emu->Hw1541.LoadState(hw1541Blob.data(), hw1541Blob.size());

	if (c1 != nullptr && c2 != nullptr)
	{
		if (!cia1Blob.empty()) c1->LoadState(cia1Blob.data(), cia1Blob.size());
		if (!cia2Blob.empty()) c2->LoadState(cia2Blob.data(), cia2Blob.size());
		if (outPendingCia != nullptr)
		{
			outPendingCia->valid = false;
			outPendingCia->cia1.clear();
			outPendingCia->cia2.clear();
		}
	}
	else if (outPendingCia != nullptr)
	{
		outPendingCia->valid = (!cia1Blob.empty() || !cia2Blob.empty());
		outPendingCia->cia1 = std::move(cia1Blob);
		outPendingCia->cia2 = std::move(cia2Blob);
	}

	emu->CycleResetEpoch++;
	return true;
}
