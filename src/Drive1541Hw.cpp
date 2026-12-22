//---------------------------------------------------------------------------

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "Drive1541Hw.h"
//---------------------------------------------------------------------------

namespace
{
const unsigned char kGcrEncode[16] = {
	0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17,
	0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15
};

const int kZoneByteCycles[4] = { 32, 30, 28, 26 };

//    Function SectorsForTrack
//    Function Purpose: Returns the standard Commodore 1541 sector count for a given 1-based track number
//    Function Inputs: track - 1-based track number (1..42)
//    Function Output: Sector count (21, 19, 18, 17, or 0 if out of range)
inline int SectorsForTrack(int track)
{
	if (track >= 1  && track <= 17) return 21;
	if (track >= 18 && track <= 24) return 19;
	if (track >= 25 && track <= 30) return 18;
	if (track >= 31 && track <= 42) return 17;
	return 0;
}

//    Function DefaultZoneForTrack
//    Function Purpose: Returns the default 1541 bitrate speed zone (0=outer slowest..3=inner fastest) for a track
//    Function Inputs: track - 1-based track number
//    Function Output: Speed zone index (0..3)
inline unsigned char DefaultZoneForTrack(int track)
{
	if (track <= 17) return 3u;
	if (track <= 24) return 2u;
	if (track <= 30) return 1u;
	return 0u;
}
} // namespace

//    Function True1541::True1541
//    Function Purpose: Initializes the 1541 drive CPU, RAM/ROM, VIAs, IEC lines, and positions the head on track 18
True1541::True1541()
	: FRomLoaded(false),
	  FPC(0xEAA0u),
	  FA(0),
	  FX(0),
	  FY(0),
	  FSP(0xFFu),
	  FP(0x34u),
	  FCpuStallCycles(0),
	  FC64AtnLow(false),
	  FC64ClkLow(false),
	  FC64DataLow(false),
	  FDevClkLow(false),
	  FDevDataLow(false),
	  FDiskMounted(false),
	  FWriteProtected(true),
	  FHalfTrack(34), // Track 18 (1-based: (18-1)*2 = 34)
	  FStepPhase(0),
	  FMotorOn(false),
	  FSpeedZone(3u),
	  FByteCycleAccum(0),
	  FTrackPos(0),
	  FLatchedByte(0x55u),
	  FPrevDiskByte(0x55u),
	  FSyncDetected(false),
	  FByteReady(false)
{
	std::memset(FRam, 0, sizeof(FRam));
	std::memset(FRom, 0xFF, sizeof(FRom));
	std::memset(&FVia1, 0, sizeof(FVia1));
	std::memset(&FVia2, 0, sizeof(FVia2));
	std::memset(FTrackZones, 0, sizeof(FTrackZones));
}

//    Function True1541::LoadRom
//    Function Purpose: Loads a 16 KB (or upper 16 KB of a 32 KB) Commodore 1541 DOS ROM image and resets the drive
//    Function Inputs: romPath - filesystem path to the 1541 ROM binary
//    Function Output: true if ROM loaded successfully; false otherwise
//    Error handling: Returns false on open failure, file smaller than 16 KB, or short read
bool True1541::LoadRom(const std::wstring &romPath)
{
	FILE *fp = _wfopen(romPath.c_str(), L"rb");
	if (fp == nullptr)
	{
		return false;
	}
	std::fseek(fp, 0, SEEK_END);
	const long sz = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (sz < RomSize)
	{
		std::fclose(fp);
		return false;
	}
	// If 32KB file (some ROM packs duplicate 16KB), read upper 16KB
	if (sz >= 32768)
	{
		std::fseek(fp, sz - RomSize, SEEK_SET);
	}
	const size_t n = std::fread(FRom, 1, RomSize, fp);
	std::fclose(fp);
	FRomLoaded = (n == RomSize);
	if (FRomLoaded)
	{
		Reset();
	}
	return FRomLoaded;
}

//    Function True1541::ResetVia
//    Function Purpose: Clears a 6522 VIA structure and initializes its Timer 1/2 counters and latches to 0xFFFF
//    Function Inputs: via - reference to the Via6522 structure to reset
void True1541::ResetVia(Via6522 &via)
{
	std::memset(&via, 0, sizeof(via));
	via.t1c = 0xFFFFu;
	via.t1l = 0xFFFFu;
	via.t2c = 0xFFFFu;
	via.t2l = 0xFFFFu;
}

//    Function True1541::Reset
//    Function Purpose: Clears 1541 RAM, resets both VIAs, parks head at track 18, loads the 6502 reset vector, and refreshes IEC outputs
void True1541::Reset()
{
	std::memset(FRam, 0, sizeof(FRam));
	ResetVia(FVia1);
	ResetVia(FVia2);
	FHalfTrack = 34;
	FStepPhase = 0;
	FMotorOn = false;
	FSpeedZone = 3u;
	FByteCycleAccum = 0;
	FTrackPos = 0;
	FLatchedByte = 0x55u;
	FPrevDiskByte = 0x55u;
	FSyncDetected = false;
	FByteReady = false;
	FCpuStallCycles = 0;

	FA = 0;
	FX = 0;
	FY = 0;
	FSP = 0xFFu;
	FP = 0x34u;
	FPC = FRomLoaded
		? static_cast<unsigned short>(FRom[0x3FFCu] | (static_cast<unsigned short>(FRom[0x3FFDu]) << 8))
		: 0xEAA0u;
	UpdateIecOutputs();
}

//    Function True1541::Unmount
//    Function Purpose: Removes the mounted disk image, clears all 84 half-track GCR buffers, and resets sync/byte-ready flags
void True1541::Unmount()
{
	FDiskMounted = false;
	for (int i = 0; i < NumHalfTracks; i++)
	{
		FTracks[i].clear();
		FTrackZones[i] = 0;
	}
	FTrackPos = 0;
	FSyncDetected = false;
	FByteReady = false;
}

//    Function True1541::EncodeGcr4To5
//    Function Purpose: Encodes 4 raw bytes (8 nibbles) into 5 Commodore 1541 GCR-encoded bytes (40 bits)
//    Function Inputs: raw4 - 4 source data bytes
//    Function Output: gcr5 - 5 encoded GCR bytes
void True1541::EncodeGcr4To5(const unsigned char raw4[4], unsigned char gcr5[5])
{
	const unsigned char n0 = kGcrEncode[(raw4[0] >> 4) & 0x0Fu];
	const unsigned char n1 = kGcrEncode[raw4[0] & 0x0Fu];
	const unsigned char n2 = kGcrEncode[(raw4[1] >> 4) & 0x0Fu];
	const unsigned char n3 = kGcrEncode[raw4[1] & 0x0Fu];
	const unsigned char n4 = kGcrEncode[(raw4[2] >> 4) & 0x0Fu];
	const unsigned char n5 = kGcrEncode[raw4[2] & 0x0Fu];
	const unsigned char n6 = kGcrEncode[(raw4[3] >> 4) & 0x0Fu];
	const unsigned char n7 = kGcrEncode[raw4[3] & 0x0Fu];

	gcr5[0] = static_cast<unsigned char>((n0 << 3) | (n1 >> 2));
	gcr5[1] = static_cast<unsigned char>((n1 << 6) | (n2 << 1) | (n3 >> 4));
	gcr5[2] = static_cast<unsigned char>((n3 << 4) | (n4 >> 1));
	gcr5[3] = static_cast<unsigned char>((n4 << 7) | (n5 << 2) | (n6 >> 3));
	gcr5[4] = static_cast<unsigned char>((n6 << 5) | n7);
}

//    Function True1541::BuildSectorGcr
//    Function Purpose: Encodes one 256-byte sector with SYNC marks, header/data checksums, and gaps into GCR bytes appended to a track buffer
//    Function Inputs: track/sector - 1-based track and 0-based sector; id0/id1 - disk ID bytes; sectorData - 256-byte payload
//    Function Output: out - track byte vector receiving the appended GCR sector stream
void True1541::BuildSectorGcr(int track, int sector, unsigned char id0, unsigned char id1,
	const unsigned char sectorData[256], std::vector<unsigned char> &out)
{
	// SYNC (5 bytes of $FF)
	for (int i = 0; i < 5; i++) out.push_back(0xFFu);

	// 8-byte header -> 10 GCR bytes
	unsigned char hdrRaw[8] = {
		0x08u,
		static_cast<unsigned char>(track ^ sector ^ id0 ^ id1),
		static_cast<unsigned char>(sector),
		static_cast<unsigned char>(track),
		id1,
		id0,
		0x0Fu,
		0x0Fu
	};
	unsigned char gcr5[5];
	EncodeGcr4To5(&hdrRaw[0], gcr5);
	out.insert(out.end(), gcr5, gcr5 + 5);
	EncodeGcr4To5(&hdrRaw[4], gcr5);
	out.insert(out.end(), gcr5, gcr5 + 5);

	// Header-to-data gap (9 bytes of $55)
	for (int i = 0; i < 9; i++) out.push_back(0x55u);

	// Data SYNC (5 bytes of $FF)
	for (int i = 0; i < 5; i++) out.push_back(0xFFu);

	// 260-byte data block ($07 + 256 data + checksum + 2 zero pad bytes) -> 325 GCR bytes
	unsigned char dataRaw[260];
	unsigned char chk = 0;
	dataRaw[0] = 0x07u;
	for (int i = 0; i < 256; i++)
	{
		dataRaw[1 + i] = sectorData[i];
		chk ^= sectorData[i];
	}
	dataRaw[257] = chk;
	dataRaw[258] = 0x00u;
	dataRaw[259] = 0x00u;

	for (int blk = 0; blk < 260; blk += 4)
	{
		EncodeGcr4To5(&dataRaw[blk], gcr5);
		out.insert(out.end(), gcr5, gcr5 + 5);
	}

	// Inter-sector gap (8 bytes of $55)
	for (int i = 0; i < 8; i++) out.push_back(0x55u);
}

//    Function True1541::MountD64
//    Function Purpose: Reads a .D64 disk image (35 or 40 tracks), extracts the BAM disk ID, and synthesizes GCR half-tracks in memory
//    Function Inputs: path - path to the .D64 image
//    Function Output: errOut - error message on failure; returns true if mounted
//    Error handling: Validates file open, minimum size (>= 174848 bytes), and read completeness
bool True1541::MountD64(const std::wstring &path, std::wstring &errOut)
{
	errOut = L"";
	FILE *fp = _wfopen(path.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open D64 image.";
		return false;
	}
	std::fseek(fp, 0, SEEK_END);
	const long sz = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (sz < 174848)
	{
		std::fclose(fp);
		errOut = L"Invalid D64 size.";
		return false;
	}

	std::vector<unsigned char> d64(static_cast<size_t>(sz));
	if (std::fread(d64.data(), 1, d64.size(), fp) != d64.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read D64 image.";
		return false;
	}
	std::fclose(fp);

	int maxTracks = 35;
	if (sz >= 196608) maxTracks = 40;

	// Read disk ID from BAM (track 18 sector 0 = offset 0x16500)
	unsigned char id0 = 0x30u;
	unsigned char id1 = 0x30u;
	if (0x16500u + 0xA4u <= d64.size())
	{
		id0 = d64[0x16500u + 0xA2u];
		id1 = d64[0x16500u + 0xA3u];
	}

	Unmount();
	size_t offset = 0;
	for (int tr = 1; tr <= maxTracks; tr++)
	{
		const int numSec = SectorsForTrack(tr);
		const int ht = (tr - 1) * 2;
		FTrackZones[ht] = DefaultZoneForTrack(tr);
		FTracks[ht].reserve(8000);
		for (int sec = 0; sec < numSec; sec++)
		{
			if (offset + 256u > d64.size())
			{
				break;
			}
			BuildSectorGcr(tr, sec, id0, id1, &d64[offset], FTracks[ht]);
			offset += 256u;
		}
		if (ht + 1 < NumHalfTracks)
		{
			FTracks[ht + 1].clear();
			FTrackZones[ht + 1] = FTrackZones[ht];
		}
	}

	FWriteProtected = false;
	FDiskMounted = true;
	FTrackPos = 0;
	FByteCycleAccum = 0;
	FSyncDetected = false;
	FByteReady = false;
	return true;
}

//    Function True1541::MountG64
//    Function Purpose: Parses a GCR-1541 (.G64) image and loads raw GCR half-tracks and speed zone tables (read-only)
//    Function Inputs: path - path to the .G64 image
//    Function Output: errOut - error message on failure; returns true if mounted
//    Error handling: Validates file open, size bounds, GCR-1541 signature, and header/track offset bounds
bool True1541::MountG64(const std::wstring &path, std::wstring &errOut)
{
	errOut = L"";
	FILE *fp = _wfopen(path.c_str(), L"rb");
	if (fp == nullptr)
	{
		errOut = L"Unable to open G64 image.";
		return false;
	}
	std::fseek(fp, 0, SEEK_END);
	const long sz = std::ftell(fp);
	std::fseek(fp, 0, SEEK_SET);
	if (sz < 0x160 || sz > 8 * 1024 * 1024)
	{
		std::fclose(fp);
		errOut = L"Invalid G64 file size.";
		return false;
	}

	std::vector<unsigned char> g64(static_cast<size_t>(sz));
	if (std::fread(g64.data(), 1, g64.size(), fp) != g64.size())
	{
		std::fclose(fp);
		errOut = L"Failed to read G64 image.";
		return false;
	}
	std::fclose(fp);

	if (std::memcmp(g64.data(), "GCR-1541", 8) != 0)
	{
		errOut = L"Not a valid GCR-1541 (.G64) image.";
		return false;
	}

	const int numHalf = std::min<int>(g64[9], NumHalfTracks);
	const size_t trackOffTable = 12u;
	const size_t speedOffTable = 12u + static_cast<size_t>(numHalf) * 4u;
	if (speedOffTable + static_cast<size_t>(numHalf) * 4u > g64.size())
	{
		errOut = L"Truncated G64 header.";
		return false;
	}

	Unmount();
	for (int ht = 0; ht < numHalf; ht++)
	{
		const size_t to = trackOffTable + static_cast<size_t>(ht) * 4u;
		const unsigned int dataOff =
			static_cast<unsigned int>(g64[to]) |
			(static_cast<unsigned int>(g64[to + 1]) << 8) |
			(static_cast<unsigned int>(g64[to + 2]) << 16) |
			(static_cast<unsigned int>(g64[to + 3]) << 24);
		if (dataOff == 0u || dataOff + 2u > g64.size())
		{
			continue;
		}
		const unsigned short trackLen = static_cast<unsigned short>(
			g64[dataOff] | (static_cast<unsigned short>(g64[dataOff + 1]) << 8));
		if (trackLen > 0u && dataOff + 2u + trackLen <= g64.size())
		{
			FTracks[ht].assign(g64.begin() + dataOff + 2u, g64.begin() + dataOff + 2u + trackLen);
		}
		const size_t so = speedOffTable + static_cast<size_t>(ht) * 4u;
		FTrackZones[ht] = static_cast<unsigned char>(g64[so] & 0x03u);
	}

	FWriteProtected = true;
	FDiskMounted = true;
	FTrackPos = 0;
	FByteCycleAccum = 0;
	FSyncDetected = false;
	FByteReady = false;
	return true;
}

//    Function True1541::UpdateIecOutputs
//    Function Purpose: Updates the 1541's open-collector CLK and DATA IEC output lines from VIA1 Port B and hardware ATN auto-ack XOR logic
void True1541::UpdateIecOutputs()
{
	const bool atnAck = (FVia1.orb & FVia1.ddrb & 0x10u) != 0;
	const bool viaData = (FVia1.orb & FVia1.ddrb & 0x02u) != 0;
	const bool viaClk = (FVia1.orb & FVia1.ddrb & 0x08u) != 0;

	FDevClkLow = viaClk;
	FDevDataLow = viaData || (atnAck != FC64AtnLow);
}

//    Function True1541::SetC64IecLines
//    Function Purpose: Updates incoming C64 ATN/CLK/DATA line states, fires VIA1 CA1 on ATN assertion edge, and refreshes IEC outputs
//    Function Inputs: atnLow/clkLow/dataLow - active-low IEC bus line states driven by the C64
void True1541::SetC64IecLines(bool atnLow, bool clkLow, bool dataLow)
{
	const bool prevAtn = FC64AtnLow;
	FC64AtnLow = atnLow;
	FC64ClkLow = clkLow;
	FC64DataLow = dataLow;

	if (!prevAtn && atnLow)
	{
		FVia1.ifr |= 0x02u; // CA1 ATN interrupt
		UpdateViaIrqFlag(FVia1);
	}
	UpdateIecOutputs();
}

//    Function True1541::UpdateViaIrqFlag
//    Function Purpose: Recomputes bit 7 (master IRQ) of a VIA's IFR register from enabled pending interrupt flags
//    Function Inputs: via - reference to the VIA to update
void True1541::UpdateViaIrqFlag(Via6522 &via)
{
	if ((via.ifr & via.ier & 0x7Fu) != 0)
	{
		via.ifr |= 0x80u;
	}
	else
	{
		via.ifr &= 0x7Fu;
	}
}

//    Function True1541::AnyViaIrqAsserted
//    Function Purpose: Checks whether either VIA1 or VIA2 is currently asserting the 1541 CPU IRQ line
//    Function Output: true if any enabled interrupt flag is active on VIA1 or VIA2
bool True1541::AnyViaIrqAsserted() const
{
	return ((FVia1.ifr & FVia1.ier & 0x7Fu) != 0) ||
	       ((FVia2.ifr & FVia2.ier & 0x7Fu) != 0);
}

//    Function True1541::ReadVia
//    Function Purpose: Reads a register ($00-$0F) from VIA1 (IEC bus) or VIA2 (drive head/sync/GCR byte), clearing side-effect flags
//    Function Inputs: which - VIA selector (1 or 2); reg - register offset
//    Function Output: Register value read
unsigned char True1541::ReadVia(int which, unsigned char reg)
{
	Via6522 &via = (which == 1) ? FVia1 : FVia2;
	const unsigned char r = static_cast<unsigned char>(reg & 0x0Fu);
	switch (r)
	{
		case 0x00u:
		{
			via.ifr &= static_cast<unsigned char>(~0x18u);
			UpdateViaIrqFlag(via);
			if (which == 1)
			{
				const bool busDataLow = FC64DataLow || FDevDataLow;
				const bool busClkLow = FC64ClkLow || FDevClkLow;
				unsigned char in = 0x00u;
				if (busDataLow) in |= 0x01u;
				if (busClkLow)  in |= 0x04u;
				if (FC64AtnLow) in |= 0x80u;
				return static_cast<unsigned char>((via.orb & via.ddrb) | (in & static_cast<unsigned char>(~via.ddrb)));
			}
			else
			{
				unsigned char in = 0x00u;
				if (!FWriteProtected) in |= 0x10u;
				if (!FSyncDetected)   in |= 0x80u;
				return static_cast<unsigned char>((via.orb & via.ddrb) | (in & static_cast<unsigned char>(~via.ddrb)));
			}
		}
		case 0x01u:
			via.ifr &= static_cast<unsigned char>(~0x03u);
			UpdateViaIrqFlag(via);
			if (which == 2)
			{
				FByteReady = false;
				return FLatchedByte;
			}
			return static_cast<unsigned char>((via.ora & via.ddra) | (0xFFu & static_cast<unsigned char>(~via.ddra)));
		case 0x02u: return via.ddrb;
		case 0x03u: return via.ddra;
		case 0x04u:
			via.ifr &= static_cast<unsigned char>(~0x40u);
			UpdateViaIrqFlag(via);
			return static_cast<unsigned char>(via.t1c & 0xFFu);
		case 0x05u:
			return static_cast<unsigned char>((via.t1c >> 8) & 0xFFu);
		case 0x06u:
			return static_cast<unsigned char>(via.t1l & 0xFFu);
		case 0x07u:
			return static_cast<unsigned char>((via.t1l >> 8) & 0xFFu);
		case 0x08u:
			via.ifr &= static_cast<unsigned char>(~0x20u);
			UpdateViaIrqFlag(via);
			return static_cast<unsigned char>(via.t2c & 0xFFu);
		case 0x09u:
			return static_cast<unsigned char>((via.t2c >> 8) & 0xFFu);
		case 0x0Au:
			via.ifr &= static_cast<unsigned char>(~0x04u);
			UpdateViaIrqFlag(via);
			return via.sr;
		case 0x0Bu: return via.acr;
		case 0x0Cu: return via.pcr;
		case 0x0Du:
			UpdateViaIrqFlag(via);
			return via.ifr;
		case 0x0Eu:
			return static_cast<unsigned char>(via.ier | 0x80u);
		case 0x0Fu:
			if (which == 2)
			{
				FByteReady = false;
				return FLatchedByte;
			}
			return static_cast<unsigned char>((via.ora & via.ddra) | (0xFFu & static_cast<unsigned char>(~via.ddra)));
	}
	return 0xFFu;
}

//    Function True1541::WriteVia
//    Function Purpose: Writes a register ($00-$0F) to VIA1 or VIA2, driving IEC outputs, stepper motor phase, spindle motor, speed zone, and GCR writes
//    Function Inputs: which - VIA selector (1 or 2); reg - register offset; val - byte written
void True1541::WriteVia(int which, unsigned char reg, unsigned char val)
{
	Via6522 &via = (which == 1) ? FVia1 : FVia2;
	const unsigned char r = static_cast<unsigned char>(reg & 0x0Fu);
	switch (r)
	{
		case 0x00u:
			via.orb = val;
			via.ifr &= static_cast<unsigned char>(~0x18u);
			UpdateViaIrqFlag(via);
			if (which == 1)
			{
				UpdateIecOutputs();
			}
			else
			{
				const int newPhase = val & 0x03;
				const int diff = (newPhase - FStepPhase) & 0x03;
				if (diff == 1)
				{
					if (FHalfTrack < NumHalfTracks - 1) FHalfTrack++;
					FTrackPos = 0;
				}
				else if (diff == 3)
				{
					if (FHalfTrack > 0) FHalfTrack--;
					FTrackPos = 0;
				}
				FStepPhase = newPhase;
				FMotorOn = (val & 0x04u) != 0;
				FSpeedZone = static_cast<unsigned char>((val >> 5) & 0x03u);
			}
			break;
		case 0x01u:
			via.ora = val;
			via.ifr &= static_cast<unsigned char>(~0x03u);
			UpdateViaIrqFlag(via);
			if (which == 2 && FDiskMounted && !FWriteProtected && (via.pcr & 0xE0u) == 0xC0u)
			{
				auto &trk = FTracks[FHalfTrack];
				if (!trk.empty())
				{
					trk[FTrackPos % trk.size()] = val;
				}
			}
			break;
		case 0x02u:
			via.ddrb = val;
			if (which == 1) UpdateIecOutputs();
			break;
		case 0x03u: via.ddra = val; break;
		case 0x04u:
		case 0x06u:
			via.t1l = static_cast<unsigned short>((via.t1l & 0xFF00u) | val);
			break;
		case 0x05u:
			via.t1l = static_cast<unsigned short>((via.t1l & 0x00FFu) | (static_cast<unsigned short>(val) << 8));
			via.t1c = via.t1l;
			via.t1Running = true;
			via.t1Pb7 = false;
			via.ifr &= static_cast<unsigned char>(~0x40u);
			UpdateViaIrqFlag(via);
			break;
		case 0x07u:
			via.t1l = static_cast<unsigned short>((via.t1l & 0x00FFu) | (static_cast<unsigned short>(val) << 8));
			via.ifr &= static_cast<unsigned char>(~0x40u);
			UpdateViaIrqFlag(via);
			break;
		case 0x08u:
			via.t2l = static_cast<unsigned short>((via.t2l & 0xFF00u) | val);
			break;
		case 0x09u:
			via.t2l = static_cast<unsigned short>((via.t2l & 0x00FFu) | (static_cast<unsigned short>(val) << 8));
			via.t2c = via.t2l;
			via.t2Running = true;
			via.ifr &= static_cast<unsigned char>(~0x20u);
			UpdateViaIrqFlag(via);
			break;
		case 0x0Au:
			via.sr = val;
			via.ifr &= static_cast<unsigned char>(~0x04u);
			UpdateViaIrqFlag(via);
			break;
		case 0x0Bu: via.acr = val; break;
		case 0x0Cu: via.pcr = val; break;
		case 0x0Du:
			via.ifr &= static_cast<unsigned char>(~(val & 0x7Fu));
			UpdateViaIrqFlag(via);
			break;
		case 0x0Eu:
			if ((val & 0x80u) != 0)
			{
				via.ier |= static_cast<unsigned char>(val & 0x7Fu);
			}
			else
			{
				via.ier &= static_cast<unsigned char>(~(val & 0x7Fu));
			}
			UpdateViaIrqFlag(via);
			break;
		case 0x0Fu:
			via.ora = val;
			if (which == 2 && FDiskMounted && !FWriteProtected && (via.pcr & 0xE0u) == 0xC0u)
			{
				auto &trk = FTracks[FHalfTrack];
				if (!trk.empty())
				{
					trk[FTrackPos % trk.size()] = val;
				}
			}
			break;
	}
}

//    Function True1541::StepViaTimers
//    Function Purpose: Advances Timer 1 (free-run/one-shot) and Timer 2 (one-shot) by one cycle for a 6522 VIA
//    Function Inputs: via - VIA instance to tick; isVia1 - unused identifier flag
void True1541::StepViaTimers(Via6522 &via, bool isVia1)
{
	(void)isVia1;
	if (via.t1Running)
	{
		if (via.t1c == 0u)
		{
			via.ifr |= 0x40u;
			UpdateViaIrqFlag(via);
			if ((via.acr & 0x40u) != 0)
			{
				via.t1c = via.t1l;
				via.t1Pb7 = !via.t1Pb7;
			}
			else
			{
				via.t1Running = false;
				via.t1c = 0xFFFFu;
				via.t1Pb7 = true;
			}
		}
		else
		{
			via.t1c--;
		}
	}

	if (via.t2Running && (via.acr & 0x20u) == 0)
	{
		if (via.t2c == 0u)
		{
			via.ifr |= 0x20u;
			UpdateViaIrqFlag(via);
			via.t2Running = false;
			via.t2c = 0xFFFFu;
		}
		else
		{
			via.t2c--;
		}
	}
}

//    Function True1541::StepDiskOneCycle
//    Function Purpose: Advances disk rotation by one cycle when mounted and motor is on, latching GCR bytes, SYNC detection, and SO/CA1 byte-ready signals
void True1541::StepDiskOneCycle()
{
	if (!FDiskMounted || !FMotorOn)
	{
		FSyncDetected = false;
		return;
	}
	const auto &trk = FTracks[FHalfTrack];
	if (trk.empty())
	{
		FSyncDetected = false;
		return;
	}

	const int period = kZoneByteCycles[FSpeedZone & 0x03u];
	FByteCycleAccum++;
	if (FByteCycleAccum >= period)
	{
		FByteCycleAccum -= period;
		FTrackPos++;
		if (FTrackPos >= trk.size())
		{
			FTrackPos = 0;
		}
		const unsigned char cur = trk[FTrackPos];
		FSyncDetected = (cur == 0xFFu && FPrevDiskByte == 0xFFu);
		FPrevDiskByte = cur;
		if (!FSyncDetected)
		{
			FLatchedByte = cur;
			FByteReady = true;
			if ((FVia2.pcr & 0x0Eu) == 0x0Eu)
			{
				FP |= 0x40u; // SO pin sets Overflow flag
			}
			FVia2.ifr |= 0x02u; // CA1
			UpdateViaIrqFlag(FVia2);
		}
	}
}

//    Function True1541::CpuRead
//    Function Purpose: Decodes a 1541 6502 memory read across 2KB RAM, VIA1 ($1800), VIA2 ($1C00), and 16KB DOS ROM ($8000-$FFFF)
//    Function Inputs: addr - 16-bit 1541 CPU address
//    Function Output: Byte read from the 1541 bus (0xFF for unmapped regions)
unsigned char True1541::CpuRead(unsigned short addr)
{
	if (addr < 0x1800u)
	{
		return FRam[addr & 0x07FFu];
	}
	if (addr < 0x1C00u)
	{
		return ReadVia(1, static_cast<unsigned char>(addr & 0x0Fu));
	}
	if (addr < 0x2000u)
	{
		return ReadVia(2, static_cast<unsigned char>(addr & 0x0Fu));
	}
	if (addr >= 0x8000u)
	{
		return FRom[addr & 0x3FFFu];
	}
	return 0xFFu;
}

//    Function True1541::CpuWrite
//    Function Purpose: Decodes a 1541 6502 memory write to 2KB RAM, VIA1 ($1800), or VIA2 ($1C00)
//    Function Inputs: addr - 16-bit 1541 CPU address; val - byte written
void True1541::CpuWrite(unsigned short addr, unsigned char val)
{
	if (addr < 0x1800u)
	{
		FRam[addr & 0x07FFu] = val;
	}
	else if (addr < 0x1C00u)
	{
		WriteVia(1, static_cast<unsigned char>(addr & 0x0Fu), val);
	}
	else if (addr < 0x2000u)
	{
		WriteVia(2, static_cast<unsigned char>(addr & 0x0Fu), val);
	}
}

//    Function True1541::Clock
//    Function Purpose: Advances the entire 1541 subsystem (both VIAs, disk rotation, IRQ servicing, and 6502 CPU) by phi2Cycles
//    Function Inputs: phi2Cycles - number of 1 MHz cycles to execute
//    Error handling: Returns immediately if ROM is not loaded or phi2Cycles <= 0
void True1541::Clock(int phi2Cycles)
{
	if (!FRomLoaded || phi2Cycles <= 0)
	{
		return;
	}
	for (int c = 0; c < phi2Cycles; c++)
	{
		StepViaTimers(FVia1, true);
		StepViaTimers(FVia2, false);
		StepDiskOneCycle();
		if (FCpuStallCycles > 0)
		{
			FCpuStallCycles--;
		}
		else
		{
			if ((FP & 0x04u) == 0 && AnyViaIrqAsserted())
			{
				FRam[0x0100u + FSP--] = static_cast<unsigned char>((FPC >> 8) & 0xFFu);
				FRam[0x0100u + FSP--] = static_cast<unsigned char>(FPC & 0xFFu);
				FRam[0x0100u + FSP--] = static_cast<unsigned char>((FP & ~0x10u) | 0x20u);
				FP |= 0x04u;
				FPC = static_cast<unsigned short>(CpuRead(0xFFFEu) | (static_cast<unsigned short>(CpuRead(0xFFFFu)) << 8));
				FCpuStallCycles = 6;
			}
			else
			{
				StepCpuInstruction();
			}
		}
	}
}

//    Function True1541::StepCpuInstruction
//    Function Purpose: Fetches, decodes, and executes one 1541 6502 instruction (including official opcodes and common NOPs) and sets stall cycles
void True1541::StepCpuInstruction()
{
	auto setNZ = [&](unsigned char v) {
		FP = static_cast<unsigned char>((FP & ~0x82u) | (v & 0x80u) | (v == 0 ? 0x02u : 0x00u));
	};
	auto push = [&](unsigned char v) { FRam[0x0100u + FSP--] = v; };
	auto pop = [&]() -> unsigned char { return FRam[0x0100u + (++FSP)]; };
	auto read16 = [&](unsigned short a) -> unsigned short {
		return static_cast<unsigned short>(CpuRead(a) | (static_cast<unsigned short>(CpuRead(a + 1u)) << 8));
	};

	const unsigned char op = CpuRead(FPC++);
	static const unsigned char kBaseCyc[256] = {
		7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
		6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
		6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
		6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
		2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,
		2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,
		2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
		2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7
	};

	int cycles = kBaseCyc[op];
	unsigned short addr = 0;
	auto addrZp = [&]() { addr = CpuRead(FPC++); };
	auto addrZpX = [&]() { addr = (CpuRead(FPC++) + FX) & 0xFFu; };
	auto addrZpY = [&]() { addr = (CpuRead(FPC++) + FY) & 0xFFu; };
	auto addrAbs = [&]() { addr = read16(FPC); FPC = static_cast<unsigned short>(FPC + 2u); };
	auto addrAbsX = [&](bool pagePenalty) {
		unsigned short base = read16(FPC); FPC = static_cast<unsigned short>(FPC + 2u);
		addr = static_cast<unsigned short>(base + FX);
		if (pagePenalty && ((base & 0xFF00u) != (addr & 0xFF00u))) cycles++;
	};
	auto addrAbsY = [&](bool pagePenalty) {
		unsigned short base = read16(FPC); FPC = static_cast<unsigned short>(FPC + 2u);
		addr = static_cast<unsigned short>(base + FY);
		if (pagePenalty && ((base & 0xFF00u) != (addr & 0xFF00u))) cycles++;
	};
	auto addrIndX = [&]() {
		unsigned char zp = static_cast<unsigned char>((CpuRead(FPC++) + FX) & 0xFFu);
		addr = static_cast<unsigned short>(FRam[zp] | (static_cast<unsigned short>(FRam[(zp + 1u) & 0xFFu]) << 8));
	};
	auto addrIndY = [&](bool pagePenalty) {
		unsigned char zp = CpuRead(FPC++);
		unsigned short base = static_cast<unsigned short>(FRam[zp] | (static_cast<unsigned short>(FRam[(zp + 1u) & 0xFFu]) << 8));
		addr = static_cast<unsigned short>(base + FY);
		if (pagePenalty && ((base & 0xFF00u) != (addr & 0xFF00u))) cycles++;
	};

	auto doAdc = [&](unsigned char v) {
		unsigned int c = (FP & 0x01u);
		if ((FP & 0x08u) != 0)
		{
			unsigned int lo = (FA & 0x0Fu) + (v & 0x0Fu) + c;
			if (lo > 9u) lo += 6u;
			unsigned int hi = (FA >> 4) + (v >> 4) + (lo > 0x0Fu ? 1u : 0u);
			if (hi > 9u) hi += 6u;
			FP = static_cast<unsigned char>((FP & ~0x41u) | (hi > 0x0Fu ? 0x01u : 0x00u));
			FA = static_cast<unsigned char>(((hi & 0x0Fu) << 4) | (lo & 0x0Fu));
			setNZ(FA);
		}
		else
		{
			unsigned int sum = static_cast<unsigned int>(FA) + v + c;
			bool ov = (~(FA ^ v) & (FA ^ sum) & 0x80u) != 0;
			FP = static_cast<unsigned char>((FP & ~0x41u) | (sum > 0xFFu ? 0x01u : 0x00u) | (ov ? 0x40u : 0x00u));
			FA = static_cast<unsigned char>(sum & 0xFFu);
			setNZ(FA);
		}
	};

	auto doSbc = [&](unsigned char v) {
		if ((FP & 0x08u) != 0)
		{
			unsigned int lo = (FA & 0x0Fu) - (v & 0x0Fu) - ((FP & 0x01u) ? 0u : 1u);
			unsigned int hi = (FA >> 4) - (v >> 4);
			if (lo & 0x10u) { lo -= 6u; hi--; }
			if (hi & 0x10u) { hi -= 6u; FP &= ~0x01u; } else { FP |= 0x01u; }
			FA = static_cast<unsigned char>(((hi & 0x0Fu) << 4) | (lo & 0x0Fu));
			setNZ(FA);
		}
		else
		{
			doAdc(static_cast<unsigned char>(~v));
		}
	};

	auto doCmp = [&](unsigned char reg, unsigned char v) {
		unsigned int res = static_cast<unsigned int>(reg) - v;
		FP = static_cast<unsigned char>((FP & ~0x01u) | (reg >= v ? 0x01u : 0x00u));
		setNZ(static_cast<unsigned char>(res & 0xFFu));
	};

	auto branch = [&](bool take) {
		signed char rel = static_cast<signed char>(CpuRead(FPC++));
		if (take)
		{
			unsigned short next = static_cast<unsigned short>(FPC + rel);
			cycles += ((FPC & 0xFF00u) != (next & 0xFF00u)) ? 2 : 1;
			FPC = next;
		}
	};

	switch (op)
	{
		case 0x00:
			FPC++;
			push(static_cast<unsigned char>((FPC >> 8) & 0xFFu));
			push(static_cast<unsigned char>(FPC & 0xFFu));
			push(static_cast<unsigned char>(FP | 0x30u));
			FP |= 0x04u;
			FPC = read16(0xFFFEu);
			break;
		case 0x01: addrIndX(); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x05: addrZp(); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x06: { addrZp(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v >> 7); v <<= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x08: push(static_cast<unsigned char>(FP | 0x30u)); break;
		case 0x09: FA |= CpuRead(FPC++); setNZ(FA); break;
		case 0x0A: FP = (FP & ~1u) | (FA >> 7); FA <<= 1; setNZ(FA); break;
		case 0x0D: addrAbs(); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x0E: { addrAbs(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v >> 7); v <<= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x10: branch((FP & 0x80u) == 0); break;
		case 0x11: addrIndY(true); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x15: addrZpX(); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x16: { addrZpX(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v >> 7); v <<= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x18: FP &= ~0x01u; break;
		case 0x19: addrAbsY(true); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x1D: addrAbsX(true); FA |= CpuRead(addr); setNZ(FA); break;
		case 0x1E: { addrAbsX(false); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v >> 7); v <<= 1; CpuWrite(addr, v); setNZ(v); break; }

		case 0x20: addrAbs(); addr--; push(static_cast<unsigned char>((FPC - 1u) >> 8)); push(static_cast<unsigned char>((FPC - 1u) & 0xFFu)); FPC = static_cast<unsigned short>(addr + 1u); break;
		case 0x21: addrIndX(); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x24: { addrZp(); unsigned char v = CpuRead(addr); FP = static_cast<unsigned char>((FP & ~0xC2u) | (v & 0xC0u) | ((FA & v) == 0 ? 0x02u : 0x00u)); break; }
		case 0x25: addrZp(); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x26: { addrZp(); unsigned char v = CpuRead(addr); unsigned char nc = (v >> 7); v = static_cast<unsigned char>((v << 1) | (FP & 1u)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x28: FP = static_cast<unsigned char>((pop() & ~0x10u) | 0x20u); break;
		case 0x29: FA &= CpuRead(FPC++); setNZ(FA); break;
		case 0x2A: { unsigned char nc = (FA >> 7); FA = static_cast<unsigned char>((FA << 1) | (FP & 1u)); FP = (FP & ~1u) | nc; setNZ(FA); break; }
		case 0x2C: { addrAbs(); unsigned char v = CpuRead(addr); FP = static_cast<unsigned char>((FP & ~0xC2u) | (v & 0xC0u) | ((FA & v) == 0 ? 0x02u : 0x00u)); break; }
		case 0x2D: addrAbs(); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x2E: { addrAbs(); unsigned char v = CpuRead(addr); unsigned char nc = (v >> 7); v = static_cast<unsigned char>((v << 1) | (FP & 1u)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x30: branch((FP & 0x80u) != 0); break;
		case 0x31: addrIndY(true); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x35: addrZpX(); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x36: { addrZpX(); unsigned char v = CpuRead(addr); unsigned char nc = (v >> 7); v = static_cast<unsigned char>((v << 1) | (FP & 1u)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x38: FP |= 0x01u; break;
		case 0x39: addrAbsY(true); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x3D: addrAbsX(true); FA &= CpuRead(addr); setNZ(FA); break;
		case 0x3E: { addrAbsX(false); unsigned char v = CpuRead(addr); unsigned char nc = (v >> 7); v = static_cast<unsigned char>((v << 1) | (FP & 1u)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }

		case 0x40: { FP = static_cast<unsigned char>((pop() & ~0x10u) | 0x20u); unsigned char lo = pop(); unsigned char hi = pop(); FPC = static_cast<unsigned short>(lo | (hi << 8)); break; }
		case 0x41: addrIndX(); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x45: addrZp(); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x46: { addrZp(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v & 1u); v >>= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x48: push(FA); break;
		case 0x49: FA ^= CpuRead(FPC++); setNZ(FA); break;
		case 0x4A: FP = (FP & ~1u) | (FA & 1u); FA >>= 1; setNZ(FA); break;
		case 0x4C: addrAbs(); FPC = addr; break;
		case 0x4D: addrAbs(); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x4E: { addrAbs(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v & 1u); v >>= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x50: branch((FP & 0x40u) == 0); break;
		case 0x51: addrIndY(true); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x55: addrZpX(); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x56: { addrZpX(); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v & 1u); v >>= 1; CpuWrite(addr, v); setNZ(v); break; }
		case 0x58: FP &= ~0x04u; break;
		case 0x59: addrAbsY(true); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x5D: addrAbsX(true); FA ^= CpuRead(addr); setNZ(FA); break;
		case 0x5E: { addrAbsX(false); unsigned char v = CpuRead(addr); FP = (FP & ~1u) | (v & 1u); v >>= 1; CpuWrite(addr, v); setNZ(v); break; }

		case 0x60: { unsigned char lo = pop(); unsigned char hi = pop(); FPC = static_cast<unsigned short>((lo | (hi << 8)) + 1u); break; }
		case 0x61: addrIndX(); doAdc(CpuRead(addr)); break;
		case 0x65: addrZp(); doAdc(CpuRead(addr)); break;
		case 0x66: { addrZp(); unsigned char v = CpuRead(addr); unsigned char nc = (v & 1u); v = static_cast<unsigned char>((v >> 1) | ((FP & 1u) << 7)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x68: FA = pop(); setNZ(FA); break;
		case 0x69: doAdc(CpuRead(FPC++)); break;
		case 0x6A: { unsigned char nc = (FA & 1u); FA = static_cast<unsigned char>((FA >> 1) | ((FP & 1u) << 7)); FP = (FP & ~1u) | nc; setNZ(FA); break; }
		case 0x6C: { unsigned short ptr = read16(FPC); unsigned short ptrHi = static_cast<unsigned short>((ptr & 0xFF00u) | ((ptr + 1u) & 0xFFu)); FPC = static_cast<unsigned short>(CpuRead(ptr) | (static_cast<unsigned short>(CpuRead(ptrHi)) << 8)); break; }
		case 0x6D: addrAbs(); doAdc(CpuRead(addr)); break;
		case 0x6E: { addrAbs(); unsigned char v = CpuRead(addr); unsigned char nc = (v & 1u); v = static_cast<unsigned char>((v >> 1) | ((FP & 1u) << 7)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x70: branch((FP & 0x40u) != 0); break;
		case 0x71: addrIndY(true); doAdc(CpuRead(addr)); break;
		case 0x75: addrZpX(); doAdc(CpuRead(addr)); break;
		case 0x76: { addrZpX(); unsigned char v = CpuRead(addr); unsigned char nc = (v & 1u); v = static_cast<unsigned char>((v >> 1) | ((FP & 1u) << 7)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }
		case 0x78: FP |= 0x04u; break;
		case 0x79: addrAbsY(true); doAdc(CpuRead(addr)); break;
		case 0x7D: addrAbsX(true); doAdc(CpuRead(addr)); break;
		case 0x7E: { addrAbsX(false); unsigned char v = CpuRead(addr); unsigned char nc = (v & 1u); v = static_cast<unsigned char>((v >> 1) | ((FP & 1u) << 7)); FP = (FP & ~1u) | nc; CpuWrite(addr, v); setNZ(v); break; }

		case 0x81: addrIndX(); CpuWrite(addr, FA); break;
		case 0x84: addrZp(); CpuWrite(addr, FY); break;
		case 0x85: addrZp(); CpuWrite(addr, FA); break;
		case 0x86: addrZp(); CpuWrite(addr, FX); break;
		case 0x88: FY--; setNZ(FY); break;
		case 0x8A: FA = FX; setNZ(FA); break;
		case 0x8C: addrAbs(); CpuWrite(addr, FY); break;
		case 0x8D: addrAbs(); CpuWrite(addr, FA); break;
		case 0x8E: addrAbs(); CpuWrite(addr, FX); break;
		case 0x90: branch((FP & 0x01u) == 0); break;
		case 0x91: addrIndY(false); CpuWrite(addr, FA); break;
		case 0x94: addrZpX(); CpuWrite(addr, FY); break;
		case 0x95: addrZpX(); CpuWrite(addr, FA); break;
		case 0x96: addrZpY(); CpuWrite(addr, FX); break;
		case 0x98: FA = FY; setNZ(FA); break;
		case 0x99: addrAbsY(false); CpuWrite(addr, FA); break;
		case 0x9A: FSP = FX; break;
		case 0x9D: addrAbsX(false); CpuWrite(addr, FA); break;

		case 0xA0: FY = CpuRead(FPC++); setNZ(FY); break;
		case 0xA1: addrIndX(); FA = CpuRead(addr); setNZ(FA); break;
		case 0xA2: FX = CpuRead(FPC++); setNZ(FX); break;
		case 0xA4: addrZp(); FY = CpuRead(addr); setNZ(FY); break;
		case 0xA5: addrZp(); FA = CpuRead(addr); setNZ(FA); break;
		case 0xA6: addrZp(); FX = CpuRead(addr); setNZ(FX); break;
		case 0xA8: FY = FA; setNZ(FY); break;
		case 0xA9: FA = CpuRead(FPC++); setNZ(FA); break;
		case 0xAA: FX = FA; setNZ(FX); break;
		case 0xAC: addrAbs(); FY = CpuRead(addr); setNZ(FY); break;
		case 0xAD: addrAbs(); FA = CpuRead(addr); setNZ(FA); break;
		case 0xAE: addrAbs(); FX = CpuRead(addr); setNZ(FX); break;
		case 0xB0: branch((FP & 0x01u) != 0); break;
		case 0xB1: addrIndY(true); FA = CpuRead(addr); setNZ(FA); break;
		case 0xB4: addrZpX(); FY = CpuRead(addr); setNZ(FY); break;
		case 0xB5: addrZpX(); FA = CpuRead(addr); setNZ(FA); break;
		case 0xB6: addrZpY(); FX = CpuRead(addr); setNZ(FX); break;
		case 0xB8: FP &= ~0x40u; break;
		case 0xB9: addrAbsY(true); FA = CpuRead(addr); setNZ(FA); break;
		case 0xBA: FX = FSP; setNZ(FX); break;
		case 0xBC: addrAbsX(true); FY = CpuRead(addr); setNZ(FY); break;
		case 0xBD: addrAbsX(true); FA = CpuRead(addr); setNZ(FA); break;
		case 0xBE: addrAbsY(true); FX = CpuRead(addr); setNZ(FX); break;

		case 0xC0: doCmp(FY, CpuRead(FPC++)); break;
		case 0xC1: addrIndX(); doCmp(FA, CpuRead(addr)); break;
		case 0xC4: addrZp(); doCmp(FY, CpuRead(addr)); break;
		case 0xC5: addrZp(); doCmp(FA, CpuRead(addr)); break;
		case 0xC6: { addrZp(); unsigned char v = CpuRead(addr) - 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xC8: FY++; setNZ(FY); break;
		case 0xC9: doCmp(FA, CpuRead(FPC++)); break;
		case 0xCA: FX--; setNZ(FX); break;
		case 0xCC: addrAbs(); doCmp(FY, CpuRead(addr)); break;
		case 0xCD: addrAbs(); doCmp(FA, CpuRead(addr)); break;
		case 0xCE: { addrAbs(); unsigned char v = CpuRead(addr) - 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xD0: branch((FP & 0x02u) == 0); break;
		case 0xD1: addrIndY(true); doCmp(FA, CpuRead(addr)); break;
		case 0xD5: addrZpX(); doCmp(FA, CpuRead(addr)); break;
		case 0xD6: { addrZpX(); unsigned char v = CpuRead(addr) - 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xD8: FP &= ~0x08u; break;
		case 0xD9: addrAbsY(true); doCmp(FA, CpuRead(addr)); break;
		case 0xDD: addrAbsX(true); doCmp(FA, CpuRead(addr)); break;
		case 0xDE: { addrAbsX(false); unsigned char v = CpuRead(addr) - 1u; CpuWrite(addr, v); setNZ(v); break; }

		case 0xE0: doCmp(FX, CpuRead(FPC++)); break;
		case 0xE1: addrIndX(); doSbc(CpuRead(addr)); break;
		case 0xE4: addrZp(); doCmp(FX, CpuRead(addr)); break;
		case 0xE5: addrZp(); doSbc(CpuRead(addr)); break;
		case 0xE6: { addrZp(); unsigned char v = CpuRead(addr) + 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xE8: FX++; setNZ(FX); break;
		case 0xE9: case 0xEB: doSbc(CpuRead(FPC++)); break;
		case 0xEC: addrAbs(); doCmp(FX, CpuRead(addr)); break;
		case 0xED: addrAbs(); doSbc(CpuRead(addr)); break;
		case 0xEE: { addrAbs(); unsigned char v = CpuRead(addr) + 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xF0: branch((FP & 0x02u) != 0); break;
		case 0xF1: addrIndY(true); doSbc(CpuRead(addr)); break;
		case 0xF5: addrZpX(); doSbc(CpuRead(addr)); break;
		case 0xF6: { addrZpX(); unsigned char v = CpuRead(addr) + 1u; CpuWrite(addr, v); setNZ(v); break; }
		case 0xF8: FP |= 0x08u; break;
		case 0xF9: addrAbsY(true); doSbc(CpuRead(addr)); break;
		case 0xFD: addrAbsX(true); doSbc(CpuRead(addr)); break;
		case 0xFE: { addrAbsX(false); unsigned char v = CpuRead(addr) + 1u; CpuWrite(addr, v); setNZ(v); break; }

		// NOPs (official + common 2/3-byte undocumented)
		case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xEA: case 0xFA: break;
		case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2:
		case 0x04: case 0x44: case 0x64: case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4:
			FPC++;
			break;
		case 0x0C:
			FPC = static_cast<unsigned short>(FPC + 2u);
			break;
		case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC:
			addrAbsX(true);
			break;
		default:
			break;
	}
	FCpuStallCycles = (cycles > 1) ? (cycles - 1) : 0;
}


//    Function True1541::SaveState
//    Function Purpose: Serializes 1541 RAM, CPU registers, both VIAs, IEC lines, and disk head/GCR tracking state into a binary blob
//    Function Output: out - cleared and populated with serialized 1541 state
void True1541::SaveState(std::vector<uint8_t> &out) const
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

	out.insert(out.end(), FRam, FRam + sizeof(FRam));
	writePod(FPC);
	writePod(FA);
	writePod(FX);
	writePod(FY);
	writePod(FSP);
	writePod(FP);
	writePod(FCpuStallCycles);

	writePod(FVia1);
	writePod(FVia2);

	writeBool(FC64AtnLow);
	writeBool(FC64ClkLow);
	writeBool(FC64DataLow);
	writeBool(FDevClkLow);
	writeBool(FDevDataLow);

	writeBool(FWriteProtected);
	writePod(FHalfTrack);
	writePod(FStepPhase);
	writeBool(FMotorOn);
	writePod(FSpeedZone);
	writePod(FByteCycleAccum);
	const uint64_t trackPos = static_cast<uint64_t>(FTrackPos);
	writePod(trackPos);
	writePod(FLatchedByte);
	writePod(FPrevDiskByte);
	writeBool(FSyncDetected);
	writeBool(FByteReady);
}

//    Function True1541::LoadState
//    Function Purpose: Deserializes 1541 hardware state from a binary blob, validating bounds before committing and clamping head/track indices
//    Function Inputs: data - serialized buffer; size - buffer length in bytes
//    Function Output: true if restored; false on null or truncated input
//    Error handling: Leaves live drive state unchanged on failure and wraps FTrackPos safely within track length
bool True1541::LoadState(const uint8_t *data, size_t size)
{
	if (data == nullptr || size == 0)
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

	if (pos + sizeof(FRam) > size) return false;
	const uint8_t *ramSrc = data + pos;
	pos += sizeof(FRam);

	unsigned short pc = 0;
	unsigned char a = 0, x = 0, y = 0, sp = 0, p = 0;
	int stall = 0;
	Via6522 via1 = {}, via2 = {};
	bool c64Atn = false, c64Clk = false, c64Data = false, devClk = false, devData = false;
	bool writeProt = true;
	int halfTrack = 0, stepPhase = 0;
	bool motorOn = false;
	unsigned char speedZone = 0;
	int byteCycleAccum = 0;
	uint64_t trackPos = 0;
	unsigned char latchedByte = 0, prevDiskByte = 0;
	bool syncDetected = false, byteReady = false;

	if (!readPod(pc) || !readPod(a) || !readPod(x) || !readPod(y) ||
	    !readPod(sp) || !readPod(p) || !readPod(stall) ||
	    !readPod(via1) || !readPod(via2) ||
	    !readBool(c64Atn) || !readBool(c64Clk) || !readBool(c64Data) ||
	    !readBool(devClk) || !readBool(devData) ||
	    !readBool(writeProt) || !readPod(halfTrack) || !readPod(stepPhase) ||
	    !readBool(motorOn) || !readPod(speedZone) || !readPod(byteCycleAccum) ||
	    !readPod(trackPos) || !readPod(latchedByte) || !readPod(prevDiskByte) ||
	    !readBool(syncDetected) || !readBool(byteReady))
	{
		return false;
	}

	std::memcpy(FRam, ramSrc, sizeof(FRam));
	FPC = pc;
	FA = a;
	FX = x;
	FY = y;
	FSP = sp;
	FP = p;
	FCpuStallCycles = stall;
	FVia1 = via1;
	FVia2 = via2;
	FC64AtnLow = c64Atn;
	FC64ClkLow = c64Clk;
	FC64DataLow = c64Data;
	FDevClkLow = devClk;
	FDevDataLow = devData;
	FWriteProtected = writeProt;
	FHalfTrack = std::clamp(halfTrack, 0, NumHalfTracks - 1);
	FStepPhase = stepPhase;
	FMotorOn = motorOn;
	FSpeedZone = speedZone;
	FByteCycleAccum = byteCycleAccum;
	if (!FTracks[FHalfTrack].empty())
	{
		FTrackPos = static_cast<size_t>(trackPos % FTracks[FHalfTrack].size());
	}
	else
	{
		FTrackPos = 0;
	}
	FLatchedByte = latchedByte;
	FPrevDiskByte = prevDiskByte;
	FSyncDetected = syncDetected;
	FByteReady = byteReady;
	return true;
}
