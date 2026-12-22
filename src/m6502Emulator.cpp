//---------------------------------------------------------------------------
/*
mp64 PeggSoft Permissive Attribution License

Copyright (c) 2026 D. Matthew Pegg, PeggSoft

Original project:
mp64
https://github.com/LuckyElba/mp64

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to use,
copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software for any lawful purpose, subject to the following conditions:

1. The above copyright notice, the name "D. Matthew Pegg", the name
   "PeggSoft", and a reference to the original source repository
   https://github.com/LuckyElba/MCPActivity must be retained in the Software
   or in accompanying documentation distributed with the Software.

2. Modified versions are permitted, provided they retain an attribution
   identifying D. Matthew Pegg / PeggSoft as the original author and include
   a reference to the original MCP Activity source repository.

3. The Software may not be used for any unlawful purpose.
*/
//---------------------------------------------------------------------------
/*
mp64 started life as m64 in 2015/2016
It was written by hand in Embacadero's C++Builder
In 2926 it was converted by Gemma Neon to Microsoft Visual Studio C++23  (2026 Edition)
and made into a Github ready project from a local svn file.

Dark/Light/Auto themes have beeb added as well as a little dialog clean up.
Comments were checked by AI for spelling and neatness.
*/
//---------------------------------------------------------------------------

#include <stdio.h>
#include <cstring>
#include <immintrin.h>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "AppHost.h"
#include "m6502Emulator.h"
#include "main.h"
#include "m64Screen.h"
#include "DisassembleOutput.h"
#include "CIAThread.h"
#include "VicII.h"
#ifdef DebugOutput
#include "monitor.h"
#include "keyboard.h"
#endif
//---------------------------------------------------------------------------

namespace
{
//    Data Structure ScopedTimerResolution
//    Purpose: RAII helper that requests 1ms Windows multimedia timer resolution while real-time emulation pacing is active
class ScopedTimerResolution
{
public:
	//    Function ScopedTimerResolution
	//    Function Purpose: Dynamically loads winmm.dll and calls timeBeginPeriod(1) when enabled
	//    Function Inputs: enable - true to activate 1ms timer resolution
	//    Error handling: Releases winmm.dll without setting FActive if loading or timeBeginPeriod fails
	explicit ScopedTimerResolution(bool enable)
		: FWinmm(nullptr), FEndPeriod(nullptr), FActive(false)
	{
		if (!enable)
		{
			return;
		}
		FWinmm = ::LoadLibraryA("winmm.dll");
		if (FWinmm != nullptr)
		{
			using TimePeriodFn = UINT (WINAPI *)(UINT);
			TimePeriodFn beginPeriod = reinterpret_cast<TimePeriodFn>(
				::GetProcAddress(FWinmm, "timeBeginPeriod"));
			TimePeriodFn endPeriod = reinterpret_cast<TimePeriodFn>(
				::GetProcAddress(FWinmm, "timeEndPeriod"));
			if (beginPeriod != nullptr && endPeriod != nullptr && beginPeriod(1) == 0)
			{
				FEndPeriod = reinterpret_cast<void *>(endPeriod);
				FActive = true;
			}
			else
			{
				::FreeLibrary(FWinmm);
				FWinmm = nullptr;
			}
		}
	}

	//    Function ~ScopedTimerResolution
	//    Function Purpose: Restores timer resolution via timeEndPeriod(1) and unloads winmm.dll if acquired
	~ScopedTimerResolution()
	{
		if (FActive && FEndPeriod != nullptr)
		{
			using TimePeriodFn = UINT (WINAPI *)(UINT);
			reinterpret_cast<TimePeriodFn>(FEndPeriod)(1);
		}
		if (FWinmm != nullptr)
		{
			::FreeLibrary(FWinmm);
		}
	}

private:
	HMODULE FWinmm;
	void *FEndPeriod;
	bool FActive;
};

//    Data Structure ScopedSidAudio
//    Purpose: RAII guard that enables SID audio output for the duration of a real-time emulation run and stops it on exit
class ScopedSidAudio
{
public:
	ScopedSidAudio(mSid6581 &sid, bool enable)
		: FSid(sid), FEnabled(enable)
	{
		FSid.SetAudioEnabled(enable);
	}

	~ScopedSidAudio()
	{
		if (FEnabled)
		{
			FSid.StopAudio();
		}
	}

private:
	mSid6581 &FSid;
	bool FEnabled;
};
} // namespace

//command *cc = new command("BRK",1,1,1);
command cmdlist[256]={
{command("BRK",9,1,7)}, {command("ORA",0,2,6)}, {command("JAM",9,1,2)}, {command("SLO",0,2,8)}, {command("NOP",1,2,3)}, {command("ORA",1,2,3)}, {command("ASL",1,2,5)}, {command("SLO",1,2,5)}, {command("PHP",9,1,3)}, {command("ORA",2,2,2)}, {command("ASL",9,1,2)}, {command("ANC",2,2,2)}, {command("NOP",3,3,4)}, {command("ORA",3,3,4)}, {command("ASL",3,3,6)}, {command("SLO",3,3,6)},
{command("BPL",8,2,2)}, {command("ORA",4,2,5)}, {command("JAM",9,1,2)}, {command("SLO",4,2,8)}, {command("NOP",5,2,4)}, {command("ORA",5,2,4)}, {command("ASL",5,2,6)}, {command("SLO",5,2,6)}, {command("CLC",9,1,2)}, {command("ORA",6,3,4)}, {command("NOP",9,1,2)}, {command("SLO",6,3,7)}, {command("NOP",7,3,4)}, {command("ORA",7,3,4)}, {command("ASL",7,3,7)}, {command("SLO",7,3,7)},
{command("JSR",3,3,6)}, {command("AND",0,2,6)}, {command("JAM",9,1,2)}, {command("RLA",0,2,8)}, {command("BIT",1,2,3)}, {command("AND",1,2,3)}, {command("ROL",1,2,5)}, {command("RLA",1,2,5)}, {command("PLP",9,1,4)}, {command("AND",2,2,2)}, {command("ROL",9,1,2)}, {command("ANC",2,2,2)}, {command("BIT",3,3,4)}, {command("AND",3,3,4)}, {command("ROL",3,3,6)}, {command("RLA",3,3,6)},
{command("BMI",8,2,2)}, {command("AND",4,2,5)}, {command("JAM",9,1,2)}, {command("RLA",4,2,8)}, {command("NOP",5,2,4)}, {command("AND",5,2,4)}, {command("ROL",5,2,6)}, {command("RLA",5,2,6)}, {command("SEC",9,1,2)}, {command("AND",6,3,4)}, {command("NOP",9,1,2)}, {command("RLA",6,3,7)}, {command("NOP",7,3,4)}, {command("AND",7,3,4)}, {command("ROL",7,3,7)}, {command("RLA",7,3,7)},
{command("RTI",9,1,6)}, {command("EOR",0,2,6)}, {command("JAM",9,1,2)}, {command("SRE",0,2,8)}, {command("NOP",1,2,3)}, {command("EOR",1,2,3)}, {command("LSR",1,2,5)}, {command("SRE",1,2,5)}, {command("PHA",9,1,3)}, {command("EOR",2,2,2)}, {command("LSR",9,1,2)}, {command("ALR",2,2,2)}, {command("JMP",3,3,3)}, {command("EOR",3,3,4)}, {command("LSR",3,3,6)}, {command("SRE",3,3,6)},
{command("BVC",8,2,2)}, {command("EOR",4,2,5)}, {command("JAM",9,1,2)}, {command("SRE",4,2,8)}, {command("NOP",5,2,4)}, {command("EOR",5,2,4)}, {command("LSR",5,2,6)}, {command("SRE",5,2,6)}, {command("CLI",9,1,2)}, {command("EOR",6,3,4)}, {command("NOP",9,1,2)}, {command("SRE",6,3,7)}, {command("NOP",7,3,4)}, {command("EOR",7,3,4)}, {command("LSR",7,3,7)}, {command("SRE",7,3,7)},
{command("RTS",9,1,6)}, {command("ADC",0,2,6)}, {command("JAM",9,1,2)}, {command("RRA",0,2,8)}, {command("NOP",1,2,3)}, {command("ADC",1,2,3)}, {command("ROR",1,2,5)}, {command("RRA",1,2,5)}, {command("PLA",9,1,4)}, {command("ADC",2,2,2)}, {command("ROR",9,1,2)}, {command("ARR",2,2,2)}, {command("JMP",10,3,5)}, {command("ADC",3,3,4)}, {command("ROR",3,3,6)}, {command("RRA",3,3,6)},
{command("BVS",8,2,2)}, {command("ADC",4,2,5)}, {command("JAM",9,1,2)}, {command("RRA",4,2,8)}, {command("NOP",5,2,4)}, {command("ADC",5,2,4)}, {command("ROR",5,2,6)}, {command("RRA",5,2,6)}, {command("SEI",9,1,2)}, {command("ADC",6,3,4)}, {command("NOP",9,1,2)}, {command("RRA",6,3,7)}, {command("NOP",7,3,4)}, {command("ADC",7,3,4)}, {command("ROR",7,3,7)}, {command("RRA",7,3,7)},
{command("NOP",2,2,2)}, {command("STA",0,2,6)}, {command("NOP",2,2,2)}, {command("SAX",0,2,6)}, {command("STY",1,2,3)}, {command("STA",1,2,3)}, {command("STX",1,2,3)}, {command("SAX",1,2,3)}, {command("DEY",9,1,2)}, {command("NOP",2,2,2)}, {command("TXA",9,1,2)}, {command("ANE",2,2,2)}, {command("STY",3,3,4)}, {command("STA",3,3,4)}, {command("STX",3,3,4)}, {command("SAX",3,3,4)},
{command("BCC",8,2,2)}, {command("STA",4,2,6)}, {command("JAM",9,1,2)}, {command("SHA",4,2,6)}, {command("STY",5,2,4)}, {command("STA",5,2,4)}, {command("STX",5,2,4)}, {command("SAX",5,2,4)}, {command("TYA",9,1,2)}, {command("STA",6,3,5)}, {command("TXS",9,1,2)}, {command("TAS",6,3,5)}, {command("SHY",7,3,5)}, {command("STA",7,3,5)}, {command("SHX",6,3,5)}, {command("SHA",6,3,5)},
{command("LDY",2,2,2)}, {command("LDA",0,2,6)}, {command("LDX",2,2,2)}, {command("LAX",0,2,6)}, {command("LDY",1,2,3)}, {command("LDA",1,2,3)}, {command("LDX",1,2,3)}, {command("LAX",1,2,3)}, {command("TAY",9,1,2)}, {command("LDA",2,2,2)}, {command("TAX",9,1,2)}, {command("LXA",2,2,2)}, {command("LDY",3,3,4)}, {command("LDA",3,3,4)}, {command("LDX",3,3,4)}, {command("LAX",3,3,4)},
{command("BCS",8,2,2)}, {command("LDA",4,2,5)}, {command("JAM",9,1,2)}, {command("LAX",4,2,5)}, {command("LDY",5,2,4)}, {command("LDA",5,2,4)}, {command("LDX",5,2,4)}, {command("LAX",5,2,4)}, {command("CLV",9,1,2)}, {command("LDA",6,3,4)}, {command("TSX",9,1,2)}, {command("LAS",6,3,4)}, {command("LDY",7,3,4)}, {command("LDA",7,3,4)}, {command("LDX",6,3,4)}, {command("LAX",6,3,4)},
{command("CPY",2,2,2)}, {command("CMP",0,2,6)}, {command("NOP",2,2,2)}, {command("DCP",0,2,8)}, {command("CPY",1,2,3)}, {command("CMP",1,2,3)}, {command("DEC",1,2,5)}, {command("DCP",1,2,5)}, {command("INY",9,1,2)}, {command("CMP",2,2,2)}, {command("DEX",9,1,2)}, {command("SBX",2,2,2)}, {command("CPY",3,3,4)}, {command("CMP",3,3,4)}, {command("DEC",3,3,6)}, {command("DCP",3,3,6)},
{command("BNE",8,2,2)}, {command("CMP",4,2,5)}, {command("JAM",9,1,2)}, {command("DCP",4,2,8)}, {command("NOP",5,2,4)}, {command("CMP",5,2,4)}, {command("DEC",5,2,6)}, {command("DCP",5,2,6)}, {command("CLD",9,1,2)}, {command("CMP",6,3,4)}, {command("NOP",9,1,2)}, {command("DCP",6,3,7)}, {command("NOP",7,3,4)}, {command("CMP",7,3,4)}, {command("DEC",7,3,7)}, {command("DCP",7,3,7)},
{command("CPX",2,2,2)}, {command("SBC",0,2,6)}, {command("NOP",2,2,2)}, {command("ISB",0,2,8)}, {command("CPX",1,2,3)}, {command("SBC",1,2,3)}, {command("INC",1,2,5)}, {command("ISB",1,2,5)}, {command("INX",9,1,2)}, {command("SBC",2,2,2)}, {command("NOP",9,1,2)}, {command("SBC",2,2,2)}, {command("CPX",3,3,4)}, {command("SBC",3,3,4)}, {command("INC",3,3,6)}, {command("ISB",3,3,6)},
{command("BEQ",8,2,2)}, {command("SBC",4,2,5)}, {command("JAM",9,1,2)}, {command("ISB",4,2,8)}, {command("NOP",5,2,4)}, {command("SBC",5,2,4)}, {command("INC",5,2,6)}, {command("ISB",5,2,6)}, {command("SED",9,1,2)}, {command("SBC",6,3,4)}, {command("NOP",9,1,2)}, {command("ISB",6,3,7)}, {command("NOP",7,3,4)}, {command("SBC",7,3,4)}, {command("INC",7,3,7)}, {command("ISB",7,3,7)}

};
char addTypeName[][20]= {
{"(zero page,X)"},
{"zero page"},
{"#immediate"},
{"absolute"},
{"(zero page),Y"},
{"zero page,X"},
{"absolute,Y"},

{"absolute,X"},
{"branch"},
{"None"},
{"indirect"}
};
char StatusFlagIndicatorON[][1]={'N','V','-','B','D','I','Z','C'};
char StatusFlagIndicatorOff[][1]={'n','v','-','b','d','i','z','c'};
long long JifClock;
#define ADDR_ZP \
	ax = ReadMem(PC++);
#define ADDR_ZP_X \
	ax = (ReadMem(PC++) + X) & 0xFF; \
	TickBusRead();
#define ADDR_ZP_Y \
	ax = (ReadMem(PC++) + Y) & 0xFF; \
	TickBusRead();
#define ADDR_ABSOLUTE \
	al = ReadMem(PC++); \
	ah = ReadMem(PC++); \
	ax = static_cast<unsigned short>((ah << 8) | al);
#define ADDR_ABSOLUTE_X_RAW \
	al = ReadMem(PC++); \
	ah = ReadMem(PC++); \
	ax = static_cast<unsigned short>(((ah << 8) | al) + X);
#define ADDR_ABSOLUTE_Y_RAW \
	al = ReadMem(PC++); \
	ah = ReadMem(PC++); \
	ax = static_cast<unsigned short>(((ah << 8) | al) + Y);
#define ADDR_ABSOLUTE_X \
	ADDR_ABSOLUTE_X_RAW \
	TickBusRead();
#define ADDR_ABSOLUTE_Y \
	ADDR_ABSOLUTE_Y_RAW \
	TickBusRead();
#define ADDR_ZP_X_INDIRECT \
	al = (ReadMem(PC++) + X) & 0xFF; \
	TickBusRead(); \
	ah = ReadZp(static_cast<unsigned short>((al + 1) & 0xFF)); \
	al = ReadZp(al); \
	ax = static_cast<unsigned short>((ah << 8) | al);
#define ADDR_ZP_Y_INDIRECT_RAW \
	al = ReadMem(PC++); \
	ah = ReadZp(static_cast<unsigned short>((al + 1) & 0xFF)); \
	al = ReadZp(al); \
	ax = static_cast<unsigned short>(((ah << 8) | al) + Y);
#define ADDR_ZP_Y_INDIRECT \
	ADDR_ZP_Y_INDIRECT_RAW \
	TickBusRead();

#define READ_IMMEDIATE \
	m = ReadMem(PC++);
#define READ_ZP \
	ADDR_ZP \
	m = ReadZp(ax);
#define READ_ZP_X \
	ADDR_ZP_X \
	m = ReadZp(ax);
#define READ_ZP_Y \
	ADDR_ZP_Y \
	m = ReadZp(ax);
#define READ_ABSOLUTE \
	ADDR_ABSOLUTE \
	m = ReadMem(ax);
#define READ_ABSOLUTE_X \
	ADDR_ABSOLUTE_X_RAW \
	if ((ax >> 8) != ah) { extraCycles++; TickBusRead(); } \
	m = ReadMem(ax);
#define READ_ABSOLUTE_Y \
	ADDR_ABSOLUTE_Y_RAW \
	if ((ax >> 8) != ah) { extraCycles++; TickBusRead(); } \
	m = ReadMem(ax);
#define READ_ZP_X_INDIRECT \
	ADDR_ZP_X_INDIRECT \
	m = ReadMem(ax);
#define READ_ZP_Y_INDIRECT \
	ADDR_ZP_Y_INDIRECT_RAW \
	if ((ax >> 8) != ah) { extraCycles++; TickBusRead(); } \
	m = ReadMem(ax);

#define SET_NZ(val) \
	SF.N = ((val) & 0x80) ? 1 : 0; \
	SF.Z = ((val) == 0) ? 1 : 0;

#define BRANCH_IF(cond) \
	b = static_cast<signed char>(ReadMem(PC++)); \
	if (cond) { \
		ax = static_cast<unsigned short>(PC + b); \
		extraCycles += ((ax & 0xFF00u) != (PC & 0xFF00u)) ? 2 : 1; \
		PC = ax; \
	}

#define PUSH_BYTE(val) \
	TickBusWrite(); \
	mem64[0x100 + SP--] = static_cast<unsigned char>(val);

#define POP_BYTE(dst) \
	TickBusRead(); \
	SP++; \
	(dst) = mem64[0x100 + SP];

#define OP_ORA \
	A |= m; \
	SET_NZ(A)
#define OP_AND \
	A &= m; \
	SET_NZ(A)
#define OP_EOR \
	A ^= m; \
	SET_NZ(A)
#define OP_BIT \
	d = static_cast<unsigned char>(A & m); \
	SF.N = (m & 0x80) ? 1 : 0; \
	SF.V = (m & 0x40) ? 1 : 0; \
	SF.Z = (d == 0) ? 1 : 0;
#define OP_LDA \
	A = m; \
	SET_NZ(A)
#define OP_LDX \
	X = m; \
	SET_NZ(X)
#define OP_LDY \
	Y = m; \
	SET_NZ(Y)
#define OP_CMP(reg) \
	d = static_cast<unsigned char>((reg) - m); \
	SF.C = ((reg) >= m) ? 1 : 0; \
	SET_NZ(d)
#define OP_ADC \
	if (SF.D) \
	{ \
		cx = bcd_add(A, m); \
		A = static_cast<unsigned char>(cx & 0xFF); \
		SF.C = (cx & 0x0100) ? 1 : 0; \
	} \
	else \
	{ \
		cx = static_cast<short>(A + m + SF.C); \
		d = static_cast<unsigned char>(cx & 0xFF); \
		SF.V = ((A ^ d) & (m ^ d) & 0x80) ? 1 : 0; \
		SF.C = (cx > 255) ? 1 : 0; \
		A = d; \
	} \
	SET_NZ(A)
#define OP_SBC \
	if (SF.D) \
	{ \
		cx = bcd_sub(A, m); \
		A = static_cast<unsigned char>(cx & 0xFF); \
		SF.C = (cx & 0x0100) ? 0 : 1; \
		SF.N = SF.C ? 0 : 1; \
		SF.Z = (A == 0) ? 1 : 0; \
	} \
	else \
	{ \
		cx = static_cast<short>(A - m - (SF.C ? 0 : 1)); \
		d = static_cast<unsigned char>(cx & 0xFF); \
		SF.V = ((A ^ d) & ((255 - m) ^ d) & 0x80) ? 1 : 0; \
		SF.C = (cx >= 0) ? 1 : 0; \
		A = d; \
		SET_NZ(A) \
	}

#define OP_ASL_VAL(val) \
	SF.C = ((val) & 0x80) ? 1 : 0; \
	d = static_cast<unsigned char>(((val) << 1) & 0xFE); \
	SET_NZ(d)
#define OP_ROL_VAL(val) \
	d = static_cast<unsigned char>((((val) << 1) | (SF.C ? 1 : 0)) & 0xFF); \
	SF.C = ((val) & 0x80) ? 1 : 0; \
	SET_NZ(d)
#define OP_LSR_VAL(val) \
	SF.C = ((val) & 0x01) ? 1 : 0; \
	d = static_cast<unsigned char>(((val) >> 1) & 0x7F); \
	SET_NZ(d)
#define OP_ROR_VAL(val) \
	d = static_cast<unsigned char>((((val) >> 1) & 0x7F) | (SF.C ? 0x80 : 0x00)); \
	SF.C = ((val) & 0x01) ? 1 : 0; \
	SET_NZ(d)
#define OP_DEC_VAL(val) \
	d = static_cast<unsigned char>(((val) - 1) & 0xFF); \
	SET_NZ(d)
#define OP_INC_VAL(val) \
	d = static_cast<unsigned char>(((val) + 1) & 0xFF); \
	SET_NZ(d)

#define RMW_ZP(OP_MACRO) \
	m = ReadZp(ax); \
	TickBusWrite(); \
	OP_MACRO(m) \
	WriteZp(ax, d);
#define RMW_MEM(OP_MACRO) \
	m = ReadMem(ax); \
	WriteVicRmwDummy(ax, m); \
	OP_MACRO(m) \
	WriteMem(ax, d);

#define OP_LAX \
	A = m; \
	X = m; \
	SET_NZ(A)
#define OP_ANC \
	A &= m; \
	SET_NZ(A) \
	SF.C = SF.N;
#define OP_ALR \
	A &= m; \
	OP_LSR_VAL(A) \
	A = d;
#define OP_ARR \
	d = static_cast<unsigned char>(A & m); \
	A = static_cast<unsigned char>(((d >> 1) & 0x7F) | (SF.C ? 0x80 : 0x00)); \
	if (SF.D) \
	{ \
		SF.N = SF.C ? 1 : 0; \
		SF.Z = (A == 0) ? 1 : 0; \
		SF.V = ((d ^ A) & 0x40) ? 1 : 0; \
		if (((d & 0x0F) + (d & 0x01)) > 5) \
		{ \
			A = static_cast<unsigned char>((A & 0xF0) | ((A + 6) & 0x0F)); \
		} \
		if (((d & 0xF0) + (d & 0x10)) > 0x50) \
		{ \
			A = static_cast<unsigned char>((A + 0x60) & 0xFF); \
			SF.C = 1; \
		} \
		else \
		{ \
			SF.C = 0; \
		} \
	} \
	else \
	{ \
		SET_NZ(A) \
		SF.C = (A & 0x40) ? 1 : 0; \
		SF.V = (((A >> 6) ^ (A >> 5)) & 0x01) ? 1 : 0; \
	}
#define OP_SBX \
	d = static_cast<unsigned char>(A & X); \
	SF.C = (d >= m) ? 1 : 0; \
	X = static_cast<unsigned char>(d - m); \
	SET_NZ(X)
#define OP_LAS \
	d = static_cast<unsigned char>(m & SP); \
	A = d; \
	X = d; \
	SP = d; \
	SET_NZ(d)
#define OP_ANE \
	A = static_cast<unsigned char>((A | 0xEE) & X & m); \
	SET_NZ(A)
#define OP_LXA \
	d = static_cast<unsigned char>((A | 0xEE) & m); \
	A = d; \
	X = d; \
	SET_NZ(d)
#define OP_JAM \
	PC--; \
	if (mainform != nullptr) mainform->Output(AppHost::FormatPrintf("JAM opcode 0x%0.2X at PC=$%0.4X", ci, PC)); \
	BreakNow = true;

//    Function mEmulator::mEmulator
//    Function Purpose: Initializes CPU, memory arrays, video standard defaults, CIA/VIC I/O defaults, and binds the global Vic2 register pointer
mEmulator::mEmulator()
{
	Running = false;
	Stop = false;
	TotalCycles = 0;
	LastInstructionCycles = 0;
	CycleResetEpoch = 0;
	ThrottleEnabled = true;
	VicBadlineEnable = false;
	VideoMode = VideoStandard::PAL;
	VicLinesPerFrame = VIC_LINES_PER_FRAME;
	VicCyclesPerLine = VIC_CYCLES_PER_LINE;
	Phi2Hz = C64_PAL_PHI2_HZ;
	BusCycleActive = false;
	CyclesUsedThisInstr = 0;
	PendingPeriphCycles = 0;
	IrqSampledBeforeLastTick = false;
	std::memset(mem64, 0, sizeof(mem64));
	std::memset(basicRom, 0, sizeof(basicRom));
	std::memset(kernalRom, 0, sizeof(kernalRom));
	std::memset(ioMem, 0, sizeof(ioMem));
	std::memset(font, 0, sizeof(font));
	BasicRomLoaded = false;
	KernalRomLoaded = false;

	ResetCpuPort();
	PortPotX[0] = 0xFF;
	PortPotX[1] = 0xFF;
	PortPotY[0] = 0xFF;
	PortPotY[1] = 0xFF;

	ioMem[0xC00] = 0xFF;
	ioMem[0xC01] = 0xFF;
	ioMem[0xC04] = 0xFF;
	ioMem[0xC05] = 0xFF;
	ioMem[0xC06] = 0xFF;
	ioMem[0xC07] = 0xFF;
	ioMem[0xC0B] = 0x01;

	ioMem[0xD00] = 0xFF;
	ioMem[0xD01] = 0xFF;
	ioMem[0xD04] = 0xFF;
	ioMem[0xD05] = 0xFF;
	ioMem[0xD06] = 0xFF;
	ioMem[0xD07] = 0xFF;
	ioMem[0xD0B] = 0x01;

	ResetVicState();
	Vic2 = reinterpret_cast<mVic2 *>(&ioMem[0x000]);
}

//    Function mEmulator::~mEmulator
//    Function Purpose: Stops SID audio output when the emulator instance is destroyed
mEmulator::~mEmulator()
{
	Sid.StopAudio();
}

//    Function mEmulator::ResetCpuPort
//    Function Purpose: Clears the 6510 on-chip I/O port DDR ($0000) and data ($0001) registers to zero
void mEmulator::ResetCpuPort()
{
	CpuPortDdr = 0x00;
	CpuPortData = 0x00;
}

//    Function mEmulator::ReadCpuPort
//    Function Purpose: Computes the effective 6510 port value ($0001) by combining output bits and external input lines (including datasette sense)
//    Function Output: 8-bit effective value of CPU port $0001
unsigned char mEmulator::ReadCpuPort() const
{
	const unsigned char inBits = static_cast<unsigned char>(Datasette.IsSenseLow() ? 0x07u : 0x17u);
	return static_cast<unsigned char>((CpuPortData & CpuPortDdr) | (static_cast<unsigned char>(~CpuPortDdr) & inBits));
}

//    Function mEmulator::IsUltimaxMode
//    Function Purpose: Reports whether an attached cartridge currently forces Ultimax memory banking
//    Function Output: true when Ultimax mode is active
bool mEmulator::IsUltimaxMode() const
{
	return Cart.IsUltimax();
}

//    Function mEmulator::IsBasicRomMapped
//    Function Purpose: Determines whether the BASIC ROM ($A000-$BFFF) is currently visible to the CPU
//    Function Output: true when BASIC ROM is loaded and mapped by port/cartridge state
bool mEmulator::IsBasicRomMapped() const
{
	const unsigned char p = ReadCpuPort();
	return BasicRomLoaded && !Cart.IsUltimax() && Cart.GetGame() && ((p & 0x03u) == 0x03u);
}

//    Function mEmulator::IsKernalRomMapped
//    Function Purpose: Determines whether the KERNAL ROM ($E000-$FFFF) is currently visible to the CPU
//    Function Output: true when KERNAL ROM is loaded and mapped by port/cartridge state
bool mEmulator::IsKernalRomMapped() const
{
	return KernalRomLoaded && !Cart.IsUltimax() && ((ReadCpuPort() & 0x02u) != 0);
}

//    Function mEmulator::IsIoMapped
//    Function Purpose: Determines whether the I/O region ($D000-$DFFF) is currently mapped into the CPU address space
//    Function Output: true when I/O registers are visible instead of RAM or character ROM
bool mEmulator::IsIoMapped() const
{
	if (Cart.IsUltimax())
	{
		return true;
	}
	const unsigned char p = ReadCpuPort();
	return ((p & 0x03u) != 0) && ((p & 0x04u) != 0);
}

//    Function mEmulator::IsCharRomMapped
//    Function Purpose: Determines whether the character generator ROM ($D000-$DFFF) is currently mapped into the CPU address space
//    Function Output: true when character ROM is visible to the CPU
bool mEmulator::IsCharRomMapped() const
{
	if (Cart.IsUltimax())
	{
		return false;
	}
	const unsigned char p = ReadCpuPort();
	return ((p & 0x03u) != 0) && ((p & 0x04u) == 0);
}

//    Function mEmulator::SetPortPots
//    Function Purpose: Updates the simulated paddle potentiometer values (POTX/POTY) for control port 1 or 2
//    Function Inputs: portIndex - control port index (0 or 1); potX - X paddle reading; potY - Y paddle reading
//    Error handling: Ignores requests with portIndex outside {0, 1}
void mEmulator::SetPortPots(int portIndex, unsigned char potX, unsigned char potY)
{
	if (portIndex == 0 || portIndex == 1)
	{
		PortPotX[portIndex] = potX;
		PortPotY[portIndex] = potY;
	}
}

//    Function mEmulator::ReadZp
//    Function Purpose: Performs a single zero-page CPU read cycle, handling 6510 port registers $0000/$0001
//    Function Inputs: addr - zero-page address
//    Function Output: Byte read from zero page
unsigned char mEmulator::ReadZp(unsigned short addr)
{
	WaitBusRead();
	unsigned char res = 0;
	if (addr == 0x0000u)
	{
		res = CpuPortDdr;
	}
	else if (addr == 0x0001u)
	{
		res = ReadCpuPort();
	}
	else
	{
		res = mem64[addr];
	}
	FinishBusCycle();
	return res;
}

//    Function mEmulator::WriteZp
//    Function Purpose: Performs a single zero-page CPU write cycle, updating 6510 port registers $0000/$0001 and datasette motor state
//    Function Inputs: addr - zero-page address; val - byte to write
void mEmulator::WriteZp(unsigned short addr, unsigned char val)
{
	WaitBusWrite();
	if (addr == 0x0000u)
	{
		CpuPortDdr = val;
		Datasette.SetMotorOn(((CpuPortDdr & 0x20u) != 0) && ((CpuPortData & 0x20u) == 0));
	}
	else if (addr == 0x0001u)
	{
		CpuPortData = val;
		Datasette.SetMotorOn(((CpuPortDdr & 0x20u) != 0) && ((CpuPortData & 0x20u) == 0));
	}
	else
	{
		mem64[addr] = val;
	}
	FinishBusCycle();
}

//    Function mEmulator::ResetCycleState
//    Function Purpose: Resets cycle counters, jiffy clock, pending peripheral cycles, and increments CycleResetEpoch to re-anchor pacing
void mEmulator::ResetCycleState()
{
	TotalCycles = 0;
	LastInstructionCycles = 0;
	JifClock = 0;
	PendingPeriphCycles = 0;
	IrqSampledBeforeLastTick = false;
	CycleResetEpoch++;
}

//    Function mEmulator::SetVideoStandard
//    Function Purpose: Switches the emulator, VIC-II, screen window, SID, and CIAs between PAL and NTSC timing parameters
//    Function Inputs: mode - target VideoStandard (PAL or NTSC)
//    Error handling: Null-checks screen window and CIA pointers and clamps raster/cycle counters if out of range for the new standard
void mEmulator::SetVideoStandard(VideoStandard mode)
{
	VideoMode = mode;
	if (mode == VideoStandard::NTSC)
	{
		VicLinesPerFrame = VIC_NTSC_LINES_PER_FRAME;
		VicCyclesPerLine = VIC_NTSC_CYCLES_PER_LINE;
		Phi2Hz = C64_NTSC_PHI2_HZ;
	}
	else
	{
		VicLinesPerFrame = VIC_LINES_PER_FRAME;
		VicCyclesPerLine = VIC_CYCLES_PER_LINE;
		Phi2Hz = C64_PAL_PHI2_HZ;
	}
	if (frmm64Screeen != nullptr)
	{
		frmm64Screeen->SetVideoStandard(mode);
	}
	if (VicRasterLine >= static_cast<unsigned short>(VicLinesPerFrame))
	{
		VicRasterLine = 0;
		SyncVicRasterRegs();
	}
	if (VicState.Cycle > VicCyclesPerLine)
	{
		VicState.Cycle = 1;
	}
	Sid.SetClockHz(Phi2Hz);
	if (cia1 != nullptr)
	{
		cia1->SetPhi2Hz(Phi2Hz);
	}
	if (cia2 != nullptr)
	{
		cia2->SetPhi2Hz(Phi2Hz);
	}
	CycleResetEpoch++;
}

//    Function mEmulator::TickOnePhi2Cycle
//    Function Purpose: Samples pending IRQ state, advances VIC-II by one PHI2 cycle, and accumulates one pending peripheral cycle
void mEmulator::TickOnePhi2Cycle()
{
	IrqSampledBeforeLastTick =
		((cia1 != nullptr && cia1->IsIRQAsserted()) || IsVicIRQAsserted());
	VicStepOneCycle(this);
	TotalCycles++;
	JifClock = static_cast<long long>(TotalCycles);
	PendingPeriphCycles++;
}

//    Function mEmulator::FlushPeripherals
//    Function Purpose: Dispatches accumulated PHI2 cycles to CIA1, CIA2, datasette, cartridge, hardware 1541, and SID
//    Error handling: Returns immediately if PendingPeriphCycles <= 0 and null-checks CIA pointers
void mEmulator::FlushPeripherals()
{
	const int cyc = PendingPeriphCycles;
	if (cyc <= 0)
	{
		return;
	}
	PendingPeriphCycles = 0;
	if (cia1 != nullptr)
	{
		cia1->ClockCycles(static_cast<unsigned int>(cyc));
	}
	if (cia2 != nullptr)
	{
		cia2->ClockCycles(static_cast<unsigned int>(cyc));
	}
	if (Datasette.Clock(cyc) && cia1 != nullptr)
	{
		cia1->TriggerFlagPin();
	}
	if (Cart.IsActive())
	{
		Cart.Clock(cyc);
	}
	if (Hw1541.IsActive())
	{
		Hw1541.Clock(cyc);
	}
	Sid.Clock(cyc);
}

//    Function mEmulator::WaitBusRead
//    Function Purpose: Stalls the CPU read bus cycle while the VIC-II asserts BA low to steal cycles
void mEmulator::WaitBusRead()
{
	if (!BusCycleActive)
	{
		return;
	}
	while (VicIsStealingCycle(this))
	{
		TickOnePhi2Cycle();
	}
}

//    Function mEmulator::WaitBusWrite
//    Function Purpose: Stalls the CPU write bus cycle while the VIC-II is actively blocking CPU writes (AEC low)
void mEmulator::WaitBusWrite()
{
	if (!BusCycleActive)
	{
		return;
	}
	while (VicIsStallingWrite(this))
	{
		TickOnePhi2Cycle();
	}
}

//    Function mEmulator::FinishBusCycle
//    Function Purpose: Completes an active CPU bus cycle by ticking one PHI2 cycle and incrementing CyclesUsedThisInstr
void mEmulator::FinishBusCycle()
{
	if (!BusCycleActive)
	{
		return;
	}
	TickOnePhi2Cycle();
	CyclesUsedThisInstr++;
}

//    Function mEmulator::TickBusRead
//    Function Purpose: Executes a complete dummy/internal bus read cycle with VIC-II BA stalling
void mEmulator::TickBusRead()
{
	WaitBusRead();
	FinishBusCycle();
}

//    Function mEmulator::TickBusWrite
//    Function Purpose: Executes a complete dummy/internal bus write cycle with VIC-II AEC stalling
void mEmulator::TickBusWrite()
{
	WaitBusWrite();
	FinishBusCycle();
}

//    Function mEmulator::AdvanceCpuCycles
//    Function Purpose: Consumes the specified number of remaining CPU cycles (respecting VIC-II cycle stealing) and flushes peripherals
//    Function Inputs: cycles - number of CPU cycles to advance
//    Error handling: Returns immediately if cycles <= 0
void mEmulator::AdvanceCpuCycles(int cycles)
{
	if (cycles <= 0)
	{
		return;
	}
	for (int i = 0; i < cycles; i++)
	{
		while (VicIsStealingCycle(this))
		{
			TickOnePhi2Cycle();
		}
		TickOnePhi2Cycle();
	}
	FlushPeripherals();
}

//    Function mEmulator::ResetVicState
//    Function Purpose: Resets VIC-II, SID, cartridge, datasette, hardware 1541, cycle state, and restores power-on I/O and color RAM defaults
void mEmulator::ResetVicState()
{
	VicRasterLine = 0;
	VicCycleAccum = 0;
	VicBadlineEnable = false;

	VicRasterCompare = 0;
	VicIrqFlags = 0;
	VicIrqEnable = 0;
	VicResetInternalState(this);
	Sid.Reset();
	Cart.Reset();
	Datasette.Reset();
	if (Hw1541.IsActive())
	{
		Hw1541.Reset();
	}
	for (int reg = 0; reg < 0x20; reg++)
	{
		ioMem[0x400 + reg] = 0x00;
	}
	ResetCycleState();

	for (int reg = 0; reg <= 0x2E; reg++)
	{
		ioMem[reg] = 0x00;
	}
	for (int reg = 0x2F; reg <= 0x3F; reg++)
	{
		ioMem[reg] = 0xFF;
	}

	ioMem[0x11] = 0x1B;
	ioMem[0x12] = 0x00;
	ioMem[0x16] = 0xC8;
	ioMem[0x18] = 0x15;
	ioMem[0x19] = VIC_IRQ_UNUSED_MASK;
	ioMem[0x1A] = VIC_IRQ_ENABLE_UNUSED_MASK;
	ioMem[0x1E] = 0x00;
	ioMem[0x1F] = 0x00;
	ioMem[0x20] = 0xFE;
	ioMem[0x21] = 0xF6;
	for (int reg = 0x22; reg <= 0x2E; reg++)
	{
		ioMem[reg] = 0xF0;
	}
	for (int i = 0; i < 0x0400; i++)
	{
		ioMem[0x800 + i] = 0x0E;
	}
}

//    Function mEmulator::SyncVicRasterRegs
//    Function Purpose: Mirrors the current 9-bit VicRasterLine into $D012 (low byte) and bit 7 of $D011 (high bit)
void mEmulator::SyncVicRasterRegs()
{
	ioMem[0x12] = static_cast<unsigned char>(VicRasterLine & 0xFFu);
	ioMem[0x11] = static_cast<unsigned char>(
		(ioMem[0x11] & 0x7Fu) | ((VicRasterLine >= 256u) ? 0x80u : 0x00u));
}

//    Function mEmulator::SyncVicIrqReg
//    Function Purpose: Updates the VIC-II interrupt status register ($D019) including unused bits and master IRQ bit 7
void mEmulator::SyncVicIrqReg()
{
	const unsigned char active =
		((VicIrqFlags & VicIrqEnable & 0x0Fu) != 0) ? VIC_IRQ_ANY : 0x00u;
	ioMem[0x19] = static_cast<unsigned char>(
		(VicIrqFlags & 0x0Fu) | VIC_IRQ_UNUSED_MASK | active);
}

//    Function mEmulator::RaiseVicIRQ
//    Function Purpose: Sets one or more VIC-II interrupt flag bits and updates $D019
//    Function Inputs: bitMask - bitmask of VIC_IRQ_* flags to latch
void mEmulator::RaiseVicIRQ(unsigned char bitMask)
{
	VicIrqFlags |= static_cast<unsigned char>(bitMask & 0x0Fu);
	SyncVicIrqReg();
}

//    Function mEmulator::IsVicIRQAsserted
//    Function Purpose: Checks whether any latched VIC-II interrupt flag is also enabled in $D01A
//    Function Output: true if the VIC-II IRQ line is asserted
bool mEmulator::IsVicIRQAsserted() const
{
	return (VicIrqFlags & VicIrqEnable & 0x0Fu) != 0;
}

//    Function mEmulator::WriteVicRmwDummy
//    Function Purpose: Emulates the 6502 read-modify-write dummy write cycle to VIC-II registers when I/O is mapped
//    Function Inputs: addr - target address of the RMW instruction; oldVal - original value read before modification
void mEmulator::WriteVicRmwDummy(unsigned short addr, unsigned char oldVal)
{
	WaitBusWrite();
	if ((addr & 0xFC00u) == 0xD000u && IsIoMapped())
	{
		WriteMemRaw(addr, oldVal);
	}
	FinishBusCycle();
}

//    Function mEmulator::StepVicCycles
//    Function Purpose: Steps the VIC-II directly by a fixed number of PHI2 cycles
//    Function Inputs: cycles - number of cycles to step
void mEmulator::StepVicCycles(int cycles)
{
	for (int i = 0; i < cycles; i++)
	{
		VicStepOneCycle(this);
	}
}

//    Function mEmulator::PeekMem
//    Function Purpose: Reads the C64 64KB memory map without side effects (no bus timing ticks, flag clears, or peripheral flushes)
//    Function Inputs: addr - 16-bit CPU address to inspect
//    Function Output: Value currently mapped at addr (RAM, ROM, cartridge, or I/O register)
unsigned char mEmulator::PeekMem(unsigned short addr) const
{
	if (addr == 0x0000u)
	{
		return CpuPortDdr;
	}
	if (addr == 0x0001u)
	{
		return ReadCpuPort();
	}
	if (IsUltimaxMode())
	{
		if (addr < 0x1000u)
		{
			return mem64[addr];
		}
		if (addr >= 0x8000u && addr <= 0x9FFFu)
		{
			return Cart.ReadRomL(addr);
		}
		if (addr >= 0xE000u)
		{
			return Cart.ReadRomH(addr);
		}
		if (addr < 0xD000u)
		{
			return 0xFFu;
		}
	}
	else
	{
		const unsigned char port = ReadCpuPort();
		const bool loram = (port & 0x01u) != 0;
		const bool hiram = (port & 0x02u) != 0;
		const bool exrom = Cart.GetExrom();
		const bool game = Cart.GetGame();

		if (addr >= 0x8000u && addr <= 0x9FFFu)
		{
			return (!exrom && loram && hiram) ? Cart.ReadRomL(addr) : mem64[addr];
		}
		if (addr >= 0xA000u && addr <= 0xBFFFu)
		{
			if (!exrom && !game && hiram)
			{
				return Cart.ReadRomH(addr);
			}
			if (loram && hiram && game && BasicRomLoaded)
			{
				return basicRom[addr - 0xA000u];
			}
			return mem64[addr];
		}
		if (addr >= 0xE000u)
		{
			return (hiram && KernalRomLoaded) ? kernalRom[addr - 0xE000u] : mem64[addr];
		}
	}
	if (addr >= 0xD000u && addr <= 0xDFFFu)
	{
		if (IsIoMapped())
		{
			if (addr < 0xD400u)
			{
				const unsigned char reg = static_cast<unsigned char>(addr & 0x3Fu);
				if (reg == 0x11u)
				{
					return static_cast<unsigned char>(
						(ioMem[0x11] & 0x7Fu) | ((VicRasterLine >= 256u) ? 0x80u : 0x00u));
				}
				if (reg == 0x12u)
				{
					return static_cast<unsigned char>(VicRasterLine & 0xFFu);
				}
				if (reg == 0x16u)
				{
					return static_cast<unsigned char>(ioMem[0x16] | VIC_CR2_UNUSED_MASK);
				}
				if (reg == 0x18u)
				{
					return static_cast<unsigned char>(ioMem[0x18] | 0x01u);
				}
				if (reg == 0x19u)
				{
					const unsigned char active =
						((VicIrqFlags & VicIrqEnable & 0x0Fu) != 0) ? VIC_IRQ_ANY : 0x00u;
					return static_cast<unsigned char>(
						(VicIrqFlags & 0x0Fu) | VIC_IRQ_UNUSED_MASK | active);
				}
				if (reg == 0x1Au)
				{
					return static_cast<unsigned char>(
						(VicIrqEnable & 0x0Fu) | VIC_IRQ_ENABLE_UNUSED_MASK);
				}
				if (reg >= 0x20u && reg <= 0x2Eu)
				{
					return static_cast<unsigned char>((ioMem[reg] & 0x0Fu) | 0xF0u);
				}
				if (reg >= 0x2Fu)
				{
					return 0xFFu;
				}
				return ioMem[reg];
			}
			if (addr < 0xD800u)
			{
				const unsigned char sidReg = static_cast<unsigned char>(addr & 0x1Fu);
				const unsigned char sel = ioMem[0xC00] & 0xC0u;
				unsigned char potX = 0xFFu;
				unsigned char potY = 0xFFu;
				if (sel == 0x40u)
				{
					potX = PortPotX[0];
					potY = PortPotY[0];
				}
				else if (sel == 0x80u)
				{
					potX = PortPotX[1];
					potY = PortPotY[1];
				}
				return Sid.PeekRegister(sidReg, potX, potY);
			}
			if (addr < 0xDC00u)
			{
				return static_cast<unsigned char>((ioMem[0x800u + (addr & 0x03FFu)] & 0x0Fu) | (VicState.LastBusByte & 0xF0u));
			}
			if (addr < 0xDD00u)
			{
				return ioMem[0xC00u + (addr & 0x0Fu)];
			}
			if (addr < 0xDE00u)
			{
				return ioMem[0xD00u + (addr & 0x0Fu)];
			}
			if (addr < 0xDF00u)
			{
				return Cart.PeekIO1(addr);
			}
			return Cart.PeekIO2(addr);
		}
		if (IsCharRomMapped())
		{
			return font[addr - 0xD000u];
		}
		return mem64[addr];
	}
	return mem64[addr];
}

//    Function mEmulator::ReadMem
//    Function Purpose: Performs a timed CPU memory read with full side effects (VIC collision clear, peripheral flushing, CIA/SID/cartridge reads)
//    Function Inputs: addr - 16-bit CPU address to read
//    Function Output: Byte returned onto the CPU data bus
unsigned char mEmulator::ReadMem(unsigned short addr)
{
	WaitBusRead();
	unsigned char res = 0;
	if (addr >= 0xD000u && addr <= 0xDFFFu && IsIoMapped())
	{
		if (addr < 0xD400u)
		{
			const unsigned char reg = static_cast<unsigned char>(addr & 0x3Fu);
			if (reg == 0x1Eu)
			{
				res = ioMem[0x1E];
				ioMem[0x1E] = 0;
			}
			else if (reg == 0x1Fu)
			{
				res = ioMem[0x1F];
				ioMem[0x1F] = 0;
			}
			else if (reg == 0x19u)
			{
				SyncVicIrqReg();
				res = ioMem[0x19];
			}
			else
			{
				res = PeekMem(addr);
			}
		}
		else if (addr < 0xD800u)
		{
			FlushPeripherals();
			const unsigned char sidReg = static_cast<unsigned char>(addr & 0x1Fu);
			const unsigned char sel = ioMem[0xC00] & 0xC0u;
			unsigned char potX = 0xFFu;
			unsigned char potY = 0xFFu;
			if (sel == 0x40u)
			{
				potX = PortPotX[0];
				potY = PortPotY[0];
			}
			else if (sel == 0x80u)
			{
				potX = PortPotX[1];
				potY = PortPotY[1];
			}
			res = Sid.ReadRegister(sidReg, potX, potY);
		}
		else if (addr >= 0xDC00u && addr < 0xDD00u)
		{
			FlushPeripherals();
			if (cia1 != nullptr)
			{
				const unsigned char v = cia1->ReadRegister(static_cast<unsigned char>(addr & 0x0Fu));
				ioMem[0xC00u + (addr & 0x0Fu)] = v;
				res = v;
			}
			else
			{
				res = ioMem[0xC00u + (addr & 0x0Fu)];
			}
		}
		else if (addr >= 0xDD00u && addr < 0xDE00u)
		{
			FlushPeripherals();
			if (cia2 != nullptr)
			{
				const unsigned char v = cia2->ReadRegister(static_cast<unsigned char>(addr & 0x0Fu));
				ioMem[0xD00u + (addr & 0x0Fu)] = v;
				res = v;
			}
			else
			{
				res = ioMem[0xD00u + (addr & 0x0Fu)];
			}
		}
		else if (addr >= 0xDE00u && addr < 0xDF00u)
		{
			FlushPeripherals();
			res = Cart.ReadIO1(addr);
		}
		else if (addr >= 0xDF00u)
		{
			FlushPeripherals();
			res = Cart.ReadIO2(addr);
		}
		else
		{
			res = PeekMem(addr);
		}
	}
	else
	{
		res = PeekMem(addr);
	}
	FinishBusCycle();
	return res;
}

//    Function mEmulator::WriteMem
//    Function Purpose: Performs a timed CPU memory write cycle with VIC-II AEC stalling
//    Function Inputs: addr - 16-bit CPU address to write; val - byte to write
void mEmulator::WriteMem(unsigned short addr, unsigned char val)
{
	WaitBusWrite();
	WriteMemRaw(addr, val);
	FinishBusCycle();
}

//    Function mEmulator::WriteMemRaw
//    Function Purpose: Applies a CPU write directly to CPU port, RAM, color RAM, or I/O device registers without advancing bus timing
//    Function Inputs: addr - 16-bit CPU address; val - byte to store
void mEmulator::WriteMemRaw(unsigned short addr, unsigned char val)
{
	if (addr == 0x0000u)
	{
		CpuPortDdr = val;
		Datasette.SetMotorOn(((CpuPortDdr & 0x20u) != 0) && ((CpuPortData & 0x20u) == 0));
		return;
	}
	if (addr == 0x0001u)
	{
		CpuPortData = val;
		Datasette.SetMotorOn(((CpuPortDdr & 0x20u) != 0) && ((CpuPortData & 0x20u) == 0));
		return;
	}
	if (IsUltimaxMode() && addr >= 0x1000u && (addr < 0xD000u || addr >= 0xE000u))
	{
		return;
	}
	if (addr >= 0xD000u && addr <= 0xDFFFu && IsIoMapped())
	{
		if (addr >= 0xD400u)
		{
			FlushPeripherals();
		}
		if (addr < 0xD400u)
		{
			const unsigned char reg = static_cast<unsigned char>(addr & 0x3Fu);
			if (reg == 0x11u)
			{
				const unsigned short oldCompare = VicRasterCompare;
				VicRasterCompare = static_cast<unsigned short>(
					(VicRasterCompare & 0x00FFu) | ((val & 0x80u) ? 0x0100u : 0x0000u));
				ioMem[0x11] = static_cast<unsigned char>((ioMem[0x11] & 0x80u) | (val & 0x7Fu));
				if (oldCompare != VicRasterCompare && VicRasterLine == VicRasterCompare &&
				    !(VicState.Cycle == 1 || (VicRasterLine == 0 && VicState.Cycle == 2)))
				{
					RaiseVicIRQ(VIC_IRQ_RASTER);
				}
				VicOnWriteCR1(this, val);
				return;
			}
			if (reg == 0x12u)
			{
				const unsigned short oldCompare = VicRasterCompare;
				VicRasterCompare = static_cast<unsigned short>((VicRasterCompare & 0x0100u) | val);
				if (oldCompare != VicRasterCompare && VicRasterLine == VicRasterCompare &&
				    !(VicState.Cycle == 1 || (VicRasterLine == 0 && VicState.Cycle == 2)))
				{
					RaiseVicIRQ(VIC_IRQ_RASTER);
				}
				return;
			}
			if (reg == 0x13u || reg == 0x14u || reg == 0x1Eu || reg == 0x1Fu || reg >= 0x2Fu)
			{
				return;
			}
			if (reg == 0x16u)
			{
				ioMem[0x16] = static_cast<unsigned char>(val | VIC_CR2_UNUSED_MASK);
				return;
			}
			if (reg == 0x17u)
			{
				ioMem[0x17] = val;
				VicOnWriteSpriteExpandY(this, val);
				return;
			}
			if (reg == 0x18u)
			{
				ioMem[0x18] = static_cast<unsigned char>(val | 0x01u);
				return;
			}
			if (reg == 0x19u)
			{
				VicIrqFlags &= static_cast<unsigned char>(~(val & 0x0Fu));
				SyncVicIrqReg();
				return;
			}
			if (reg == 0x1Au)
			{
				VicIrqEnable = static_cast<unsigned char>(val & 0x0Fu);
				ioMem[0x1A] = static_cast<unsigned char>(VicIrqEnable | VIC_IRQ_ENABLE_UNUSED_MASK);
				SyncVicIrqReg();
				return;
			}
			if (reg >= 0x20u && reg <= 0x2Eu)
			{
				ioMem[reg] = static_cast<unsigned char>((val & 0x0Fu) | 0xF0u);
				return;
			}
			ioMem[reg] = val;
			return;
		}
		if (addr < 0xD800u)
		{
			const unsigned char sidReg = static_cast<unsigned char>(addr & 0x1Fu);
			ioMem[0x400u + sidReg] = val;
			Sid.WriteRegister(sidReg, val);
			return;
		}
		if (addr < 0xDC00u)
		{
			ioMem[0x800u + (addr & 0x03FFu)] = static_cast<unsigned char>(val & 0x0Fu);
			return;
		}
		if (addr < 0xDD00u)
		{
			ioMem[0xC00u + (addr & 0x0Fu)] = val;
			if (cia1 != nullptr)
			{
				cia1->WriteRegister(static_cast<unsigned char>(addr & 0x0F), val);
			}
			return;
		}
		if (addr < 0xDE00u)
		{
			ioMem[0xD00u + (addr & 0x0Fu)] = val;
			if (cia2 != nullptr)
			{
				cia2->WriteRegister(static_cast<unsigned char>(addr & 0x0F), val);
			}
			return;
		}
		if (addr < 0xDF00u)
		{
			Cart.WriteIO1(addr, val);
			return;
		}
		Cart.WriteIO2(addr, val);
		return;
	}
	mem64[addr] = val;
}
//    Function mEmulator::Disassemble
//    Function Purpose: Disassembles a single instruction at the address formed by low/high bytes
//    Function Inputs: al - low byte of address; ah - high byte of address
void mEmulator::Disassemble(unsigned char al,unsigned char ah)
{
	DisassembleLine(ah*256+al);
}

//    Function BinToString
//    Function Purpose: Formats the lower len bits of an integer into a null-terminated binary ASCII string
//    Function Inputs: b - integer value to convert; len - number of bits to emit
//    Function Output: S - destination buffer receiving the null-terminated binary string
void BinToString(char *S,int b,int len)
{
  //  int v=b;
	char c;
	int p=1;
	for (int i =0 ; i <len; i++)
	{
		c = (b&p)?'1':'0';
		S[len-i-1]=c;
		p = p*2;
	}
	S[len]=0;
}
//    Function mEmulator::MonitorLine
//    Function Purpose: Formats a hex and printable ASCII memory dump line and appends it to the main debug note output
//    Function Inputs: pc - starting address; linelen - number of bytes to dump
//    Error handling: Returns immediately if mainform is null
void mEmulator::MonitorLine(unsigned short pc,int linelen)
{
	if (mainform == nullptr)
	{
		return;
	}
	std::string M = AppHost::FormatPrintf("%0.4X", pc);
	std::string D;
	std::string C;
	for (int i = 0; i < linelen; i++)
	{
		const unsigned char v = PeekMem(static_cast<unsigned short>(pc + i));
		D += AppHost::FormatPrintf("%0.2X ", v);
		char c = static_cast<char>(v);
		if (c < 0x20 || c >= 0x7F) c = '.';
		C.push_back(c);
		C.push_back(' ');
	}
	std::string S = AppHost::FormatPrintf("%s %s %s", M.c_str(), D.c_str(), C.c_str());
	mainform->OutputNote(S);
}
//    Function mEmulator::MonitorStack
//    Function Purpose: Clears the note panel and dumps 256 bytes starting at the configured dump location
//    Error handling: Returns immediately if mainform is null
void mEmulator::MonitorStack()
{
	if (mainform == nullptr)
	{
		return;
	}
	unsigned short m = mainform->GetDumpLocation();
	mainform->ClearNoteOutput();
	for (int i = 0; i < 256; i+=16)
	{
	  MonitorLine(static_cast<unsigned short>(m+i),16);
	}

}
//    Function mEmulator::DumpMemory
//    Function Purpose: Dumps count bytes of memory in 16-byte rows starting at memstart to the note panel
//    Function Inputs: memstart - starting 16-bit address; count - total byte count to display
void mEmulator::DumpMemory(unsigned short memstart,int count)

{
	for (int i = 0; i < count; i+=16)
	{
	  MonitorLine(static_cast<unsigned short>(memstart+i),16);
	}
}
//    Function mEmulator::Disassemble
//    Function Purpose: Disassembles instructions starting at pc until at least 1024 bytes have been decoded
//    Function Inputs: pc - starting 16-bit address
void mEmulator::Disassemble(unsigned short pc)
{
	int len=0;
	for (int ii=0; len < 1024; ii++)
	{
		len+=DisassembleLine(static_cast<unsigned short>(pc+len));
	}
}
//    Function mEmulator::DisassembleLine
//    Function Purpose: Decodes and prints one 6502 instruction with addressing syntax and X/Y/A registers to the disassembly window
//    Function Inputs: pc - 16-bit address of the instruction
//    Function Output: Instruction length in bytes
//    Error handling: Null-checks frmDisassemble before showing or outputting text
int mEmulator::DisassembleLine(unsigned short pc)
{
	std::string M,D,S,L;
	char pre[10];
	char post[10];
	char cmd[10];
	unsigned char ci,c2,c3;
	signed char b;
	unsigned short br;
	int len;
	ci = PeekMem(pc);
	c2 = PeekMem(static_cast<unsigned short>(pc + 1));
	c3 = PeekMem(static_cast<unsigned short>(pc + 2));
	strcpy(pre,"");
	strcpy(post,"");
	strcpy(cmd,cmdlist[ci].cmd);
	len=cmdlist[ci].len;
	if (frmDisassemble != nullptr)
	{
		frmDisassemble->Show();
	}
	switch (cmdlist[ci].AddressType)
	{
		case ZeropageX:
			strcpy(post,",X");
			break;
		case ZeropageidX:    // for ldx/stx/sax/lax ZP,Y becomes ,Y
			if (ci==0x86 || ci==0x96 || ci==0x97 || ci==0xB6 || ci==0xB7)
			  strcpy(post,",Y");
			else
			  strcpy(post,",X");
			break;
		case ZeropageY:
			strcpy(pre,"(");
			strcpy(post,"),Y");
			break;
		case Zeropage:
			break;
		case Immediate:
			strcpy(pre,"#");
			break;
		case Absolute:
			break;
		case Indirect:
			strcpy(pre,"(");
			strcpy(post,")");
			break;
		case AbsoluteY:
			strcpy(post,",Y");
			break;
		case AbsoluteX:
			strcpy(post,",X");
			break;
	default:

		;
	}

	if (len==1)
	{
		D = AppHost::FormatPrintf("%0.2X      ",ci);
		M = AppHost::FormatPrintf("%s",cmd);
	}else
	if (len==2)
	{
		D = AppHost::FormatPrintf("%0.2X %0.2X   ",ci,c2);
		if (cmdlist[ci].AddressType == Branch)
		{
			b = static_cast<signed char>(c2);
			br = static_cast<unsigned short>(pc+b+2);
			M = AppHost::FormatPrintf("%s $%X",cmd,br);
		}else
		{
			M = AppHost::FormatPrintf("%s %s$%0.2X%s",cmd,pre,c2,post);
		}
	}
	else
	if (len==3)
	{
		D = AppHost::FormatPrintf("%0.2X %0.2X %0.2X",ci,c2,c3);
		M = AppHost::FormatPrintf("%s $%s%0.2X%0.2X%s",cmd,pre,c3,c2,post);
	}
	S = AppHost::FormatPrintf("%0.4X %s %s",pc,D.c_str(),M.c_str());
	L = AppHost::FormatPrintf("%-26s X %0.2X Y %0.2X A %0.2X ",S.c_str(),X,Y,A);
	if (frmDisassemble != nullptr)
	{
		frmDisassemble->Output(L);
	}
	return len;
}
//    Function mEmulator::bcd_add
//    Function Purpose: Adds two packed BCD bytes plus the current carry flag
//    Function Inputs: a - first BCD operand; b - second BCD operand
//    Function Output: Packed BCD sum in low byte with carry out in bit 8 (0x0100)
short mEmulator::bcd_add(unsigned char a,unsigned char b)
{
	unsigned char ah,al;
  	unsigned char bh,bl,rh,rl;
    short r=0;
	ah = (a&0xf0)>>4;
	al = a&0x0f;
   	bh = (b&0xf0)>>4;
	bl = b&0x0f;
    rl = al+bl+SF.C;
    if (rl>9)
    {
        rl -= 10;
        rh = 1;
    } else
    rh=0;
    rh = rh+ah+bh;
    if (rh>9)
    {
        rh -= 10;
        r = r | 0x0100;
	}
    r = r|((rh<<4)|rl);
	return (r);
}
//    Function mEmulator::bcd_sub
//    Function Purpose: Subtracts a packed BCD byte and borrow (inverted carry) from operand a
//    Function Inputs: a - minuend BCD operand; b - subtrahend BCD operand
//    Function Output: Packed BCD difference in low byte with borrow out in bit 8 (0x0100)
short mEmulator::bcd_sub(unsigned char a,unsigned char b)
{
	char ah,al;
	char bh,bl,rh,rl;
    short r=0;
	ah = (a&0xf0)>>4;
	al = a&0x0f;
   	bh = (b&0xf0)>>4;
	bl = b&0x0f;
    rl = al-bl - (SF.C?0:1);
    if (rl<0)
    {
        rl += 10;
        rh = 1;
    } else
    rh=0;
    rh = ah-bh-rh;
    if (rh<0)
    {
        rh += 10;
        r = r | 0x0100;
    }
    r = r|((rh<<4)|rl);
	return (r);
}
//    Function mEmulator::Emulate
//    Function Purpose: Executes the main 6502/6510 instruction loop (including undocumented opcodes), cycle pacing, IRQ/NMI sampling, and message pumping
//    Function Inputs: a - starting program counter; breakat - stop address (0 executes a single instruction without real-time pacing)
//    Error handling: Logs and breaks on JAM or unimplemented opcodes, and checks termination/stop flags and cycle reset epochs during pacing
void mEmulator::Emulate(unsigned short a,unsigned short breakat)
{
	std::string S;
	PC = a;
	signed char b;
	short cx;
	unsigned short ax;
	unsigned short al;
	unsigned short ah;
	unsigned short ci;
	unsigned char d;
	unsigned char m;
	int jsr = 0;
	int rts = 0;
	int cmdCnt = 0;
	const bool paceRealtime = ThrottleEnabled && (breakat != 0);
	ScopedTimerResolution timerRes(paceRealtime);
	ScopedSidAudio sidAudio(Sid, paceRealtime);
	LARGE_INTEGER qpcFreq = {};
	LARGE_INTEGER qpcAnchor = {};
	::QueryPerformanceFrequency(&qpcFreq);
	::QueryPerformanceCounter(&qpcAnchor);
	double qpcPerCycle = (qpcFreq.QuadPart > 0)
		? (static_cast<double>(qpcFreq.QuadPart) / Phi2Hz)
		: 0.0;
	constexpr unsigned long long kPaceSliceCycles = 3931ULL;
	unsigned long long cycleAnchor = TotalCycles;
	unsigned int paceEpoch = CycleResetEpoch;
	unsigned long long nextSyncCycle = TotalCycles + kPaceSliceCycles;

	for (;;)
	{
		cmdCnt++;
		const bool prevI = (SF.I != 0);
		int extraCycles = 0;
		CyclesUsedThisInstr = 0;
		BusCycleActive = true;
		ci = ReadMem(PC++);
		switch (ci)
		{
#pragma region decode instructions
			case 0x00:  // BRK
				ax = static_cast<unsigned short>(PC + 1);
				PUSH_BYTE((ax >> 8) & 0xFF)
				PUSH_BYTE(ax & 0xFF)
				d = SF.GetFlag();
				SF.B = 1;
				SF.Unused = 1;
				PUSH_BYTE(SF.GetFlag())
				SF.SetFlag(d);
				SF.I = 1;
				al = ReadMem(0xFFFE);
				ah = ReadMem(0xFFFF);
				PC = static_cast<unsigned short>((ah << 8) | al);
				if (mainform != nullptr) mainform->Output(AppHost::FormatPrintf("BRK PC = $%0.4X", PC));
				break;
			case 0x01:  // ORA (ZP,X)
				READ_ZP_X_INDIRECT
				OP_ORA
				break;
			case 0x02:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x03:  // SLO (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x04:  // NOP ZP (undocumented)
				READ_ZP
				break;
			case 0x05:  // ORA ZP
				READ_ZP
				OP_ORA
				break;
			case 0x06:  // ASL ZP
				ADDR_ZP
				RMW_ZP(OP_ASL_VAL)
				break;
			case 0x07:  // SLO ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x08:  // PHP
				d = static_cast<unsigned char>(SF.GetFlag() | 0x30);
				PUSH_BYTE(d)
				break;
			case 0x09:  // ORA #
				READ_IMMEDIATE
				OP_ORA
				break;
			case 0x0A:  // ASL A
				OP_ASL_VAL(A)
				A = d;
				break;
			case 0x0B:  // ANC # (undocumented)
				READ_IMMEDIATE
				OP_ANC
				break;
			case 0x0C:  // NOP abs (undocumented)
				READ_ABSOLUTE
				break;
			case 0x0D:  // ORA abs
				READ_ABSOLUTE
				OP_ORA
				break;
			case 0x0E:  // ASL abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_ASL_VAL)
				break;
			case 0x0F:  // SLO abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x10:  // BPL
				BRANCH_IF(SF.N == 0)
				break;
			case 0x11:  // ORA (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_ORA
				break;
			case 0x12:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x13:  // SLO (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x14:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0x15:  // ORA ZP,X
				READ_ZP_X
				OP_ORA
				break;
			case 0x16:  // ASL ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_ASL_VAL)
				break;
			case 0x17:  // SLO ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x18:  // CLC
				SF.C = 0;
				break;
			case 0x19:  // ORA abs,Y
				READ_ABSOLUTE_Y
				OP_ORA
				break;
			case 0x1A:  // NOP (undocumented)
				break;
			case 0x1B:  // SLO abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x1C:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0x1D:  // ORA abs,X
				READ_ABSOLUTE_X
				OP_ORA
				break;
			case 0x1E:  // ASL abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ASL_VAL)
				break;
			case 0x1F:  // SLO abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ASL_VAL)
				m = d;
				OP_ORA
				break;
			case 0x20:  // JSR
			{
				unsigned short ret = static_cast<unsigned short>(PC + 1);
				unsigned short src = static_cast<unsigned short>(PC - 1);
				PUSH_BYTE((ret >> 8) & 0xFF)
				PUSH_BYTE(ret & 0xFF)
				ADDR_ABSOLUTE
#ifdef DebugOutput
				jsrHook(ax, src);
#else
				(void)src;
				PC = ax;
				jsr++;
#endif
				break;
			}
			case 0x21:  // AND (ZP,X)
				READ_ZP_X_INDIRECT
				OP_AND
				break;
			case 0x22:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x23:  // RLA (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x24:  // BIT ZP
				READ_ZP
				OP_BIT
				break;
			case 0x25:  // AND ZP
				READ_ZP
				OP_AND
				break;
			case 0x26:  // ROL ZP
				ADDR_ZP
				RMW_ZP(OP_ROL_VAL)
				break;
			case 0x27:  // RLA ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x28:  // PLP
				POP_BYTE(d)
				SF.SetFlag(d);
				break;
			case 0x29:  // AND #
				READ_IMMEDIATE
				OP_AND
				break;
			case 0x2A:  // ROL A
				OP_ROL_VAL(A)
				A = d;
				break;
			case 0x2B:  // ANC # (undocumented)
				READ_IMMEDIATE
				OP_ANC
				break;
			case 0x2C:  // BIT abs
				READ_ABSOLUTE
				OP_BIT
				break;
			case 0x2D:  // AND abs
				READ_ABSOLUTE
				OP_AND
				break;
			case 0x2E:  // ROL abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_ROL_VAL)
				break;
			case 0x2F:  // RLA abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x30:  // BMI
				BRANCH_IF(SF.N == 1)
				break;
			case 0x31:  // AND (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_AND
				break;
			case 0x32:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x33:  // RLA (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x34:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0x35:  // AND ZP,X
				READ_ZP_X
				OP_AND
				break;
			case 0x36:  // ROL ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_ROL_VAL)
				break;
			case 0x37:  // RLA ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x38:  // SEC
				SF.C = 1;
				break;
			case 0x39:  // AND abs,Y
				READ_ABSOLUTE_Y
				OP_AND
				break;
			case 0x3A:  // NOP (undocumented)
				break;
			case 0x3B:  // RLA abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x3C:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0x3D:  // AND abs,X
				READ_ABSOLUTE_X
				OP_AND
				break;
			case 0x3E:  // ROL abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ROL_VAL)
				break;
			case 0x3F:  // RLA abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ROL_VAL)
				m = d;
				OP_AND
				break;
			case 0x40:  // RTI
				POP_BYTE(d)
				SF.SetFlag(d);
				POP_BYTE(al)
				POP_BYTE(ah)
				PC = static_cast<unsigned short>((ah << 8) | al);
				IRQTriggered = false;
				break;
			case 0x41:  // EOR (ZP,X)
				READ_ZP_X_INDIRECT
				OP_EOR
				break;
			case 0x42:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x43:  // SRE (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x44:  // NOP ZP (undocumented)
				READ_ZP
				break;
			case 0x45:  // EOR ZP
				READ_ZP
				OP_EOR
				break;
			case 0x46:  // LSR ZP
				ADDR_ZP
				RMW_ZP(OP_LSR_VAL)
				break;
			case 0x47:  // SRE ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x48:  // PHA
				PUSH_BYTE(A)
				break;
			case 0x49:  // EOR #
				READ_IMMEDIATE
				OP_EOR
				break;
			case 0x4A:  // LSR A
				OP_LSR_VAL(A)
				A = d;
				break;
			case 0x4B:  // ALR # (undocumented)
				READ_IMMEDIATE
				OP_ALR
				break;
			case 0x4C:  // JMP abs
				ADDR_ABSOLUTE
				PC = ax;
				break;
			case 0x4D:  // EOR abs
				READ_ABSOLUTE
				OP_EOR
				break;
			case 0x4E:  // LSR abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_LSR_VAL)
				break;
			case 0x4F:  // SRE abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x50:  // BVC
				BRANCH_IF(SF.V == 0)
				break;
			case 0x51:  // EOR (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_EOR
				break;
			case 0x52:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x53:  // SRE (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x54:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0x55:  // EOR ZP,X
				READ_ZP_X
				OP_EOR
				break;
			case 0x56:  // LSR ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_LSR_VAL)
				break;
			case 0x57:  // SRE ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x58:  // CLI
				SF.I = 0;
				break;
			case 0x59:  // EOR abs,Y
				READ_ABSOLUTE_Y
				OP_EOR
				break;
			case 0x5A:  // NOP (undocumented)
				break;
			case 0x5B:  // SRE abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x5C:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0x5D:  // EOR abs,X
				READ_ABSOLUTE_X
				OP_EOR
				break;
			case 0x5E:  // LSR abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_LSR_VAL)
				break;
			case 0x5F:  // SRE abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_LSR_VAL)
				m = d;
				OP_EOR
				break;
			case 0x60:  // RTS
				POP_BYTE(al)
				POP_BYTE(ah)
				PC = static_cast<unsigned short>(((ah << 8) | al) + 1);
				rts++;
				break;
			case 0x61:  // ADC (ZP,X)
				READ_ZP_X_INDIRECT
				OP_ADC
				break;
			case 0x62:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x63:  // RRA (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x64:  // NOP ZP (undocumented)
				READ_ZP
				break;
			case 0x65:  // ADC ZP
				READ_ZP
				OP_ADC
				break;
			case 0x66:  // ROR ZP
				ADDR_ZP
				RMW_ZP(OP_ROR_VAL)
				break;
			case 0x67:  // RRA ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x68:  // PLA
				POP_BYTE(A)
				SET_NZ(A)
				break;
			case 0x69:  // ADC #
				READ_IMMEDIATE
				OP_ADC
				break;
			case 0x6A:  // ROR A
				OP_ROR_VAL(A)
				A = d;
				break;
			case 0x6B:  // ARR # (undocumented)
				READ_IMMEDIATE
				OP_ARR
				break;
			case 0x6C:  // JMP (ind)
				ADDR_ABSOLUTE
				al = ReadMem(ax);
				ah = ReadMem(static_cast<unsigned short>(ax + 1));
				PC = static_cast<unsigned short>((ah << 8) | al);
				break;
			case 0x6D:  // ADC abs
				READ_ABSOLUTE
				OP_ADC
				break;
			case 0x6E:  // ROR abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_ROR_VAL)
				break;
			case 0x6F:  // RRA abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x70:  // BVS
				BRANCH_IF(SF.V == 1)
				break;
			case 0x71:  // ADC (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_ADC
				break;
			case 0x72:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x73:  // RRA (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x74:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0x75:  // ADC ZP,X
				READ_ZP_X
				OP_ADC
				break;
			case 0x76:  // ROR ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_ROR_VAL)
				break;
			case 0x77:  // RRA ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x78:  // SEI
				SF.I = 1;
				break;
			case 0x79:  // ADC abs,Y
				READ_ABSOLUTE_Y
				OP_ADC
				break;
			case 0x7A:  // NOP (undocumented)
				break;
			case 0x7B:  // RRA abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x7C:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0x7D:  // ADC abs,X
				READ_ABSOLUTE_X
				OP_ADC
				break;
			case 0x7E:  // ROR abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ROR_VAL)
				break;
			case 0x7F:  // RRA abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_ROR_VAL)
				m = d;
				OP_ADC
				break;
			case 0x80:  // NOP # (undocumented)
				READ_IMMEDIATE
				break;
			case 0x81:  // STA (ZP,X)
				ADDR_ZP_X_INDIRECT
				WriteMem(ax, A);
				break;
			case 0x82:  // NOP # (undocumented)
				READ_IMMEDIATE
				break;
			case 0x83:  // SAX (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				WriteMem(ax, static_cast<unsigned char>(A & X));
				break;
			case 0x84:  // STY ZP
				ADDR_ZP
				WriteZp(ax, Y);
				break;
			case 0x85:  // STA ZP
				ADDR_ZP
				WriteZp(ax, A);
				break;
			case 0x86:  // STX ZP
				ADDR_ZP
				WriteZp(ax, X);
				break;
			case 0x87:  // SAX ZP (undocumented)
				ADDR_ZP
				WriteZp(ax, static_cast<unsigned char>(A & X));
				break;
			case 0x88:  // DEY
				Y--;
				SET_NZ(Y)
				break;
			case 0x89:  // NOP # (undocumented)
				READ_IMMEDIATE
				break;
			case 0x8A:  // TXA
				A = X;
				SET_NZ(A)
				break;
			case 0x8B:  // ANE # (undocumented unstable)
				READ_IMMEDIATE
				OP_ANE
				break;
			case 0x8C:  // STY abs
				ADDR_ABSOLUTE
				WriteMem(ax, Y);
				break;
			case 0x8D:  // STA abs
				ADDR_ABSOLUTE
				WriteMem(ax, A);
				break;
			case 0x8E:  // STX abs
				ADDR_ABSOLUTE
				WriteMem(ax, X);
				break;
			case 0x8F:  // SAX abs (undocumented)
				ADDR_ABSOLUTE
				WriteMem(ax, static_cast<unsigned char>(A & X));
				break;
			case 0x90:  // BCC
				BRANCH_IF(SF.C == 0)
				break;
			case 0x91:  // STA (ZP),Y
				ADDR_ZP_Y_INDIRECT
				WriteMem(ax, A);
				break;
			case 0x92:  // JAM (undocumented)
				OP_JAM
				break;
			case 0x93:  // SHA (ZP),Y (undocumented unstable)
				ADDR_ZP_Y_INDIRECT
				d = static_cast<unsigned char>(A & X & ((ah + 1) & 0xFF));
				WriteMem(ax, d);
				break;
			case 0x94:  // STY ZP,X
				ADDR_ZP_X
				WriteZp(ax, Y);
				break;
			case 0x95:  // STA ZP,X
				ADDR_ZP_X
				WriteZp(ax, A);
				break;
			case 0x96:  // STX ZP,Y
				ADDR_ZP_Y
				WriteZp(ax, X);
				break;
			case 0x97:  // SAX ZP,Y (undocumented)
				ADDR_ZP_Y
				WriteZp(ax, static_cast<unsigned char>(A & X));
				break;
			case 0x98:  // TYA
				A = Y;
				SET_NZ(A)
				break;
			case 0x99:  // STA abs,Y
				ADDR_ABSOLUTE_Y
				WriteMem(ax, A);
				break;
			case 0x9A:  // TXS
				SP = X;
				break;
			case 0x9B:  // TAS abs,Y (undocumented unstable)
				ADDR_ABSOLUTE_Y
				SP = static_cast<unsigned char>(A & X);
				d = static_cast<unsigned char>(SP & ((ah + 1) & 0xFF));
				WriteMem(ax, d);
				break;
			case 0x9C:  // SHY abs,X (undocumented unstable)
				ADDR_ABSOLUTE_X
				d = static_cast<unsigned char>(Y & ((ah + 1) & 0xFF));
				WriteMem(ax, d);
				break;
			case 0x9D:  // STA abs,X
				ADDR_ABSOLUTE_X
				WriteMem(ax, A);
				break;
			case 0x9E:  // SHX abs,Y (undocumented unstable)
				ADDR_ABSOLUTE_Y
				d = static_cast<unsigned char>(X & ((ah + 1) & 0xFF));
				WriteMem(ax, d);
				break;
			case 0x9F:  // SHA abs,Y (undocumented unstable)
				ADDR_ABSOLUTE_Y
				d = static_cast<unsigned char>(A & X & ((ah + 1) & 0xFF));
				WriteMem(ax, d);
				break;
			case 0xA0:  // LDY #
				READ_IMMEDIATE
				OP_LDY
				break;
			case 0xA1:  // LDA (ZP,X)
				READ_ZP_X_INDIRECT
				OP_LDA
				break;
			case 0xA2:  // LDX #
				READ_IMMEDIATE
				OP_LDX
				break;
			case 0xA3:  // LAX (ZP,X) (undocumented)
				READ_ZP_X_INDIRECT
				OP_LAX
				break;
			case 0xA4:  // LDY ZP
				READ_ZP
				OP_LDY
				break;
			case 0xA5:  // LDA ZP
				READ_ZP
				OP_LDA
				break;
			case 0xA6:  // LDX ZP
				READ_ZP
				OP_LDX
				break;
			case 0xA7:  // LAX ZP (undocumented)
				READ_ZP
				OP_LAX
				break;
			case 0xA8:  // TAY
				Y = A;
				SET_NZ(Y)
				break;
			case 0xA9:  // LDA #
				READ_IMMEDIATE
				OP_LDA
				break;
			case 0xAA:  // TAX
				X = A;
				SET_NZ(X)
				break;
			case 0xAB:  // LXA # (undocumented unstable)
				READ_IMMEDIATE
				OP_LXA
				break;
			case 0xAC:  // LDY abs
				READ_ABSOLUTE
				OP_LDY
				break;
			case 0xAD:  // LDA abs
				READ_ABSOLUTE
				OP_LDA
				break;
			case 0xAE:  // LDX abs
				READ_ABSOLUTE
				OP_LDX
				break;
			case 0xAF:  // LAX abs (undocumented)
				READ_ABSOLUTE
				OP_LAX
				break;
			case 0xB0:  // BCS
				BRANCH_IF(SF.C == 1)
				break;
			case 0xB1:  // LDA (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_LDA
				break;
			case 0xB2:  // JAM (undocumented)
				OP_JAM
				break;
			case 0xB3:  // LAX (ZP),Y (undocumented)
				READ_ZP_Y_INDIRECT
				OP_LAX
				break;
			case 0xB4:  // LDY ZP,X
				READ_ZP_X
				OP_LDY
				break;
			case 0xB5:  // LDA ZP,X
				READ_ZP_X
				OP_LDA
				break;
			case 0xB6:  // LDX ZP,Y
				READ_ZP_Y
				OP_LDX
				break;
			case 0xB7:  // LAX ZP,Y (undocumented)
				READ_ZP_Y
				OP_LAX
				break;
			case 0xB8:  // CLV
				SF.V = 0;
				break;
			case 0xB9:  // LDA abs,Y
				READ_ABSOLUTE_Y
				OP_LDA
				break;
			case 0xBA:  // TSX
				X = SP;
				SET_NZ(X)
				break;
			case 0xBB:  // LAS abs,Y (undocumented)
				READ_ABSOLUTE_Y
				OP_LAS
				break;
			case 0xBC:  // LDY abs,X
				READ_ABSOLUTE_X
				OP_LDY
				break;
			case 0xBD:  // LDA abs,X
				READ_ABSOLUTE_X
				OP_LDA
				break;
			case 0xBE:  // LDX abs,Y
				READ_ABSOLUTE_Y
				OP_LDX
				break;
			case 0xBF:  // LAX abs,Y (undocumented)
				READ_ABSOLUTE_Y
				OP_LAX
				break;
			case 0xC0:  // CPY #
				READ_IMMEDIATE
				OP_CMP(Y)
				break;
			case 0xC1:  // CMP (ZP,X)
				READ_ZP_X_INDIRECT
				OP_CMP(A)
				break;
			case 0xC2:  // NOP # (undocumented)
				READ_IMMEDIATE
				break;
			case 0xC3:  // DCP (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xC4:  // CPY ZP
				READ_ZP
				OP_CMP(Y)
				break;
			case 0xC5:  // CMP ZP
				READ_ZP
				OP_CMP(A)
				break;
			case 0xC6:  // DEC ZP
				ADDR_ZP
				RMW_ZP(OP_DEC_VAL)
				break;
			case 0xC7:  // DCP ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xC8:  // INY
				Y++;
				SET_NZ(Y)
				break;
			case 0xC9:  // CMP #
				READ_IMMEDIATE
				OP_CMP(A)
				break;
			case 0xCA:  // DEX
				X--;
				SET_NZ(X)
				break;
			case 0xCB:  // SBX # (undocumented)
				READ_IMMEDIATE
				OP_SBX
				break;
			case 0xCC:  // CPY abs
				READ_ABSOLUTE
				OP_CMP(Y)
				break;
			case 0xCD:  // CMP abs
				READ_ABSOLUTE
				OP_CMP(A)
				break;
			case 0xCE:  // DEC abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_DEC_VAL)
				break;
			case 0xCF:  // DCP abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xD0:  // BNE
				BRANCH_IF(SF.Z == 0)
				break;
			case 0xD1:  // CMP (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_CMP(A)
				break;
			case 0xD2:  // JAM (undocumented)
				OP_JAM
				break;
			case 0xD3:  // DCP (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xD4:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0xD5:  // CMP ZP,X
				READ_ZP_X
				OP_CMP(A)
				break;
			case 0xD6:  // DEC ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_DEC_VAL)
				break;
			case 0xD7:  // DCP ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xD8:  // CLD
				SF.D = 0;
				break;
			case 0xD9:  // CMP abs,Y
				READ_ABSOLUTE_Y
				OP_CMP(A)
				break;
			case 0xDA:  // NOP (undocumented)
				break;
			case 0xDB:  // DCP abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xDC:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0xDD:  // CMP abs,X
				READ_ABSOLUTE_X
				OP_CMP(A)
				break;
			case 0xDE:  // DEC abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_DEC_VAL)
				break;
			case 0xDF:  // DCP abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_DEC_VAL)
				m = d;
				OP_CMP(A)
				break;
			case 0xE0:  // CPX #
				READ_IMMEDIATE
				OP_CMP(X)
				break;
			case 0xE1:  // SBC (ZP,X)
				READ_ZP_X_INDIRECT
				OP_SBC
				break;
			case 0xE2:  // NOP # (undocumented)
				READ_IMMEDIATE
				break;
			case 0xE3:  // ISB (ZP,X) (undocumented)
				ADDR_ZP_X_INDIRECT
				RMW_MEM(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xE4:  // CPX ZP
				READ_ZP
				OP_CMP(X)
				break;
			case 0xE5:  // SBC ZP
				READ_ZP
				OP_SBC
				break;
			case 0xE6:  // INC ZP
				ADDR_ZP
				RMW_ZP(OP_INC_VAL)
				break;
			case 0xE7:  // ISB ZP (undocumented)
				ADDR_ZP
				RMW_ZP(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xE8:  // INX
				X++;
				SET_NZ(X)
				break;
			case 0xE9:  // SBC #
				READ_IMMEDIATE
				OP_SBC
				break;
			case 0xEA:  // NOP
				break;
			case 0xEB:  // SBC # (undocumented)
				READ_IMMEDIATE
				OP_SBC
				break;
			case 0xEC:  // CPX abs
				READ_ABSOLUTE
				OP_CMP(X)
				break;
			case 0xED:  // SBC abs
				READ_ABSOLUTE
				OP_SBC
				break;
			case 0xEE:  // INC abs
				ADDR_ABSOLUTE
				RMW_MEM(OP_INC_VAL)
				break;
			case 0xEF:  // ISB abs (undocumented)
				ADDR_ABSOLUTE
				RMW_MEM(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xF0:  // BEQ
				BRANCH_IF(SF.Z == 1)
				break;
			case 0xF1:  // SBC (ZP),Y
				READ_ZP_Y_INDIRECT
				OP_SBC
				break;
			case 0xF2:  // JAM (undocumented)
				OP_JAM
				break;
			case 0xF3:  // ISB (ZP),Y (undocumented)
				ADDR_ZP_Y_INDIRECT
				RMW_MEM(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xF4:  // NOP ZP,X (undocumented)
				READ_ZP_X
				break;
			case 0xF5:  // SBC ZP,X
				READ_ZP_X
				OP_SBC
				break;
			case 0xF6:  // INC ZP,X
				ADDR_ZP_X
				RMW_ZP(OP_INC_VAL)
				break;
			case 0xF7:  // ISB ZP,X (undocumented)
				ADDR_ZP_X
				RMW_ZP(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xF8:  // SED
				SF.D = 1;
				break;
			case 0xF9:  // SBC abs,Y
				READ_ABSOLUTE_Y
				OP_SBC
				break;
			case 0xFA:  // NOP (undocumented)
				break;
			case 0xFB:  // ISB abs,Y (undocumented)
				ADDR_ABSOLUTE_Y
				RMW_MEM(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			case 0xFC:  // NOP abs,X (undocumented)
				READ_ABSOLUTE_X
				break;
			case 0xFD:  // SBC abs,X
				READ_ABSOLUTE_X
				OP_SBC
				break;
			case 0xFE:  // INC abs,X
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_INC_VAL)
				break;
			case 0xFF:  // ISB abs,X (undocumented)
				ADDR_ABSOLUTE_X
				RMW_MEM(OP_INC_VAL)
				m = d;
				OP_SBC
				break;
			default:
#pragma endregion
				DisassembleLine(--PC);
				PC = static_cast<unsigned short>(PC + cmdlist[ci].len - 1);
				if (mainform != nullptr)
				{
					mainform->Output(AppHost::FormatPrintf("^^^ 0x%0.2X not implemened^^^", ci));
					mainform->Output(AppHost::FormatPrintf("PC: %0.4X %d commands executed", PC, cmdCnt));
					mainform->Output(AppHost::FormatPrintf("jsr %d rts %d", jsr, rts));
				}
				BreakNow = true;
		}
		{
			BusCycleActive = false;
			const int baseCycles = (cmdlist[ci].timing > 0) ? static_cast<int>(cmdlist[ci].timing) : 2;
			const int instrCycles = baseCycles + extraCycles;
			LastInstructionCycles = instrCycles;
			if (instrCycles > CyclesUsedThisInstr)
			{
				AdvanceCpuCycles(instrCycles - CyclesUsedThisInstr);
			}
			else
			{
				FlushPeripherals();
			}
		}
		if ((PC==breakat)||(breakat==0)||(BreakNow)||(Stop)||(AppHost::IsTerminated()))
			break;
		if (cia2 != nullptr && cia2->ConsumePendingNMI())
		{
			TriggerNMI();
		}
		else
		{
			const bool irqMasked = (ci == 0x58 || ci == 0x78 || ci == 0x28) ? prevI : (SF.I != 0);
			if (!irqMasked && IrqSampledBeforeLastTick)
			{
				TriggerIRQ(true);
			}
		}

		if (paceRealtime && qpcPerCycle > 0.0)
		{
			if (CycleResetEpoch != paceEpoch || TotalCycles < cycleAnchor)
			{
				::QueryPerformanceCounter(&qpcAnchor);
				cycleAnchor = TotalCycles;
				paceEpoch = CycleResetEpoch;
				qpcPerCycle = static_cast<double>(qpcFreq.QuadPart) / Phi2Hz;
				nextSyncCycle = TotalCycles + kPaceSliceCycles;
			}
			else if (TotalCycles >= nextSyncCycle)
			{
				AppHost::ProcessMessages();
				if (BreakNow || Stop || AppHost::IsTerminated())
				{
					break;
				}
				if (CycleResetEpoch != paceEpoch || TotalCycles < cycleAnchor)
				{
					::QueryPerformanceCounter(&qpcAnchor);
					cycleAnchor = TotalCycles;
					paceEpoch = CycleResetEpoch;
					qpcPerCycle = static_cast<double>(qpcFreq.QuadPart) / Phi2Hz;
					nextSyncCycle = TotalCycles + kPaceSliceCycles;
					continue;
				}
				const long long elapsedCycles = static_cast<long long>(TotalCycles - cycleAnchor);
				const long long targetQpc = qpcAnchor.QuadPart +
					static_cast<long long>(static_cast<double>(elapsedCycles) * qpcPerCycle);
				LARGE_INTEGER now = {};
				::QueryPerformanceCounter(&now);
				if (now.QuadPart < targetQpc)
				{
					while (now.QuadPart < targetQpc && !BreakNow && !Stop && !AppHost::IsTerminated())
					{
						const double remMs = static_cast<double>(targetQpc - now.QuadPart) * 1000.0 /
							static_cast<double>(qpcFreq.QuadPart);
						if (remMs > 2.0)
						{
							AppHost::ProcessMessages();
							if (BreakNow || Stop || AppHost::IsTerminated())
							{
								break;
							}
							if (CycleResetEpoch != paceEpoch || TotalCycles < cycleAnchor)
							{
								break;
							}
							::Sleep(1);
						}
						else if (remMs > 0.25)
						{
							::Sleep(0);
						}
						else
						{
							_mm_pause();
						}
						::QueryPerformanceCounter(&now);
					}
					if (CycleResetEpoch != paceEpoch || TotalCycles < cycleAnchor)
					{
						::QueryPerformanceCounter(&qpcAnchor);
						cycleAnchor = TotalCycles;
						paceEpoch = CycleResetEpoch;
						qpcPerCycle = static_cast<double>(qpcFreq.QuadPart) / Phi2Hz;
						nextSyncCycle = TotalCycles + kPaceSliceCycles;
						continue;
					}
				}
				else if ((now.QuadPart - targetQpc) > (qpcFreq.QuadPart / 10))
				{
					qpcAnchor = now;
					cycleAnchor = TotalCycles;
				}
				nextSyncCycle = TotalCycles + kPaceSliceCycles;
			}
		}
		else if ((cmdCnt & 0xFFF) == 0)
		{
			AppHost::ProcessMessages();
		}

	}
	if (!Stop && !AppHost::IsTerminated() && mainform != nullptr)
	{
		MonitorStack();
		UpdateRegisterStatus();
		mainform->ScrollDebugOutputToEnd();
	}
}
//    Function mEmulator::PushPCAFToStacl
//    Function Purpose: Pushes PC (high byte then low byte) and the packed status flag byte onto the 6502 hardware stack ($0100+SP)
void mEmulator::PushPCAFToStacl()
{
  	unsigned short ah,al;

	ah = (PC)/256;
	al = (PC)&255;
	mem64[0x100+SP--]=static_cast<unsigned char>(ah);
	mem64[0x100+SP--]=static_cast<unsigned char>(al);
	mem64[0x100+SP--]=SF.GetFlag();
}
//    Function mEmulator::jsrHook
//    Function Purpose: Debug hook point for JSR instructions that transfers control to the destination address
//    Function Inputs: dest - target subroutine address; src - caller instruction address
void mEmulator::jsrHook(unsigned short dest,unsigned short src)
{
	(void)src;
	switch (dest)
	{
		case 0xff48:
			PC = dest;
			break;
	}
	PC = dest;
}

//    Function mStatusFlag::GetFlag
//    Function Purpose: Packs the individual flag fields into a single 8-bit 6502 processor status register (P)
//    Function Output: 8-bit packed NV-BDIZC status byte
unsigned char mStatusFlag::GetFlag() const
{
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
	unsigned char r;
	r = ((C>0)?1:0);
	r = r + ((Z>0)?2:0);
	r = r + ((I>0)?4:0);
	r = r + ((D>0)?8:0);
	r = r + ((B>0)?16:0);
	r = r + ((Unused>0)?32:0);
	r = r + ((V>0)?64:0);
	r = r + ((N>0)?128:0);

//	unsigned char r = C+Z*2+I*4+D*8+B*16+V*64+N*128;
	return r;
}
//    Function mStatusFlag::SetFlag
//    Function Purpose: Unpacks an 8-bit 6502 processor status register value into individual flag fields
//    Function Inputs: f - packed NV-BDIZC status byte
void mStatusFlag::SetFlag(unsigned char f)
{
	C=(f&1)?1:0;
	Z=(f&2)?1:0;
	I=(f&4)?1:0;
	D=(f&8)?1:0;
	B=(f&16)?1:0;
	Unused=(f&32)?1:0;
	V=(f&64)?1:0;
	N=(f&128)?1:0;
}
//    Function mEmulator::UpdateRegisterStatus
//    Function Purpose: Formats PC, A, X, Y, SP, status flags, and test counter strings and updates the main debug UI
//    Error handling: Returns immediately if mainform is null
void mEmulator::UpdateRegisterStatus()
{
	if (mainform == nullptr)
	{
		return;
	}
	const std::string status = AppHost::FormatPrintf("PC: $%0.2X A:%0.2X X:%0.2X Y:%0.2X", PC, A, X, Y);
	const std::string flags = AppHost::FormatPrintf("SP:$%.2X Status %c%c%c%c%c%c%c%c %0.2X",
		SP, SF.N?'N':'n', SF.V?'V':'v', '-', SF.B?'B':'b', SF.D?'D':'d', SF.I?'I':'i', SF.Z?'Z':'z', SF.C?'C':'c', SF.GetFlag());
	const std::string test = AppHost::FormatPrintf("Test #%d", mem64[0x200]);
	mainform->SetRegisterStatusText(status, flags, test);
}

//    Function mEmulator::TriggerIRQ
//    Function Purpose: Performs a timed 6502 IRQ sequence (push PC and P with B=0, set I, load vector $FFFE/$FFFF)
//    Function Inputs: ignoreMask - when true, ignores the current I flag (used after delayed instruction-boundary sampling)
void mEmulator::TriggerIRQ(bool ignoreMask)
{
	if ((Running) && (ignoreMask || (!SF.I)))
	{
		const bool savedBusActive = BusCycleActive;
		BusCycleActive = true;
		TickBusRead();
		TickBusRead();
		SF.B = 0;
		SF.Unused = 1;
		WaitBusWrite(); mem64[0x100 + SP--] = static_cast<unsigned char>((PC >> 8) & 0xFFu); FinishBusCycle();
		WaitBusWrite(); mem64[0x100 + SP--] = static_cast<unsigned char>(PC & 0xFFu); FinishBusCycle();
		WaitBusWrite(); mem64[0x100 + SP--] = SF.GetFlag(); FinishBusCycle();
		SF.I = true;
		IRQTriggered = true;
		const unsigned char lo = ReadMem(0xFFFE);
		const unsigned char hi = ReadMem(0xFFFF);
		PC = static_cast<unsigned short>(lo | (hi << 8));
		FlushPeripherals();
		BusCycleActive = savedBusActive;
	}
}
//    Function mEmulator::TriggerNMI
//    Function Purpose: Performs a timed 6502 NMI sequence (push PC and P with B=0, set I, load vector $FFFA/$FFFB)
void mEmulator::TriggerNMI()
{
	if (Running)
	{
		const bool savedBusActive = BusCycleActive;
		BusCycleActive = true;
		TickBusRead();
		TickBusRead();
		SF.B = 0;
		SF.Unused = 1;
		WaitBusWrite(); mem64[0x100 + SP--] = static_cast<unsigned char>((PC >> 8) & 0xFFu); FinishBusCycle();
		WaitBusWrite(); mem64[0x100 + SP--] = static_cast<unsigned char>(PC & 0xFFu); FinishBusCycle();
		WaitBusWrite(); mem64[0x100 + SP--] = SF.GetFlag(); FinishBusCycle();
		SF.I = true;
		IRQTriggered = true;
		const unsigned char lo = ReadMem(0xFFFA);
		const unsigned char hi = ReadMem(0xFFFB);
		PC = static_cast<unsigned short>(lo | (hi << 8));
		FlushPeripherals();
		BusCycleActive = savedBusActive;
	}
}
