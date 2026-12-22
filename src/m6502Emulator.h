//---------------------------------------------------------------------------

#ifndef m6502EmulatorH
#define m6502EmulatorH
#include <stdio.h>
#include <string.h>
#include "VicII.h"
#include "Sid6581.h"
#include "Cartridge.h"
#include "Datasette.h"
#include "Drive1541Hw.h"
/*
bit 7  P.N  Negative*
bit 6  P.V  oVerflow
bit 5   -   unused
bit 4  P.B  BRK was executed

bit 3  P.D  enable binary coded Decimal
bit 2  P.I  block IRQ Interrupts
bit 1  P.Z  Zero
bit 0  P.C  Carry
*/
//    Data Structure mStatusFlag
//    Purpose: Stores the unpacked 6502 processor status flags (P register) as individual byte fields
class mStatusFlag
{
public:
    unsigned char N;
    unsigned char V;
    unsigned char Unused;
    unsigned char B;
    unsigned char D;
    unsigned char I;
    unsigned char Z;
    unsigned char C;

	unsigned char GetFlag() const;
	void SetFlag(unsigned char);
};
//    Data Structure mEmulator
//    Purpose: Core C64 MOS 6502/6510 CPU, memory map, bus timing, and peripheral coordinator
class mEmulator
{
public:
    mEmulator();
	~mEmulator();
	void Disassemble(unsigned char,unsigned char);
	void Disassemble(unsigned short);
	int  DisassembleLine(unsigned short);
	void MonitorLine(unsigned short,int);
	void MonitorStack();
	void DumpMemory(unsigned short,int);
	void Emulate(unsigned short,unsigned short);
	void UpdateRegisterStatus();
	void PushPCAFToStacl();
	void TriggerIRQ(bool ignoreMask = false);
   	void TriggerNMI();
	void jsrHook (unsigned short,unsigned short);
	unsigned char ReadMem(unsigned short addr);
	void WriteMem(unsigned short addr, unsigned char val);
	unsigned char PeekMem(unsigned short addr) const;
	unsigned char ReadZp(unsigned short addr);
	void WriteZp(unsigned short addr, unsigned char val);
	void ResetCpuPort();
	unsigned char ReadCpuPort() const;
	bool IsBasicRomMapped() const;
	bool IsKernalRomMapped() const;
	bool IsIoMapped() const;
	bool IsCharRomMapped() const;
	bool IsUltimaxMode() const;
	void SetPortPots(int portIndex, unsigned char potX, unsigned char potY);
	void ResetVicState();
	void SetVideoStandard(VideoStandard mode);
	void ResetCycleState();
	void AdvanceCpuCycles(int cycles);
	void TickOnePhi2Cycle();
	void WaitBusRead();
	void WaitBusWrite();
	void FinishBusCycle();
	void TickBusRead();
	void TickBusWrite();
	void FlushPeripherals();
	void WriteMemRaw(unsigned short addr, unsigned char val);
	void StepVicCycles(int cycles);
	void RaiseVicIRQ(unsigned char bitMask);
	bool IsVicIRQAsserted() const;
	void SyncVicRasterRegs();
	void SyncVicIrqReg();
	void WriteVicRmwDummy(unsigned short addr, unsigned char oldVal);
	short bcd_add(unsigned char,unsigned char);
   	short bcd_sub(unsigned char,unsigned char);
	unsigned char mem64[65536+100];
	unsigned char basicRom[8192];
	unsigned char kernalRom[8192];
	unsigned char ioMem[4096];
	unsigned char font[4096];
	bool BasicRomLoaded;
	bool KernalRomLoaded;
	unsigned char CpuPortDdr;
	unsigned char CpuPortData;
	unsigned char PortPotX[2];
	unsigned char PortPotY[2];
	unsigned short VicRasterCompare;
	unsigned short VicRasterLine;
	int VicCycleAccum;
	bool VicBadlineEnable;
	VideoStandard VideoMode;
	int VicLinesPerFrame;
	int VicCyclesPerLine;
	double Phi2Hz;
	bool BusCycleActive;
	int CyclesUsedThisInstr;
	int PendingPeriphCycles;
	bool IrqSampledBeforeLastTick;
	mVicState VicState;
	mSid6581 Sid;
	mCartridge Cart;
	mDatasette Datasette;
	True1541 Hw1541;
	unsigned long long TotalCycles;
	int LastInstructionCycles;
	unsigned int CycleResetEpoch;
	bool ThrottleEnabled;
	unsigned char VicIrqFlags;
	unsigned char VicIrqEnable;
	unsigned short PC;
	unsigned char SP;
	unsigned char A;
	unsigned char X;
	unsigned char Y;
    mStatusFlag SF;
	bool BreakNow;
	bool Running;
	bool IRQTriggered;
	bool BraekAtAddress;
  	bool Stop;
	int repeatcount;
};

//---------------------------------------------------------------------------

void BinToString(char *,int,int );
//    Data Structure addType
//    Purpose: Enumerates 6502 addressing modes used by the opcode table and disassembler
enum addType {ZeropageX,Zeropage,Immediate,Absolute,
			ZeropageY,ZeropageidX,AbsoluteY,AbsoluteX,
			Branch,None,Indirect,UnknownOpcode};


//    Data Structure command
//    Purpose: Describes a single 6502 opcode entry (mnemonic, addressing mode, byte length, base cycle count)
struct command {
    char cmd[4];
    unsigned short AddressType;
    unsigned short len;
    unsigned short timing;
    //    Function command
    //    Function Purpose: Initializes an opcode metadata entry from mnemonic, addressing mode, length, and cycle timing
    //    Function Inputs: mn - 3-character opcode mnemonic string; am - addressing mode enum; ln - instruction byte length; ti - base cycle count
    command(const char* mn,unsigned short am,unsigned short ln,unsigned short ti){strncpy(cmd,mn,3);cmd[3]='\0';AddressType=am;len=ln;timing=ti;};
};
extern long long JifClock;
#endif
