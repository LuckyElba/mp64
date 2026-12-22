//---------------------------------------------------------------------------

#include <cstring>
#include "VicII.h"
#include "m6502Emulator.h"
#include "m64Screen.h"
#include "CIAThread.h"
#include "main.h"
//---------------------------------------------------------------------------
mVic2 *Vic2 = nullptr;

namespace
{
//    Function GetVicBankBase
//    Function Purpose: Resolves the active 16KB VIC-II memory bank base address from CIA2 port A
//    Function Inputs: emu - pointer to the active emulator instance
//    Function Output: 16-bit base address of the selected VIC bank ($0000, $4000, $8000, or $C000)
//    Error handling: Falls back to reading CIA2 port A/DDR directly from ioMem when cia2 is null
inline unsigned short GetVicBankBase(const mEmulator *emu)
{
	if (cia2 != nullptr)
	{
		return cia2->GetVicBankBase();
	}
	const unsigned char portA = static_cast<unsigned char>(
		(emu->ioMem[0xD00] | static_cast<unsigned char>(~emu->ioMem[0xD02])) & 0x03u);
	return static_cast<unsigned short>((3u - portA) * 0x4000u);
}

//    Function ReadVicByte
//    Function Purpose: Reads a byte from the VIC-II address space, handling Ultimax ROMH and character ROM shadows, and updates LastBusByte
//    Function Inputs: emu - active emulator instance; vicBankBase - current 16KB VIC bank base; bankOffset - offset within the 16KB bank
//    Function Output: Byte fetched onto the VIC-II data bus
inline unsigned char ReadVicByte(mEmulator *emu, unsigned short vicBankBase, unsigned short bankOffset)
{
	const unsigned short off = static_cast<unsigned short>(bankOffset & 0x3FFFu);
	unsigned char val;
	if (emu->IsUltimaxMode())
	{
		if (off >= 0x3000u)
		{
			val = emu->Cart.ReadRomH(static_cast<unsigned short>(0xF000u + (off - 0x3000u)));
		}
		else
		{
			val = emu->mem64[static_cast<unsigned short>(vicBankBase + off)];
		}
	}
	else if ((vicBankBase == 0x0000u || vicBankBase == 0x8000u) && off >= 0x1000u && off < 0x2000u)
	{
		val = emu->font[off - 0x1000u];
	}
	else
	{
		val = emu->mem64[static_cast<unsigned short>(vicBankBase + off)];
	}
	emu->VicState.LastBusByte = val;
	return val;
}

//    Function GetFirstCycleX
//    Function Purpose: Computes the starting VIC-II X coordinate for cycle 1 of a raster line
//    Function Inputs: cyclesPerLine - number of PHI2 cycles per raster line (63 PAL or 65 NTSC)
//    Function Output: Starting pixel X coordinate for cycle 1
inline int GetFirstCycleX(int cyclesPerLine)
{
	return cyclesPerLine * 8 - 100;
}

//    Function GetSpritePCycle
//    Function Purpose: Returns the raster cycle on which the given sprite performs its pointer (p) fetch
//    Function Inputs: sprite - sprite index (0-7); cyclesPerLine - cycles per raster line (PAL/NTSC variant)
//    Function Output: 1-based cycle number for the sprite pointer fetch
inline int GetSpritePCycle(int sprite, int cyclesPerLine)
{
	static constexpr int kPalPCycles[8]    = { 58, 60, 62, 1, 3, 5, 7, 9 };
	static constexpr int kNtsc64PCycles[8] = { 59, 61, 63, 1, 3, 5, 7, 9 };
	static constexpr int kNtsc65PCycles[8] = { 59, 61, 63, 65, 2, 4, 6, 8 };
	if (cyclesPerLine >= 65)
	{
		return kNtsc65PCycles[sprite];
	}
	if (cyclesPerLine == 64)
	{
		return kNtsc64PCycles[sprite];
	}
	return kPalPCycles[sprite];
}

//    Function GetSpriteS2Cycle
//    Function Purpose: Returns the raster cycle immediately following the sprite pointer fetch for s1/s2 DMA reads
//    Function Inputs: sprite - sprite index (0-7); cyclesPerLine - cycles per raster line
//    Function Output: 1-based cycle number for the sprite s1/s2 fetch
inline int GetSpriteS2Cycle(int sprite, int cyclesPerLine)
{
	return (GetSpritePCycle(sprite, cyclesPerLine) % cyclesPerLine) + 1;
}

//    Function IsCycleInSpriteBaWindow
//    Function Purpose: Determines whether a raster cycle falls within the BA-low bus-stealing window of a sprite
//    Function Inputs: cyc - current 1-based cycle; sprite - sprite index (0-7); cyclesPerLine - cycles per raster line
//    Function Output: true if cyc lies within [-3, +1] cycles around the sprite pointer fetch (wrapped across line end)
inline bool IsCycleInSpriteBaWindow(int cyc, int sprite, int cyclesPerLine)
{
	const int p = GetSpritePCycle(sprite, cyclesPerLine);
	int diff = cyc - p;
	if (diff > 1)
	{
		diff -= cyclesPerLine;
	}
	if (diff < -3)
	{
		diff += cyclesPerLine;
	}
	return diff >= -3 && diff <= 1;
}

//    Function IsBadlineConditionLive
//    Function Purpose: Evaluates whether the VIC-II badline condition currently holds for the active raster line and YSCROLL
//    Function Inputs: emu - active emulator instance
//    Function Output: true when the current line triggers badline DMA fetching
inline bool IsBadlineConditionLive(const mEmulator *emu)
{
	const int raster = static_cast<int>(emu->VicRasterLine);
	const unsigned char cr1 = emu->ioMem[0x11];
	const bool badlineEn = emu->VicBadlineEnable ||
		(raster == VIC_BADLINE_FIRST_RASTER && (cr1 & VIC_CR1_DEN) != 0);
	return raster >= VIC_BADLINE_FIRST_RASTER &&
	       raster <= VIC_BADLINE_LAST_RASTER &&
	       badlineEn &&
	       ((raster & 7) == static_cast<int>(cr1 & VIC_CR1_YSCROLL_MASK));
}

//    Function ShiftGfxPixel
//    Function Purpose: Advances the graphics shift register by one pixel and decodes its color and foreground hit flag for all VIC-II display modes
//    Function Inputs: st - mutable VIC internal state; cr1/cr2 - VIC control registers $D011/$D016; palette - 16-entry ARGB palette; bgColors - 4 resolved background colors
//    Function Output: outColor - resolved pixel ARGB color; outFg - 1 if foreground pixel for sprite collision/priority, 0 otherwise
inline void ShiftGfxPixel(mVicState &st, unsigned char cr1, unsigned char cr2,
	const unsigned int palette[16], const unsigned int bgColors[4],
	unsigned int &outColor, unsigned char &outFg)
{
	const bool bmm = (cr1 & VIC_CR1_BMM) != 0;
	const bool ecm = (cr1 & VIC_CR1_ECM) != 0;
	const bool mcm = (cr2 & VIC_CR2_MCM) != 0;
	const bool invalidMode = ecm && (bmm || mcm);

	if (st.GfxShiftBitsLeft <= 0)
	{
		outColor = invalidMode ? palette[0] : bgColors[0];
		outFg = 0;
		return;
	}

	const unsigned char effVm = st.GfxShiftIdle ? 0x00u : st.GfxShiftVm;
	const unsigned char effColor = st.GfxShiftIdle ? 0x00u : static_cast<unsigned char>(st.GfxShiftColor & 0x0Fu);
	const bool cellMc = mcm && (bmm || ((effColor & 0x08u) != 0));

	if (cellMc)
	{
		if ((st.GfxShiftBitsLeft & 1) == 0)
		{
			st.GfxMcLatch = static_cast<unsigned char>((st.GfxShiftReg >> 6) & 0x03u);
		}
		st.GfxShiftReg = static_cast<unsigned char>(st.GfxShiftReg << 1);
		st.GfxShiftBitsLeft--;

		const unsigned char code = st.GfxMcLatch;
		outFg = (code >= 2u) ? 1u : 0u;
		if (invalidMode)
		{
			outColor = palette[0];
		}
		else if (bmm)
		{
			switch (code)
			{
				case 0:  outColor = bgColors[0]; break;
				case 1:  outColor = palette[(effVm >> 4) & 0x0Fu]; break;
				case 2:  outColor = palette[effVm & 0x0Fu]; break;
				default: outColor = palette[effColor]; break;
			}
		}
		else
		{
			outColor = (code == 3u) ? palette[effColor & 0x07u] : bgColors[code];
		}
		return;
	}

	const bool isFg = (st.GfxShiftReg & 0x80u) != 0;
	st.GfxShiftReg = static_cast<unsigned char>(st.GfxShiftReg << 1);
	st.GfxShiftBitsLeft--;
	outFg = isFg ? 1u : 0u;

	if (invalidMode)
	{
		outColor = palette[0];
	}
	else if (bmm)
	{
		outColor = isFg ? palette[(effVm >> 4) & 0x0Fu] : palette[effVm & 0x0Fu];
	}
	else if (ecm)
	{
		outColor = isFg ? palette[effColor] : bgColors[(effVm >> 6) & 0x03u];
	}
	else
	{
		const unsigned int fgCol = palette[mcm ? (effColor & 0x07u) : effColor];
		outColor = isFg ? fgCol : bgColors[0];
	}
}
} // namespace

//    Function VicResetInternalState
//    Function Purpose: Resets all internal VIC-II pipeline counters, border flip-flops, sprite expansion toggles, and cycle accumulator to power-on defaults
//    Function Inputs: emu - emulator instance whose VIC state is reset
//    Error handling: Returns immediately if emu is null
void VicResetInternalState(mEmulator *emu)
{
	if (emu == nullptr)
	{
		return;
	}
	std::memset(&emu->VicState, 0, sizeof(emu->VicState));
	emu->VicState.Cycle = 1;
	emu->VicState.MainBorder = true;
	emu->VicState.VertBorder = true;
	emu->VicState.LastBusByte = 0xFFu;
	emu->VicState.RefreshCounter = 0xFFu;
	for (int s = 0; s < 8; s++)
	{
		emu->VicState.SprExpFlipFlop[s] = true;
	}
	emu->VicCycleAccum = 0;
}

//    Function VicNotifyLightPenPin
//    Function Purpose: Detects a falling edge on the light pen input pin, latches the current X/Y position into $D013/$D014, and raises a light pen IRQ
//    Function Inputs: emu - active emulator instance; pinLow - current active-low state of the light pen line
//    Error handling: Returns immediately if emu is null; falls back to PAL cyclesPerLine if VicCyclesPerLine is non-positive
void VicNotifyLightPenPin(mEmulator *emu, bool pinLow)
{
	if (emu == nullptr)
	{
		return;
	}
	mVicState &st = emu->VicState;
	if (!st.PrevLightPenLow && pinLow && !st.LightPenLatched)
	{
		const int cyclesPerLine = (emu->VicCyclesPerLine > 0) ? emu->VicCyclesPerLine : VIC_CYCLES_PER_LINE;
		const int pixelsPerLine = cyclesPerLine * 8;
		const int firstCycleX = GetFirstCycleX(cyclesPerLine);
		const int vicX = (firstCycleX + (st.Cycle - 1) * 8) % pixelsPerLine;
		emu->ioMem[0x13] = static_cast<unsigned char>((vicX >> 1) & 0xFFu);
		emu->ioMem[0x14] = static_cast<unsigned char>(emu->VicRasterLine & 0xFFu);
		st.LightPenLatched = true;
		emu->RaiseVicIRQ(VIC_IRQ_LIGHTPEN);
	}
	st.PrevLightPenLow = pinLow;
}

//    Function VicOnWriteCR1
//    Function Purpose: Updates badline enable, DisplayState, and BA-low tracking when the CPU writes to VIC control register 1 ($D011)
//    Function Inputs: emu - active emulator instance; val - value written to $D011
//    Error handling: Returns immediately if emu is null
void VicOnWriteCR1(mEmulator *emu, unsigned char val)
{
	if (emu == nullptr)
	{
		return;
	}
	if (emu->VicRasterLine == VIC_BADLINE_FIRST_RASTER && (val & VIC_CR1_DEN) != 0)
	{
		emu->VicBadlineEnable = true;
	}
	const bool cond = (emu->VicRasterLine >= VIC_BADLINE_FIRST_RASTER &&
	                   emu->VicRasterLine <= VIC_BADLINE_LAST_RASTER &&
	                   emu->VicBadlineEnable &&
	                   ((emu->VicRasterLine & 7u) == (val & VIC_CR1_YSCROLL_MASK)));
	emu->VicState.BadlineNow = cond;
	if (cond && emu->VicState.Cycle >= 14 && emu->VicState.Cycle <= 54)
	{
		emu->VicState.DisplayState = true;
	}
	if (!VicIsStealingCycle(emu))
	{
		emu->VicState.BaLowCycles = 0;
	}
}

//    Function VicOnWriteSpriteExpandY
//    Function Purpose: Resets the Y-expansion flip-flop for any sprite whose expansion bit is cleared in $D017
//    Function Inputs: emu - active emulator instance; val - value written to $D017
//    Error handling: Returns immediately if emu is null
void VicOnWriteSpriteExpandY(mEmulator *emu, unsigned char val)
{
	if (emu == nullptr)
	{
		return;
	}
	for (int s = 0; s < 8; s++)
	{
		if ((val & (1u << s)) == 0)
		{
			emu->VicState.SprExpFlipFlop[s] = true;
		}
	}
}

//    Function VicIsStealingCycle
//    Function Purpose: Checks whether the VIC-II is pulling BA low to steal the current PHI2 cycle for badline or sprite DMA
//    Function Inputs: emu - active emulator instance
//    Function Output: true if the VIC-II needs the bus on the current cycle
//    Error handling: Returns false if emu is null; falls back to PAL cyclesPerLine if VicCyclesPerLine is non-positive
bool VicIsStealingCycle(const mEmulator *emu)
{
	if (emu == nullptr)
	{
		return false;
	}
	const mVicState &st = emu->VicState;
	const int cyc = st.Cycle;
	if (cyc >= 12 && cyc <= 54 && IsBadlineConditionLive(emu))
	{
		return true;
	}
	const int cyclesPerLine = (emu->VicCyclesPerLine > 0) ? emu->VicCyclesPerLine : VIC_CYCLES_PER_LINE;
	const int raster = static_cast<int>(emu->VicRasterLine);
	for (int s = 0; s < 8; s++)
	{
		if (!IsCycleInSpriteBaWindow(cyc, s, cyclesPerLine))
		{
			continue;
		}
		if (st.SprDma[s])
		{
			return true;
		}
		if ((cyc == 55 || cyc == 56) &&
		    ((emu->ioMem[0x15] & (1u << s)) != 0) &&
		    (static_cast<int>(emu->ioMem[s * 2 + 1]) == raster))
		{
			return true;
		}
	}
	return false;
}

//    Function VicIsStallingWrite
//    Function Purpose: Reports whether a CPU write cycle must stall because BA has been low for at least 3 consecutive cycles (AEC low)
//    Function Inputs: emu - active emulator instance
//    Function Output: true if CPU write access is currently stalled by VIC-II DMA
bool VicIsStallingWrite(const mEmulator *emu)
{
	return VicIsStealingCycle(emu) && (emu->VicState.BaLowCycles >= 3);
}

//    Function VicStepOneCycle
//    Function Purpose: Advances the VIC-II by one PHI2 cycle: handles raster IRQ compares, DRAM refresh, c/g-accesses, sprite DMA, border logic, pixel shifting, collisions, and raster rollover
//    Function Inputs: emu - active emulator instance
//    Error handling: Returns immediately if emu is null; uses default PAL timings/fallback palette if video parameters or screen window are unavailable
void VicStepOneCycle(mEmulator *emu)
{
	if (emu == nullptr)
	{
		return;
	}

	mVicState &st = emu->VicState;
	const int cyc = st.Cycle;
	const int raster = static_cast<int>(emu->VicRasterLine);
	const int cyclesPerLine = (emu->VicCyclesPerLine > 0) ? emu->VicCyclesPerLine : VIC_CYCLES_PER_LINE;
	const int linesPerFrame = (emu->VicLinesPerFrame > 0) ? emu->VicLinesPerFrame : VIC_LINES_PER_FRAME;
	const unsigned char cr1 = emu->ioMem[0x11];
	const unsigned char cr2 = emu->ioMem[0x16];
	const unsigned char memPtr = emu->ioMem[0x18];
	const unsigned short vicBankBase = GetVicBankBase(emu);
	const unsigned short screenOffset = static_cast<unsigned short>(((memPtr >> 4) & 0x0Fu) * 0x0400u);
	const unsigned short charOffset = static_cast<unsigned short>(((memPtr >> 1) & 0x07u) * 0x0800u);
	const unsigned short bitmapOffset = ((memPtr & 0x08u) != 0) ? 0x2000u : 0x0000u;

	if (cyc == 1)
	{
		if (raster == 0)
		{
			st.VcBase = 0;
			st.LightPenLatched = false;
			st.RefreshCounter = 0xFFu;
			emu->VicBadlineEnable = false;
		}
		if (raster != 0 && emu->VicRasterLine == emu->VicRasterCompare)
		{
			emu->RaiseVicIRQ(VIC_IRQ_RASTER);
		}
		st.BadlineNow = false;
		st.GfxLatchedValid = false;
		st.GfxShiftBitsLeft = 0;
		st.GfxMcLatch = 0;
	}
	else if (cyc == 2 && raster == 0 && emu->VicRasterCompare == 0)
	{
		emu->RaiseVicIRQ(VIC_IRQ_RASTER);
	}

	if (raster == VIC_BADLINE_FIRST_RASTER && (cr1 & VIC_CR1_DEN) != 0)
	{
		emu->VicBadlineEnable = true;
	}

	st.BadlineNow = IsBadlineConditionLive(emu);
	if (st.BadlineNow && cyc >= 14 && cyc <= 54)
	{
		st.DisplayState = true;
	}

	// Cycles 11..15: DRAM refresh fetches update the VIC bus byte
	if (cyc >= 11 && cyc <= 15)
	{
		ReadVicByte(emu, vicBankBase, static_cast<unsigned short>(0x3F00u | st.RefreshCounter));
		st.RefreshCounter = static_cast<unsigned char>((st.RefreshCounter - 1u) & 0xFFu);
	}

	if (cyc == 14)
	{
		st.Vc = st.VcBase;
		st.Vmli = 0;
		if (st.BadlineNow)
		{
			st.Rc = 0;
		}
	}
	else if (cyc == 15)
	{
		for (int s = 0; s < 8; s++)
		{
			if (st.SprExpFlipFlop[s])
			{
				st.SprMcBase[s] = st.SprMc[s];
			}
		}
	}
	else if (cyc == 16)
	{
		for (int s = 0; s < 8; s++)
		{
			if (st.SprMcBase[s] >= 63u)
			{
				st.SprDma[s] = false;
			}
		}
	}

	// Execute g-accesses (cycles 16..55) BEFORE c-accesses (cycles 15..54) so Vc/Vmli
	// increment cleanly between column col and the next c-access.
	bool hasCycGfx = false;
	unsigned char cycGfxBits = 0;
	unsigned char cycGfxVm = 0;
	unsigned char cycGfxColor = 0;
	bool cycGfxIdle = false;

	if (cyc >= 16 && cyc <= 55)
	{
		hasCycGfx = true;
		if (st.DisplayState)
		{
			const unsigned char slot = (st.Vmli < 40u) ? st.Vmli : 39u;
			const unsigned char vmByte = st.VmData[slot];
			const unsigned char colorByte = st.ColorData[slot];
			unsigned char bits = 0;
			if ((cr1 & VIC_CR1_BMM) != 0)
			{
				const unsigned short bmpAddr = static_cast<unsigned short>(
					bitmapOffset + (static_cast<unsigned short>(st.Vc) * 8u) + static_cast<unsigned short>(st.Rc));
				bits = ReadVicByte(emu, vicBankBase, bmpAddr);
			}
			else
			{
				const unsigned char glyphIdx = ((cr1 & VIC_CR1_ECM) != 0)
					? static_cast<unsigned char>(vmByte & 0x3Fu)
					: vmByte;
				const unsigned short chAddr = static_cast<unsigned short>(
					charOffset + (static_cast<unsigned short>(glyphIdx) * 8u) + static_cast<unsigned short>(st.Rc));
				bits = ReadVicByte(emu, vicBankBase, chAddr);
			}

			cycGfxBits = bits;
			cycGfxVm = vmByte;
			cycGfxColor = colorByte;
			cycGfxIdle = false;

			st.Vc = static_cast<unsigned short>((st.Vc + 1u) & 0x03FFu);
			if (st.Vmli < 40u)
			{
				st.Vmli++;
			}
		}
		else
		{
			const unsigned short idleAddr = ((cr1 & VIC_CR1_ECM) != 0) ? 0x39FFu : 0x3FFFu;
			cycGfxBits = ReadVicByte(emu, vicBankBase, idleAddr);
			cycGfxVm = 0;
			cycGfxColor = 0;
			cycGfxIdle = true;
		}
	}

	// Badline c-access (cycles 15..54)
	if (cyc >= 15 && cyc <= 54 && st.BadlineNow)
	{
		const unsigned char slot = (st.Vmli < 40u) ? st.Vmli : static_cast<unsigned char>(cyc - 15);
		if (slot < 40u)
		{
			if (st.BaLowCycles >= 3)
			{
				const unsigned short matrixOff = static_cast<unsigned short>(screenOffset + st.Vc);
				st.VmData[slot] = ReadVicByte(emu, vicBankBase, matrixOff);
				st.ColorData[slot] = static_cast<unsigned char>(emu->ioMem[0x800u + (st.Vc & 0x03FFu)] & 0x0Fu);
			}
			else
			{
				// Mid-line badline enabled while AEC is still high (FLI bug)
				st.VmData[slot] = 0xFFu;
				st.ColorData[slot] = 0x0Fu;
			}
		}
	}

	// Cycle 55: update Y-expansion flip-flops before sprite activation check
	if (cyc == 55)
	{
		for (int s = 0; s < 8; s++)
		{
			if (st.SprDma[s] && ((emu->ioMem[0x17] & (1u << s)) != 0))
			{
				st.SprExpFlipFlop[s] = !st.SprExpFlipFlop[s];
			}
		}
	}

	// Cycles 55 & 56: sprite DMA activation check
	if (cyc == 55 || cyc == 56)
	{
		for (int s = 0; s < 8; s++)
		{
			const unsigned char bit = static_cast<unsigned char>(1u << s);
			if (!st.SprDma[s] &&
			    ((emu->ioMem[0x15] & bit) != 0) &&
			    (static_cast<int>(emu->ioMem[s * 2 + 1]) == raster))
			{
				st.SprDma[s] = true;
				st.SprMcBase[s] = 0;
				st.SprExpFlipFlop[s] = ((emu->ioMem[0x17] & bit) == 0);
			}
		}
	}

	// Cycle 58: update RC/VCBASE/DisplayState and sprite MC/display status
	if (cyc == 58)
	{
		if (st.Rc == 7u)
		{
			st.DisplayState = false;
			st.VcBase = st.Vc;
		}
		if (st.DisplayState || st.BadlineNow)
		{
			st.Rc = static_cast<unsigned char>((st.Rc + 1u) & 0x07u);
		}

		unsigned char activeMask = 0;
		for (int s = 0; s < 8; s++)
		{
			st.SprMc[s] = st.SprMcBase[s];
			if (st.SprDma[s])
			{
				if (static_cast<int>(emu->ioMem[s * 2 + 1]) == raster)
				{
					st.SprDisplay[s] = true;
				}
			}
			else
			{
				st.SprDisplay[s] = false;
			}
			if (st.SprDisplay[s])
			{
				activeMask |= static_cast<unsigned char>(1u << s);
			}
		}
		st.ActiveSpriteMask = activeMask;
	}

	// Split sprite p/s0 and s1/s2 DMA fetches across the 2 cycles per sprite (PAL & NTSC)
	for (int s = 0; s < 8; s++)
	{
		if (cyc == GetSpritePCycle(s, cyclesPerLine))
		{
			const unsigned short ptrOff = static_cast<unsigned short>(
				screenOffset + 0x03F8u + static_cast<unsigned short>(s));
			st.SprPtr[s] = ReadVicByte(emu, vicBankBase, ptrOff);
			if (st.SprDma[s])
			{
				const unsigned short sprOff = static_cast<unsigned short>(
					static_cast<unsigned short>(st.SprPtr[s]) * 64u + st.SprMc[s]);
				st.SprData[s][0] = ReadVicByte(emu, vicBankBase, sprOff);
				st.SprMc[s] = static_cast<unsigned char>((st.SprMc[s] + 1u) & 0x3Fu);
			}
		}
		else if (cyc == GetSpriteS2Cycle(s, cyclesPerLine))
		{
			if (st.SprDma[s])
			{
				for (int b = 1; b <= 2; b++)
				{
					const unsigned short sprOff = static_cast<unsigned short>(
						static_cast<unsigned short>(st.SprPtr[s]) * 64u + st.SprMc[s]);
					st.SprData[s][b] = ReadVicByte(emu, vicBankBase, sprOff);
					st.SprMc[s] = static_cast<unsigned char>((st.SprMc[s] + 1u) & 0x3Fu);
				}
			}
		}
	}

	// Track consecutive BA-low cycles for AEC write-through limit (3 cycles)
	if (VicIsStealingCycle(emu))
	{
		if (st.BaLowCycles < 4)
		{
			st.BaLowCycles++;
		}
	}
	else
	{
		st.BaLowCycles = 0;
	}

	const unsigned int *palette = (frmm64Screeen != nullptr) ? frmm64Screeen->GetPalette() : nullptr;
	unsigned int fallbackPal[16] = {};
	if (palette == nullptr)
	{
		palette = fallbackPal;
	}
	const unsigned int bgColors[4] = {
		palette[emu->ioMem[0x21] & 0x0Fu],
		palette[emu->ioMem[0x22] & 0x0Fu],
		palette[emu->ioMem[0x23] & 0x0Fu],
		palette[emu->ioMem[0x24] & 0x0Fu]
	};
	const unsigned int borderCol = palette[emu->ioMem[0x20] & 0x0Fu];

	// Pixel rendering, graphics shift register, border flip-flops, sprite shifting & collisions
	const int pixelsPerLine = cyclesPerLine * 8;
	const int leftWrap = pixelsPerLine - 8;
	const int firstVisibleRaster = (linesPerFrame == VIC_NTSC_LINES_PER_FRAME)
		? VIC_NTSC_FIRST_VISIBLE_RASTER
		: VIC_FIRST_VISIBLE_RASTER;
	const int lastVisibleRaster = (linesPerFrame == VIC_NTSC_LINES_PER_FRAME)
		? VIC_NTSC_LAST_VISIBLE_RASTER
		: VIC_LAST_VISIBLE_RASTER;

	const int firstCycleX = GetFirstCycleX(cyclesPerLine);
	const int cycleStartX = (firstCycleX + (cyc - 1) * 8) % pixelsPerLine;
	const bool visibleLine = (raster >= firstVisibleRaster && raster <= lastVisibleRaster);
	const bool visibleCycle = visibleLine && (cyc >= 12 && cyc <= 60);
	const bool hasBorderCompareCycle = (cyc == 16 || cyc == 17 || cyc == 55 || cyc == 56);
	unsigned int *backBuf = (visibleLine && frmm64Screeen != nullptr) ? frmm64Screeen->GetBackBuffer() : nullptr;
	const int lineOffset = visibleLine ? ((raster - firstVisibleRaster) * 384) : 0;
	const unsigned char spriteWorkMask = static_cast<unsigned char>(st.ActiveSpriteMask | st.ShiftingSpriteMask);
	const int xScroll = static_cast<int>(cr2 & VIC_CR2_XSCROLL_MASK);

	if (visibleCycle && st.MainBorder && spriteWorkMask == 0 && !hasBorderCompareCycle)
	{
		if (hasCycGfx || st.GfxLatchedValid || st.GfxShiftBitsLeft > 0)
		{
			for (int p = 0; p < 8; p++)
			{
				int vicX = cycleStartX + p;
				if (vicX >= pixelsPerLine)
				{
					vicX -= pixelsPerLine;
				}
				if (p == 4 && hasCycGfx)
				{
					st.GfxLatchedBits = cycGfxBits;
					st.GfxLatchedVm = cycGfxVm;
					st.GfxLatchedColor = cycGfxColor;
					st.GfxLatchedIdle = cycGfxIdle;
					st.GfxLatchedValid = true;
				}
				if (st.GfxLatchedValid && ((vicX & 7) == (st.GfxLatchedIdle ? 0 : xScroll)))
				{
					st.GfxShiftReg = st.GfxLatchedBits;
					st.GfxShiftVm = st.GfxLatchedVm;
					st.GfxShiftColor = st.GfxLatchedColor;
					st.GfxShiftIdle = st.GfxLatchedIdle;
					st.GfxShiftBitsLeft = 8;
					st.GfxMcLatch = 0;
					st.GfxLatchedValid = false;
				}
				unsigned int unusedCol = 0;
				unsigned char unusedFg = 0;
				ShiftGfxPixel(st, cr1, cr2, palette, bgColors, unusedCol, unusedFg);
			}
		}

		if (backBuf != nullptr)
		{
			unsigned int *dstLine = &backBuf[lineOffset];
			for (int p = 0; p < 8; p++)
			{
				int vicX = cycleStartX + p;
				if (vicX >= pixelsPerLine)
				{
					vicX -= pixelsPerLine;
				}
				const int frameX = (vicX >= leftWrap) ? (vicX - leftWrap) : ((vicX < 376) ? (vicX + 8) : -1);
				if (frameX >= 0)
				{
					dstLine[frameX] = borderCol;
				}
			}
		}
	}
	else if (visibleCycle || spriteWorkMask != 0 || hasBorderCompareCycle || !st.MainBorder ||
	         hasCycGfx || st.GfxLatchedValid || st.GfxShiftBitsLeft > 0)
	{
		const int leftCmp  = ((cr2 & VIC_CR2_CSEL) != 0) ? 24 : 31;
		const int rightCmp = ((cr2 & VIC_CR2_CSEL) != 0) ? 344 : 335;
		const int topCmp   = ((cr1 & VIC_CR1_RSEL) != 0) ? 51 : 55;
		const int botCmp   = ((cr1 & VIC_CR1_RSEL) != 0) ? 251 : 247;

		const unsigned int sprMc0 = palette[emu->ioMem[0x25] & 0x0Fu];
		const unsigned int sprMc1 = palette[emu->ioMem[0x26] & 0x0Fu];
		unsigned int sprCol[8];
		int sprXCoord[8];
		if (spriteWorkMask != 0)
		{
			const unsigned char msb = emu->ioMem[0x10];
			for (int s = 0; s < 8; s++)
			{
				if ((spriteWorkMask & (1u << s)) != 0)
				{
					sprCol[s] = palette[emu->ioMem[0x27 + s] & 0x0Fu];
					sprXCoord[s] = static_cast<int>(emu->ioMem[s * 2]) | (((msb & (1u << s)) != 0) ? 256 : 0);
				}
			}
		}

		unsigned int *dstLine = (backBuf != nullptr) ? &backBuf[lineOffset] : nullptr;
		const unsigned char sprPriReg = emu->ioMem[0x1B];
		const unsigned char sprMcReg = emu->ioMem[0x1C];
		const unsigned char sprExpXReg = emu->ioMem[0x1D];
		unsigned char newSS = 0;
		unsigned char newSB = 0;

		for (int p = 0; p < 8; p++)
		{
			int vicX = cycleStartX + p;
			if (vicX >= pixelsPerLine)
			{
				vicX -= pixelsPerLine;
			}

			if (p == 4 && hasCycGfx)
			{
				st.GfxLatchedBits = cycGfxBits;
				st.GfxLatchedVm = cycGfxVm;
				st.GfxLatchedColor = cycGfxColor;
				st.GfxLatchedIdle = cycGfxIdle;
				st.GfxLatchedValid = true;
			}

			if (vicX == rightCmp)
			{
				st.MainBorder = true;
			}
			if (vicX == leftCmp)
			{
				if (raster == botCmp)
				{
					st.VertBorder = true;
				}
				if (raster == topCmp && ((cr1 & VIC_CR1_DEN) != 0))
				{
					st.VertBorder = false;
				}
				if (!st.VertBorder)
				{
					st.MainBorder = false;
				}
			}

			if (st.GfxLatchedValid && ((vicX & 7) == (st.GfxLatchedIdle ? 0 : xScroll)))
			{
				st.GfxShiftReg = st.GfxLatchedBits;
				st.GfxShiftVm = st.GfxLatchedVm;
				st.GfxShiftColor = st.GfxLatchedColor;
				st.GfxShiftIdle = st.GfxLatchedIdle;
				st.GfxShiftBitsLeft = 8;
				st.GfxMcLatch = 0;
				st.GfxLatchedValid = false;
			}

			unsigned int gfxColor = borderCol;
			unsigned char gfxFg = 0;
			ShiftGfxPixel(st, cr1, cr2, palette, bgColors, gfxColor, gfxFg);

			unsigned char winner = 0xFFu;
			unsigned int winColor = 0;
			if (spriteWorkMask != 0)
			{
				unsigned char sprMask = 0;
				for (int s = 0; s < 8; s++)
				{
					const unsigned char sBit = static_cast<unsigned char>(1u << s);
					if ((spriteWorkMask & sBit) == 0)
					{
						continue;
					}
					if (!st.SprShiftActive[s] && ((st.ActiveSpriteMask & sBit) != 0) && vicX == sprXCoord[s])
					{
						st.SprShiftActive[s] = true;
						st.ShiftingSpriteMask |= sBit;
						st.SprShiftReg[s] = (static_cast<unsigned int>(st.SprData[s][0]) << 16) |
						                    (static_cast<unsigned int>(st.SprData[s][1]) << 8) |
						                    static_cast<unsigned int>(st.SprData[s][2]);
						st.SprShiftBitsLeft[s] = 24;
						st.SprExpandXToggle[s] = false;
						st.SprMcToggle[s] = false;
						st.SprMcLatched[s] = 0;
					}
					if (!st.SprShiftActive[s])
					{
						continue;
					}

					const bool expandX = (sprExpXReg & sBit) != 0;
					const bool multicolor = (sprMcReg & sBit) != 0;
					unsigned char pixCode = 0;

					if (expandX && st.SprExpandXToggle[s])
					{
						pixCode = st.SprMcLatched[s];
					}
					else if (multicolor && st.SprMcToggle[s])
					{
						pixCode = st.SprMcLatched[s];
						st.SprMcToggle[s] = false;
					}
					else if (st.SprShiftBitsLeft[s] > 0)
					{
						if (multicolor)
						{
							pixCode = static_cast<unsigned char>((st.SprShiftReg[s] >> 22) & 0x03u);
							st.SprShiftReg[s] = (st.SprShiftReg[s] << 2) & 0xFFFFFFu;
							st.SprShiftBitsLeft[s] -= 2;
							st.SprMcToggle[s] = true;
						}
						else
						{
							const unsigned char bitOut = static_cast<unsigned char>((st.SprShiftReg[s] >> 23) & 0x01u);
							st.SprShiftReg[s] = (st.SprShiftReg[s] << 1) & 0xFFFFFFu;
							st.SprShiftBitsLeft[s]--;
							pixCode = bitOut ? 2u : 0u;
						}
						st.SprMcLatched[s] = pixCode;
					}

					if (expandX)
					{
						st.SprExpandXToggle[s] = !st.SprExpandXToggle[s];
					}
					if (st.SprShiftBitsLeft[s] <= 0 &&
					    (!expandX || !st.SprExpandXToggle[s]) &&
					    (!multicolor || !st.SprMcToggle[s]))
					{
						st.SprShiftActive[s] = false;
						st.ShiftingSpriteMask = static_cast<unsigned char>(st.ShiftingSpriteMask & ~sBit);
					}

					if (pixCode != 0)
					{
						sprMask |= sBit;
						if (winner == 0xFFu)
						{
							winner = static_cast<unsigned char>(s);
							if (pixCode == 1u)
							{
								winColor = sprMc0;
							}
							else if (pixCode == 3u)
							{
								winColor = sprMc1;
							}
							else
							{
								winColor = sprCol[s];
							}
						}
					}
				}

				if ((sprMask & static_cast<unsigned char>(sprMask - 1u)) != 0)
				{
					newSS |= sprMask;
				}
				if (sprMask != 0 && gfxFg != 0)
				{
					newSB |= sprMask;
				}
			}

			if (dstLine != nullptr)
			{
				const int frameX = (vicX >= leftWrap) ? (vicX - leftWrap) : ((vicX < 376) ? (vicX + 8) : -1);
				if (frameX >= 0)
				{
					if (st.MainBorder)
					{
						dstLine[frameX] = borderCol;
					}
					else if (winner != 0xFFu && (((sprPriReg & (1u << winner)) == 0) || gfxFg == 0))
					{
						dstLine[frameX] = winColor;
					}
					else
					{
						dstLine[frameX] = gfxColor;
					}
				}
			}
		}

		if (newSS != 0)
		{
			const bool wasZero = (emu->ioMem[0x01E] == 0);
			emu->ioMem[0x01E] |= newSS;
			if (wasZero)
			{
				emu->RaiseVicIRQ(VIC_IRQ_SPRITE_SPRITE);
			}
		}
		if (newSB != 0)
		{
			const bool wasZero = (emu->ioMem[0x01F] == 0);
			emu->ioMem[0x01F] |= newSB;
			if (wasZero)
			{
				emu->RaiseVicIRQ(VIC_IRQ_SPRITE_DATA);
			}
		}
	}

	// End-of-line vertical border check and frame commit
	if (cyc == cyclesPerLine)
	{
		const int topCmp = ((cr1 & VIC_CR1_RSEL) != 0) ? 51 : 55;
		const int botCmp = ((cr1 & VIC_CR1_RSEL) != 0) ? 251 : 247;
		if (raster == botCmp)
		{
			st.VertBorder = true;
		}
		if (raster == topCmp && ((cr1 & VIC_CR1_DEN) != 0))
		{
			st.VertBorder = false;
		}
		if (raster == lastVisibleRaster && frmm64Screeen != nullptr)
		{
			frmm64Screeen->CommitScanlineFrame();
		}
	}

	// Advance cycle and raster line
	st.Cycle++;
	if (st.Cycle > cyclesPerLine)
	{
		st.Cycle = 1;
		emu->VicRasterLine++;
		if (emu->VicRasterLine >= linesPerFrame)
		{
			emu->VicRasterLine = 0;
		}
		emu->SyncVicRasterRegs();
	}
	emu->VicCycleAccum = st.Cycle - 1;
}
