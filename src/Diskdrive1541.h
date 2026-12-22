//---------------------------------------------------------------------------

#ifndef Diskdrive1541H
#define Diskdrive1541H
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
//    Data Structure DiskDriveDialog
//    Purpose: Modal Win32 file browser dialog for selecting and attaching .D64 and .G64 disk images to drive 1541
class DiskDriveDialog
{
private:
	//    Data Structure Entry
	//    Purpose: Represents a single row (parent folder, subdirectory, or file) displayed in the disk browser ListView
	struct Entry
	{
		std::wstring name;
		std::wstring fullPath;
		bool isDir = false;
		bool isParent = false;
		bool isDiskImage = false;
		unsigned long long sizeBytes = 0;
	};

	HWND FParent;
	HWND FHwnd;
	HWND FListView;
	HWND FPathEdit;
	HWND FBtnFolder;
	HWND FBtnUp;
	HWND FBtnGo;
	HWND FChkShowAll;
	HWND FStatusLabel;
	HWND FBtnAttach;
	HWND FBtnCancel;
	HFONT FFont;
	HFONT FListFont;
	HFONT FSmallFont;
	std::wstring FSelectedFolder;
	std::vector<Entry> FEntries;
	bool FShowAllFiles;
	bool FDone;
	int FResult;

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
	void LayoutControls(int width, int height);
	void UpdateColumnWidths(int listWidth);
	void OnPickFolder();
	void OnGoUp();
	void OnNavigateFromPathEdit();
	void OnActivateSelected();
	void UpdateSelectionUi();
	std::wstring GetSettingsIniPath() const;

public:
	std::wstring SelectedFile;

	DiskDriveDialog();
	~DiskDriveDialog();

	void Create(HWND owner);
	int ShowModal(HWND owner);
	void PopulateFiles(const std::wstring &folderPath);
	std::wstring GetSelectedFolder() const { return FSelectedFolder; }
	void EnsureDefaultFolder();
};
//---------------------------------------------------------------------------
//    Data Structure D64DirEntry
//    Purpose: Parsed 32-byte directory entry from a D64 disk image (file type, track/sector start, PETSCII name, block count, raw offset)
struct D64DirEntry
{
	unsigned char fileType;
	unsigned char startTrack;
	unsigned char startSector;
	unsigned char rawName[16];
	int nameLen;
	unsigned short blocks;
	int dirEntryOffset;
};

//    Data Structure Virtual1541
//    Purpose: High-level IEC serial bus and CBM DOS V2.6 virtual 1541 drive supporting .D64 read/write, directories, and DOS commands
class Virtual1541
{
private:
	//    Data Structure IecRole
	//    Purpose: Tracks the active IEC bus addressing role assigned to this virtual 1541 device
	enum IecRole
	{
		RoleIdle = 0,
		RoleListener,
		RoleTalker,
		RoleOtherDevice
	};

	//    Data Structure IecBusState
	//    Purpose: State machine states for the IEC serial bus receive/talk byte handshake protocol
	enum IecBusState
	{
		BusIdle = 0,
		RecvWaitClkLowBeforeReady,
		RecvWaitClkHigh,
		RecvWaitClkLowOrEoi,
		RecvEoiAck,
		RecvWaitClkLowAfterEoi,
		RecvBits,
		RecvRejectAck,
		TalkWaitTurnaround,
		TalkHoldClkLow,
		TalkReadyToSend,
		TalkWaitEoiAck,
		TalkWaitDataHighAfterEoi,
		TalkBitLow,
		TalkBitHigh,
		TalkWaitAck
	};

	//    Data Structure ChannelState
	//    Purpose: Holds open/read/write buffer state and metadata for one of the 16 IEC secondary address channels
	struct ChannelState
	{
		bool open;
		bool isWrite;
		bool replaceExisting;
		unsigned char fileType;
		std::string filename;
		std::vector<unsigned char> buffer;
		size_t pos;
		ChannelState()
			: open(false),
			  isWrite(false),
			  replaceExisting(false),
			  fileType(0x82),
			  pos(0)
		{
		}
	};

	mutable std::mutex FMutex;
	unsigned char FDeviceNumber;
	std::atomic<bool> FDevClk;
	std::atomic<bool> FDevData;

	bool FLastAtn;
	bool FLastClk;
	bool FLastData;
	bool FAtAttention;
	bool FRecvEoi;
	bool FOpenPending;
	bool FTalkEoi;

	IecRole FRole;
	IecBusState FBusState;
	int FCurrentSa;
	int FBitIndex;
	int FReadCount;
	unsigned char FRecvByte;
	unsigned char FTalkByte;

	std::string FPendingFilename;
	std::string FCommandBuffer;
	std::string FStatusMsg;
	ChannelState FChannels[16];

	bool FDiskMounted;
	std::wstring FMountedPath;
	std::vector<unsigned char> FImageData;
	int FMaxTracks;
	unsigned char FDiskNameRaw[16];
	unsigned char FDiskIdRaw[2];
	unsigned char FDosTypeRaw[2];
	unsigned short FFreeBlocks;
	std::vector<D64DirEntry> FEntries;

	static int SectorsPerTrack(int track);
	int SectorOffset(int track, int sector) const;
	bool ParseD64Locked(std::wstring &errorOut);
	bool IsSectorFreeLocked(int track, int sector) const;
	void SetSectorAllocatedLocked(int track, int sector, bool allocated);
	bool AllocateDataSectorLocked(int &lastTrack, int &lastSector, int &outTrack, int &outSector);
	void FreeFileChainLocked(unsigned char startTrack, unsigned char startSector);
	int FindOrAllocDirSlotLocked();
	bool SaveImageToDiskLocked(std::wstring &errorOut) const;
	bool CommitWriteChannelLocked(ChannelState &ch, std::string &logMsg);
	void ScratchFilesLocked(const std::string &pattern, std::string &logMsg);
	void RenameFileLocked(const std::string &spec, std::string &logMsg);
	std::vector<unsigned char> BuildDirectoryProgramLocked(const std::string &pattern) const;
	std::vector<unsigned char> ReadFileChainLocked(unsigned char startTrack, unsigned char startSector) const;
	static bool MatchPetsciiWildcard(const unsigned char *rawName, int nameLen, const std::string &pattern);
	void OpenChannelLocked(int sa, const std::string &rawName, std::string &logMsg);
	void CloseChannelLocked(int sa, std::string &logMsg);
	void ExecuteCommandLocked(const std::string &cmd, std::string &logMsg);
	void PrepareTalkByteLocked(bool afterAck);
	void BeginSendBitLocked();
	void OnByteReceivedLocked(unsigned char byte, bool underAtn, bool eoi, std::string &logMsg);
	void SetBusOutputs(bool clkLow, bool dataLow);

public:
	explicit Virtual1541(unsigned char deviceNumber = 8);
	bool MountImage(const std::wstring &filePath, std::wstring &errorOut);
	void EjectImage();
	bool IsDiskMounted() const;
	std::wstring GetMountedFilePath() const;
	std::string GetDiskNameAscii() const;
	int GetDirectoryEntryCount() const;
	unsigned short GetFreeBlocks() const;
	unsigned char GetDeviceNumber() const;

	void ResetBus();
	void InitBusLines(bool c64Atn, bool c64Clk, bool c64Data);
	bool IsClkLow() const;
	bool IsDataLow() const;
	void UpdateBusLines(bool c64Atn, bool c64Clk, bool c64Data, std::string &logMsg);
	void OnCpuPortARead(std::string &logMsg);
};
//---------------------------------------------------------------------------
extern DiskDriveDialog *frm1541;
//---------------------------------------------------------------------------
#endif
