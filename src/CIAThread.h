//---------------------------------------------------------------------------

#ifndef CIAThreadH
#define CIAThreadH
//---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
#include "frmCIADebug.h"
//---------------------------------------------------------------------------
class Virtual1541;
class True1541;

//    Data Structure C64Key
//    Purpose: Represents a single queued C64 keyboard matrix coordinate (column, row, shift flag, and ASCII character)
struct C64Key
{
	unsigned char col;
	unsigned char row;
	unsigned char shifted;
	char ch;
};

const int DefaultKeyBufferSize = 256;
extern C64Key *KeyBuffer;
extern int KeyBufferSize;

void InitKeyBuffer(int size = DefaultKeyBufferSize);
void FreeKeyBuffer();
bool ConvertToC64Key(wchar_t key, C64Key &outKey);
bool SendKeypress(wchar_t key);
bool HandleC64KeyDown(WORD vk, bool shiftDown);
bool HandleC64KeyUp(WORD vk);
void ReleaseAllC64Keys();

//    Data Structure CIAReqOp
//    Purpose: Identifies the pending register request operation for MOS6526 worker-thread dispatch
enum class CIAReqOp : unsigned char
{
	None = 0,
	Read = 1,
	Write = 2
};

//    Data Structure MOS6526
//    Purpose: Base class emulating a MOS 6526 CIA chip (ports A/B, DDR, timers A/B, TOD clock/alarm, serial shift register, ICR, and state save/load)
class MOS6526
{
private:
	HANDLE FReqEvent;
	HANDLE FDoneEvent;
	HANDLE FStopEvent;
	std::atomic<CIAReqOp> FReqOp;
	std::atomic<unsigned char> FReqReg;
	std::atomic<unsigned char> FReqVal;
	std::atomic<unsigned char> FReqResult;
	std::atomic<bool> FStopRequested;
	std::atomic<bool> FJoined;
	std::atomic<bool> FFlagPinPending;
	std::atomic<int> FCntPulsesPending;
	std::atomic<bool> FSdrInputPending;
	std::atomic<unsigned char> FSdrInputByte;
	bool FSyncMode;

	unsigned short FBaseAddr;
	const char *FChipName;
	double FPhi2Hz;

	std::mutex FLogMutex;
	std::deque<std::string> FLogQueue;

	LARGE_INTEGER FPerfFreq;
	LARGE_INTEGER FLastPerfCount;
	double FCycleAccum;
	double FTodAccumSec;
	int FOneShotBGuardReads;

	void AdvanceClocks(std::string &logMsg);
	void StepTimers(unsigned int cycles, std::string &logMsg);
	void StepTimerB(unsigned int ticks, std::string &logMsg);
	void IncrementTodTenth(std::string &logMsg);
	void CheckTodAlarm(std::string &logMsg);
	void RaiseInterrupt(unsigned char bit);
	unsigned char HandleRead(unsigned char reg, std::string &logMsg);
	void HandleWrite(unsigned char reg, unsigned char val, std::string &logMsg);
	void FlushLogDirect(const std::string &msg);

protected:
	std::atomic<bool> FIntLine;

	unsigned char FPra;
	unsigned char FPrb;
	unsigned char FDdra;
	unsigned char FDdrb;

	unsigned short FTimerA;
	unsigned short FLatchA;
	unsigned short FTimerB;
	unsigned short FLatchB;
	unsigned char FTimerADelay;
	unsigned char FTimerBDelay;
	bool FTimerAPb6Toggle;
	bool FTimerAPb6Pulse;
	bool FTimerBPb7Toggle;
	bool FTimerBPb7Pulse;
	unsigned char FCra;
	unsigned char FCrb;

	unsigned char FTod10ths;
	unsigned char FTodSec;
	unsigned char FTodMin;
	unsigned char FTodHr;
	unsigned char FAlarm10ths;
	unsigned char FAlarmSec;
	unsigned char FAlarmMin;
	unsigned char FAlarmHr;
	unsigned char FLatchTod10ths;
	unsigned char FLatchTodSec;
	unsigned char FLatchTodMin;
	unsigned char FLatchTodHr;
	bool FTodLatched;
	bool FTodHalted;

	unsigned char FSdr;
	int FSdrHalfBitsRemaining;

	unsigned char FIcrData;
	unsigned char FIcrMask;
	bool FIrqAsserted;

	virtual unsigned char ReadPortA() const = 0;
	virtual unsigned char ReadPortB() const = 0;
	virtual void OnPortARead(std::string &logMsg);
	virtual void OnPortBRead(std::string &logMsg);
	virtual void OnPortAWrite(unsigned char val, std::string &logMsg);
	virtual void OnPortBWrite(unsigned char val, std::string &logMsg);
	virtual void OnDdrAWrite(unsigned char val, std::string &logMsg);
	virtual void OnDdrBWrite(unsigned char val, std::string &logMsg);
	virtual void OnInterruptLineChanged(bool asserted);
	virtual void OnStopped();

	unsigned char ApplyTimerPortBOutputs(unsigned char portb) const;
	void SetInterruptAsserted(bool asserted);
	void SyncRegistersToMem64() const;
	void QueueLog(const std::string &msg);
	void Execute();

public:
	MOS6526(bool CreateSuspended, unsigned short baseAddr, const char *chipName);
	virtual ~MOS6526();
	void UpdateOutput();
	unsigned char ReadRegister(unsigned char reg);
	void WriteRegister(unsigned char reg, unsigned char val);
	void TriggerFlagPin();
	void PulseCntPin();
	void ReceiveSerialByte(unsigned char val);
	void ClockCycles(unsigned int phi2Cycles);
	void SetPhi2Hz(double hz);
	void RequestStop();
	void StopThread();
	virtual void SaveState(std::vector<uint8_t> &out) const;
	virtual bool LoadState(const uint8_t *data, size_t size);
};

//    Data Structure CIA1
//    Purpose: Emulates C64 CIA1 ($DC00-$DC0F) handling the keyboard matrix, joystick ports 1/2, light pen trigger, and IRQ line
class CIA1 : public MOS6526
{
private:
	std::atomic<unsigned char> FJoy1Mask;
	std::atomic<unsigned char> FJoy2Mask;

	unsigned char FMatrix[8];
	bool FKeyDown;
	C64Key FCurrentKey;
	int FIdleScans;
	bool FInitializedLogged;

	void ClearMatrix();
	void ApplyKeyToMatrix(const C64Key &key);
	unsigned char EvalPortB(unsigned char effA) const;
	void AdvanceKeyboardOnScanStart(std::string &logMsg);

protected:
	virtual unsigned char ReadPortA() const override;
	virtual unsigned char ReadPortB() const override;
	virtual void OnPortARead(std::string &logMsg) override;
	virtual void OnPortBRead(std::string &logMsg) override;
	virtual void OnPortAWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnPortBWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnDdrAWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnDdrBWrite(unsigned char val, std::string &logMsg) override;

public:
	explicit CIA1(bool CreateSuspended);
	virtual ~CIA1() override;
	void NotifyPortAWrite(unsigned char porta);
	bool IsIRQAsserted() const;
	void SetJoystickPort1(unsigned char mask);
	void SetJoystickPort2(unsigned char mask);
};

//    Data Structure CIA2
//    Purpose: Emulates C64 CIA2 ($DD00-$DD0F) handling VIC-II bank selection, IEC serial bus, RS-232/user port, and NMI generation
class CIA2 : public MOS6526
{
private:
	Virtual1541 *FIecDrive;
	True1541 *FTrue1541;
	std::atomic<unsigned char> FVicBank;
	std::atomic<unsigned short> FVicBankBase;
	std::atomic<bool> FNmiEdgePending;
	std::atomic<unsigned char> FUserPortBMask;
	std::atomic<unsigned char> FPortAOutput;
	std::atomic<unsigned char> FPortBOutput;
	unsigned char FLastLoggedBank;

	void SyncPortAState(std::string *logMsg);
	void UpdatePortBOutput();

protected:
	virtual unsigned char ReadPortA() const override;
	virtual unsigned char ReadPortB() const override;
	virtual void OnPortARead(std::string &logMsg) override;
	virtual void OnPortAWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnPortBWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnDdrAWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnDdrBWrite(unsigned char val, std::string &logMsg) override;
	virtual void OnInterruptLineChanged(bool asserted) override;
	virtual void OnStopped() override;

public:
	explicit CIA2(bool CreateSuspended, Virtual1541 *iecDrive = nullptr);
	virtual ~CIA2() override;
	unsigned char GetVicBank() const;
	unsigned short GetVicBankBase() const;
	bool IsNMIAsserted() const;
	bool ConsumePendingNMI();
	void TriggerRestoreNMI();
	void TriggerFlag2NMI();
	void SetUserPortBInput(unsigned char mask);
	unsigned char GetPortAOutput() const;
	unsigned char GetPortBOutput() const;
	bool GetRs232Tx() const;
	Virtual1541 *GetIecDrive() const;
	void SetTrue1541(True1541 *hwDrive);
	virtual void SaveState(std::vector<uint8_t> &out) const override;
	virtual bool LoadState(const uint8_t *data, size_t size) override;
};
//    Data Structure KI
//    Purpose: Legacy key-to-matrix mapping entry pairing a key byte with its C64 matrix row and column
struct KI {
    unsigned char key;
    unsigned char row;
    unsigned char col;
};
//---------------------------------------------------------------------------
#endif
