//---------------------------------------------------------------------------

#ifndef VicIIH
#define VicIIH
//---------------------------------------------------------------------------
#define uchar unsigned char

#pragma pack(push, 1)
//    Data Structure mSpriteXY
//    Purpose: Packed X/Y coordinate pair for a single VIC-II hardware sprite ($D000-$D00F)
struct mSpriteXY
{
	uchar X;
	uchar Y;
};

//    Data Structure mVic2
//    Purpose: Packed register map mirroring the MOS 6569/6567 VIC-II I/O space ($D000-$D030; exact size 0x31 bytes)
struct mVic2
{
	mSpriteXY Sprite[8];  // $D000 - $D00F (16 bytes)
	uchar MSBSpriteX;       // $D010 - Sprite 0-7 X-coord MSB
	uchar CR1;              // $D011 - Control Register 1 (VIC control)
	uchar Raster;           // $D012 - Raster counter
	uchar LightPenX;        // $D013 - Light pen X
	uchar LightPenY;        // $D014 - Light pen Y
	uchar SpriteEnable;     // $D015 - Sprite enabled bits
	uchar CR2;              // $D016 - Control Register 2
	uchar SpriteExpandY;    // $D017 - Sprite Y-expansion
	uchar MemPointers;      // $D018 - Memory pointers (screen/charset)
	uchar IRQFlags;         // $D019 - Interrupt request flags
	uchar IRQEnable;        // $D01A - Interrupt mask/enable
	uchar SpritePriority;   // $D01B - Sprite-background priority
	uchar SpriteMulticolor; // $D01C - Sprite multicolor mode
	uchar SpriteExpandX;    // $D01D - Sprite X-expansion
	uchar SpriteCollision;  // $D01E - Sprite-sprite collision
	uchar DataCollision;    // $D01F - Sprite-background collision
	uchar BorderColor;      // $D020 - Border color
	uchar BgColor[4];       // $D021 - $D024 - Background colors 0-3
	uchar SpriteMColor[2];  // $D025 - $D026 - Sprite multicolor 0-1
	uchar SpriteColor[8];   // $D027 - $D02E - Sprite 0-7 colors
	uchar KeyMatrix;        // $D02F - Extended keyboard lines (C128 only, unused on C64)
	uchar ClockRate;        // $D030 - 2MHz clock control (C128 only, unused on C64)
};
#pragma pack(pop)

static_assert(sizeof(mVic2) == 0x31, "mVic2 register map size mismatch");

constexpr unsigned char VIC_CR1_YSCROLL_MASK = 0x07;
constexpr unsigned char VIC_CR1_RSEL         = 0x08;
constexpr unsigned char VIC_CR1_DEN          = 0x10;
constexpr unsigned char VIC_CR1_BMM          = 0x20;
constexpr unsigned char VIC_CR1_ECM          = 0x40;
constexpr unsigned char VIC_CR1_RST8         = 0x80;

constexpr unsigned char VIC_CR2_XSCROLL_MASK = 0x07;
constexpr unsigned char VIC_CR2_CSEL         = 0x08;
constexpr unsigned char VIC_CR2_MCM          = 0x10;
constexpr unsigned char VIC_CR2_RES          = 0x20;
constexpr unsigned char VIC_CR2_UNUSED_MASK  = 0xC0;

constexpr int VIC_LINES_PER_FRAME            = 312;
constexpr int VIC_CYCLES_PER_LINE            = 63;
constexpr int VIC_NTSC_LINES_PER_FRAME       = 263;
constexpr int VIC_NTSC_CYCLES_PER_LINE       = 65;
constexpr int VIC_NTSC_FIRST_VISIBLE_RASTER  = 23;
constexpr int VIC_NTSC_LAST_VISIBLE_RASTER   = 262;
constexpr int VIC_CYCLES_PER_FRAME           = VIC_LINES_PER_FRAME * VIC_CYCLES_PER_LINE; // 19656
constexpr int VIC_PIXELS_PER_LINE            = VIC_CYCLES_PER_LINE * 8; // 504
constexpr int VIC_FIRST_CYCLE_X              = 404; // $194
constexpr int VIC_FIRST_VISIBLE_RASTER       = 7;
constexpr int VIC_LAST_VISIBLE_RASTER        = 294;
constexpr int VIC_FIRST_ACTIVE_RASTER        = 51;
constexpr int VIC_LAST_ACTIVE_RASTER         = 250;
constexpr int VIC_BADLINE_FIRST_RASTER       = 48;  // $30
constexpr int VIC_BADLINE_LAST_RASTER        = 247; // $F7
constexpr int VIC_BADLINE_STOLEN_CYCLES      = 40;
constexpr double C64_PAL_PHI2_HZ             = 985248.0;
constexpr double C64_NTSC_PHI2_HZ            = 1022727.0;

//    Data Structure VideoStandard
//    Purpose: Selects PAL or NTSC video timing, raster dimensions, and system PHI2 clock rate
enum class VideoStandard : unsigned char
{
	PAL = 0,
	NTSC = 1
};

constexpr unsigned char VIC_IRQ_RASTER             = 0x01;
constexpr unsigned char VIC_IRQ_SPRITE_DATA        = 0x02;
constexpr unsigned char VIC_IRQ_SPRITE_SPRITE      = 0x04;
constexpr unsigned char VIC_IRQ_LIGHTPEN           = 0x08;
constexpr unsigned char VIC_IRQ_UNUSED_MASK        = 0x70;
constexpr unsigned char VIC_IRQ_ANY                = 0x80;
constexpr unsigned char VIC_IRQ_ENABLE_UNUSED_MASK = 0xF0;

class mEmulator;

//    Data Structure mVicState
//    Purpose: Internal cycle-exact VIC-II pipeline state covering counters, badlines, borders, shift registers, sprites, and light pen
struct mVicState
{
	int Cycle;
	unsigned short Vc;
	unsigned short VcBase;
	unsigned char Rc;
	unsigned char Vmli;
	bool DisplayState;
	bool BadlineNow;
	bool MainBorder;
	bool VertBorder;
	unsigned char VmData[40];
	unsigned char ColorData[40];
	unsigned char GfxLatchedBits;
	unsigned char GfxLatchedVm;
	unsigned char GfxLatchedColor;
	bool GfxLatchedIdle;
	bool GfxLatchedValid;
	unsigned char GfxShiftReg;
	unsigned char GfxShiftVm;
	unsigned char GfxShiftColor;
	bool GfxShiftIdle;
	int GfxShiftBitsLeft;
	unsigned char GfxMcLatch;
	unsigned char SprMc[8];
	unsigned char SprMcBase[8];
	unsigned char SprPtr[8];
	bool SprDma[8];
	bool SprDisplay[8];
	bool SprExpFlipFlop[8];
	unsigned char SprData[8][3];
	unsigned int SprShiftReg[8];
	int SprShiftBitsLeft[8];
	bool SprShiftActive[8];
	bool SprExpandXToggle[8];
	bool SprMcToggle[8];
	unsigned char SprMcLatched[8];
	unsigned char ActiveSpriteMask;
	unsigned char ShiftingSpriteMask;
	int BaLowCycles;
	unsigned char RefreshCounter;
	unsigned char LastBusByte;
	bool LightPenLatched;
	bool PrevLightPenLow;
};

void VicResetInternalState(mEmulator *emu);
bool VicIsStealingCycle(const mEmulator *emu);
bool VicIsStallingWrite(const mEmulator *emu);
void VicStepOneCycle(mEmulator *emu);
void VicOnWriteCR1(mEmulator *emu, unsigned char val);
void VicOnWriteSpriteExpandY(mEmulator *emu, unsigned char val);
void VicNotifyLightPenPin(mEmulator *emu, bool pinLow);

extern mVic2 *Vic2;
#endif

