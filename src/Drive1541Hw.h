//---------------------------------------------------------------------------

#ifndef Drive1541HwH
#define Drive1541HwH
//---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

//    Data Structure True1541
//    Purpose: Cycle-level Commodore 1541 floppy drive emulator with 6502 CPU, dual 6522 VIAs, IEC bus interface, and GCR track mechanics
class True1541
{
public:
	static constexpr int NumHalfTracks = 84;
	static constexpr int RomSize = 16384;

	True1541();

	bool LoadRom(const std::wstring &romPath);
	bool IsRomLoaded() const { return FRomLoaded; }
	bool IsActive() const { return FRomLoaded; }

	void Reset();
	bool MountD64(const std::wstring &path, std::wstring &errOut);
	bool MountG64(const std::wstring &path, std::wstring &errOut);
	void Unmount();
	bool IsDiskMounted() const { return FDiskMounted; }

	void SetC64IecLines(bool atnLow, bool clkLow, bool dataLow);
	bool IsClkLow() const { return FDevClkLow; }
	bool IsDataLow() const { return FDevDataLow; }

	void Clock(int phi2Cycles);

	void SaveState(std::vector<uint8_t> &out) const;
	bool LoadState(const uint8_t *data, size_t size);

private:
	//    Data Structure Via6522
	//    Purpose: Holds register, timer, shift register, and interrupt state for one MOS 6522 VIA inside the 1541 drive
	struct Via6522
	{
		unsigned char ora;
		unsigned char orb;
		unsigned char ddra;
		unsigned char ddrb;
		unsigned short t1c;
		unsigned short t1l;
		unsigned short t2c;
		unsigned short t2l;
		unsigned char sr;
		unsigned char acr;
		unsigned char pcr;
		unsigned char ifr;
		unsigned char ier;
		bool t1Running;
		bool t2Running;
		bool t1Pb7;
	};

	unsigned char FRam[2048];
	unsigned char FRom[RomSize];
	bool FRomLoaded;

	// 6502 CPU state
	unsigned short FPC;
	unsigned char FA;
	unsigned char FX;
	unsigned char FY;
	unsigned char FSP;
	unsigned char FP;
	int FCpuStallCycles;

	// VIA 1 ($1800) & VIA 2 ($1C00)
	Via6522 FVia1;
	Via6522 FVia2;

	// IEC bus state
	bool FC64AtnLow;
	bool FC64ClkLow;
	bool FC64DataLow;
	bool FDevClkLow;
	bool FDevDataLow;

	// Disk mechanics & GCR tracks
	bool FDiskMounted;
	bool FWriteProtected;
	int FHalfTrack;
	int FStepPhase;
	bool FMotorOn;
	unsigned char FSpeedZone;
	int FByteCycleAccum;
	size_t FTrackPos;
	unsigned char FLatchedByte;
	unsigned char FPrevDiskByte;
	bool FSyncDetected;
	bool FByteReady;
	std::vector<unsigned char> FTracks[NumHalfTracks];
	unsigned char FTrackZones[NumHalfTracks];

	void ResetVia(Via6522 &via);
	void UpdateIecOutputs();
	void StepViaTimers(Via6522 &via, bool isVia1);
	void StepDiskOneCycle();
	void StepCpuInstruction();

	unsigned char CpuRead(unsigned short addr);
	void CpuWrite(unsigned short addr, unsigned char val);
	unsigned char ReadVia(int which, unsigned char reg);
	void WriteVia(int which, unsigned char reg, unsigned char val);
	void UpdateViaIrqFlag(Via6522 &via);
	bool AnyViaIrqAsserted() const;

	static void EncodeGcr4To5(const unsigned char raw4[4], unsigned char gcr5[5]);
	static void BuildSectorGcr(int track, int sector, unsigned char id0, unsigned char id1,
		const unsigned char sectorData[256], std::vector<unsigned char> &out);
};
//---------------------------------------------------------------------------
#endif
