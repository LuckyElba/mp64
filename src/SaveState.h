//---------------------------------------------------------------------------

#ifndef SaveStateH
#define SaveStateH
//---------------------------------------------------------------------------
#include <cstdint>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
class mEmulator;
class CIA1;
class CIA2;
class Virtual1541;

//    Data Structure PendingCiaSnapshot
//    Purpose: Stores deferred CIA1/CIA2 serialized state blobs when a snapshot is loaded before CIA worker threads exist
struct PendingCiaSnapshot
{
	bool valid = false;
	std::vector<uint8_t> cia1;
	std::vector<uint8_t> cia2;
};

std::wstring GetQuickSavePath();

bool SaveEmulatorState(
	const std::wstring &filePath,
	mEmulator *emu,
	CIA1 *c1,
	CIA2 *c2,
	Virtual1541 *v1541,
	std::wstring &errOut);

bool LoadEmulatorState(
	const std::wstring &filePath,
	mEmulator *emu,
	CIA1 *c1,
	CIA2 *c2,
	Virtual1541 *v1541,
	PendingCiaSnapshot *outPendingCia,
	std::wstring &errOut);
//---------------------------------------------------------------------------
#endif
