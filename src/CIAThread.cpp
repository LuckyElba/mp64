//---------------------------------------------------------------------------

#include <cctype>
#include <cstdint>
#include <cstring>
#include "AppHost.h"
#include "CIAThread.h"
#include "main.h"
#include "Diskdrive1541.h"
#include "Drive1541Hw.h"
#include "../res/resource.h"

C64Key *KeyBuffer = nullptr;
int KeyBufferSize = 0;

namespace
{
const double kPhi2Hz = 985248.0;

//    Data Structure KeyMapEntry
//    Purpose: Maps an ASCII character to its C64 keyboard matrix column, row, and shift requirement
struct KeyMapEntry
{
	char ch;
	unsigned char col;
	unsigned char row;
	bool shifted;
};

const KeyMapEntry kKeyMap[] =
{
	// Column 0
	{'\b',   0, 0, false},
	{'\r',   0, 1, false},
	{'\n',   0, 1, false},
	// Column 1
	{'3',    1, 0, false}, {'#', 1, 0, true},
	{'W',    1, 1, false},
	{'A',    1, 2, false},
	{'4',    1, 3, false}, {'$', 1, 3, true},
	{'Z',    1, 4, false},
	{'S',    1, 5, false},
	{'E',    1, 6, false},
	// Column 2
	{'5',    2, 0, false}, {'%', 2, 0, true},
	{'R',    2, 1, false},
	{'D',    2, 2, false},
	{'6',    2, 3, false}, {'&', 2, 3, true},
	{'C',    2, 4, false},
	{'F',    2, 5, false},
	{'T',    2, 6, false},
	{'X',    2, 7, false},
	// Column 3
	{'7',    3, 0, false}, {'\'', 3, 0, true},
	{'Y',    3, 1, false},
	{'G',    3, 2, false},
	{'8',    3, 3, false}, {'(', 3, 3, true},
	{'B',    3, 4, false},
	{'H',    3, 5, false},
	{'U',    3, 6, false},
	{'V',    3, 7, false},
	// Column 4
	{'9',    4, 0, false}, {')', 4, 0, true},
	{'I',    4, 1, false},
	{'J',    4, 2, false},
	{'0',    4, 3, false},
	{'M',    4, 4, false},
	{'K',    4, 5, false},
	{'O',    4, 6, false},
	{'N',    4, 7, false},
	// Column 5
	{'+',    5, 0, false},
	{'P',    5, 1, false},
	{'L',    5, 2, false},
	{'-',    5, 3, false},
	{'.',    5, 4, false}, {'>', 5, 4, true},
	{':',    5, 5, false}, {'[', 5, 5, true},
	{'@',    5, 6, false},
	{',',    5, 7, false}, {'<', 5, 7, true},
	// Column 6
	{'*',    6, 1, false},
	{';',    6, 2, false}, {']', 6, 2, true},
	{'=',    6, 5, false},
	{'^',    6, 6, false},
	{'/',    6, 7, false}, {'?', 6, 7, true},
	// Column 7
	{'1',    7, 0, false}, {'!', 7, 0, true},
	{'2',    7, 3, false}, {'"', 7, 3, true},
	{' ',    7, 4, false},
	{'Q',    7, 6, false},
	{'\x1B', 7, 7, false},
};

std::mutex gKeyBufferMutex;
int gKeyReadPos = 0;
int gKeyWritePos = 0;
int gKeyCount = 0;

//    Data Structure C64ShiftMode
//    Purpose: Specifies whether a host virtual key preserves natural shift state or forces C64 Shift on or off
enum class C64ShiftMode : unsigned char
{
	Natural = 0,
	ForceShiftOn,
	ForceShiftOff
};

//    Data Structure C64KeyMapping
//    Purpose: Describes a mapped C64 matrix coordinate and shift mode for a host Windows virtual key
struct C64KeyMapping
{
	unsigned char col;
	unsigned char row;
	C64ShiftMode shiftMode;
};

//    Data Structure ActiveHostKey
//    Purpose: Tracks live press/deferred-release state of a host key so fast taps remain visible to C64 KERNAL scans
struct ActiveHostKey
{
	bool down;
	bool pendingRelease;
	int seenScans;
	ULONGLONG releaseTickMs;
	unsigned long long releaseCycle;
	C64KeyMapping map;
};

std::mutex gLiveKeyMutex;
ActiveHostKey gPressedKeys[256] = {};
bool gRestoreKeyDown = false;
std::atomic<uint64_t> gLiveMatrixBits(0xFFFFFFFFFFFFFFFFULL);
std::atomic<int> gLiveActiveCount(0);
std::atomic<bool> gHasPendingRelease(false);

//    Function IsStandaloneModifierVk
//    Function Purpose: Checks whether a virtual key code is a standalone Shift or Control modifier key
//    Function Inputs: vk - Windows virtual-key code
//    Function Output: true if vk is Shift or Control (left, right, or generic)
bool IsStandaloneModifierVk(WORD vk)
{
	return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
	       vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL;
}

//    Function MapVirtualKeyToC64
//    Function Purpose: Translates a Windows virtual-key code and Shift state into a C64 keyboard matrix coordinate and shift mode
//    Function Inputs: vk - Windows virtual-key code; shiftDown - true if Shift is currently held
//    Function Output: outMap - resolved C64 key mapping; returns true if the key is mapped
bool MapVirtualKeyToC64(WORD vk, bool shiftDown, C64KeyMapping &outMap)
{
	if (vk >= 'A' && vk <= 'Z')
	{
		static const unsigned char kLetterMap[26][2] = {
			{1, 2}, // A
			{3, 4}, // B
			{2, 4}, // C
			{2, 2}, // D
			{1, 6}, // E
			{2, 5}, // F
			{3, 2}, // G
			{3, 5}, // H
			{4, 1}, // I
			{4, 2}, // J
			{4, 5}, // K
			{5, 2}, // L
			{4, 4}, // M
			{4, 7}, // N
			{4, 6}, // O
			{5, 1}, // P
			{7, 6}, // Q
			{2, 1}, // R
			{1, 5}, // S
			{2, 6}, // T
			{3, 6}, // U
			{3, 7}, // V
			{1, 1}, // W
			{2, 7}, // X
			{3, 1}, // Y
			{1, 4}  // Z
		};
		outMap = { kLetterMap[vk - 'A'][0], kLetterMap[vk - 'A'][1], C64ShiftMode::Natural };
		return true;
	}

	if (vk >= '0' && vk <= '9')
	{
		static const unsigned char kDigitUnshifted[10][2] = {
			{4, 3}, // 0
			{7, 0}, // 1
			{7, 3}, // 2
			{1, 0}, // 3
			{1, 3}, // 4
			{2, 0}, // 5
			{2, 3}, // 6
			{3, 0}, // 7
			{3, 3}, // 8
			{4, 0}  // 9
		};
		static const C64KeyMapping kDigitShifted[10] = {
			{4, 0, C64ShiftMode::ForceShiftOn},  // )
			{7, 0, C64ShiftMode::ForceShiftOn},  // !
			{5, 6, C64ShiftMode::ForceShiftOff}, // @
			{1, 0, C64ShiftMode::ForceShiftOn},  // #
			{1, 3, C64ShiftMode::ForceShiftOn},  // $
			{2, 0, C64ShiftMode::ForceShiftOn},  // %
			{6, 6, C64ShiftMode::ForceShiftOff}, // ^ (up arrow)
			{2, 3, C64ShiftMode::ForceShiftOn},  // &
			{6, 1, C64ShiftMode::ForceShiftOff}, // *
			{3, 3, C64ShiftMode::ForceShiftOn}   // (
		};
		int idx = static_cast<int>(vk - '0');
		if (!shiftDown)
		{
			outMap = { kDigitUnshifted[idx][0], kDigitUnshifted[idx][1], C64ShiftMode::Natural };
		}
		else
		{
			outMap = kDigitShifted[idx];
		}
		return true;
	}

	if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
	{
		static const unsigned char kNumpadMap[10][2] = {
			{4, 3}, {7, 0}, {7, 3}, {1, 0}, {1, 3},
			{2, 0}, {2, 3}, {3, 0}, {3, 3}, {4, 0}
		};
		int idx = static_cast<int>(vk - VK_NUMPAD0);
		outMap = { kNumpadMap[idx][0], kNumpadMap[idx][1], C64ShiftMode::ForceShiftOff };
		return true;
	}

	switch (vk)
	{
		case VK_BACK:
		case VK_DELETE:   outMap = { 0, 0, C64ShiftMode::Natural }; return true;
		case VK_INSERT:   outMap = { 0, 0, C64ShiftMode::ForceShiftOn }; return true;
		case VK_RETURN:   outMap = { 0, 1, C64ShiftMode::Natural }; return true;
		case VK_SPACE:    outMap = { 7, 4, C64ShiftMode::Natural }; return true;
		case VK_ESCAPE:   outMap = { 7, 7, C64ShiftMode::Natural }; return true;
		case VK_HOME:     outMap = { 6, 3, C64ShiftMode::Natural }; return true;
		case VK_SHIFT:
		case VK_LSHIFT:   outMap = { 1, 7, C64ShiftMode::Natural }; return true;
		case VK_RSHIFT:   outMap = { 6, 4, C64ShiftMode::Natural }; return true;
		case VK_CONTROL:
		case VK_LCONTROL:
		case VK_RCONTROL: outMap = { 7, 2, C64ShiftMode::Natural }; return true;
		case VK_TAB:      outMap = { 7, 5, C64ShiftMode::Natural }; return true;
		case VK_RIGHT:    outMap = { 0, 2, C64ShiftMode::Natural }; return true;
		case VK_LEFT:     outMap = { 0, 2, C64ShiftMode::ForceShiftOn }; return true;
		case VK_DOWN:     outMap = { 0, 7, C64ShiftMode::Natural }; return true;
		case VK_UP:       outMap = { 0, 7, C64ShiftMode::ForceShiftOn }; return true;
		case VK_F1:       outMap = { 0, 4, C64ShiftMode::Natural }; return true;
		case VK_F2:       outMap = { 0, 4, C64ShiftMode::ForceShiftOn }; return true;
		case VK_F3:       outMap = { 0, 5, C64ShiftMode::Natural }; return true;
		case VK_F4:       outMap = { 0, 5, C64ShiftMode::ForceShiftOn }; return true;
		case VK_F5:       outMap = { 0, 6, C64ShiftMode::Natural }; return true;
		case VK_F6:       outMap = { 0, 6, C64ShiftMode::ForceShiftOn }; return true;
		case VK_F7:       outMap = { 0, 3, C64ShiftMode::Natural }; return true;
		case VK_F8:       outMap = { 0, 3, C64ShiftMode::ForceShiftOn }; return true;
		case VK_OEM_MINUS:
			outMap = { 5, 3, C64ShiftMode::ForceShiftOff };
			return true;
		case VK_OEM_PLUS:
			outMap = shiftDown
				? C64KeyMapping{ 5, 0, C64ShiftMode::ForceShiftOff }  // +
				: C64KeyMapping{ 6, 5, C64ShiftMode::ForceShiftOff }; // =
			return true;
		case VK_OEM_4:    outMap = { 5, 5, C64ShiftMode::ForceShiftOn }; return true;  // [
		case VK_OEM_6:    outMap = { 6, 2, C64ShiftMode::ForceShiftOn }; return true;  // ]
		case VK_OEM_1:
			outMap = shiftDown
				? C64KeyMapping{ 5, 5, C64ShiftMode::ForceShiftOff }  // :
				: C64KeyMapping{ 6, 2, C64ShiftMode::ForceShiftOff }; // ;
			return true;
		case VK_OEM_7:
			outMap = shiftDown
				? C64KeyMapping{ 7, 3, C64ShiftMode::ForceShiftOn }   // "
				: C64KeyMapping{ 3, 0, C64ShiftMode::ForceShiftOn };  // '
			return true;
		case VK_OEM_COMMA:  outMap = { 5, 7, C64ShiftMode::Natural }; return true;
		case VK_OEM_PERIOD: outMap = { 5, 4, C64ShiftMode::Natural }; return true;
		case VK_OEM_2:      outMap = { 6, 7, C64ShiftMode::Natural }; return true;
		case VK_OEM_3:      outMap = { 7, 1, C64ShiftMode::Natural }; return true;
		case VK_OEM_5:      outMap = { 6, 0, C64ShiftMode::Natural }; return true;
		case VK_ADD:        outMap = { 5, 0, C64ShiftMode::ForceShiftOff }; return true;
		case VK_SUBTRACT:   outMap = { 5, 3, C64ShiftMode::ForceShiftOff }; return true;
		case VK_MULTIPLY:   outMap = { 6, 1, C64ShiftMode::ForceShiftOff }; return true;
		case VK_DIVIDE:     outMap = { 6, 7, C64ShiftMode::ForceShiftOff }; return true;
		case VK_DECIMAL:    outMap = { 5, 4, C64ShiftMode::ForceShiftOff }; return true;
		default:            return false;
	}
}

//    Function RebuildLiveMatrixLocked
//    Function Purpose: Recomputes the atomic 64-bit active-low C64 keyboard matrix snapshot from gPressedKeys (caller holds gLiveKeyMutex)
void RebuildLiveMatrixLocked()
{
	bool anyForceShiftOn = false;
	bool anyForceShiftOff = false;
	int activeCount = 0;
	bool anyPending = false;
	for (int vk = 0; vk < 256; vk++)
	{
		if (!gPressedKeys[vk].down && !gPressedKeys[vk].pendingRelease)
		{
			continue;
		}
		activeCount++;
		if (gPressedKeys[vk].pendingRelease)
		{
			anyPending = true;
		}
		if (gPressedKeys[vk].map.shiftMode == C64ShiftMode::ForceShiftOn)
		{
			anyForceShiftOn = true;
		}
		else if (gPressedKeys[vk].map.shiftMode == C64ShiftMode::ForceShiftOff)
		{
			anyForceShiftOff = true;
		}
	}

	uint64_t bits = 0xFFFFFFFFFFFFFFFFULL;
	for (int vk = 0; vk < 256; vk++)
	{
		if (!gPressedKeys[vk].down && !gPressedKeys[vk].pendingRelease)
		{
			continue;
		}
		if (anyForceShiftOff && (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT))
		{
			continue;
		}
		unsigned int bitIndex = static_cast<unsigned int>(gPressedKeys[vk].map.col) * 8u +
		                        static_cast<unsigned int>(gPressedKeys[vk].map.row);
		bits &= ~(1ULL << bitIndex);
	}

	if (anyForceShiftOn)
	{
		bits &= ~(1ULL << (1u * 8u + 7u));
	}

	gLiveActiveCount.store(activeCount, std::memory_order_release);
	gHasPendingRelease.store(anyPending, std::memory_order_release);
	gLiveMatrixBits.store(bits, std::memory_order_release);
}

//    Function IsPendingReleaseExpired
//    Function Purpose: Checks whether a deferred key release has exceeded its maximum hold window in CPU cycles or wall-clock time
//    Function Inputs: entry - active host key entry pending release; nowMs - current GetTickCount64 timestamp
//    Function Output: true if the deferred release should be completed immediately
bool IsPendingReleaseExpired(const ActiveHostKey &entry, ULONGLONG nowMs)
{
	if (Emu != nullptr && entry.releaseCycle > 0ULL && Emu->TotalCycles >= entry.releaseCycle)
	{
		return (Emu->TotalCycles - entry.releaseCycle) >= 1000000ULL;
	}
	return (nowMs - entry.releaseTickMs) >= 1500ULL;
}

//    Function ExpirePendingReleasesIfNeeded
//    Function Purpose: Releases any host keys whose deferred-release timeout has expired and rebuilds the live matrix bitmask
void ExpirePendingReleasesIfNeeded()
{
	if (!gHasPendingRelease.load(std::memory_order_acquire))
	{
		return;
	}
	std::lock_guard<std::mutex> lock(gLiveKeyMutex);
	const ULONGLONG now = ::GetTickCount64();
	bool dirty = false;
	for (int vk = 0; vk < 256; vk++)
	{
		ActiveHostKey &entry = gPressedKeys[vk];
		if (entry.pendingRelease && IsPendingReleaseExpired(entry, now))
		{
			entry.pendingRelease = false;
			entry.seenScans = 0;
			entry.releaseCycle = 0;
			dirty = true;
		}
	}
	if (dirty)
	{
		RebuildLiveMatrixLocked();
	}
}

//    Function NotifyLiveMatrixScanRead
//    Function Purpose: Increments seen-scan counters for pressed/pending keys when the C64 scans their column or row
//    Function Inputs: effA/effB - effective CIA1 port A and B lines; readPortB - true for Port B read, false for Port A read
void NotifyLiveMatrixScanRead(unsigned char effA, unsigned char effB, bool readPortB)
{
	if (gLiveActiveCount.load(std::memory_order_acquire) == 0)
	{
		return;
	}
	std::lock_guard<std::mutex> lock(gLiveKeyMutex);
	for (int vk = 0; vk < 256; vk++)
	{
		ActiveHostKey &entry = gPressedKeys[vk];
		if (!entry.down && !entry.pendingRelease)
		{
			continue;
		}
		const bool scanned = readPortB
			? ((effA & (1u << entry.map.col)) == 0)
			: ((effB & (1u << entry.map.row)) == 0);
		if (scanned && entry.seenScans < 16)
		{
			entry.seenScans++;
		}
	}
}

//    Function NotifyLiveMatrixPortLinesChanged
//    Function Purpose: Finalizes pending key releases once the C64 has scanned them at least twice and deselected their matrix lines (or expired)
//    Function Inputs: effA/effB - effective CIA1 port A and B lines
void NotifyLiveMatrixPortLinesChanged(unsigned char effA, unsigned char effB)
{
	if (!gHasPendingRelease.load(std::memory_order_acquire))
	{
		return;
	}
	std::lock_guard<std::mutex> lock(gLiveKeyMutex);
	const ULONGLONG now = ::GetTickCount64();
	bool dirty = false;
	for (int vk = 0; vk < 256; vk++)
	{
		ActiveHostKey &entry = gPressedKeys[vk];
		if (!entry.pendingRelease)
		{
			continue;
		}
		const bool lineDeselected = ((effA & (1u << entry.map.col)) != 0) &&
		                            ((effB & (1u << entry.map.row)) != 0);
		if ((entry.seenScans >= 2 && lineDeselected) || IsPendingReleaseExpired(entry, now))
		{
			entry.pendingRelease = false;
			entry.seenScans = 0;
			entry.releaseCycle = 0;
			dirty = true;
		}
	}
	if (dirty)
	{
		RebuildLiveMatrixLocked();
	}
}

//    Function AllocateKeyBufferLocked
//    Function Purpose: Reallocates and clears the circular queued-keypress buffer (caller holds gKeyBufferMutex)
//    Function Inputs: size - desired buffer capacity (defaults to DefaultKeyBufferSize if <= 0)
void AllocateKeyBufferLocked(int size)
{
	delete[] KeyBuffer;
	KeyBuffer = nullptr;
	if (size <= 0)
	{
		size = DefaultKeyBufferSize;
	}
	KeyBuffer = new C64Key[size];
	std::memset(KeyBuffer, 0, sizeof(C64Key) * static_cast<size_t>(size));
	KeyBufferSize = size;
	gKeyReadPos = 0;
	gKeyWritePos = 0;
	gKeyCount = 0;
}

//    Function PopKey
//    Function Purpose: Dequeues the next buffered keypress from KeyBuffer under gKeyBufferMutex
//    Function Output: outKey - dequeued C64Key; returns true if a key was available
bool PopKey(C64Key &outKey)
{
	std::lock_guard<std::mutex> lock(gKeyBufferMutex);
	if (KeyBuffer == nullptr || gKeyCount <= 0)
	{
		return false;
	}
	outKey = KeyBuffer[gKeyReadPos];
	std::memset(&KeyBuffer[gKeyReadPos], 0, sizeof(C64Key));
	gKeyReadPos = (gKeyReadPos + 1) % KeyBufferSize;
	gKeyCount--;
	return true;
}

//    Function FormatKeyLabel
//    Function Purpose: Converts a queued key character into a readable debug label (e.g., <RET>, <DEL>, <SPC>)
//    Function Inputs: ch - key character
//    Function Output: Human-readable label string
std::string FormatKeyLabel(char ch)
{
	switch (ch)
	{
		case '\r':
		case '\n': return "<RET>";
		case '\b': return "<DEL>";
		case '\x1B': return "<STOP>";
		case ' ': return "<SPC>";
		default:
		{
			char buf[2] = { ch, '\0' };
			return std::string(buf);
		}
	}
}

//    Function IncrementBcd
//    Function Purpose: Increments a packed two-digit BCD byte by 1 with decimal carry into the upper nibble
//    Function Inputs: val - packed BCD byte
//    Function Output: Incremented packed BCD byte
unsigned char IncrementBcd(unsigned char val)
{
	return ((val & 0x0F) >= 9)
		? static_cast<unsigned char>((val & 0xF0) + 0x10)
		: static_cast<unsigned char>(val + 1);
}

//    Function StepSingleTimer
//    Function Purpose: Advances a single MOS 6526 16-bit timer (startup delay, continuous or one-shot reload, PB6/PB7 toggle/pulse) by ticks
//    Function Inputs: timer/latch/ctrl/delay/pbToggle/pbPulse - timer state references; ticks - elapsed input ticks
//    Function Output: Number of timer underflows that occurred during this step
unsigned int StepSingleTimer(unsigned short &timer,
							 unsigned short latch,
							 unsigned char &ctrl,
							 unsigned char &delay,
							 bool &pbToggle,
							 bool &pbPulse,
							 unsigned int ticks)
{
	pbPulse = false;
	if ((ctrl & 0x01) == 0 || ticks == 0)
	{
		return 0;
	}

	if (delay > 0)
	{
		if (ticks <= delay)
		{
			delay = static_cast<unsigned char>(delay - ticks);
			return 0;
		}
		ticks -= delay;
		delay = 0;
	}

	const uint32_t toUnderflow = static_cast<uint32_t>(timer) + 1u;
	if (ticks < toUnderflow)
	{
		timer = static_cast<unsigned short>(timer - ticks);
		return 0;
	}

	if (ctrl & 0x08) // One-shot mode stops after single underflow
	{
		timer = latch;
		ctrl = static_cast<unsigned char>(ctrl & ~0x01);
		pbToggle = !pbToggle;
		pbPulse = (ticks == toUnderflow);
		return 1;
	}

	const uint32_t rem = ticks - toUnderflow;
	const uint32_t period = static_cast<uint32_t>(latch) + 1u;
	const uint32_t underflows = 1u + (rem / period);
	const uint32_t mod = rem % period;
	timer = static_cast<unsigned short>(latch - mod);
	if (underflows & 1u)
	{
		pbToggle = !pbToggle;
	}
	pbPulse = (mod == 0);
	return underflows;
}
} // namespace

//---------------------------------------------------------------------------
//    Function InitKeyBuffer
//    Function Purpose: Thread-safely initializes or resizes the global queued C64 keypress ring buffer
//    Function Inputs: size - requested buffer capacity
void InitKeyBuffer(int size)
{
	std::lock_guard<std::mutex> lock(gKeyBufferMutex);
	AllocateKeyBufferLocked(size);
}
//---------------------------------------------------------------------------
//    Function FreeKeyBuffer
//    Function Purpose: Thread-safely deallocates the global queued C64 keypress ring buffer and resets indices
void FreeKeyBuffer()
{
	std::lock_guard<std::mutex> lock(gKeyBufferMutex);
	delete[] KeyBuffer;
	KeyBuffer = nullptr;
	KeyBufferSize = 0;
	gKeyReadPos = 0;
	gKeyWritePos = 0;
	gKeyCount = 0;
}
//---------------------------------------------------------------------------
//    Function ConvertToC64Key
//    Function Purpose: Maps a wide ASCII character (case-insensitive for letters) to a C64Key matrix entry
//    Function Inputs: key - wide character to convert
//    Function Output: outKey - populated C64Key; returns true if supported
//    Error handling: Returns false for null, non-ASCII (> 0x7F), or unmapped characters
bool ConvertToC64Key(wchar_t key, C64Key &outKey)
{
	outKey = {};
	if (key == 0 || key > 0x7F)
	{
		return false;
	}

	char ch = static_cast<char>(key);
	if (ch >= 'a' && ch <= 'z')
	{
		ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
	}

	for (const KeyMapEntry &entry : kKeyMap)
	{
		if (entry.ch == ch)
		{
			outKey.col = entry.col;
			outKey.row = entry.row;
			outKey.shifted = entry.shifted ? 1 : 0;
			outKey.ch = ch;
			return true;
		}
	}
	return false;
}
//---------------------------------------------------------------------------
//    Function SendKeypress
//    Function Purpose: Converts a character to a C64Key and enqueues it into the keypress buffer for automated typing
//    Function Inputs: key - wide character to enqueue
//    Function Output: true if enqueued; false if unmapped or buffer is full
//    Error handling: Lazily allocates KeyBuffer if uninitialized and rejects enqueue when full
bool SendKeypress(wchar_t key)
{
	C64Key c64Key;
	if (!ConvertToC64Key(key, c64Key))
	{
		return false;
	}

	std::lock_guard<std::mutex> lock(gKeyBufferMutex);
	if (KeyBuffer == nullptr || KeyBufferSize <= 0)
	{
		AllocateKeyBufferLocked(DefaultKeyBufferSize);
	}
	if (gKeyCount >= KeyBufferSize)
	{
		return false;
	}

	KeyBuffer[gKeyWritePos] = c64Key;
	gKeyWritePos = (gKeyWritePos + 1) % KeyBufferSize;
	gKeyCount++;
	return true;
}
//---------------------------------------------------------------------------
//    Function HandleC64KeyDown
//    Function Purpose: Records a live host key press into the C64 keyboard matrix, or triggers RESTORE NMI on Page Up (VK_PRIOR)
//    Function Inputs: vk - Windows virtual-key code; shiftDown - current Shift modifier state
//    Function Output: true if the key was handled by the C64 keyboard mapping
//    Error handling: Ignores out-of-range virtual keys (>= 256) and auto-repeat presses for already-down keys
bool HandleC64KeyDown(WORD vk, bool shiftDown)
{
	if (vk == VK_PRIOR)
	{
		bool fireNmi = false;
		{
			std::lock_guard<std::mutex> lock(gLiveKeyMutex);
			if (!gRestoreKeyDown)
			{
				gRestoreKeyDown = true;
				fireNmi = true;
			}
		}
		if (fireNmi && cia2 != nullptr)
		{
			cia2->TriggerRestoreNMI();
		}
		return true;
	}
	if (vk >= 256)
	{
		return false;
	}

	{
		std::lock_guard<std::mutex> lock(gLiveKeyMutex);
		if (gPressedKeys[vk].down)
		{
			return true;
		}

		C64KeyMapping map;
		if (!MapVirtualKeyToC64(vk, shiftDown, map))
		{
			return false;
		}
		gPressedKeys[vk].down = true;
		gPressedKeys[vk].pendingRelease = false;
		gPressedKeys[vk].seenScans = 0;
		gPressedKeys[vk].releaseTickMs = 0;
		gPressedKeys[vk].releaseCycle = 0;
		gPressedKeys[vk].map = map;
		RebuildLiveMatrixLocked();
	}
	return true;
}
//---------------------------------------------------------------------------
//    Function HandleC64KeyUp
//    Function Purpose: Releases a host key from the C64 keyboard matrix, deferring release for brief taps until scanned by the C64
//    Function Inputs: vk - Windows virtual-key code
//    Function Output: true if the key was tracked as pressed or pending release
//    Error handling: Returns false for virtual keys >= 256
bool HandleC64KeyUp(WORD vk)
{
	if (vk == VK_PRIOR)
	{
		std::lock_guard<std::mutex> lock(gLiveKeyMutex);
		bool wasDown = gRestoreKeyDown;
		gRestoreKeyDown = false;
		return wasDown;
	}
	if (vk >= 256)
	{
		return false;
	}

	std::lock_guard<std::mutex> lock(gLiveKeyMutex);
	if (!gPressedKeys[vk].down)
	{
		return gPressedKeys[vk].pendingRelease;
	}
	gPressedKeys[vk].down = false;
	if (!IsStandaloneModifierVk(vk) && gPressedKeys[vk].seenScans < 2)
	{
		gPressedKeys[vk].pendingRelease = true;
		gPressedKeys[vk].releaseTickMs = ::GetTickCount64();
		gPressedKeys[vk].releaseCycle = (Emu != nullptr) ? Emu->TotalCycles : 0ULL;
	}
	else
	{
		gPressedKeys[vk].pendingRelease = false;
		gPressedKeys[vk].seenScans = 0;
		gPressedKeys[vk].releaseCycle = 0;
	}
	RebuildLiveMatrixLocked();
	return true;
}
//---------------------------------------------------------------------------
//    Function ReleaseAllC64Keys
//    Function Purpose: Clears all live pressed keys, RESTORE state, and resets the atomic keyboard matrix to all-released (all 1s)
void ReleaseAllC64Keys()
{
	std::lock_guard<std::mutex> lock(gLiveKeyMutex);
	std::memset(gPressedKeys, 0, sizeof(gPressedKeys));
	gRestoreKeyDown = false;
	gLiveActiveCount.store(0, std::memory_order_release);
	gHasPendingRelease.store(false, std::memory_order_release);
	gLiveMatrixBits.store(0xFFFFFFFFFFFFFFFFULL, std::memory_order_release);
}
//---------------------------------------------------------------------------
//    Function MOS6526::UpdateOutput
//    Function Purpose: Drains queued CIA debug log messages onto the CIA Debug window (and 1541 messages onto the main debug window)
//    Error handling: Returns early during shutdown/termination and checks window liveness before logging
void MOS6526::UpdateOutput()
{
	std::deque<std::string> batch;
	{
		std::lock_guard<std::mutex> lock(FLogMutex);
		batch.swap(FLogQueue);
	}

	if (FStopRequested.load(std::memory_order_acquire) || AppHost::IsTerminated())
	{
		return;
	}

	bool canLogDebug = (frmDebug != nullptr && frmDebug->IsAlive());
	bool canLogMain = (mainform != nullptr && mainform->IsAlive());

	for (const std::string &msg : batch)
	{
		if (canLogDebug)
		{
			frmDebug->Output(msg);
		}
		if (canLogMain && std::strstr(msg.c_str(), "1541 ") != nullptr)
		{
			mainform->Output(msg);
		}
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::MOS6526
//    Function Purpose: Initializes CIA registers to power-on defaults, creates synchronization events, and captures QPC timing baseline
//    Function Inputs: CreateSuspended - legacy thread creation flag (unused in sync mode); baseAddr - I/O base ($DC00/$DD00); chipName - label for logs
MOS6526::MOS6526(bool CreateSuspended, unsigned short baseAddr, const char *chipName)
	: FReqEvent(nullptr),
	  FDoneEvent(nullptr),
	  FStopEvent(nullptr),
	  FReqOp(CIAReqOp::None),
	  FReqReg(0),
	  FReqVal(0),
	  FReqResult(0xFF),
	  FStopRequested(false),
	  FJoined(false),
	  FFlagPinPending(false),
	  FCntPulsesPending(0),
	  FSdrInputPending(false),
	  FSdrInputByte(0),
	  FSyncMode(true),
	  FBaseAddr(baseAddr),
	  FChipName(chipName),
	  FPhi2Hz(kPhi2Hz),
	  FCycleAccum(0.0),
	  FTodAccumSec(0.0),
	  FOneShotBGuardReads(0),
	  FIntLine(false),
	  FPra(0xFF),
	  FPrb(0xFF),
	  FDdra(0x00),
	  FDdrb(0x00),
	  FTimerA(0xFFFF),
	  FLatchA(0xFFFF),
	  FTimerB(0xFFFF),
	  FLatchB(0xFFFF),
	  FTimerADelay(0),
	  FTimerBDelay(0),
	  FTimerAPb6Toggle(false),
	  FTimerAPb6Pulse(false),
	  FTimerBPb7Toggle(false),
	  FTimerBPb7Pulse(false),
	  FCra(0x00),
	  FCrb(0x00),
	  FTod10ths(0x00),
	  FTodSec(0x00),
	  FTodMin(0x00),
	  FTodHr(0x01),
	  FAlarm10ths(0x00),
	  FAlarmSec(0x00),
	  FAlarmMin(0x00),
	  FAlarmHr(0x00),
	  FLatchTod10ths(0x00),
	  FLatchTodSec(0x00),
	  FLatchTodMin(0x00),
	  FLatchTodHr(0x01),
	  FTodLatched(false),
	  FTodHalted(false),
	  FSdr(0x00),
	  FSdrHalfBitsRemaining(0),
	  FIcrData(0x00),
	  FIcrMask(0x00),
	  FIrqAsserted(false)
{
	(void)CreateSuspended;
	FReqEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	FDoneEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	FStopEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
	QueryPerformanceFrequency(&FPerfFreq);
	QueryPerformanceCounter(&FLastPerfCount);

	if (frmDebug != nullptr)
	{
		frmDebug->SetTitle(L"CIA DEBUG");
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::~MOS6526
//    Function Purpose: Stops the CIA worker state and closes all Win32 event handles
MOS6526::~MOS6526()
{
	StopThread();
	if (FReqEvent != nullptr)
	{
		CloseHandle(FReqEvent);
		FReqEvent = nullptr;
	}
	if (FDoneEvent != nullptr)
	{
		CloseHandle(FDoneEvent);
		FDoneEvent = nullptr;
	}
	if (FStopEvent != nullptr)
	{
		CloseHandle(FStopEvent);
		FStopEvent = nullptr;
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::RequestStop
//    Function Purpose: Signals the CIA to stop processing, deasserts its interrupt line, and sets the stop event
void MOS6526::RequestStop()
{
	FStopRequested.store(true, std::memory_order_release);
	FIntLine.store(false, std::memory_order_release);
	if (FStopEvent != nullptr)
	{
		SetEvent(FStopEvent);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::StopThread
//    Function Purpose: Requests stop and invokes the OnStopped hook exactly once
void MOS6526::StopThread()
{
	RequestStop();
	if (!FJoined.exchange(true, std::memory_order_acq_rel))
	{
		OnStopped();
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::FlushLogDirect
//    Function Purpose: Writes a non-empty log message directly to the CIA debug window (and main window for 1541 events)
//    Function Inputs: msg - log line to emit
//    Error handling: Skips output if stopping, terminated, or target windows are not alive
void MOS6526::FlushLogDirect(const std::string &msg)
{
	if (msg.empty() || FStopRequested.load(std::memory_order_acquire) || AppHost::IsTerminated())
	{
		return;
	}
	if (frmDebug != nullptr && frmDebug->IsAlive())
	{
		frmDebug->Output(msg);
	}
	if (mainform != nullptr && mainform->IsAlive() &&
	    std::strstr(msg.c_str(), "1541 ") != nullptr)
	{
		mainform->Output(msg);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::ReadRegister
//    Function Purpose: Reads a CIA register ($00-$0F) synchronously in sync mode or via event handshake in threaded mode
//    Function Inputs: reg - register offset (masked to 0x0F)
//    Function Output: Byte value read from the register
//    Error handling: Falls back to Emu->ioMem (or 0xFF) if stopping, missing event handles, or wait timeout occurs
unsigned char MOS6526::ReadRegister(unsigned char reg)
{
	unsigned char regIdx = static_cast<unsigned char>(reg & 0x0F);
	if (FSyncMode)
	{
		if (FStopRequested.load(std::memory_order_acquire))
		{
			return (Emu != nullptr) ? Emu->ioMem[(FBaseAddr - 0xD000u) + regIdx] : 0xFF;
		}
		std::string reqLog;
		unsigned char result = HandleRead(regIdx, reqLog);
		SyncRegistersToMem64();
		FlushLogDirect(reqLog);
		return result;
	}
	if (FStopRequested.load(std::memory_order_acquire) ||
	    FReqEvent == nullptr || FDoneEvent == nullptr || FStopEvent == nullptr)
	{
		return (Emu != nullptr) ? Emu->ioMem[(FBaseAddr - 0xD000u) + regIdx] : 0xFF;
	}

	ResetEvent(FDoneEvent);
	FReqReg.store(regIdx, std::memory_order_relaxed);
	FReqOp.store(CIAReqOp::Read, std::memory_order_release);
	SetEvent(FReqEvent);

	HANDLE waits[2] = { FDoneEvent, FStopEvent };
	if (WaitForMultipleObjects(2, waits, FALSE, 2000) == WAIT_OBJECT_0)
	{
		return FReqResult.load(std::memory_order_acquire);
	}
	return (Emu != nullptr) ? Emu->ioMem[(FBaseAddr - 0xD000u) + regIdx] : 0xFF;
}
//---------------------------------------------------------------------------
//    Function MOS6526::WriteRegister
//    Function Purpose: Writes a CIA register ($00-$0F) synchronously in sync mode or via event handshake in threaded mode
//    Function Inputs: reg - register offset (masked to 0x0F); val - byte value to write
//    Error handling: Silently ignores writes when stopping or missing event handles
void MOS6526::WriteRegister(unsigned char reg, unsigned char val)
{
	if (FSyncMode)
	{
		if (FStopRequested.load(std::memory_order_acquire))
		{
			return;
		}
		std::string reqLog;
		HandleWrite(static_cast<unsigned char>(reg & 0x0F), val, reqLog);
		SyncRegistersToMem64();
		FlushLogDirect(reqLog);
		return;
	}
	if (FStopRequested.load(std::memory_order_acquire) ||
	    FReqEvent == nullptr || FDoneEvent == nullptr || FStopEvent == nullptr)
	{
		return;
	}

	ResetEvent(FDoneEvent);
	FReqReg.store(static_cast<unsigned char>(reg & 0x0F), std::memory_order_relaxed);
	FReqVal.store(val, std::memory_order_relaxed);
	FReqOp.store(CIAReqOp::Write, std::memory_order_release);
	SetEvent(FReqEvent);

	HANDLE waits[2] = { FDoneEvent, FStopEvent };
	WaitForMultipleObjects(2, waits, FALSE, 2000);
}
//---------------------------------------------------------------------------
//    Function MOS6526::SetPhi2Hz
//    Function Purpose: Updates the reference PHI2 clock rate used to advance the Time-Of-Day (TOD) clock
//    Function Inputs: hz - system PHI2 clock frequency in Hz (ignored if <= 0)
void MOS6526::SetPhi2Hz(double hz)
{
	if (hz > 0.0)
	{
		FPhi2Hz = hz;
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::ClockCycles
//    Function Purpose: Steps CIA timers, pending pin events (FLAG, CNT, SDR), and the TOD clock by phi2Cycles
//    Function Inputs: phi2Cycles - number of elapsed CPU PHI2 cycles
//    Error handling: Returns immediately when stopping
void MOS6526::ClockCycles(unsigned int phi2Cycles)
{
	if (FStopRequested.load(std::memory_order_acquire))
	{
		return;
	}
	std::string clockLog;
	if (phi2Cycles > 0u || FFlagPinPending.load(std::memory_order_acquire) ||
	    FSdrInputPending.load(std::memory_order_acquire) ||
	    FCntPulsesPending.load(std::memory_order_acquire) != 0)
	{
		StepTimers(phi2Cycles, clockLog);
	}
	if (!FTodHalted && phi2Cycles > 0u)
	{
		FTodAccumSec += static_cast<double>(phi2Cycles) / FPhi2Hz;
		while (FTodAccumSec >= 0.1)
		{
			FTodAccumSec -= 0.1;
			IncrementTodTenth(clockLog);
		}
	}
	FlushLogDirect(clockLog);
}
//---------------------------------------------------------------------------
void MOS6526::TriggerFlagPin()
{
	FFlagPinPending.store(true, std::memory_order_release);
}
//---------------------------------------------------------------------------
void MOS6526::PulseCntPin()
{
	FCntPulsesPending.fetch_add(1, std::memory_order_acq_rel);
}
//---------------------------------------------------------------------------
void MOS6526::ReceiveSerialByte(unsigned char val)
{
	FSdrInputByte.store(val, std::memory_order_release);
	FSdrInputPending.store(true, std::memory_order_release);
}
//---------------------------------------------------------------------------
void MOS6526::OnPortARead(std::string &logMsg)
{
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnPortBRead(std::string &logMsg)
{
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnPortAWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnPortBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnDdrAWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnDdrBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
}
//---------------------------------------------------------------------------
void MOS6526::OnInterruptLineChanged(bool asserted)
{
	FIntLine.store(asserted, std::memory_order_release);
}
//---------------------------------------------------------------------------
void MOS6526::OnStopped()
{
}
//---------------------------------------------------------------------------
//    Function MOS6526::ApplyTimerPortBOutputs
//    Function Purpose: Overrides Port B bits 6 and/or 7 with Timer A/B output toggle or pulse state when enabled in CRA/CRB
//    Function Inputs: portb - base Port B byte value
//    Function Output: Port B byte with timer outputs applied
unsigned char MOS6526::ApplyTimerPortBOutputs(unsigned char portb) const
{
	if (FCra & 0x02)
	{
		bool pb6High = (FCra & 0x04) ? FTimerAPb6Toggle : FTimerAPb6Pulse;
		if (pb6High)
		{
			portb |= 0x40;
		}
		else
		{
			portb &= static_cast<unsigned char>(~0x40);
		}
	}
	if (FCrb & 0x02)
	{
		bool pb7High = (FCrb & 0x04) ? FTimerBPb7Toggle : FTimerBPb7Pulse;
		if (pb7High)
		{
			portb |= 0x80;
		}
		else
		{
			portb &= static_cast<unsigned char>(~0x80);
		}
	}
	return portb;
}
//---------------------------------------------------------------------------
//    Function MOS6526::SetInterruptAsserted
//    Function Purpose: Updates FIrqAsserted and invokes OnInterruptLineChanged on edge transitions
//    Function Inputs: asserted - desired interrupt line state
void MOS6526::SetInterruptAsserted(bool asserted)
{
	bool prev = FIrqAsserted;
	FIrqAsserted = asserted;
	if (prev != asserted)
	{
		OnInterruptLineChanged(asserted);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::RaiseInterrupt
//    Function Purpose: Latches an interrupt source bit in ICR data and asserts the interrupt line if unmasked
//    Function Inputs: bit - interrupt source bitmask (0x01..0x10)
void MOS6526::RaiseInterrupt(unsigned char bit)
{
	FIcrData |= static_cast<unsigned char>(bit & 0x1F);
	if ((FIcrData & FIcrMask) != 0)
	{
		SetInterruptAsserted(true);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::CheckTodAlarm
//    Function Purpose: Compares the current TOD registers against the alarm registers and raises ICR bit 2 on match
//    Function Output: logMsg - receives alarm log string when triggered and logMsg is empty
void MOS6526::CheckTodAlarm(std::string &logMsg)
{
	if ((FTod10ths & 0x0F) == (FAlarm10ths & 0x0F) &&
	    (FTodSec & 0x7F) == (FAlarmSec & 0x7F) &&
	    (FTodMin & 0x7F) == (FAlarmMin & 0x7F) &&
	    (FTodHr & 0x9F) == (FAlarmHr & 0x9F))
	{
		RaiseInterrupt(0x04);
		if (logMsg.empty())
		{
			logMsg = AppHost::FormatPrintf("%s TOD Alarm %02X:%02X:%02X.%X %s",
				FChipName, FTodHr & 0x1F, FTodMin, FTodSec, FTod10ths, (FTodHr & 0x80) ? "PM" : "AM");
		}
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::IncrementTodTenth
//    Function Purpose: Increments the BCD Time-Of-Day clock by 0.1s with sec/min/12-hour AM/PM rollover and checks the alarm
//    Function Output: logMsg - receives alarm message if triggered
void MOS6526::IncrementTodTenth(std::string &logMsg)
{
	FTod10ths++;
	if (FTod10ths >= 10)
	{
		FTod10ths = 0;
		FTodSec = IncrementBcd(FTodSec);
		if (FTodSec >= 0x60)
		{
			FTodSec = 0;
			FTodMin = IncrementBcd(FTodMin);
			if (FTodMin >= 0x60)
			{
				FTodMin = 0;
				bool pm = (FTodHr & 0x80) != 0;
				unsigned char hr = IncrementBcd(static_cast<unsigned char>(FTodHr & 0x1F));
				if (hr == 0x12)
				{
					pm = !pm;
				}
				else if (hr > 0x12)
				{
					hr = 0x01;
				}
				FTodHr = static_cast<unsigned char>((pm ? 0x80 : 0x00) | hr);
			}
		}
	}
	CheckTodAlarm(logMsg);
}
//---------------------------------------------------------------------------
//    Function MOS6526::StepTimerB
//    Function Purpose: Advances Timer B (respecting the one-shot guard reads window) and raises ICR bit 1 on underflow
//    Function Inputs: ticks - elapsed Timer B input ticks; logMsg - unused log buffer
void MOS6526::StepTimerB(unsigned int ticks, std::string &logMsg)
{
	(void)logMsg;
	if (FOneShotBGuardReads > 0 && (FCrb & 0x09) == 0x09 && (FIcrMask & 0x02) == 0)
	{
		uint32_t cur = static_cast<uint32_t>(FTimerB) + 1u;
		if (ticks >= cur)
		{
			ticks = cur - 1u;
		}
	}
	if (StepSingleTimer(FTimerB, FLatchB, FCrb, FTimerBDelay, FTimerBPb7Toggle, FTimerBPb7Pulse, ticks) > 0)
	{
		RaiseInterrupt(0x02);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::StepTimers
//    Function Purpose: Processes pending FLAG/SDR/CNT pin events, steps Timer A (including SDR output shifting), and steps Timer B from its configured clock source
//    Function Inputs: cycles - elapsed PHI2 cycles
//    Function Output: logMsg - receives any diagnostic log text
void MOS6526::StepTimers(unsigned int cycles, std::string &logMsg)
{
	if (FFlagPinPending.exchange(false, std::memory_order_acq_rel))
	{
		RaiseInterrupt(0x10);
	}
	if ((FCra & 0x40) == 0 && FSdrInputPending.exchange(false, std::memory_order_acq_rel))
	{
		FSdr = FSdrInputByte.load(std::memory_order_acquire);
		RaiseInterrupt(0x08);
	}

	unsigned int cntPulses = static_cast<unsigned int>(FCntPulsesPending.exchange(0, std::memory_order_acq_rel));

	unsigned int ticksA = (FCra & 0x20) ? cntPulses : cycles;
	unsigned int underflowsA = StepSingleTimer(FTimerA, FLatchA, FCra, FTimerADelay, FTimerAPb6Toggle, FTimerAPb6Pulse, ticksA);
	if (underflowsA > 0)
	{
		RaiseInterrupt(0x01);
		if ((FCra & 0x40) != 0 && FSdrHalfBitsRemaining > 0)
		{
			if (underflowsA >= static_cast<unsigned int>(FSdrHalfBitsRemaining))
			{
				FSdrHalfBitsRemaining = 0;
				RaiseInterrupt(0x08);
			}
			else
			{
				FSdrHalfBitsRemaining -= static_cast<int>(underflowsA);
			}
		}
	}

	unsigned int ticksB = 0;
	switch ((FCrb >> 5) & 0x03)
	{
		case 0: ticksB = cycles; break;
		case 1: ticksB = cntPulses; break;
		case 2:
		case 3: ticksB = underflowsA; break;
	}
	StepTimerB(ticksB, logMsg);
}
//---------------------------------------------------------------------------
//    Function MOS6526::AdvanceClocks
//    Function Purpose: Advances timers and TOD clock using wall-clock QPC delta (used by threaded Execute loop, clamped to 50ms)
//    Function Output: logMsg - receives any diagnostic log text
void MOS6526::AdvanceClocks(std::string &logMsg)
{
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	double dt = static_cast<double>(now.QuadPart - FLastPerfCount.QuadPart) / static_cast<double>(FPerfFreq.QuadPart);
	FLastPerfCount = now;
	if (dt < 0.0)
	{
		dt = 0.0;
	}
	if (dt > 0.05)
	{
		dt = 0.05;
	}

	FCycleAccum += dt * FPhi2Hz;
	unsigned int cycles = static_cast<unsigned int>(FCycleAccum);
	if (cycles > 0)
	{
		FCycleAccum -= static_cast<double>(cycles);
	}
	StepTimers(cycles, logMsg);

	if (!FTodHalted)
	{
		FTodAccumSec += dt;
		while (FTodAccumSec >= 0.1)
		{
			FTodAccumSec -= 0.1;
			IncrementTodTenth(logMsg);
		}
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::HandleRead
//    Function Purpose: Executes a CIA register read with full side effects (TOD latch/unlatch, ICR clear, port read callbacks)
//    Function Inputs: reg - register offset (0x00..0x0F)
//    Function Output: logMsg - receives optional log message; returns register value
unsigned char MOS6526::HandleRead(unsigned char reg, std::string &logMsg)
{
	(void)logMsg;
	switch (reg & 0x0F)
	{
		case 0x00:
		{
			unsigned char ret = ReadPortA();
			OnPortARead(logMsg);
			return ret;
		}
		case 0x01:
		{
			unsigned char ret = ReadPortB();
			OnPortBRead(logMsg);
			return ret;
		}
		case 0x02: return FDdra;
		case 0x03: return FDdrb;
		case 0x04: return static_cast<unsigned char>(FTimerA & 0xFF);
		case 0x05: return static_cast<unsigned char>((FTimerA >> 8) & 0xFF);
		case 0x06: return static_cast<unsigned char>(FTimerB & 0xFF);
		case 0x07: return static_cast<unsigned char>((FTimerB >> 8) & 0xFF);
		case 0x08:
		{
			unsigned char v = FTodLatched ? FLatchTod10ths : FTod10ths;
			FTodLatched = false;
			return v;
		}
		case 0x09: return FTodLatched ? FLatchTodSec : FTodSec;
		case 0x0A: return FTodLatched ? FLatchTodMin : FTodMin;
		case 0x0B:
		{
			if (!FTodLatched)
			{
				FLatchTod10ths = FTod10ths;
				FLatchTodSec = FTodSec;
				FLatchTodMin = FTodMin;
				FLatchTodHr = FTodHr;
				FTodLatched = true;
			}
			return FLatchTodHr;
		}
		case 0x0C: return FSdr;
		case 0x0D:
		{
			if (FOneShotBGuardReads > 0)
			{
				FOneShotBGuardReads--;
			}
			unsigned char ret = static_cast<unsigned char>((FIrqAsserted ? 0x80 : 0x00) | (FIcrData & 0x1F));
			FIcrData = 0;
			SetInterruptAsserted(false);
			return ret;
		}
		case 0x0E: return static_cast<unsigned char>(FCra & ~0x10);
		case 0x0F: return static_cast<unsigned char>(FCrb & ~0x10);
	}
	return 0xFF;
}
//---------------------------------------------------------------------------
//    Function MOS6526::HandleWrite
//    Function Purpose: Executes a CIA register write covering ports, DDRs, timer latches/strobe/delays, TOD/alarm, SDR, ICR mask, and CRA/CRB
//    Function Inputs: reg - register offset (0x00..0x0F); val - byte value written
//    Function Output: logMsg - receives diagnostic log message for notable state changes
void MOS6526::HandleWrite(unsigned char reg, unsigned char val, std::string &logMsg)
{
	switch (reg & 0x0F)
	{
		case 0x00:
			FPra = val;
			OnPortAWrite(val, logMsg);
			break;
		case 0x01:
			FPrb = val;
			OnPortBWrite(val, logMsg);
			break;
		case 0x02:
			FDdra = val;
			OnDdrAWrite(val, logMsg);
			break;
		case 0x03:
			FDdrb = val;
			OnDdrBWrite(val, logMsg);
			break;
		case 0x04:
			FLatchA = static_cast<unsigned short>((FLatchA & 0xFF00) | val);
			break;
		case 0x05:
			FLatchA = static_cast<unsigned short>((FLatchA & 0x00FF) | (static_cast<unsigned short>(val) << 8));
			if ((FCra & 0x01) == 0)
			{
				FTimerA = FLatchA;
			}
			break;
		case 0x06:
			FLatchB = static_cast<unsigned short>((FLatchB & 0xFF00) | val);
			break;
		case 0x07:
			FLatchB = static_cast<unsigned short>((FLatchB & 0x00FF) | (static_cast<unsigned short>(val) << 8));
			if ((FCrb & 0x01) == 0)
			{
				FTimerB = FLatchB;
			}
			break;
		case 0x08:
			if (FCrb & 0x80)
			{
				FAlarm10ths = static_cast<unsigned char>(val & 0x0F);
			}
			else
			{
				FTod10ths = static_cast<unsigned char>(val & 0x0F);
				FTodHalted = false;
				FTodAccumSec = 0.0;
			}
			CheckTodAlarm(logMsg);
			break;
		case 0x09:
			if (FCrb & 0x80)
			{
				FAlarmSec = static_cast<unsigned char>(val & 0x7F);
			}
			else
			{
				FTodSec = static_cast<unsigned char>(val & 0x7F);
			}
			CheckTodAlarm(logMsg);
			break;
		case 0x0A:
			if (FCrb & 0x80)
			{
				FAlarmMin = static_cast<unsigned char>(val & 0x7F);
			}
			else
			{
				FTodMin = static_cast<unsigned char>(val & 0x7F);
			}
			CheckTodAlarm(logMsg);
			break;
		case 0x0B:
			if (FCrb & 0x80)
			{
				FAlarmHr = static_cast<unsigned char>(val & 0x9F);
			}
			else
			{
				FTodHr = static_cast<unsigned char>(val & 0x9F);
				FTodHalted = true;
			}
			CheckTodAlarm(logMsg);
			break;
		case 0x0C:
			FSdr = val;
			if ((FCra & 0x40) != 0)
			{
				FSdrHalfBitsRemaining = 16;
			}
			break;
		case 0x0D:
			if (val & 0x80)
			{
				FIcrMask |= static_cast<unsigned char>(val & 0x1F);
			}
			else
			{
				FIcrMask &= static_cast<unsigned char>(~(val & 0x1F));
			}
			if ((FIcrData & FIcrMask) != 0)
			{
				SetInterruptAsserted(true);
			}
			logMsg = AppHost::FormatPrintf("%s ICR write $%0.2X -> mask=$%0.2X", FChipName, val, FIcrMask);
			break;
		case 0x0E:
		{
			bool wasRunning = (FCra & 0x01) != 0;
			if (val & 0x10)
			{
				FTimerA = FLatchA;
			}
			if (!wasRunning && (val & 0x01))
			{
				FTimerAPb6Toggle = true;
			}
			FCra = static_cast<unsigned char>(val & ~0x10);
			bool nowRunning = (FCra & 0x01) != 0;
			if (!nowRunning)
			{
				FTimerADelay = 0;
			}
			else if (!wasRunning || (val & 0x10) != 0)
			{
				FTimerADelay = 3;
			}
			if (wasRunning != nowRunning)
			{
				logMsg = AppHost::FormatPrintf("%s Timer A %s (latch=$%0.4X CRA=$%0.2X)",
					FChipName, nowRunning ? "started" : "stopped", FLatchA, FCra);
			}
			break;
		}
		case 0x0F:
		{
			bool wasRunning = (FCrb & 0x01) != 0;
			if (val & 0x10)
			{
				FTimerB = FLatchB;
			}
			if (!wasRunning && (val & 0x01))
			{
				FTimerBPb7Toggle = true;
			}
			FCrb = static_cast<unsigned char>(val & ~0x10);
			if ((val & 0x19) == 0x19 && (FIcrMask & 0x02) == 0)
			{
				FOneShotBGuardReads = 2;
			}
			else if ((val & 0x01) == 0)
			{
				FOneShotBGuardReads = 0;
			}
			bool nowRunning = (FCrb & 0x01) != 0;
			if (!nowRunning)
			{
				FTimerBDelay = 0;
			}
			else if (!wasRunning || (val & 0x10) != 0)
			{
				FTimerBDelay = 3;
			}
			if (wasRunning != nowRunning && (FCrb & 0x08) == 0)
			{
				logMsg = AppHost::FormatPrintf("%s Timer B %s (latch=$%0.4X CRB=$%0.2X)",
					FChipName, nowRunning ? "started" : "stopped", FLatchB, FCrb);
			}
			break;
		}
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::SyncRegistersToMem64
//    Function Purpose: Mirrors all 16 live CIA register values into Emu->ioMem for side-effect-free inspection/peeks
//    Error handling: Returns immediately if Emu is null
void MOS6526::SyncRegistersToMem64() const
{
	if (Emu == nullptr)
	{
		return;
	}
	const unsigned short ioBase = static_cast<unsigned short>(FBaseAddr - 0xD000u);
	Emu->ioMem[ioBase + 0x00] = ReadPortA();
	Emu->ioMem[ioBase + 0x01] = ReadPortB();
	Emu->ioMem[ioBase + 0x02] = FDdra;
	Emu->ioMem[ioBase + 0x03] = FDdrb;
	Emu->ioMem[ioBase + 0x04] = static_cast<unsigned char>(FTimerA & 0xFF);
	Emu->ioMem[ioBase + 0x05] = static_cast<unsigned char>((FTimerA >> 8) & 0xFF);
	Emu->ioMem[ioBase + 0x06] = static_cast<unsigned char>(FTimerB & 0xFF);
	Emu->ioMem[ioBase + 0x07] = static_cast<unsigned char>((FTimerB >> 8) & 0xFF);
	Emu->ioMem[ioBase + 0x08] = FTodLatched ? FLatchTod10ths : FTod10ths;
	Emu->ioMem[ioBase + 0x09] = FTodLatched ? FLatchTodSec : FTodSec;
	Emu->ioMem[ioBase + 0x0A] = FTodLatched ? FLatchTodMin : FTodMin;
	Emu->ioMem[ioBase + 0x0B] = FTodLatched ? FLatchTodHr : FTodHr;
	Emu->ioMem[ioBase + 0x0C] = FSdr;
	Emu->ioMem[ioBase + 0x0D] = static_cast<unsigned char>((FIrqAsserted ? 0x80 : 0x00) | (FIcrData & 0x1F));
	Emu->ioMem[ioBase + 0x0E] = static_cast<unsigned char>(FCra & ~0x10);
	Emu->ioMem[ioBase + 0x0F] = static_cast<unsigned char>(FCrb & ~0x10);
}
//---------------------------------------------------------------------------
//    Function MOS6526::QueueLog
//    Function Purpose: Appends a log string to the mutex-protected queue and posts WM_M64_CIA_LOG to the debug window
//    Function Inputs: msg - log line to enqueue
//    Error handling: Skips empty messages, stopped state, and null debug window handles
void MOS6526::QueueLog(const std::string &msg)
{
	if (msg.empty() || FStopRequested.load(std::memory_order_acquire))
	{
		return;
	}
	{
		std::lock_guard<std::mutex> lock(FLogMutex);
		FLogQueue.push_back(msg);
	}
	if (frmDebug != nullptr && frmDebug->GetHwnd() != nullptr)
	{
		::PostMessageW(frmDebug->GetHwnd(), WM_M64_CIA_LOG, 0, 0);
	}
}
//---------------------------------------------------------------------------
//    Function MOS6526::Execute
//    Function Purpose: Worker-thread event loop servicing register read/write requests and advancing clocks until stop is signaled
//    Error handling: Marks stop requested and exits immediately if event handles are missing
void MOS6526::Execute()
{
	if (FStopEvent == nullptr || FReqEvent == nullptr)
	{
		FStopRequested.store(true, std::memory_order_release);
		return;
	}

	HANDLE waits[2] = { FStopEvent, FReqEvent };
	while (!FStopRequested.load(std::memory_order_acquire) && Emu != nullptr && !Emu->Stop)
	{
		DWORD res = WaitForMultipleObjects(2, waits, FALSE, 1);
		if (res == WAIT_OBJECT_0)
		{
			break;
		}

		std::string clockLog;
		std::string reqLog;
		AdvanceClocks(clockLog);

		if (res == WAIT_OBJECT_0 + 1)
		{
			CIAReqOp op = FReqOp.exchange(CIAReqOp::None, std::memory_order_acq_rel);
			unsigned char reg = FReqReg.load(std::memory_order_relaxed);
			if (op == CIAReqOp::Read)
			{
				unsigned char result = HandleRead(reg, reqLog);
				FReqResult.store(result, std::memory_order_release);
			}
			else if (op == CIAReqOp::Write)
			{
				unsigned char val = FReqVal.load(std::memory_order_relaxed);
				HandleWrite(reg, val, reqLog);
			}
			SyncRegistersToMem64();
			if (FDoneEvent != nullptr)
			{
				SetEvent(FDoneEvent);
			}
		}
		else if (res == WAIT_TIMEOUT)
		{
			SyncRegistersToMem64();
		}

		QueueLog(clockLog);
		QueueLog(reqLog);
	}

	FStopRequested.store(true, std::memory_order_release);
	FIntLine.store(false, std::memory_order_release);
	OnStopped();
	if (FStopEvent != nullptr)
	{
		SetEvent(FStopEvent);
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::CIA1
//    Function Purpose: Initializes CIA1 at base address $DC00, clears the keyboard matrix, and syncs registers to ioMem
//    Function Inputs: CreateSuspended - legacy thread creation flag
CIA1::CIA1(bool CreateSuspended)
	: MOS6526(CreateSuspended, 0xDC00, "CIA1"),
	  FJoy1Mask(0xFF),
	  FJoy2Mask(0xFF),
	  FKeyDown(false),
	  FCurrentKey{},
	  FIdleScans(0),
	  FInitializedLogged(false)
{
	ClearMatrix();
	SyncRegistersToMem64();
}
//---------------------------------------------------------------------------
CIA1::~CIA1()
{
	StopThread();
}
//---------------------------------------------------------------------------
void CIA1::NotifyPortAWrite(unsigned char porta)
{
	WriteRegister(0x00, porta);
}
//---------------------------------------------------------------------------
bool CIA1::IsIRQAsserted() const
{
	return FIntLine.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
//    Function CIA1::SetJoystickPort1
//    Function Purpose: Updates joystick port 1 active-low input mask and notifies VIC-II light pen line (bit 4)
//    Function Inputs: mask - active-low joystick bitmask (0 = pressed, 1 = released)
void CIA1::SetJoystickPort1(unsigned char mask)
{
	FJoy1Mask.store(mask, std::memory_order_release);
	if (Emu != nullptr)
	{
		const bool cpuLpLow = ((FDdrb & 0x10u) != 0) && ((FPrb & 0x10u) == 0);
		VicNotifyLightPenPin(Emu, ((mask & 0x10u) == 0) || cpuLpLow);
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::OnPortBWrite
//    Function Purpose: Updates deferred key release tracking and light pen pin state after writing CIA1 Port B ($DC01)
//    Function Inputs: val - byte written; logMsg - unused log buffer
void CIA1::OnPortBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixPortLinesChanged(effA, effB);
	if (Emu != nullptr)
	{
		const bool cpuLpLow = ((FDdrb & 0x10u) != 0) && ((FPrb & 0x10u) == 0);
		VicNotifyLightPenPin(Emu, ((FJoy1Mask.load(std::memory_order_acquire) & 0x10u) == 0) || cpuLpLow);
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::OnDdrAWrite
//    Function Purpose: Re-evaluates deferred key releases when CIA1 DDR A ($DC02) changes line directions
//    Function Inputs: val - byte written; logMsg - unused log buffer
void CIA1::OnDdrAWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixPortLinesChanged(effA, effB);
}
//---------------------------------------------------------------------------
//    Function CIA1::OnDdrBWrite
//    Function Purpose: Re-evaluates deferred key releases and light pen pin state when CIA1 DDR B ($DC03) changes
//    Function Inputs: val - byte written; logMsg - unused log buffer
void CIA1::OnDdrBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixPortLinesChanged(effA, effB);
	if (Emu != nullptr)
	{
		const bool cpuLpLow = ((FDdrb & 0x10u) != 0) && ((FPrb & 0x10u) == 0);
		VicNotifyLightPenPin(Emu, ((FJoy1Mask.load(std::memory_order_acquire) & 0x10u) == 0) || cpuLpLow);
	}
}
//---------------------------------------------------------------------------
void CIA1::SetJoystickPort2(unsigned char mask)
{
	FJoy2Mask.store(mask, std::memory_order_release);
}
//---------------------------------------------------------------------------
//    Function CIA1::ClearMatrix
//    Function Purpose: Sets all 8 columns of the queued-key keyboard matrix to 0xFF (no keys pressed)
void CIA1::ClearMatrix()
{
	for (int i = 0; i < 8; i++)
	{
		FMatrix[i] = 0xFF;
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::ApplyKeyToMatrix
//    Function Purpose: Clears the queued-key matrix and pulls down the column/row bits (plus Shift if needed) for a single C64Key
//    Function Inputs: key - queued C64Key to press
void CIA1::ApplyKeyToMatrix(const C64Key &key)
{
	ClearMatrix();
	FMatrix[key.col] &= static_cast<unsigned char>(~(1u << key.row));
	if (key.shifted)
	{
		FMatrix[1] &= static_cast<unsigned char>(~(1u << 7));
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::EvalPortB
//    Function Purpose: Evaluates active-low keyboard matrix row outputs pulled low by columns selected in effA
//    Function Inputs: effA - effective Port A line levels
//    Function Output: 8-bit active-low Port B keyboard matrix reading
unsigned char CIA1::EvalPortB(unsigned char effA) const
{
	uint64_t liveBits = gLiveMatrixBits.load(std::memory_order_acquire);
	unsigned char portb = 0xFF;
	for (int col = 0; col < 8; col++)
	{
		if ((effA & (1u << col)) == 0)
		{
			unsigned char colMatrix = static_cast<unsigned char>(
				FMatrix[col] & static_cast<unsigned char>((liveBits >> (col * 8)) & 0xFFu));
			portb &= colMatrix;
		}
	}
	return portb;
}
//---------------------------------------------------------------------------
//    Function CIA1::ReadPortA
//    Function Purpose: Computes effective CIA1 Port A ($DC00) reading combining DDR, joystick port 2, and reverse keyboard matrix scan
//    Function Output: 8-bit effective Port A value
unsigned char CIA1::ReadPortA() const
{
	ExpirePendingReleasesIfNeeded();
	uint64_t liveBits = gLiveMatrixBits.load(std::memory_order_acquire);
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	for (int col = 0; col < 8; col++)
	{
		unsigned char colMatrix = static_cast<unsigned char>(
			FMatrix[col] & static_cast<unsigned char>((liveBits >> (col * 8)) & 0xFFu));
		if ((static_cast<unsigned char>(~effB) & static_cast<unsigned char>(~colMatrix)) != 0)
		{
			effA &= static_cast<unsigned char>(~(1u << col));
		}
	}
	return effA;
}
//---------------------------------------------------------------------------
//    Function CIA1::ReadPortB
//    Function Purpose: Computes effective CIA1 Port B ($DC01) reading combining DDR, joystick port 1, keyboard matrix, and Timer A/B outputs
//    Function Output: 8-bit effective Port B value
unsigned char CIA1::ReadPortB() const
{
	ExpirePendingReleasesIfNeeded();
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	unsigned char portb = static_cast<unsigned char>(effB & EvalPortB(effA));
	return ApplyTimerPortBOutputs(portb);
}
//---------------------------------------------------------------------------
void CIA1::OnPortARead(std::string &logMsg)
{
	(void)logMsg;
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixScanRead(effA, effB, false);
}
//---------------------------------------------------------------------------
void CIA1::OnPortBRead(std::string &logMsg)
{
	(void)logMsg;
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixScanRead(effA, effB, true);
}
//---------------------------------------------------------------------------
//    Function CIA1::OnPortAWrite
//    Function Purpose: Notifies live keyboard scan tracking and steps queued keypress injection on Port A scan-start writes
//    Function Inputs: val - byte written to $DC00
//    Function Output: logMsg - receives first-activation log message
void CIA1::OnPortAWrite(unsigned char val, std::string &logMsg)
{
	unsigned char effA = static_cast<unsigned char>((FPra | static_cast<unsigned char>(~FDdra)) & FJoy2Mask.load(std::memory_order_acquire));
	unsigned char effB = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FJoy1Mask.load(std::memory_order_acquire));
	NotifyLiveMatrixPortLinesChanged(effA, effB);
	if (val == 0x00 && FDdra != 0)
	{
		AdvanceKeyboardOnScanStart(logMsg);
	}
}
//---------------------------------------------------------------------------
//    Function CIA1::AdvanceKeyboardOnScanStart
//    Function Purpose: Alternates releasing the previous queued key and popping/pressing the next queued key at each keyboard scan cycle
//    Function Output: logMsg - receives initial CIA1 activation message on first call
void CIA1::AdvanceKeyboardOnScanStart(std::string &logMsg)
{
	if (!FInitializedLogged)
	{
		FInitializedLogged = true;
		logMsg = AppHost::FormatPrintf("CIA1 active ($DC02=%0.2X $DC03=%0.2X PC=$%0.4X)",
			FDdra, FDdrb, Emu != nullptr ? Emu->PC : 0);
	}

	C64Key nextKey;
	if (FKeyDown)
	{
		ClearMatrix();
		FKeyDown = false;
		FIdleScans = 0;
	  //	logMsg = AppHost::FormatPrintf("Key released %s", FormatKeyLabel(FCurrentKey.ch).c_str());
	}
	else if (FIdleScans > 0)
	{
		FIdleScans--;
	}
	else if (PopKey(nextKey))
	{
		ApplyKeyToMatrix(nextKey);
		FCurrentKey = nextKey;
		FKeyDown = true;
	   //	logMsg = AppHost::FormatPrintf("Key pressed %s (col=%u row=%u shift=%u)",
	   //	FormatKeyLabel(nextKey.ch).c_str(), nextKey.col, nextKey.row, nextKey.shifted);
	}
}
//---------------------------------------------------------------------------
//    Function CIA2::CIA2
//    Function Purpose: Initializes CIA2 at base address $DD00, resets IEC lines if attached, and synchronizes VIC bank and ports
//    Function Inputs: CreateSuspended - legacy thread flag; iecDrive - optional Virtual1541 drive pointer
CIA2::CIA2(bool CreateSuspended, Virtual1541 *iecDrive)
	: MOS6526(CreateSuspended, 0xDD00, "CIA2"),
	  FIecDrive(iecDrive),
	  FTrue1541(nullptr),
	  FVicBank(0),
	  FVicBankBase(0x0000),
	  FNmiEdgePending(false),
	  FUserPortBMask(0xFF),
	  FPortAOutput(0xFF),
	  FPortBOutput(0xFF),
	  FLastLoggedBank(0)
{
	if (FIecDrive != nullptr)
	{
		FIecDrive->InitBusLines(true, true, true);
	}
	SyncPortAState(nullptr);
	UpdatePortBOutput();
	SyncRegistersToMem64();
}
//---------------------------------------------------------------------------
CIA2::~CIA2()
{
	StopThread();
}
//---------------------------------------------------------------------------
//    Function CIA2::SetTrue1541
//    Function Purpose: Binds (or detaches) a hardware-level True1541 drive and resynchronizes IEC Port A lines
//    Function Inputs: hwDrive - pointer to True1541 instance or nullptr
void CIA2::SetTrue1541(True1541 *hwDrive)
{
	FTrue1541 = hwDrive;
	SyncPortAState(nullptr);
}
//---------------------------------------------------------------------------
//    Function CIA2::SyncPortAState
//    Function Purpose: Updates cached Port A output, 16KB VIC-II bank/base address, and forwards ATN/CLK/DATA lines to the active 1541 drive
//    Function Output: logMsg - optional pointer receiving bank-change and IEC log messages
void CIA2::SyncPortAState(std::string *logMsg)
{
	unsigned char effA = static_cast<unsigned char>(FPra | static_cast<unsigned char>(~FDdra));
	FPortAOutput.store(effA, std::memory_order_release);

	unsigned char bank = static_cast<unsigned char>(3u - (effA & 0x03u));
	unsigned short bankBase = static_cast<unsigned short>(bank * 0x4000u);
	FVicBank.store(bank, std::memory_order_release);
	FVicBankBase.store(bankBase, std::memory_order_release);
	if (logMsg != nullptr && bank != FLastLoggedBank)
	{
		FLastLoggedBank = bank;
		*logMsg = AppHost::FormatPrintf("CIA2 VIC bank -> %u ($%0.4X-$%0.4X) ($DD00=$%0.2X $DD02=$%0.2X)",
			bank, bankBase, static_cast<unsigned short>(bankBase + 0x3FFFu), FPra, FDdra);
	}

	if (FTrue1541 != nullptr && FTrue1541->IsActive())
	{
		FTrue1541->SetC64IecLines((effA & 0x08) != 0, (effA & 0x10) != 0, (effA & 0x20) != 0);
	}
	else if (FIecDrive != nullptr)
	{
		std::string iecLog;
		FIecDrive->UpdateBusLines((effA & 0x08) != 0, (effA & 0x10) != 0, (effA & 0x20) != 0, iecLog);
		if (logMsg != nullptr && !iecLog.empty())
		{
			if (logMsg->empty())
			{
				*logMsg = iecLog;
			}
			else
			{
				*logMsg = *logMsg + " | " + iecLog;
			}
		}
	}
}
//---------------------------------------------------------------------------
//    Function CIA2::UpdatePortBOutput
//    Function Purpose: Recomputes and caches CIA2 Port B output including Timer A/B PB6/PB7 overrides
void CIA2::UpdatePortBOutput()
{
	unsigned char effB = static_cast<unsigned char>(FPrb | static_cast<unsigned char>(~FDdrb));
	FPortBOutput.store(ApplyTimerPortBOutputs(effB), std::memory_order_release);
}
//---------------------------------------------------------------------------
//    Function CIA2::ReadPortA
//    Function Purpose: Computes effective CIA2 Port A ($DD00) value combining output latches with open-collector IEC CLK/DATA inputs from the 1541
//    Function Output: 8-bit effective Port A value
unsigned char CIA2::ReadPortA() const
{
	unsigned char effA = static_cast<unsigned char>(FPra | static_cast<unsigned char>(~FDdra));
	const bool useTrue1541 = (FTrue1541 != nullptr && FTrue1541->IsActive());
	bool clkLow = ((effA & 0x10) != 0) ||
		(useTrue1541 ? FTrue1541->IsClkLow() : (FIecDrive != nullptr && FIecDrive->IsClkLow()));
	bool dataLow = ((effA & 0x20) != 0) ||
		(useTrue1541 ? FTrue1541->IsDataLow() : (FIecDrive != nullptr && FIecDrive->IsDataLow()));

	unsigned char busInputs = 0xFF;
	if (clkLow)
	{
		busInputs &= static_cast<unsigned char>(~0x40); // CLK IN (bit 6, 0 = bus LOW)
	}
	if (dataLow)
	{
		busInputs &= static_cast<unsigned char>(~0x80); // DATA IN (bit 7, 0 = bus LOW)
	}
	return static_cast<unsigned char>((effA & FDdra) | (busInputs & static_cast<unsigned char>(~FDdra)));
}
//---------------------------------------------------------------------------
//    Function CIA2::ReadPortB
//    Function Purpose: Computes effective CIA2 Port B ($DD01) value combining DDR, user port input mask, and timer outputs
//    Function Output: 8-bit effective Port B value
unsigned char CIA2::ReadPortB() const
{
	unsigned char portb = static_cast<unsigned char>((FPrb | static_cast<unsigned char>(~FDdrb)) & FUserPortBMask.load(std::memory_order_acquire));
	return ApplyTimerPortBOutputs(portb);
}
//---------------------------------------------------------------------------
void CIA2::OnPortARead(std::string &logMsg)
{
	if ((FTrue1541 == nullptr || !FTrue1541->IsActive()) && FIecDrive != nullptr)
	{
		FIecDrive->OnCpuPortARead(logMsg);
	}
}
//---------------------------------------------------------------------------
void CIA2::OnPortAWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	SyncPortAState(&logMsg);
}
//---------------------------------------------------------------------------
void CIA2::OnPortBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
	UpdatePortBOutput();
}
//---------------------------------------------------------------------------
void CIA2::OnDdrAWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	SyncPortAState(&logMsg);
}
//---------------------------------------------------------------------------
void CIA2::OnDdrBWrite(unsigned char val, std::string &logMsg)
{
	(void)val;
	(void)logMsg;
	UpdatePortBOutput();
}
//---------------------------------------------------------------------------
//    Function CIA2::OnInterruptLineChanged
//    Function Purpose: Updates CIA2 interrupt state and latches a pending NMI edge on assertion
//    Function Inputs: asserted - true when CIA2 asserts its active-low NMI line
void CIA2::OnInterruptLineChanged(bool asserted)
{
	FIntLine.store(asserted, std::memory_order_release);
	if (asserted)
	{
		FNmiEdgePending.store(true, std::memory_order_release);
	}
}
//---------------------------------------------------------------------------
//    Function CIA2::OnStopped
//    Function Purpose: Clears pending NMI state and releases IEC bus lines on the attached 1541 drive(s)
void CIA2::OnStopped()
{
	FNmiEdgePending.store(false, std::memory_order_release);
	if (FTrue1541 != nullptr && FTrue1541->IsActive())
	{
		FTrue1541->SetC64IecLines(false, false, false);
	}
	if (FIecDrive != nullptr)
	{
		FIecDrive->ResetBus();
	}
}
//---------------------------------------------------------------------------
unsigned char CIA2::GetVicBank() const
{
	return FVicBank.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
unsigned short CIA2::GetVicBankBase() const
{
	return FVicBankBase.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
bool CIA2::IsNMIAsserted() const
{
	return FIntLine.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
bool CIA2::ConsumePendingNMI()
{
	return FNmiEdgePending.exchange(false, std::memory_order_acq_rel);
}
//---------------------------------------------------------------------------
//    Function CIA2::TriggerRestoreNMI
//    Function Purpose: Latches an NMI edge for the C64 RESTORE key when NMI is not already asserted and logs the event
void CIA2::TriggerRestoreNMI()
{
	if (!IsNMIAsserted())
	{
		FNmiEdgePending.store(true, std::memory_order_release);
		QueueLog("CIA2 RESTORE NMI");
	}
}
//---------------------------------------------------------------------------
void CIA2::TriggerFlag2NMI()
{
	TriggerFlagPin();
}
//---------------------------------------------------------------------------
void CIA2::SetUserPortBInput(unsigned char mask)
{
	FUserPortBMask.store(mask, std::memory_order_release);
}
//---------------------------------------------------------------------------
unsigned char CIA2::GetPortAOutput() const
{
	return FPortAOutput.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
unsigned char CIA2::GetPortBOutput() const
{
	return FPortBOutput.load(std::memory_order_acquire);
}
//---------------------------------------------------------------------------
bool CIA2::GetRs232Tx() const
{
	return (FPortAOutput.load(std::memory_order_acquire) & 0x04) != 0;
}
//---------------------------------------------------------------------------
Virtual1541 *CIA2::GetIecDrive() const
{
	return FIecDrive;
}
//---------------------------------------------------------------------------


//    Function MOS6526::SaveState
//    Function Purpose: Serializes all CIA ports, DDRs, timers, TOD/alarm registers, SDR, ICR, accumulators, and pending pin flags
//    Function Output: out - cleared and filled with serialized CIA state
void MOS6526::SaveState(std::vector<uint8_t> &out) const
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

	writePod(FPra);
	writePod(FPrb);
	writePod(FDdra);
	writePod(FDdrb);

	writePod(FTimerA);
	writePod(FLatchA);
	writePod(FTimerB);
	writePod(FLatchB);
	writePod(FTimerADelay);
	writePod(FTimerBDelay);
	writeBool(FTimerAPb6Toggle);
	writeBool(FTimerAPb6Pulse);
	writeBool(FTimerBPb7Toggle);
	writeBool(FTimerBPb7Pulse);
	writePod(FCra);
	writePod(FCrb);

	writePod(FTod10ths);
	writePod(FTodSec);
	writePod(FTodMin);
	writePod(FTodHr);
	writePod(FAlarm10ths);
	writePod(FAlarmSec);
	writePod(FAlarmMin);
	writePod(FAlarmHr);
	writePod(FLatchTod10ths);
	writePod(FLatchTodSec);
	writePod(FLatchTodMin);
	writePod(FLatchTodHr);
	writeBool(FTodLatched);
	writeBool(FTodHalted);

	writePod(FSdr);
	writePod(FSdrHalfBitsRemaining);

	writePod(FIcrData);
	writePod(FIcrMask);
	writeBool(FIrqAsserted);
	writeBool(FIntLine.load(std::memory_order_acquire));

	writePod(FCycleAccum);
	writePod(FTodAccumSec);
	writePod(FOneShotBGuardReads);

	writeBool(FFlagPinPending.load(std::memory_order_acquire));
	const int cntPending = FCntPulsesPending.load(std::memory_order_acquire);
	writePod(cntPending);
	writeBool(FSdrInputPending.load(std::memory_order_acquire));
	const unsigned char sdrByte = FSdrInputByte.load(std::memory_order_acquire);
	writePod(sdrByte);
}

//    Function MOS6526::LoadState
//    Function Purpose: Restores MOS 6526 state from a binary blob, validating all fields into temporaries before committing and syncing ioMem
//    Function Inputs: data - serialized buffer; size - buffer length in bytes
//    Function Output: true if restored successfully; false on null or truncated input
//    Error handling: Leaves live CIA state untouched if any field read fails
bool MOS6526::LoadState(const uint8_t *data, size_t size)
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

	unsigned char pra, prb, ddra, ddrb;
	unsigned short ta, la, tb, lb;
	unsigned char taDelay, tbDelay, cra, crb;
	bool taPb6Tog, taPb6Pul, tbPb7Tog, tbPb7Pul;
	unsigned char tod10, todS, todM, todH;
	unsigned char al10, alS, alM, alH;
	unsigned char lt10, ltS, ltM, ltH;
	bool todLatched, todHalted;
	unsigned char sdr;
	int sdrHalfBits;
	unsigned char icrData, icrMask;
	bool irqAsserted, intLine;
	double cycleAccum, todAccumSec;
	int oneShotGuard;
	bool flagPending, sdrInPending;
	int cntPending;
	unsigned char sdrInByte;

	if (!readPod(pra) || !readPod(prb) || !readPod(ddra) || !readPod(ddrb) ||
	    !readPod(ta) || !readPod(la) || !readPod(tb) || !readPod(lb) ||
	    !readPod(taDelay) || !readPod(tbDelay) ||
	    !readBool(taPb6Tog) || !readBool(taPb6Pul) || !readBool(tbPb7Tog) || !readBool(tbPb7Pul) ||
	    !readPod(cra) || !readPod(crb) ||
	    !readPod(tod10) || !readPod(todS) || !readPod(todM) || !readPod(todH) ||
	    !readPod(al10) || !readPod(alS) || !readPod(alM) || !readPod(alH) ||
	    !readPod(lt10) || !readPod(ltS) || !readPod(ltM) || !readPod(ltH) ||
	    !readBool(todLatched) || !readBool(todHalted) ||
	    !readPod(sdr) || !readPod(sdrHalfBits) ||
	    !readPod(icrData) || !readPod(icrMask) ||
	    !readBool(irqAsserted) || !readBool(intLine) ||
	    !readPod(cycleAccum) || !readPod(todAccumSec) || !readPod(oneShotGuard) ||
	    !readBool(flagPending) || !readPod(cntPending) || !readBool(sdrInPending) || !readPod(sdrInByte))
	{
		return false;
	}

	FPra = pra;
	FPrb = prb;
	FDdra = ddra;
	FDdrb = ddrb;
	FTimerA = ta;
	FLatchA = la;
	FTimerB = tb;
	FLatchB = lb;
	FTimerADelay = taDelay;
	FTimerBDelay = tbDelay;
	FTimerAPb6Toggle = taPb6Tog;
	FTimerAPb6Pulse = taPb6Pul;
	FTimerBPb7Toggle = tbPb7Tog;
	FTimerBPb7Pulse = tbPb7Pul;
	FCra = cra;
	FCrb = crb;
	FTod10ths = tod10;
	FTodSec = todS;
	FTodMin = todM;
	FTodHr = todH;
	FAlarm10ths = al10;
	FAlarmSec = alS;
	FAlarmMin = alM;
	FAlarmHr = alH;
	FLatchTod10ths = lt10;
	FLatchTodSec = ltS;
	FLatchTodMin = ltM;
	FLatchTodHr = ltH;
	FTodLatched = todLatched;
	FTodHalted = todHalted;
	FSdr = sdr;
	FSdrHalfBitsRemaining = sdrHalfBits;
	FIcrData = icrData;
	FIcrMask = icrMask;
	FIrqAsserted = irqAsserted;
	FIntLine.store(intLine, std::memory_order_release);
	FCycleAccum = cycleAccum;
	FTodAccumSec = todAccumSec;
	FOneShotBGuardReads = oneShotGuard;
	FFlagPinPending.store(flagPending, std::memory_order_release);
	FCntPulsesPending.store(cntPending, std::memory_order_release);
	FSdrInputPending.store(sdrInPending, std::memory_order_release);
	FSdrInputByte.store(sdrInByte, std::memory_order_release);

	SyncRegistersToMem64();
	return true;
}

//    Function CIA2::SaveState
//    Function Purpose: Serializes base MOS6526 state plus CIA2-specific VIC bank, pending NMI edge, and cached Port A/B outputs
//    Function Output: out - populated with base + CIA2 extension bytes
void CIA2::SaveState(std::vector<uint8_t> &out) const
{
	MOS6526::SaveState(out);
	auto writePod = [&](const auto &v) {
		const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
		out.insert(out.end(), p, p + sizeof(v));
	};

	const uint8_t vicBank = FVicBank.load(std::memory_order_acquire);
	const uint16_t vicBankBase = FVicBankBase.load(std::memory_order_acquire);
	const uint8_t nmiPending = FNmiEdgePending.load(std::memory_order_acquire) ? 1u : 0u;
	const uint8_t portAOut = FPortAOutput.load(std::memory_order_acquire);
	const uint8_t portBOut = FPortBOutput.load(std::memory_order_acquire);

	writePod(vicBank);
	writePod(vicBankBase);
	writePod(nmiPending);
	writePod(portAOut);
	writePod(portBOut);
}

//    Function CIA2::LoadState
//    Function Purpose: Restores base MOS6526 state and trailing CIA2 extension fields, then refreshes ioMem and Port B output
//    Function Inputs: data - serialized buffer; size - buffer length in bytes
//    Function Output: true on success; false if null, too short, or base LoadState fails
//    Error handling: Validates minimum extension size before delegating to MOS6526::LoadState
bool CIA2::LoadState(const uint8_t *data, size_t size)
{
	constexpr size_t kExtraBytes = sizeof(uint8_t) + sizeof(uint16_t) + sizeof(uint8_t) * 3u;
	if (data == nullptr || size < kExtraBytes)
	{
		return false;
	}
	const size_t baseSize = size - kExtraBytes;
	if (!MOS6526::LoadState(data, baseSize))
	{
		return false;
	}

	size_t pos = baseSize;
	auto readPod = [&](auto &v) {
		std::memcpy(&v, data + pos, sizeof(v));
		pos += sizeof(v);
	};

	uint8_t vicBank = 0;
	uint16_t vicBankBase = 0;
	uint8_t nmiPending = 0;
	uint8_t portAOut = 0xFF;
	uint8_t portBOut = 0xFF;
	readPod(vicBank);
	readPod(vicBankBase);
	readPod(nmiPending);
	readPod(portAOut);
	readPod(portBOut);

	FVicBank.store(vicBank, std::memory_order_release);
	FVicBankBase.store(vicBankBase, std::memory_order_release);
	FNmiEdgePending.store(nmiPending != 0, std::memory_order_release);
	FPortAOutput.store(portAOut, std::memory_order_release);
	FPortBOutput.store(portBOut, std::memory_order_release);
	SyncRegistersToMem64();
	UpdatePortBOutput();
	return true;
}
