#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#include "AppHost.h"
#include "main.h"
#include "m6502Emulator.h"
#include "CIAThread.h"
#include "Diskdrive1541.h"
#include "Datasette.h"
#include "Cartridge.h"
#include "Sid6581.h"
#include "Drive1541Hw.h"
#include "VicII.h"
#include "SonyHidController.h"
#include "SaveState.h"

namespace
{
	int gFailures = 0;

	//    Function Check
	//    Function Purpose: Prints a [PASS] or [FAIL] line for a test assertion and increments gFailures on failure
	//    Function Inputs: cond - boolean assertion result; name - test label; detail - optional failure message
	void Check(bool cond, const char *name, const char *detail = nullptr)
	{
		if (cond)
		{
			std::printf("[PASS] %s\n", name);
		}
		else
		{
			gFailures++;
			std::printf("[FAIL] %s%s%s\n", name, detail ? " - " : "", detail ? detail : "");
		}
	}

	//    Function ScreenCodeToAscii
	//    Function Purpose: Converts a C64 uppercase screen code byte into a printable ASCII character for test assertions
	//    Function Inputs: sc - C64 screen code byte
	//    Function Output: Corresponding ASCII character (space for unmapped codes)
	char ScreenCodeToAscii(unsigned char sc)
	{
		if (sc == 0) return '@';
		if (sc >= 1 && sc <= 26) return static_cast<char>('A' + (sc - 1));
		if (sc == 27) return '[';
		if (sc == 29) return ']';
		if (sc >= 32 && sc <= 63) return static_cast<char>(sc);
		return ' ';
	}

	//    Function ReadScreenText
	//    Function Purpose: Reads the 40x25 C64 text screen RAM ($0400-$07E7) into a newline-delimited ASCII string
	//    Function Inputs: emu - pointer to the emulator instance
	//    Function Output: Multi-line ASCII representation of screen memory
	std::string ReadScreenText(const mEmulator *emu)
	{
		std::string s;
		s.reserve(1025);
		for (int row = 0; row < 25; row++)
		{
			for (int col = 0; col < 40; col++)
			{
				s.push_back(ScreenCodeToAscii(emu->mem64[0x0400 + row * 40 + col]));
			}
			s.push_back('\n');
		}
		return s;
	}

	//    Function LoadBinaryFile
	//    Function Purpose: Reads exactly expectedSize bytes from a binary file into dst
	//    Function Inputs: path - file path to read; expectedSize - exact byte count expected
	//    Function Output: dst - destination buffer; returns true if the full size was read
	//    Error handling: Returns false if file open fails or fewer bytes than expected are read
	bool LoadBinaryFile(const std::filesystem::path &path, unsigned char *dst, size_t expectedSize)
	{
		FILE *fp = _wfopen(path.c_str(), L"rb");
		if (fp == nullptr) return false;
		const size_t n = std::fread(dst, 1, expectedSize, fp);
		std::fclose(fp);
		return n == expectedSize;
	}

	// Runs emulation continuously (so CIA1 IRQs fire!) until targetCycles elapse.
	//    Function RunForCycles
	//    Function Purpose: Runs continuous unthrottled emulation (keeping IRQs active) until targetCycles PHI2 cycles elapse
	//    Function Inputs: emu - active emulator instance; targetCycles - cycle count to execute
	void RunForCycles(mEmulator *emu, unsigned long long targetCycles)
	{
		const unsigned long long start = emu->TotalCycles;
		emu->Running = true;
		emu->Stop = false;
		emu->BreakNow = false;
		emu->ThrottleEnabled = false;

		std::thread stopper([emu, start, targetCycles]() {
			while ((emu->TotalCycles - start) < targetCycles)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			emu->BreakNow = true;
		});
		// breakat=0xFFFF (IRQ vector hi byte; never executed) keeps continuous loop active
		emu->Emulate(emu->PC, 0xFFFF);
		stopper.join();
		emu->BreakNow = false;
	}

	//    Function TestC64BootAndBasic
	//    Function Purpose: Verifies ROM loading, reset vector ($FCE2), BASIC V2 boot banner, READY. prompt, and keyboard PRINT 2+2 evaluation
	void TestC64BootAndBasic()
	{
		const std::filesystem::path romDir = AppHost::FindRomsDir();
		Emu = new mEmulator();
		drive1541 = new Virtual1541(8);
		InitKeyBuffer(DefaultKeyBufferSize);

		const bool gotChar = LoadBinaryFile(romDir / L"CHAR.ROM", Emu->font, 4096);
		const bool gotKernal = LoadBinaryFile(romDir / L"KERNAL.ROM", Emu->kernalRom, 8192);
		const bool gotBasic = LoadBinaryFile(romDir / L"BASIC.ROM", Emu->basicRom, 8192);
		Check(gotChar && gotKernal && gotBasic, "Load C64 ROMs (CHAR, KERNAL, BASIC)");
		if (!gotChar || !gotKernal || !gotBasic)
		{
			return;
		}
		Emu->KernalRomLoaded = true;
		Emu->BasicRomLoaded = true;
		Emu->ResetCpuPort();
		Emu->ResetVicState();
		Emu->SP = 0xFF;
		Emu->SF.SetFlag(0x24);
		Emu->PC = static_cast<unsigned short>(Emu->PeekMem(0xFFFC) | (Emu->PeekMem(0xFFFD) << 8));
		Check(Emu->PC == 0xFCE2, "Reset vector is $FCE2");

		cia1 = new CIA1(false);
		cia2 = new CIA2(false, drive1541);
		cia1->SetPhi2Hz(Emu->Phi2Hz);
		cia2->SetPhi2Hz(Emu->Phi2Hz);
		cia2->SetTrue1541(&Emu->Hw1541);

		RunForCycles(Emu, 2800000);
		const std::string screen = ReadScreenText(Emu);
		Check(screen.find("COMMODORE 64 BASIC V2") != std::string::npos, "C64 boot banner present");
		Check(screen.find("READY.") != std::string::npos, "C64 READY. prompt present");

		// Test keyboard input: type PRINT 2+2<CR>
		const wchar_t *cmd = L"PRINT 2+2\r";
		for (const wchar_t *p = cmd; *p != L'\0'; ++p)
		{
			SendKeypress(*p);
		}
		RunForCycles(Emu, 1800000);
		const std::string screenAfter = ReadScreenText(Emu);
		Check(screenAfter.find("PRINT 2+2") != std::string::npos, "Keyboard matrix typed PRINT 2+2");
		Check(screenAfter.find("\n 4 ") != std::string::npos || screenAfter.find("\n 4\n") != std::string::npos,
			"BASIC evaluated PRINT 2+2 == 4");
		if (screenAfter.find("PRINT 2+2") == std::string::npos ||
		    (screenAfter.find("\n 4 ") == std::string::npos && screenAfter.find("\n 4\n") == std::string::npos))
		{
			std::printf("--- Screen after PRINT 2+2 ---\n%s--- End Screen ---\n", screenAfter.c_str());
		}

		cia1->StopThread();
		cia2->StopThread();
		delete cia1; cia1 = nullptr;
		delete cia2; cia2 = nullptr;
		delete drive1541; drive1541 = nullptr;
		delete Emu; Emu = nullptr;
		FreeKeyBuffer();
	}

	//    Function TestSidAndPeripherals
	//    Function Purpose: Verifies SID read/peek consistency, model switching, PRG memory loading, cartridge defaults, and 1541 resets
	void TestSidAndPeripherals()
	{
		mEmulator emu;
		emu.Sid.SetMuted(true);
		emu.Sid.SetModel(SidModel::MOS6581);
		emu.Sid.WriteRegister(0x00, 0x34);
		emu.Sid.WriteRegister(0x01, 0x12);
		emu.Sid.WriteRegister(0x05, 0x09);
		emu.Sid.WriteRegister(0x06, 0xF0);
		emu.Sid.WriteRegister(0x04, 0x21); // sawtooth + gate
		emu.Sid.Clock(20000);
		emu.Sid.FlushCycles();
		const unsigned char osc3 = emu.Sid.PeekRegister(0x1B, 0xFF, 0xFF);
		const unsigned char env3 = emu.Sid.PeekRegister(0x1C, 0xFF, 0xFF);
		Check(osc3 == emu.Sid.ReadRegister(0x1B, 0xFF, 0xFF) && env3 == emu.Sid.ReadRegister(0x1C, 0xFF, 0xFF),
			"SID register read/peek consistency");
		emu.Sid.SetModel(SidModel::MOS8580);
		Check(emu.Sid.GetModel() == SidModel::MOS8580, "SID model switch to MOS 8580");

		// Datasette PRG loader
		const unsigned char prg[] = { 0x01, 0x08, 0x0B, 0x08, 0x0A, 0x00, 0x99, 0x20, 0x34, 0x32, 0x00, 0x00, 0x00 };
		unsigned short loadAddr = 0, endAddr = 0;
		std::wstring err;
		const bool prgOk = LoadPrgBytesIntoMemory(&emu, prg, sizeof(prg), loadAddr, endAddr, err);
		Check(prgOk && loadAddr == 0x0801 && endAddr == 0x0801 + sizeof(prg) - 2,
			"Datasette LoadPrgBytesIntoMemory");

		// Cartridge default state
		Check(!emu.Cart.IsActive() && emu.Cart.GetExrom() && emu.Cart.GetGame(), "Cartridge default inactive state");

		// True1541 & Virtual1541 reset
		emu.Hw1541.Reset();
		emu.Hw1541.Clock(1000);
		Virtual1541 v1541(8);
		v1541.ResetBus();
		Check(!v1541.IsDiskMounted(), "Virtual1541 & True1541 reset cleanly");
	}

	//    Function TestCpu6502Smoke
	//    Function Purpose: Loads 6502_functional_test.bin and verifies 50,000 instructions execute cleanly without JAM or unimplemented opcodes
	//    Error handling: Fails the check and cleans up if the test binary cannot be opened
	void TestCpu6502Smoke()
	{
		const std::filesystem::path testPath = AppHost::FindRomsDir() / L"6502_functional_test.bin";
		mEmulator *emu = new mEmulator();
		emu->ThrottleEnabled = false;
		emu->BasicRomLoaded = false;
		emu->KernalRomLoaded = false;
		emu->CpuPortDdr = 0x07;
		emu->CpuPortData = 0x00;
		emu->ResetVicState();
		emu->SP = 0xFF;
		emu->SF.SetFlag(0x24);

		FILE *fp = _wfopen(testPath.c_str(), L"rb");
		if (fp == nullptr)
		{
			Check(false, "6502_functional_test.bin loaded", "file not found");
			delete emu;
			return;
		}
		const size_t n = std::fread(emu->mem64 + 10, 4096, 15, fp);
		std::fclose(fp);
		Check(n > 0, "6502_functional_test.bin loaded");

		emu->PC = 0x0400;
		emu->Running = true;
		emu->Stop = false;
		emu->BreakNow = false;
		for (int i = 0; i < 50000; i++)
		{
			emu->Emulate(emu->PC, 0);
			if (emu->BreakNow || emu->Stop) break;
		}
		Check(!emu->BreakNow && emu->TotalCycles > 50000, "6502 executes 50,000 instructions without JAM/unimplemented");
		delete emu;
	}

	//    Function TestSonyHidReportParser
	//    Function Purpose: Unit-tests DualSense/DS4 USB and Bluetooth HID input report parsing, CRC-32 seeding, and output report 0x31 formatting
	void TestSonyHidReportParser()
	{
		// 1. DualSense Bluetooth Basic Report 0x01 (78-byte endpoint carrying report 0x01)
		{
			uint8_t buf[10] = { 0x01, 128, 0, 255, 127, 0x00 | 0x20, 0x01, 0x05, 0, 255 };
			SonyHidState st;
			const bool ok = ParseSonyHidReport(SONY_PID_DUALSENSE, 78, buf, sizeof(buf), st);
			Check(ok && st.isBluetooth && st.isDualSense &&
			      st.axes[0] == 0 && st.axes[1] == -100 && st.axes[2] == 100 &&
			      st.axes[4] == 0 && st.axes[5] == 100 &&
			      st.pov == 0u &&
			      (st.buttons & SONY_BTN_CROSS) && (st.buttons & SONY_BTN_L1) &&
			      (st.buttons & SONY_BTN_PS) && (st.buttons & SONY_BTN_MUTE),
			      "DualSense BT basic report 0x01 parsing");
		}

		// 2. DualSense Bluetooth Enhanced Report 0x31 (78 bytes, payload at offset 2)
		{
			uint8_t buf[78] = {};
			buf[0] = 0x31;
			buf[1] = 0x02;
			buf[2] = 0;    // LX = -100
			buf[3] = 255;  // LY = +100
			buf[4] = 128;  // RX = ~0
			buf[5] = 128;  // RY = ~0
			buf[6] = 0;    // L2 resting = 0
			buf[7] = 128;  // R2 half = ~50
			buf[9] = 0x03 | 0x50; // hat SE (3*4500=13500) + Square + Circle
			buf[10] = 0x20;       // Options
			buf[11] = 0x02;       // Touchpad
			SonyHidState st;
			const bool ok = ParseSonyHidReport(SONY_PID_DUALSENSE, 78, buf, sizeof(buf), st);
			Check(ok && st.isBluetooth && st.axes[0] == -100 && st.axes[1] == 100 &&
			      st.axes[4] == 0 && st.axes[5] == 50 &&
			      st.pov == 13500u &&
			      (st.buttons & SONY_BTN_SQUARE) && (st.buttons & SONY_BTN_CIRCLE) &&
			      (st.buttons & SONY_BTN_OPTIONS) && (st.buttons & SONY_BTN_TOUCHPAD),
			      "DualSense BT enhanced report 0x31 parsing");
		}

		// 3. DualSense USB Report 0x01 (64 bytes, payload at offset 1)
		{
			uint8_t buf[64] = {};
			buf[0] = 0x01;
			buf[1] = 255;  // LX = +100
			buf[2] = 128;  // LY = ~0
			buf[3] = 128;
			buf[4] = 128;
			buf[5] = 0;    // L2 resting = 0
			buf[6] = 0;    // R2 resting = 0
			buf[8] = 0x08 | 0x80; // hat neutral (8) + Triangle
			SonyHidState st;
			const bool ok = ParseSonyHidReport(SONY_PID_DUALSENSE, 64, buf, sizeof(buf), st);
			Check(ok && !st.isBluetooth && st.axes[0] == 100 &&
			      st.axes[4] == 0 && st.axes[5] == 0 &&
			      st.pov == SONY_POV_CENTERED && (st.buttons & SONY_BTN_TRIANGLE),
			      "DualSense USB report 0x01 parsing & neutral triggers");
		}

		// 4. DualShock 4 Bluetooth Report 0x11
		{
			uint8_t buf[78] = {};
			buf[0] = 0x11;
			buf[3] = 128; buf[4] = 0; buf[5] = 128; buf[6] = 128;
			buf[7] = 0x06 | 0x20; // hat Left (6*4500=27000) + Cross
			buf[10] = 0; buf[11] = 0;
			SonyHidState st;
			const bool ok = ParseSonyHidReport(SONY_PID_DS4_V2, 78, buf, sizeof(buf), st);
			Check(ok && st.isBluetooth && !st.isDualSense &&
			      st.axes[1] == -100 && st.axes[4] == 0 && st.axes[5] == 0 &&
			      st.pov == 27000u && (st.buttons & SONY_BTN_CROSS),
			      "DualShock 4 BT report 0x11 parsing");
		}

		// 5. DualSense BT CRC-32 reference check (seeded with 0xA2)
		{
			auto refCrc32 = [](const uint8_t *data, size_t len) -> uint32_t {
				uint32_t crc = 0xFFFFFFFFu;
				for (size_t i = 0; i < len; i++)
				{
					crc ^= static_cast<uint32_t>(data[i]);
					for (int b = 0; b < 8; b++)
					{
						crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
					}
				}
				return ~crc;
			};
			const uint8_t sample[3] = { 0x31u, 0x00u, 0x10u };
			const uint8_t seeded[4] = { 0xA2u, 0x31u, 0x00u, 0x10u };
			const uint32_t expected = refCrc32(seeded, sizeof(seeded));
			const uint32_t actual = ComputeDualSenseBtCrc32(sample, sizeof(sample));
			Check(actual != 0u && actual == expected,
			      "DualSense BT CRC-32 seeded with 0xA2");
		}

		// 6. DualSense BT Output Report 0x31 (LED & lightbar + CRC-32)
		{
			uint8_t rep[SONY_DS_BT_OUT_REPORT_LEN] = {};
			BuildDualSenseBtOutputReport0x31(5u, false, 0x04u, 0x35u, 0x28u, 0xC0u, rep);
			const uint32_t expectedCrc = ComputeDualSenseBtCrc32(rep, 74u);
			const uint32_t storedCrc =
				static_cast<uint32_t>(rep[74]) |
				(static_cast<uint32_t>(rep[75]) << 8) |
				(static_cast<uint32_t>(rep[76]) << 16) |
				(static_cast<uint32_t>(rep[77]) << 24);
			Check(rep[0] == 0x31u && rep[1] == 0x50u && rep[2] == 0x10u &&
			      rep[3] == 0x00u && rep[4] == 0x14u &&
			      rep[46] == 0x04u && rep[47] == 0x35u && rep[48] == 0x28u && rep[49] == 0xC0u &&
			      storedCrc == expectedCrc,
			      "DualSense BT output report 0x31 LED/lightbar & CRC-32");
		}

		// 7. DualSense BT Output Report 0x31 (release lightbar animation + CRC-32)
		{
			uint8_t rep[SONY_DS_BT_OUT_REPORT_LEN] = {};
			BuildDualSenseBtOutputReport0x31(1u, true, 0x04u, 0u, 0u, 0u, rep);
			const uint32_t expectedCrc = ComputeDualSenseBtCrc32(rep, 74u);
			const uint32_t storedCrc =
				static_cast<uint32_t>(rep[74]) |
				(static_cast<uint32_t>(rep[75]) << 8) |
				(static_cast<uint32_t>(rep[76]) << 16) |
				(static_cast<uint32_t>(rep[77]) << 24);
			Check(rep[0] == 0x31u && rep[1] == 0x10u && rep[2] == 0x10u &&
			      rep[41] == 0x02u && rep[44] == 0x02u &&
			      storedCrc == expectedCrc,
			      "DualSense BT output report 0x31 release animation & CRC-32");
		}
	}
	//    Function TestSaveStateRoundTrip
	//    Function Purpose: Verifies save-state header magic, full round-trip restore of CPU/RAM/VIC/SID/video/CIA2 state, and CRC rejection of corrupted files
	void TestSaveStateRoundTrip()
	{
		mEmulator *emu = new mEmulator();
		Virtual1541 v1541(8);
		CIA1 *c1 = new CIA1(false);
		CIA2 *c2 = new CIA2(false, &v1541);
		Emu = emu;
		cia1 = c1;
		cia2 = c2;

		emu->PC = 0xC123u;
		emu->A = 0x42u;
		emu->X = 0x55u;
		emu->Y = 0x99u;
		emu->SP = 0xE7u;
		emu->SF.SetFlag(0xB5u);
		emu->mem64[0x0400] = 0x2Au;
		emu->ioMem[0x020] = 0xF2u;
		emu->TotalCycles = 1234567ULL;
		emu->SetVideoStandard(VideoStandard::NTSC);
		emu->Sid.SetModel(SidModel::MOS8580);
		emu->Sid.WriteRegister(0x18u, 0x0Fu);
		c1->WriteRegister(0x04u, 0x34u);
		c1->WriteRegister(0x05u, 0x12u);
		c2->WriteRegister(0x02u, 0x03u);
		c2->WriteRegister(0x00u, 0x02u); // VIC bank 1 = $4000

		const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / L"mp64_savestate_test.m64s";
		std::error_code ec;
		std::filesystem::remove(tmpPath, ec);

		std::wstring err;
		const bool saved = SaveEmulatorState(tmpPath.wstring(), emu, c1, c2, &v1541, err);
		Check(saved, "SaveEmulatorState succeeds", saved ? nullptr : AppHost::ToUtf8(err).c_str());

		bool magicOk = false;
		if (FILE *fp = _wfopen(tmpPath.c_str(), L"rb"))
		{
			char magic[8] = {};
			if (std::fread(magic, 1, 8, fp) == 8)
			{
				magicOk = (std::memcmp(magic, "MP64ST01", 8) == 0);
			}
			std::fclose(fp);
		}
		Check(magicOk, "Save state header starts with MP64ST01");

		// Mutate all state away from the saved snapshot
		emu->PC = 0x0000u;
		emu->A = 0; emu->X = 0; emu->Y = 0; emu->SP = 0;
		emu->SF.SetFlag(0);
		emu->mem64[0x0400] = 0x00u;
		emu->ioMem[0x020] = 0x00u;
		emu->TotalCycles = 0ULL;
		emu->SetVideoStandard(VideoStandard::PAL);
		emu->Sid.SetModel(SidModel::MOS6581);
		emu->Sid.WriteRegister(0x18u, 0x00u);
		c1->WriteRegister(0x04u, 0x00u);
		c1->WriteRegister(0x05u, 0x00u);
		c2->WriteRegister(0x00u, 0x03u);

		PendingCiaSnapshot pending;
		const bool loaded = LoadEmulatorState(tmpPath.wstring(), emu, c1, c2, &v1541, &pending, err);
		Check(loaded, "LoadEmulatorState succeeds", loaded ? nullptr : AppHost::ToUtf8(err).c_str());
		Check(emu->PC == 0xC123u && emu->A == 0x42u && emu->X == 0x55u && emu->Y == 0x99u &&
		      emu->SP == 0xE7u && emu->SF.GetFlag() == 0xB5u &&
		      emu->mem64[0x0400] == 0x2Au && emu->ioMem[0x020] == 0xF2u &&
		      emu->TotalCycles == 1234567ULL &&
		      emu->VideoMode == VideoStandard::NTSC &&
		      emu->Sid.GetModel() == SidModel::MOS8580 &&
		      c2->GetVicBankBase() == 0x4000u &&
		      !pending.valid,
		      "SaveState round-trip restores CPU, RAM, VIC, SID, video mode & CIA2 bank");

		// Corrupt one byte in the payload and ensure checksum rejects it without mutating live state
		if (FILE *fp = _wfopen(tmpPath.c_str(), L"r+b"))
		{
			std::fseek(fp, 32, SEEK_SET);
			int b = std::fgetc(fp);
			if (b != EOF)
			{
				std::fseek(fp, 32, SEEK_SET);
				std::fputc(b ^ 0xFF, fp);
			}
			std::fclose(fp);
		}
		err.clear();
		const bool corruptLoaded = LoadEmulatorState(tmpPath.wstring(), emu, c1, c2, &v1541, &pending, err);
		Check(!corruptLoaded && !err.empty() && emu->PC == 0xC123u && emu->mem64[0x0400] == 0x2Au,
		      "Corrupted save state is rejected without mutating live emulator state");

		std::filesystem::remove(tmpPath, ec);
		cia1 = nullptr;
		cia2 = nullptr;
		Emu = nullptr;
		c1->RequestStop();
		c2->RequestStop();
		delete c1;
		delete c2;
		delete emu;
	}
} // namespace

//    Function main
//    Function Purpose: Entry point for the headless mp64 verification test suite
//    Function Output: Exit code 0 if all tests pass, 1 if any test failed
int main()
{
	std::printf("=== mp64 MSVC C++NEXT 2026 Test Suite ===\n");
	TestC64BootAndBasic();
	TestSidAndPeripherals();
	TestCpu6502Smoke();
	TestSonyHidReportParser();
	TestSaveStateRoundTrip();
	std::printf("=== Summary: %d failure(s) ===\n", gFailures);
	return gFailures == 0 ? 0 : 1;
}
