//---------------------------------------------------------------------------

#ifndef DatasetteH
#define DatasetteH
//---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class mEmulator;

//    Data Structure mDatasette
//    Purpose: Emulates the C64 1530 Datasette tape deck for .TAP pulse playback, motor/play/sense control, and state persistence
class mDatasette
{
public:
	mDatasette();

	bool LoadTap(const std::wstring &path, std::wstring &errOut);
	void Detach();
	void Reset();

	void SetPlayPressed(bool pressed);
	bool IsPlayPressed() const { return FPlayPressed; }
	bool IsAttached() const { return FAttached; }
	void SetMotorOn(bool on) { FMotorOn = on; }
	bool IsMotorOn() const { return FMotorOn; }
	bool IsSenseLow() const { return FAttached && FPlayPressed; }

	// Advances tape by phi2Cycles; returns true if a pulse edge occurred (CIA1 FLAG).
	bool Clock(int phi2Cycles);
	std::wstring GetStatusText() const;

	void SaveState(std::vector<uint8_t> &out) const;
	bool LoadState(const uint8_t *data, size_t size);

private:
	unsigned int DecodeNextPulseCycles();

	bool FAttached;
	bool FPlayPressed;
	bool FMotorOn;
	unsigned char FVersion;
	std::vector<unsigned char> FTapData;
	size_t FPos;
	int FCycleCountdown;
	std::wstring FFileName;
};

bool LoadPrgBytesIntoMemory(mEmulator *emu, const unsigned char *data, size_t size,
	unsigned short &outLoadAddr, unsigned short &outEndAddr, std::wstring &errOut);
bool LoadPrgOrT64File(mEmulator *emu, const std::wstring &path,
	unsigned short &outLoadAddr, unsigned short &outEndAddr,
	std::wstring &loadedName, std::wstring &errOut);
//---------------------------------------------------------------------------
#endif
