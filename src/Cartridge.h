//---------------------------------------------------------------------------

#ifndef CartridgeH
#define CartridgeH
//---------------------------------------------------------------------------
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class mCartridge
{
public:
	static constexpr int MaxBanks = 64;

	mCartridge();

	bool LoadFile(const std::wstring &path, std::wstring &errOut);
	void Detach();
	void Reset();
	void Clock(int phi2Cycles);

	bool IsActive() const { return FActive; }
	bool GetExrom() const { return FExrom; }
	bool GetGame() const { return FGame; }
	bool IsUltimax() const { return FActive && FExrom && !FGame; }

	unsigned char ReadRomL(unsigned short addr) const;
	unsigned char ReadRomH(unsigned short addr) const;
	unsigned char ReadIO1(unsigned short addr);
	unsigned char PeekIO1(unsigned short addr) const;
	void WriteIO1(unsigned short addr, unsigned char val);
	unsigned char ReadIO2(unsigned short addr);
	unsigned char PeekIO2(unsigned short addr) const;
	void WriteIO2(unsigned short addr, unsigned char val);

	const std::string &GetName() const { return FName; }
	unsigned short GetHardwareType() const { return FHardwareType; }

	void SaveState(std::vector<uint8_t> &out) const;
	bool LoadState(const uint8_t *data, size_t size);

private:
	struct CartBank
	{
		bool hasL;
		bool hasH;
		std::array<unsigned char, 8192> romL;
		std::array<unsigned char, 8192> romH;
		CartBank() : hasL(false), hasH(false)
		{
			romL.fill(0xFFu);
			romH.fill(0xFFu);
		}
	};

	const CartBank *GetBankPtr(int bank) const;

	bool FActive;
	unsigned short FHardwareType;
	bool FInitExrom;
	bool FInitGame;
	bool FExrom;
	bool FGame;
	bool FDisabled;
	unsigned char FCurrentBank;
	unsigned char FEasyFlags;
	bool FArRamEnabled;
	int FEpyxCounter;
	std::string FName;
	std::vector<CartBank> FBanks;
	unsigned char FCartRam[8192];
};
//---------------------------------------------------------------------------
#endif
