//---------------------------------------------------------------------------

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include "Cartridge.h"
//---------------------------------------------------------------------------

namespace
{
//    Function ReadBe16
//    Function Purpose: Reads an unsigned 16-bit big-endian integer from a byte pointer
//    Function Inputs: p - pointer to at least 2 bytes
//    Function Output: Decoded 16-bit unsigned value
inline unsigned short ReadBe16(const unsigned char *p)
{
	return static_cast<unsigned short>((static_cast<unsigned short>(p[0]) << 8) | p[1]);
}

//    Function ReadBe32
//    Function Purpose: Reads an unsigned 32-bit big-endian integer from a byte pointer
//    Function Inputs: p - pointer to at least 4 bytes
//    Function Output: Decoded 32-bit unsigned value
inline unsigned int ReadBe32(const unsigned char *p)
{
	return (static_cast<unsigned int>(p[0]) << 24) |
	       (static_cast<unsigned int>(p[1]) << 16) |
	       (static_cast<unsigned int>(p[2]) << 8)  |
	        static_cast<unsigned int>(p[3]);
}
} // namespace

//    Function mCartridge::mCartridge
//    Function Purpose: Initializes the cartridge slot to inactive with EXROM/GAME deasserted and clears cartridge RAM
mCartridge::mCartridge()
	: FActive(false),
	  FHardwareType(0),
	  FInitExrom(true),
	  FInitGame(true),
	  FExrom(true),
	  FGame(true),
	  FDisabled(false),
	  FCurrentBank(0),
	  FEasyFlags(0),
	  FArRamEnabled(false),
	  FEpyxCounter(0)
{
	std::memset(FCartRam, 0, sizeof(FCartRam));
}

//    Function mCartridge::Detach
//    Function Purpose: Removes any attached cartridge, releases all ROM banks, and restores inactive EXROM/GAME state
void mCartridge::Detach()
{
	FActive = false;
	FHardwareType = 0;
	FInitExrom = true;
	FInitGame = true;
	FExrom = true;
	FGame = true;
	FDisabled = false;
	FCurrentBank = 0;
	FEasyFlags = 0;
	FArRamEnabled = false;
	FEpyxCounter = 0;
	FName.clear();
	FBanks.clear();
	std::memset(FCartRam, 0, sizeof(FCartRam));
}

//    Function mCartridge::Reset
//    Function Purpose: Restores cartridge bank, EXROM/GAME lines, and hardware-specific power-on flags (e.g., Epyx timer, EasyFlash Ultimax mode)
void mCartridge::Reset()
{
	if (!FActive)
	{
		FExrom = true;
		FGame = true;
		return;
	}
	FExrom = FInitExrom;
	FGame = FInitGame;
	FDisabled = false;
	FCurrentBank = 0;
	FEasyFlags = 0;
	FArRamEnabled = false;
	FEpyxCounter = (FHardwareType == 10u) ? 512 : 0;
	if (FHardwareType == 32u)
	{
		// EasyFlash powers up in Ultimax mode until register $DE02 switches mode
		FExrom = true;
		FGame = false;
	}
}

//    Function mCartridge::LoadFile
//    Function Purpose: Loads a C64 .CRT cartridge image (parsing CHIP chunks into ROM banks) or raw 8K/16K .BIN fallback
//    Function Inputs: path - filesystem path to the cartridge file
//    Function Output: errOut - descriptive error message on failure; returns true on success
//    Error handling: Validates file open, size limits (<= 4 MB), CRT header/CHIP chunk bounds, and detaches partial state on failure
bool mCartridge::LoadFile(const std::wstring &path, std::wstring &errOut)
{
	errOut = L"";
	FILE *fp = _wfopen(path.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open cartridge file.";
		return false;
	}

	std::fseek(fp, 0, SEEK_END);
	const long fsize = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (fsize <= 0 || fsize > 4 * 1024 * 1024)
	{
		std::fclose(fp);
		errOut = L"Invalid cartridge file size.";
		return false;
	}

	std::vector<unsigned char> data(static_cast<size_t>(fsize));
	if (std::fread(data.data(), 1, data.size(), fp) != data.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read cartridge file.";
		return false;
	}
	std::fclose(fp);

	Detach();

	if (data.size() >= 64 && std::memcmp(data.data(), "C64 CARTRIDGE   ", 16) == 0)
	{
		const unsigned int hdrLen = ReadBe32(&data[16]);
		if (hdrLen < 64 || hdrLen > data.size())
		{
			errOut = L"Corrupt CRT header length.";
			return false;
		}
		FHardwareType = ReadBe16(&data[22]);
		FInitExrom = (data[24] != 0);
		FInitGame = (data[25] != 0);

		char nameBuf[33] = {};
		std::memcpy(nameBuf, &data[32], 32);
		for (int i = 31; i >= 0; i--)
		{
			if (nameBuf[i] == '\0' || nameBuf[i] == ' ')
			{
				nameBuf[i] = '\0';
			}
			else
			{
				break;
			}
		}
		FName = nameBuf;

		size_t pos = hdrLen;
		int chipCount = 0;
		while (pos + 16 <= data.size())
		{
			if (std::memcmp(&data[pos], "CHIP", 4) != 0)
			{
				errOut = L"Unexpected chunk signature in CRT file.";
				Detach();
				return false;
			}
			const unsigned int packetLen = ReadBe32(&data[pos + 4]);
			const unsigned short bankNo = ReadBe16(&data[pos + 10]);
			const unsigned short loadAddr = ReadBe16(&data[pos + 12]);
			const unsigned short romSize = ReadBe16(&data[pos + 14]);
			if (packetLen < 16 || pos + packetLen > data.size() || pos + 16 + romSize > data.size())
			{
				errOut = L"Corrupt CRT CHIP chunk.";
				Detach();
				return false;
			}

			if (bankNo < MaxBanks)
			{
				if (static_cast<int>(bankNo) >= static_cast<int>(FBanks.size()))
				{
					FBanks.resize(static_cast<size_t>(bankNo) + 1u);
				}
				CartBank &bank = FBanks[bankNo];
				const unsigned char *payload = &data[pos + 16];
				if (loadAddr == 0x8000u)
				{
					const size_t copyL = std::min<size_t>(romSize, 8192u);
					std::memcpy(bank.romL.data(), payload, copyL);
					if (romSize > 0u && romSize <= 4096u)
					{
						std::memcpy(bank.romL.data() + 0x1000u, payload, copyL);
					}
					bank.hasL = true;
					if (romSize > 8192u)
					{
						const size_t copyH = std::min<size_t>(romSize - 8192u, 8192u);
						std::memcpy(bank.romH.data(), payload + 8192u, copyH);
						if (copyH <= 4096u)
						{
							std::memcpy(bank.romH.data() + 0x1000u, payload + 8192u, copyH);
						}
						bank.hasH = true;
					}
				}
				else if (loadAddr == 0xA000u || loadAddr == 0xE000u)
				{
					const size_t copyH = std::min<size_t>(romSize, 8192u);
					std::memcpy(bank.romH.data(), payload, copyH);
					if (!bank.hasH && romSize > 0u && romSize <= 4096u)
					{
						std::memcpy(bank.romH.data() + 0x1000u, payload, copyH);
					}
					bank.hasH = true;
				}
				else if (loadAddr == 0xB000u || loadAddr == 0xF000u)
				{
					const size_t copyH = std::min<size_t>(romSize, 4096u);
					std::memcpy(bank.romH.data() + 0x1000u, payload, copyH);
					if (!bank.hasH && romSize > 0u)
					{
						std::memcpy(bank.romH.data(), payload, copyH);
					}
					bank.hasH = true;
				}
				chipCount++;
			}

			pos += packetLen;
		}

		if (chipCount == 0 || FBanks.empty())
		{
			errOut = L"No CHIP ROM banks found in CRT file.";
			Detach();
			return false;
		}
		FActive = true;
		Reset();
		return true;
	}

	// Raw .BIN cartridge image fallback (8K or 16K)
	FBanks.resize(1);
	if (data.size() <= 8192)
	{
		std::memcpy(FBanks[0].romL.data(), data.data(), data.size());
		FBanks[0].hasL = true;
		FInitExrom = false;
		FInitGame = true;
	}
	else
	{
		std::memcpy(FBanks[0].romL.data(), data.data(), 8192);
		FBanks[0].hasL = true;
		const size_t copyH = std::min<size_t>(data.size() - 8192u, 8192u);
		std::memcpy(FBanks[0].romH.data(), data.data() + 8192u, copyH);
		FBanks[0].hasH = true;
		FInitExrom = false;
		FInitGame = false;
	}
	FHardwareType = 0;
	FName = std::filesystem::path(path).filename().string();
	FActive = true;
	Reset();
	return true;
}

//    Function mCartridge::GetBankPtr
//    Function Purpose: Resolves a bank index to a CartBank pointer, wrapping modulo the number of loaded banks
//    Function Inputs: bank - requested bank index
//    Function Output: Pointer to the selected CartBank, or nullptr if no banks are loaded
const mCartridge::CartBank *mCartridge::GetBankPtr(int bank) const
{
	if (FBanks.empty())
	{
		return nullptr;
	}
	const size_t idx = static_cast<size_t>(bank) % FBanks.size();
	return &FBanks[idx];
}

//    Function mCartridge::Clock
//    Function Purpose: Advances cartridge-internal timers (currently Epyx FastLoad capacitor discharge)
//    Function Inputs: phi2Cycles - number of elapsed PHI2 cycles
void mCartridge::Clock(int phi2Cycles)
{
	if (!FActive || FHardwareType != 10u || FEpyxCounter <= 0)
	{
		return;
	}
	FEpyxCounter -= phi2Cycles;
	if (FEpyxCounter <= 0)
	{
		FEpyxCounter = 0;
		FExrom = true;
		FGame = true;
	}
}

//    Function mCartridge::ReadRomL
//    Function Purpose: Reads a byte from the active bank's ROML ($8000-$9FFF) space
//    Function Inputs: addr - 16-bit CPU address
//    Function Output: ROML byte or 0xFF if unmapped
unsigned char mCartridge::ReadRomL(unsigned short addr) const
{
	const CartBank *b = GetBankPtr(FCurrentBank);
	if (b != nullptr && b->hasL)
	{
		return b->romL[addr & 0x1FFFu];
	}
	return 0xFFu;
}

//    Function mCartridge::ReadRomH
//    Function Purpose: Reads a byte from the active bank's ROMH ($A000-$BFFF / $E000-$FFFF), mirroring ROML when in Ultimax mode without ROMH
//    Function Inputs: addr - 16-bit CPU address
//    Function Output: ROMH byte or 0xFF if unmapped
unsigned char mCartridge::ReadRomH(unsigned short addr) const
{
	const CartBank *b = GetBankPtr(FCurrentBank);
	if (b != nullptr && b->hasH)
	{
		return b->romH[addr & 0x1FFFu];
	}
	if (b != nullptr && b->hasL && IsUltimax())
	{
		return b->romL[addr & 0x1FFFu];
	}
	return 0xFFu;
}

//    Function mCartridge::PeekIO1
//    Function Purpose: Reads cartridge I/O1 ($DE00-$DEFF) without side effects for supported hardware mappers
//    Function Inputs: addr - 16-bit CPU address in $DE00-$DEFF
//    Function Output: Mapper byte or 0xFF if inactive/unused
unsigned char mCartridge::PeekIO1(unsigned short addr) const
{
	if (!FActive)
	{
		return 0xFFu;
	}
	const CartBank *b = GetBankPtr(FCurrentBank);
	if (FHardwareType == 3u && b != nullptr && b->hasL) // Final Cartridge III
	{
		return b->romL[0x1E00u + (addr & 0xFFu)];
	}
	if (FHardwareType == 4u) // Simons' BASIC
	{
		return 0x00u;
	}
	if (FHardwareType == 10u && b != nullptr && b->hasL) // Epyx FastLoad
	{
		return b->romL[0x1E00u + (addr & 0xFFu)];
	}
	if (FHardwareType == 32u) // EasyFlash
	{
		return (addr & 0x02u) ? FEasyFlags : FCurrentBank;
	}
	return 0xFFu;
}

//    Function mCartridge::ReadIO1
//    Function Purpose: Performs a side-effecting read from cartridge I/O1 ($DE00-$DEFF) (bank resets, capacitor recharge, mode switches)
//    Function Inputs: addr - 16-bit CPU address in $DE00-$DEFF
//    Function Output: Byte returned from I/O1
unsigned char mCartridge::ReadIO1(unsigned short addr)
{
	if (!FActive)
	{
		return 0xFFu;
	}
	if (FHardwareType == 4u) // Simons' BASIC: read $DE00 switches to 8K mode
	{
		FExrom = false;
		FGame = true;
		return 0x00u;
	}
	if (FHardwareType == 10u) // Epyx FastLoad: recharge capacitor
	{
		FEpyxCounter = 512;
		FExrom = false;
		FGame = true;
	}
	else if (FHardwareType == 15u) // C64 Game System
	{
		FCurrentBank = 0;
		FExrom = false;
		FGame = true;
	}
	return PeekIO1(addr);
}

//    Function mCartridge::WriteIO1
//    Function Purpose: Handles bank-switching and control register writes to cartridge I/O1 ($DE00-$DEFF) for supported mappers
//    Function Inputs: addr - 16-bit CPU address; val - byte written
void mCartridge::WriteIO1(unsigned short addr, unsigned char val)
{
	if (!FActive)
	{
		return;
	}
	switch (FHardwareType)
	{
		case 1u: // Action Replay
			if (!FDisabled)
			{
				FGame = (val & 0x01u) == 0;
				FExrom = (val & 0x02u) != 0;
				FDisabled = (val & 0x04u) != 0;
				FCurrentBank = static_cast<unsigned char>((val >> 3) & 0x03u);
				FArRamEnabled = (val & 0x20u) != 0;
				if (FDisabled)
				{
					FExrom = true;
					FGame = true;
				}
			}
			break;
		case 4u: // Simons' BASIC: write $DE00 switches to 16K mode
			FExrom = false;
			FGame = false;
			break;
		case 5u: // Ocean Type 1
			FCurrentBank = static_cast<unsigned char>(val & 0x3Fu);
			FExrom = false;
			FGame = (FBanks.size() > 32) ? true : FInitGame;
			break;
		case 7u: // Fun Play / Power Play
			FCurrentBank = static_cast<unsigned char>(((val >> 3) & 0x07u) | ((val & 0x01u) << 3));
			if ((val & 0x86u) == 0x86u)
			{
				FExrom = true;
				FGame = true;
			}
			else
			{
				FExrom = false;
				FGame = true;
			}
			break;
		case 15u: // C64 Game System
			FCurrentBank = static_cast<unsigned char>(addr & 0x3Fu);
			FExrom = false;
			FGame = true;
			break;
		case 19u: // Magic Desk
			FCurrentBank = static_cast<unsigned char>(val & 0x7Fu);
			if ((val & 0x80u) != 0)
			{
				FExrom = true;
				FGame = true;
			}
			else
			{
				FExrom = false;
				FGame = true;
			}
			break;
		case 32u: // EasyFlash
			if ((addr & 0x02u) == 0)
			{
				FCurrentBank = static_cast<unsigned char>(val & 0x3Fu);
			}
			else
			{
				FEasyFlags = val;
				const bool exromLow = (val & 0x02u) != 0;
				const bool gameLow = (val & 0x04u) ? ((val & 0x01u) != 0) : true;
				FExrom = !exromLow;
				FGame = !gameLow;
			}
			break;
		default:
			break;
	}
}

//    Function mCartridge::PeekIO2
//    Function Purpose: Reads cartridge I/O2 ($DF00-$DFFF) RAM or ROM window without side effects
//    Function Inputs: addr - 16-bit CPU address in $DF00-$DFFF
//    Function Output: Mapper byte or 0xFF if inactive/unused
unsigned char mCartridge::PeekIO2(unsigned short addr) const
{
	if (!FActive)
	{
		return 0xFFu;
	}
	if (FHardwareType == 1u)
	{
		if (FArRamEnabled)
		{
			return FCartRam[addr & 0xFFu];
		}
		const CartBank *b = GetBankPtr(FCurrentBank);
		return (b != nullptr && b->hasL) ? b->romL[0x1F00u + (addr & 0xFFu)] : 0xFFu;
	}
	if (FHardwareType == 3u)
	{
		const CartBank *b = GetBankPtr(FCurrentBank);
		return (b != nullptr && b->hasL) ? b->romL[0x1F00u + (addr & 0xFFu)] : 0xFFu;
	}
	if (FHardwareType == 10u)
	{
		const CartBank *b = GetBankPtr(0);
		return (b != nullptr && b->hasL) ? b->romL[0x1F00u + (addr & 0xFFu)] : 0xFFu;
	}
	if (FHardwareType == 32u)
	{
		return FCartRam[addr & 0xFFu];
	}
	return 0xFFu;
}

//    Function mCartridge::ReadIO2
//    Function Purpose: Performs a side-effecting read from cartridge I/O2 ($DF00-$DFFF), recharging Epyx FastLoad when active
//    Function Inputs: addr - 16-bit CPU address in $DF00-$DFFF
//    Function Output: Byte returned from I/O2
unsigned char mCartridge::ReadIO2(unsigned short addr)
{
	if (!FActive)
	{
		return 0xFFu;
	}
	if (FHardwareType == 10u)
	{
		FEpyxCounter = 512;
		FExrom = false;
		FGame = true;
	}
	return PeekIO2(addr);
}

//    Function mCartridge::WriteIO2
//    Function Purpose: Handles RAM writes and control register updates in cartridge I/O2 ($DF00-$DFFF) (AR, FC3, Super Games, EasyFlash)
//    Function Inputs: addr - 16-bit CPU address; val - byte written
void mCartridge::WriteIO2(unsigned short addr, unsigned char val)
{
	if (!FActive)
	{
		return;
	}
	if (FHardwareType == 1u && FArRamEnabled)
	{
		FCartRam[addr & 0xFFu] = val;
	}
	else if (FHardwareType == 3u && addr == 0xDFFFu && !FDisabled)
	{
		FCurrentBank = static_cast<unsigned char>(val & 0x03u);
		FExrom = (val & 0x10u) != 0;
		FGame = (val & 0x20u) != 0;
		FDisabled = (val & 0x80u) != 0;
	}
	else if (FHardwareType == 8u && !FDisabled) // Super Games
	{
		FCurrentBank = static_cast<unsigned char>(val & 0x03u);
		FDisabled = (val & 0x08u) != 0;
		if (FDisabled)
		{
			FExrom = true;
			FGame = true;
		}
		else if ((val & 0x04u) != 0)
		{
			FExrom = true;
			FGame = true;
		}
		else
		{
			FExrom = false;
			FGame = false;
		}
	}
	else if (FHardwareType == 32u)
	{
		FCartRam[addr & 0xFFu] = val;
	}
}


//    Function mCartridge::SaveState
//    Function Purpose: Serializes cartridge attachment flag, mapper registers, name, RAM, and loaded ROM banks into a binary blob
//    Function Output: out - cleared and filled with serialized cartridge state
void mCartridge::SaveState(std::vector<uint8_t> &out) const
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

	writeBool(FActive);
	if (!FActive)
	{
		return;
	}

	writePod(FHardwareType);
	writeBool(FInitExrom);
	writeBool(FInitGame);
	writeBool(FExrom);
	writeBool(FGame);
	writeBool(FDisabled);
	writePod(FCurrentBank);
	writePod(FEasyFlags);
	writeBool(FArRamEnabled);
	writePod(FEpyxCounter);

	const uint32_t nameLen = static_cast<uint32_t>(FName.size());
	writePod(nameLen);
	if (nameLen > 0)
	{
		out.insert(out.end(), FName.begin(), FName.end());
	}

	out.insert(out.end(), FCartRam, FCartRam + sizeof(FCartRam));

	const uint32_t bankCount = static_cast<uint32_t>(FBanks.size());
	writePod(bankCount);
	for (const CartBank &b : FBanks)
	{
		writeBool(b.hasL);
		writeBool(b.hasH);
		if (b.hasL)
		{
			out.insert(out.end(), b.romL.begin(), b.romL.end());
		}
		if (b.hasH)
		{
			out.insert(out.end(), b.romH.begin(), b.romH.end());
		}
	}
}

//    Function mCartridge::LoadState
//    Function Purpose: Restores cartridge state and ROM banks from a binary blob, validating bounds before committing
//    Function Inputs: data - serialized state buffer; size - buffer size in bytes
//    Function Output: true if restored successfully; false on malformed data
//    Error handling: Rejects null, truncated, or oversized bank/name lengths without mutating live cartridge state
bool mCartridge::LoadState(const uint8_t *data, size_t size)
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

	bool active = false;
	if (!readBool(active)) return false;
	if (!active)
	{
		Detach();
		return true;
	}

	unsigned short hwType = 0;
	bool initExrom = true, initGame = true, exrom = true, game = true, disabled = false;
	unsigned char currentBank = 0, easyFlags = 0;
	bool arRamEnabled = false;
	int epyxCounter = 0;
	if (!readPod(hwType) ||
	    !readBool(initExrom) || !readBool(initGame) ||
	    !readBool(exrom) || !readBool(game) || !readBool(disabled) ||
	    !readPod(currentBank) || !readPod(easyFlags) ||
	    !readBool(arRamEnabled) || !readPod(epyxCounter))
	{
		return false;
	}

	uint32_t nameLen = 0;
	if (!readPod(nameLen) || nameLen > 4096u || pos + nameLen > size) return false;
	std::string name(reinterpret_cast<const char *>(data + pos), nameLen);
	pos += nameLen;

	if (pos + sizeof(FCartRam) > size) return false;
	const uint8_t *ramSrc = data + pos;
	pos += sizeof(FCartRam);

	uint32_t bankCount = 0;
	if (!readPod(bankCount) || bankCount > static_cast<uint32_t>(MaxBanks)) return false;
	std::vector<CartBank> banks(bankCount);
	for (uint32_t i = 0; i < bankCount; i++)
	{
		if (!readBool(banks[i].hasL) || !readBool(banks[i].hasH)) return false;
		if (banks[i].hasL)
		{
			if (pos + banks[i].romL.size() > size) return false;
			std::memcpy(banks[i].romL.data(), data + pos, banks[i].romL.size());
			pos += banks[i].romL.size();
		}
		if (banks[i].hasH)
		{
			if (pos + banks[i].romH.size() > size) return false;
			std::memcpy(banks[i].romH.data(), data + pos, banks[i].romH.size());
			pos += banks[i].romH.size();
		}
	}

	FActive = true;
	FHardwareType = hwType;
	FInitExrom = initExrom;
	FInitGame = initGame;
	FExrom = exrom;
	FGame = game;
	FDisabled = disabled;
	FCurrentBank = currentBank;
	FEasyFlags = easyFlags;
	FArRamEnabled = arRamEnabled;
	FEpyxCounter = epyxCounter;
	FName = std::move(name);
	std::memcpy(FCartRam, ramSrc, sizeof(FCartRam));
	FBanks = std::move(banks);
	return true;
}
