//---------------------------------------------------------------------------

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

#include <cmath>
#include <cstring>
#include "Sid6581.h"
#include "VicII.h"
//---------------------------------------------------------------------------

namespace
{
const unsigned int kRateCounterPeriod[16] = {
	9u, 32u, 63u, 95u, 149u, 220u, 267u, 313u,
	392u, 977u, 1954u, 3126u, 3907u, 11720u, 19532u, 31251u
};

//    Function ExpPeriodForEnv
//    Function Purpose: Returns the SID exponential decay/release counter period corresponding to an 8-bit envelope level
//    Function Inputs: env - current 8-bit envelope counter value (0x00..0xFF)
//    Function Output: Exponential divider period (1, 2, 4, 8, 16, or 30)
inline unsigned int ExpPeriodForEnv(unsigned char env)
{
	if (env == 0xFFu || env == 0x00u) return 1u;
	if (env <= 0x06u) return 30u;
	if (env <= 0x0Eu) return 16u;
	if (env <= 0x1Au) return 8u;
	if (env <= 0x36u) return 4u;
	if (env <= 0x5Du) return 2u;
	return 1u;
}

//    Function DecodeNoise12
//    Function Purpose: Extracts the 8 tapped bits of the 23-bit SID noise LFSR and shifts them into a 12-bit waveform sample
//    Function Inputs: lfsr - current 23-bit noise shift register state
//    Function Output: 12-bit unsigned noise sample (bits 11..4 populated)
inline unsigned short DecodeNoise12(unsigned int lfsr)
{
	const unsigned int bits =
		(((lfsr >> 22) & 1u) << 7) |
		(((lfsr >> 20) & 1u) << 6) |
		(((lfsr >> 16) & 1u) << 5) |
		(((lfsr >> 13) & 1u) << 4) |
		(((lfsr >> 11) & 1u) << 3) |
		(((lfsr >>  7) & 1u) << 2) |
		(((lfsr >>  4) & 1u) << 1) |
		(((lfsr >>  2) & 1u) << 0);
	return static_cast<unsigned short>(bits << 4);
}

typedef MMRESULT (WINAPI *PFN_waveOutOpen)(LPHWAVEOUT, UINT, LPCWAVEFORMATEX, DWORD_PTR, DWORD_PTR, DWORD);
typedef MMRESULT (WINAPI *PFN_waveOutPrepareHeader)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *PFN_waveOutUnprepareHeader)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *PFN_waveOutWrite)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *PFN_waveOutReset)(HWAVEOUT);
typedef MMRESULT (WINAPI *PFN_waveOutClose)(HWAVEOUT);
} // namespace

//    Data Structure SidAudioRing
//    Purpose: Holds dynamically loaded WinMM waveOut function pointers, device handle, and circular PCM output buffers
struct SidAudioRing
{
	HMODULE winmmMod;
	HWAVEOUT waveOut;
	WAVEHDR headers[mSid6581::AudioBufferCount];
	short buffers[mSid6581::AudioBufferCount][mSid6581::AudioBufferSamples];
	PFN_waveOutOpen pWaveOutOpen;
	PFN_waveOutPrepareHeader pWaveOutPrepareHeader;
	PFN_waveOutUnprepareHeader pWaveOutUnprepareHeader;
	PFN_waveOutWrite pWaveOutWrite;
	PFN_waveOutReset pWaveOutReset;
	PFN_waveOutClose pWaveOutClose;
	bool openFailed;
};

//    Function mSid6581::mSid6581
//    Function Purpose: Allocates the WinMM audio ring buffer structure and resets all SID registers and voices
mSid6581::mSid6581()
	: FAudio(nullptr),
	  FSamplePos(0),
	  FAudioEnabled(false),
	  FModel(SidModel::MOS6581),
	  FClockHz(C64_PAL_PHI2_HZ),
	  FDriftScale(1.0),
	  FMuted(false)
{
	FAudio = new SidAudioRing();
	std::memset(FAudio, 0, sizeof(*FAudio));
	std::memset(FSampleScratch, 0, sizeof(FSampleScratch));
	Reset();
}

void mSid6581::SetModel(SidModel model)
{
	FModel = model;
}

//    Function mSid6581::SetClockHz
//    Function Purpose: Updates the reference PHI2 clock frequency used for sample-rate accumulation
//    Function Inputs: phi2Hz - target system clock frequency in Hz (ignored if <= 0)
void mSid6581::SetClockHz(double phi2Hz)
{
	if (phi2Hz > 0.0)
	{
		FClockHz = phi2Hz;
	}
}

void mSid6581::SetMuted(bool muted)
{
	FMuted = muted;
}

//    Function mSid6581::~mSid6581
//    Function Purpose: Stops audio playback, unloads winmm.dll if loaded, and frees the audio ring structure
mSid6581::~mSid6581()
{
	StopAudio();
	if (FAudio != nullptr && FAudio->winmmMod != nullptr)
	{
		::FreeLibrary(FAudio->winmmMod);
		FAudio->winmmMod = nullptr;
	}
	delete FAudio;
	FAudio = nullptr;
}

//    Function mSid6581::Reset
//    Function Purpose: Resets all three voices, noise LFSR seeds, filter state, bus decay, and audio staging buffers
void mSid6581::Reset()
{
	std::memset(Voices, 0, sizeof(Voices));
	for (int v = 0; v < 3; v++)
	{
		Voices[v].Lfsr = 0x7FFFF8u;
		Voices[v].State = EnvRelease;
		Voices[v].ExpPeriod = 1u;
		Voices[v].HoldZero = true;
	}
	FilterCutoff = 0;
	FilterRes = 0;
	FilterRoute = 0;
	FilterMode = 0;
	MasterVolume = 0;
	Vlp = 0.0f;
	Vbp = 0.0f;
	DcPrevIn = 0.0f;
	DcPrevOut = 0.0f;
	LastBusByte = 0;
	BusDecayCycles = 0;
	PendingCycles = 0;
	SampleCycleAccum = 0.0;
	FDriftScale = 1.0;
	FSamplePos = 0;
	std::memset(Regs, 0, sizeof(Regs));
	std::memset(FSampleScratch, 0, sizeof(FSampleScratch));
}

//    Function mSid6581::EnsureAudioOpen
//    Function Purpose: Lazily loads winmm.dll waveOut entry points and opens a 44.1 kHz 16-bit mono PCM output device
//    Function Output: true if waveOut is open and ready to accept buffers; false on failure
//    Error handling: Latches openFailed and returns false if winmm loading, entry point lookup, or waveOutOpen fails
bool mSid6581::EnsureAudioOpen()
{
	if (FAudio == nullptr)
	{
		return false;
	}
	if (FAudio->waveOut != nullptr)
	{
		return true;
	}
	if (FAudio->openFailed)
	{
		return false;
	}

	if (FAudio->winmmMod == nullptr)
	{
		FAudio->winmmMod = ::LoadLibraryA("winmm.dll");
		if (FAudio->winmmMod != nullptr)
		{
			FAudio->pWaveOutOpen = reinterpret_cast<PFN_waveOutOpen>(
				::GetProcAddress(FAudio->winmmMod, "waveOutOpen"));
			FAudio->pWaveOutPrepareHeader = reinterpret_cast<PFN_waveOutPrepareHeader>(
				::GetProcAddress(FAudio->winmmMod, "waveOutPrepareHeader"));
			FAudio->pWaveOutUnprepareHeader = reinterpret_cast<PFN_waveOutUnprepareHeader>(
				::GetProcAddress(FAudio->winmmMod, "waveOutUnprepareHeader"));
			FAudio->pWaveOutWrite = reinterpret_cast<PFN_waveOutWrite>(
				::GetProcAddress(FAudio->winmmMod, "waveOutWrite"));
			FAudio->pWaveOutReset = reinterpret_cast<PFN_waveOutReset>(
				::GetProcAddress(FAudio->winmmMod, "waveOutReset"));
			FAudio->pWaveOutClose = reinterpret_cast<PFN_waveOutClose>(
				::GetProcAddress(FAudio->winmmMod, "waveOutClose"));
		}
	}

	if (FAudio->pWaveOutOpen == nullptr ||
	    FAudio->pWaveOutPrepareHeader == nullptr ||
	    FAudio->pWaveOutUnprepareHeader == nullptr ||
	    FAudio->pWaveOutWrite == nullptr ||
	    FAudio->pWaveOutReset == nullptr ||
	    FAudio->pWaveOutClose == nullptr)
	{
		FAudio->openFailed = true;
		return false;
	}

	WAVEFORMATEX fmt = {};
	fmt.wFormatTag = WAVE_FORMAT_PCM;
	fmt.nChannels = 1;
	fmt.nSamplesPerSec = static_cast<DWORD>(SampleRate);
	fmt.wBitsPerSample = 16;
	fmt.nBlockAlign = 2;
	fmt.nAvgBytesPerSec = static_cast<DWORD>(SampleRate * 2);
	fmt.cbSize = 0;

	if (FAudio->pWaveOutOpen(&FAudio->waveOut, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
	{
		FAudio->waveOut = nullptr;
		FAudio->openFailed = true;
		return false;
	}

	std::memset(FAudio->headers, 0, sizeof(FAudio->headers));
	return true;
}

//    Function mSid6581::StopAudio
//    Function Purpose: Disables audio generation, resets and unprepares all queued waveOut headers, and closes the audio device
void mSid6581::StopAudio()
{
	FAudioEnabled = false;
	FSamplePos = 0;
	if (FAudio == nullptr || FAudio->waveOut == nullptr)
	{
		return;
	}
	if (FAudio->pWaveOutReset != nullptr)
	{
		FAudio->pWaveOutReset(FAudio->waveOut);
	}
	if (FAudio->pWaveOutUnprepareHeader != nullptr)
	{
		for (int i = 0; i < AudioBufferCount; i++)
		{
			if ((FAudio->headers[i].dwFlags & WHDR_PREPARED) != 0)
			{
				FAudio->pWaveOutUnprepareHeader(FAudio->waveOut, &FAudio->headers[i], sizeof(WAVEHDR));
			}
		}
	}
	if (FAudio->pWaveOutClose != nullptr)
	{
		FAudio->pWaveOutClose(FAudio->waveOut);
	}
	FAudio->waveOut = nullptr;
	std::memset(FAudio->headers, 0, sizeof(FAudio->headers));
}

//    Function mSid6581::SetAudioEnabled
//    Function Purpose: Enables real-time SID audio output (opening waveOut if needed) or stops playback when disabled
//    Function Inputs: enabled - true to start audio output, false to stop
//    Error handling: Leaves FAudioEnabled false if EnsureAudioOpen fails
void mSid6581::SetAudioEnabled(bool enabled)
{
	if (enabled)
	{
		if (EnsureAudioOpen())
		{
			FAudioEnabled = true;
		}
		else
		{
			FAudioEnabled = false;
		}
	}
	else
	{
		StopAudio();
	}
}

//    Function mSid6581::SubmitAudioBlock
//    Function Purpose: Submits the filled PCM scratch buffer to an available waveOut slot and adjusts drift scaling based on queue depth
//    Error handling: Drops the block if waveOut is closed or no free slot exists; unprepares header if waveOutWrite fails
void mSid6581::SubmitAudioBlock()
{
	if (FAudio == nullptr || FAudio->waveOut == nullptr)
	{
		return;
	}

	int inFlight = 0;
	int slot = -1;
	for (int i = 0; i < AudioBufferCount; i++)
	{
		WAVEHDR &hdr = FAudio->headers[i];
		if ((hdr.dwFlags & WHDR_PREPARED) != 0 && (hdr.dwFlags & WHDR_DONE) == 0)
		{
			inFlight++;
		}
		else if (slot < 0)
		{
			slot = i;
		}
	}
	if (inFlight <= 1)
	{
		FDriftScale = 0.996;
	}
	else if (inFlight >= 5)
	{
		FDriftScale = 1.004;
	}
	else
	{
		FDriftScale = 1.0;
	}
	if (slot < 0)
	{
		return;
	}

	WAVEHDR &hdr = FAudio->headers[slot];
	if ((hdr.dwFlags & WHDR_PREPARED) != 0)
	{
		FAudio->pWaveOutUnprepareHeader(FAudio->waveOut, &hdr, sizeof(WAVEHDR));
	}

	std::memcpy(FAudio->buffers[slot], FSampleScratch, sizeof(FSampleScratch));
	std::memset(&hdr, 0, sizeof(hdr));
	hdr.lpData = reinterpret_cast<LPSTR>(FAudio->buffers[slot]);
	hdr.dwBufferLength = static_cast<DWORD>(sizeof(FSampleScratch));

	if (FAudio->pWaveOutPrepareHeader(FAudio->waveOut, &hdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
	{
		if (FAudio->pWaveOutWrite(FAudio->waveOut, &hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
		{
			FAudio->pWaveOutUnprepareHeader(FAudio->waveOut, &hdr, sizeof(WAVEHDR));
		}
	}
}

//    Function mSid6581::StepVoices
//    Function Purpose: Advances bus decay, voice phase accumulators, noise LFSRs, hard sync, ADSR envelopes, and combined waveforms by delta PHI2 cycles
//    Function Inputs: delta - number of PHI2 cycles to simulate (ignored if <= 0)
void mSid6581::StepVoices(int delta)
{
	if (delta <= 0)
	{
		return;
	}

	if (BusDecayCycles > 0)
	{
		BusDecayCycles -= delta;
		if (BusDecayCycles <= 0)
		{
			BusDecayCycles = 0;
			LastBusByte = 0;
		}
	}

	unsigned int prevAcc[3];
	unsigned int step[3];
	for (int v = 0; v < 3; v++)
	{
		SidVoice &vc = Voices[v];
		prevAcc[v] = vc.Acc;
		if ((vc.Control & 0x08u) != 0)
		{
			vc.Acc = 0;
			step[v] = 0;
		}
		else
		{
			step[v] = static_cast<unsigned int>(vc.Freq) * static_cast<unsigned int>(delta);
			const unsigned int oldH = prevAcc[v] >> 19;
			const unsigned int newH = (prevAcc[v] + step[v]) >> 19;
			unsigned int edges = ((newH + 1u) >> 1) - ((oldH + 1u) >> 1);
			if (edges > 64u)
			{
				edges = 64u;
			}
			for (unsigned int e = 0; e < edges; e++)
			{
				const unsigned int bit0 = ((vc.Lfsr >> 22) ^ (vc.Lfsr >> 17)) & 1u;
				vc.Lfsr = ((vc.Lfsr << 1) | bit0) & 0x7FFFFFu;
			}
			vc.Acc = (prevAcc[v] + step[v]) & 0xFFFFFFu;
		}
	}

	for (int v = 0; v < 3; v++)
	{
		SidVoice &vc = Voices[v];
		const int src = (v + 2) % 3;
		if ((vc.Control & 0x02u) != 0 && (vc.Control & 0x08u) == 0)
		{
			const unsigned int oldM = prevAcc[src] >> 23;
			const unsigned int newM = (prevAcc[src] + step[src]) >> 23;
			const unsigned int syncEdges = ((newM + 1u) >> 1) - ((oldM + 1u) >> 1);
			if (syncEdges > 0)
			{
				vc.Acc = 0;
			}
		}
	}

	for (int v = 0; v < 3; v++)
	{
		SidVoice &vc = Voices[v];
		auto currentRatePeriod = [&]() -> unsigned int {
			switch (vc.State)
			{
				case EnvAttack:       return kRateCounterPeriod[vc.Attack & 0x0Fu];
				case EnvDecaySustain: return kRateCounterPeriod[vc.Decay & 0x0Fu];
				default:              return kRateCounterPeriod[vc.Release & 0x0Fu];
			}
		};

		const unsigned char sustainLevel = static_cast<unsigned char>((vc.Sustain << 4) | vc.Sustain);
		unsigned int rem = static_cast<unsigned int>(delta);
		while (rem > 0u)
		{
			const unsigned int ratePeriod = currentRatePeriod();
			// Authentic 15-bit rate-counter (0..32766) wraparound delay bug
			unsigned int dist = (vc.RateCounter < ratePeriod)
				? (ratePeriod - vc.RateCounter)
				: ((32767u - vc.RateCounter) + ratePeriod);
			if (dist == 0u)
			{
				dist = 32767u;
			}
			if (rem < dist)
			{
				vc.RateCounter = (vc.RateCounter + rem) % 32767u;
				rem = 0u;
				break;
			}
			rem -= dist;
			vc.RateCounter = 0u;

			if (vc.State == EnvAttack)
			{
				vc.HoldZero = false;
				if (vc.Env < 0xFFu)
				{
					vc.Env++;
				}
				if (vc.Env == 0xFFu)
				{
					vc.State = EnvDecaySustain;
				}
				vc.ExpPeriod = 1u;
				vc.ExpCounter = 0u;
			}
			else if (vc.State == EnvDecaySustain)
			{
				if (!vc.HoldZero && vc.Env > sustainLevel)
				{
					vc.ExpCounter++;
					if (vc.ExpCounter >= vc.ExpPeriod)
					{
						vc.ExpCounter = 0u;
						vc.Env--;
						if (vc.Env == 0)
						{
							vc.HoldZero = true;
						}
						vc.ExpPeriod = ExpPeriodForEnv(vc.Env);
					}
				}
			}
			else
			{
				if (!vc.HoldZero)
				{
					vc.ExpCounter++;
					if (vc.ExpCounter >= vc.ExpPeriod)
					{
						vc.ExpCounter = 0u;
						vc.Env--;
						if (vc.Env == 0)
						{
							vc.HoldZero = true;
						}
						vc.ExpPeriod = ExpPeriodForEnv(vc.Env);
					}
				}
			}
		}
	}

	for (int v = 0; v < 3; v++)
	{
		SidVoice &vc = Voices[v];
		const unsigned char waveBits = static_cast<unsigned char>((vc.Control >> 4) & 0x0Fu);
		if (waveBits == 0)
		{
			if (vc.LastWave > 0x800u)
			{
				vc.LastWave--;
			}
			else if (vc.LastWave < 0x800u)
			{
				vc.LastWave++;
			}
			continue;
		}

		unsigned int combined = 0xFFFu;
		if ((waveBits & 0x01u) != 0)
		{
			const int src = (v + 2) % 3;
			unsigned int triAcc = vc.Acc;
			if ((vc.Control & 0x04u) != 0)
			{
				triAcc ^= (Voices[src].Acc & 0x800000u);
			}
			const bool msb = (triAcc & 0x800000u) != 0;
			const unsigned int tri = msb ? ((~triAcc >> 11) & 0xFFFu) : ((triAcc >> 11) & 0xFFFu);
			combined &= tri;
		}
		if ((waveBits & 0x02u) != 0)
		{
			combined &= ((vc.Acc >> 12) & 0xFFFu);
		}
		if ((waveBits & 0x04u) != 0)
		{
			const bool high = ((vc.Control & 0x08u) != 0) || ((vc.Acc >> 12) >= vc.PulseWidth);
			combined &= high ? 0xFFFu : 0x000u;
		}
		if ((waveBits & 0x08u) != 0)
		{
			combined &= DecodeNoise12(vc.Lfsr);
		}
		vc.LastWave = static_cast<unsigned short>(combined & 0xFFFu);
	}
}

//    Function mSid6581::GenerateSample
//    Function Purpose: Mixes the three voices through the 2x-oversampled state-variable filter (6581/8580 curve), applies master volume and DC blocking, and clamps to 16-bit PCM
//    Function Output: Signed 16-bit mono PCM audio sample (0 when muted)
short mSid6581::GenerateSample()
{
	if (FMuted)
	{
		return 0;
	}

	float vToFilter = 0.0f;
	float vDirect = 0.0f;
	const bool muteVoice3 = (FilterMode & 0x80u) != 0;
	const bool is8580 = (FModel == SidModel::MOS8580);

	for (int v = 0; v < 3; v++)
	{
		const SidVoice &vc = Voices[v];
		const float wave = static_cast<float>(vc.LastWave) - 2048.0f;
		const float env = static_cast<float>(vc.Env) / 255.0f;
		const float sig = wave * env;
		if ((FilterRoute & (1u << v)) != 0)
		{
			vToFilter += sig;
		}
		else if (!(v == 2 && muteVoice3))
		{
			vDirect += sig;
		}
	}

	float vFilt = 0.0f;
	if ((FilterMode & 0x70u) != 0)
	{
		constexpr float kFilterSampleRate = static_cast<float>(SampleRate) * 2.0f;
		const float norm = static_cast<float>(FilterCutoff) / 2047.0f;
		float fcHz;
		if (is8580)
		{
			fcHz = 30.0f + norm * 12470.0f;
		}
		else
		{
			const float shaped = norm * norm * (3.0f - 2.0f * norm);
			fcHz = 30.0f + (0.25f * norm + 0.75f * shaped) * 11970.0f;
		}
		float f = 2.0f * std::sin(3.14159265f * fcHz / kFilterSampleRate);
		if (f > 0.85f)
		{
			f = 0.85f;
		}
		const float q = 1.0f / (0.707f + (static_cast<float>(FilterRes) / 15.0f) * 4.0f);
		auto softSat = [](float x) -> float {
			const float s = x * (1.0f / 8192.0f);
			return x / (1.0f + 0.25f * s * s);
		};

		float vHp = 0.0f;
		for (int pass = 0; pass < 2; pass++)
		{
			vHp = vToFilter - Vlp - q * Vbp;
			if (!is8580)
			{
				vHp = softSat(vHp);
			}
			Vbp += f * vHp;
			if (!is8580)
			{
				Vbp = softSat(Vbp);
			}
			Vlp += f * Vbp;
			if (Vbp > 16384.0f) Vbp = 16384.0f;
			if (Vbp < -16384.0f) Vbp = -16384.0f;
			if (Vlp > 16384.0f) Vlp = 16384.0f;
			if (Vlp < -16384.0f) Vlp = -16384.0f;
		}

		if ((FilterMode & 0x10u) != 0) vFilt += Vlp;
		if ((FilterMode & 0x20u) != 0) vFilt -= Vbp;
		if ((FilterMode & 0x40u) != 0) vFilt += vHp;
	}
	else
	{
		Vlp = 0.0f;
		Vbp = 0.0f;
	}

	const float digiBias = is8580 ? 25.0f : 450.0f;
	const float vol = static_cast<float>(MasterVolume) / 15.0f;
	const float mixed = (vFilt + vDirect + digiBias) * vol;

	const float hpOut = mixed - DcPrevIn + 0.996f * DcPrevOut;
	DcPrevIn = mixed;
	DcPrevOut = hpOut;

	float scaled = hpOut * 4.2f;
	if (scaled > 32767.0f) scaled = 32767.0f;
	if (scaled < -32767.0f) scaled = -32767.0f;
	return static_cast<short>(scaled);
}

//    Function mSid6581::Clock
//    Function Purpose: Accumulates PHI2 cycles, steps voices up to sample boundaries, and emits/submits PCM samples when audio is enabled
//    Function Inputs: phi2Cycles - number of elapsed PHI2 cycles (ignored if <= 0)
void mSid6581::Clock(int phi2Cycles)
{
	if (phi2Cycles <= 0)
	{
		return;
	}

	PendingCycles += phi2Cycles;
	const double kCyclesPerSample = (FClockHz / static_cast<double>(SampleRate)) * FDriftScale;

	while (PendingCycles > 0 && (SampleCycleAccum + static_cast<double>(PendingCycles)) >= kCyclesPerSample)
	{
		const double needed = kCyclesPerSample - SampleCycleAccum;
		int step = static_cast<int>(std::ceil(needed));
		if (step < 1)
		{
			step = 1;
		}
		if (step > PendingCycles)
		{
			step = PendingCycles;
		}

		StepVoices(step);
		PendingCycles -= step;
		SampleCycleAccum += static_cast<double>(step);

		while (SampleCycleAccum >= kCyclesPerSample)
		{
			SampleCycleAccum -= kCyclesPerSample;
			if (FAudioEnabled)
			{
				FSampleScratch[FSamplePos++] = GenerateSample();
				if (FSamplePos >= AudioBufferSamples)
				{
					SubmitAudioBlock();
					FSamplePos = 0;
				}
			}
		}
	}
}

//    Function mSid6581::FlushCycles
//    Function Purpose: Forces all pending accumulated PHI2 cycles to execute immediately before a register access or state save
void mSid6581::FlushCycles()
{
	if (PendingCycles <= 0)
	{
		return;
	}

	const int step = PendingCycles;
	PendingCycles = 0;
	StepVoices(step);
	SampleCycleAccum += static_cast<double>(step);

	const double kCyclesPerSample = (FClockHz / static_cast<double>(SampleRate)) * FDriftScale;
	while (SampleCycleAccum >= kCyclesPerSample)
	{
		SampleCycleAccum -= kCyclesPerSample;
		if (FAudioEnabled)
		{
			FSampleScratch[FSamplePos++] = GenerateSample();
			if (FSamplePos >= AudioBufferSamples)
			{
				SubmitAudioBlock();
				FSamplePos = 0;
			}
		}
	}
}

//    Function mSid6581::WriteRegister
//    Function Purpose: Flushes pending cycles and applies a write to SID register $D400-$D41F (voice freq/PW/control/ADSR, filter, volume)
//    Function Inputs: reg - register offset (masked to 0x00..0x1F); val - byte written
void mSid6581::WriteRegister(unsigned char reg, unsigned char val)
{
	FlushCycles();

	const unsigned char r = static_cast<unsigned char>(reg & 0x1Fu);
	Regs[r] = val;
	LastBusByte = val;
	BusDecayCycles = 350000;

	if (r < 21u)
	{
		const int v = r / 7;
		const int vr = r % 7;
		SidVoice &vc = Voices[v];
		switch (vr)
		{
			case 0:
				vc.Freq = static_cast<unsigned short>((vc.Freq & 0xFF00u) | val);
				break;
			case 1:
				vc.Freq = static_cast<unsigned short>((vc.Freq & 0x00FFu) | (static_cast<unsigned short>(val) << 8));
				break;
			case 2:
				vc.PulseWidth = static_cast<unsigned short>((vc.PulseWidth & 0x0F00u) | val);
				break;
			case 3:
				vc.PulseWidth = static_cast<unsigned short>((vc.PulseWidth & 0x00FFu) | (static_cast<unsigned short>(val & 0x0Fu) << 8));
				break;
			case 4:
			{
				const bool prevGate = (vc.Control & 0x01u) != 0;
				const bool newGate = (val & 0x01u) != 0;
				const bool prevTest = (vc.Control & 0x08u) != 0;
				const bool newTest = (val & 0x08u) != 0;
				vc.Control = val;
				if (!prevGate && newGate)
				{
					vc.State = EnvAttack;
					vc.HoldZero = false;
					vc.ExpPeriod = 1u;
					vc.ExpCounter = 0u;
				}
				else if (prevGate && !newGate)
				{
					vc.State = EnvRelease;
				}
				if (!prevTest && newTest)
				{
					vc.Acc = 0;
					if (vc.Lfsr == 0)
					{
						vc.Lfsr = 0x7FFFF8u;
					}
					else
					{
						const unsigned int bit0 = ((vc.Lfsr >> 22) ^ (vc.Lfsr >> 17)) & 1u;
						vc.Lfsr = ((vc.Lfsr << 1) | bit0) & 0x7FFFFFu;
					}
				}
				break;
			}
			case 5:
				vc.Attack = static_cast<unsigned char>((val >> 4) & 0x0Fu);
				vc.Decay = static_cast<unsigned char>(val & 0x0Fu);
				break;
			case 6:
				vc.Sustain = static_cast<unsigned char>((val >> 4) & 0x0Fu);
				vc.Release = static_cast<unsigned char>(val & 0x0Fu);
				break;
		}
		return;
	}

	switch (r)
	{
		case 0x15u:
			FilterCutoff = static_cast<unsigned short>((FilterCutoff & 0x07F8u) | (val & 0x07u));
			break;
		case 0x16u:
			FilterCutoff = static_cast<unsigned short>((FilterCutoff & 0x0007u) | (static_cast<unsigned short>(val) << 3));
			break;
		case 0x17u:
			FilterRes = static_cast<unsigned char>((val >> 4) & 0x0Fu);
			FilterRoute = static_cast<unsigned char>(val & 0x0Fu);
			break;
		case 0x18u:
			FilterMode = static_cast<unsigned char>(val & 0xF0u);
			MasterVolume = static_cast<unsigned char>(val & 0x0Fu);
			break;
		default:
			break;
	}
}

//    Function mSid6581::PeekRegister
//    Function Purpose: Reads a SID register without flushing cycles (returns POTX/POTY, OSC3, ENV3, or decaying open-bus byte)
//    Function Inputs: reg - register offset; potX/potY - paddle potentiometer values for the selected port
//    Function Output: Register value observed on the bus
unsigned char mSid6581::PeekRegister(unsigned char reg, unsigned char potX, unsigned char potY) const
{
	switch (reg & 0x1Fu)
	{
		case 0x19u: return potX;
		case 0x1Au: return potY;
		case 0x1Bu: return static_cast<unsigned char>((Voices[2].LastWave >> 4) & 0xFFu);
		case 0x1Cu: return Voices[2].Env;
		default:    return LastBusByte;
	}
}

//    Function mSid6581::ReadRegister
//    Function Purpose: Flushes pending cycles to synchronize voice 3 output/envelope and reads a SID register
//    Function Inputs: reg - register offset; potX/potY - paddle potentiometer values
//    Function Output: Register value observed on the bus
unsigned char mSid6581::ReadRegister(unsigned char reg, unsigned char potX, unsigned char potY)
{
	FlushCycles();
	return PeekRegister(reg, potX, potY);
}


//    Function mSid6581::SaveState
//    Function Purpose: Serializes SID model, raw registers, all three voice states, filter/DC state, and cycle accumulators into a binary blob
//    Function Output: out - cleared and populated with serialized SID state bytes
void mSid6581::SaveState(std::vector<uint8_t> &out) const
{
	out.clear();
	auto writePod = [&](const auto &v) {
		const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
		out.insert(out.end(), p, p + sizeof(v));
	};

	const uint8_t model = static_cast<uint8_t>(FModel);
	writePod(model);
	out.insert(out.end(), Regs, Regs + sizeof(Regs));

	for (int v = 0; v < 3; v++)
	{
		const SidVoice &vc = Voices[v];
		writePod(vc.Freq);
		writePod(vc.PulseWidth);
		writePod(vc.Control);
		writePod(vc.Attack);
		writePod(vc.Decay);
		writePod(vc.Sustain);
		writePod(vc.Release);
		writePod(vc.Acc);
		writePod(vc.Lfsr);
		writePod(vc.LastWave);
		const uint8_t state = static_cast<uint8_t>(vc.State);
		writePod(state);
		writePod(vc.Env);
		writePod(vc.RateCounter);
		writePod(vc.ExpCounter);
		writePod(vc.ExpPeriod);
		const uint8_t holdZero = vc.HoldZero ? 1u : 0u;
		writePod(holdZero);
	}

	writePod(FilterCutoff);
	writePod(FilterRes);
	writePod(FilterRoute);
	writePod(FilterMode);
	writePod(MasterVolume);
	writePod(Vlp);
	writePod(Vbp);
	writePod(DcPrevIn);
	writePod(DcPrevOut);
	writePod(LastBusByte);
	writePod(BusDecayCycles);
	writePod(PendingCycles);
	writePod(SampleCycleAccum);
}

//    Function mSid6581::LoadState
//    Function Purpose: Deserializes SID state from a binary blob, validating all reads into temporaries before committing
//    Function Inputs: data - pointer to serialized bytes; size - length of buffer in bytes
//    Function Output: true if state was fully parsed and applied; false otherwise
//    Error handling: Rejects null/truncated input without mutating live SID state and clamps invalid enum values
bool mSid6581::LoadState(const uint8_t *data, size_t size)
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

	uint8_t model = 0;
	unsigned char regs[32] = {};
	if (!readPod(model)) return false;
	if (pos + sizeof(regs) > size) return false;
	std::memcpy(regs, data + pos, sizeof(regs));
	pos += sizeof(regs);

	SidVoice voices[3] = {};
	for (int v = 0; v < 3; v++)
	{
		SidVoice &vc = voices[v];
		uint8_t state = 0;
		uint8_t holdZero = 0;
		if (!readPod(vc.Freq) ||
		    !readPod(vc.PulseWidth) ||
		    !readPod(vc.Control) ||
		    !readPod(vc.Attack) ||
		    !readPod(vc.Decay) ||
		    !readPod(vc.Sustain) ||
		    !readPod(vc.Release) ||
		    !readPod(vc.Acc) ||
		    !readPod(vc.Lfsr) ||
		    !readPod(vc.LastWave) ||
		    !readPod(state) ||
		    !readPod(vc.Env) ||
		    !readPod(vc.RateCounter) ||
		    !readPod(vc.ExpCounter) ||
		    !readPod(vc.ExpPeriod) ||
		    !readPod(holdZero))
		{
			return false;
		}
		vc.State = (state <= static_cast<uint8_t>(EnvRelease)) ? static_cast<EnvState>(state) : EnvRelease;
		vc.HoldZero = (holdZero != 0);
	}

	unsigned short filterCutoff = 0;
	unsigned char filterRes = 0, filterRoute = 0, filterMode = 0, masterVolume = 0;
	float vlp = 0.0f, vbp = 0.0f, dcPrevIn = 0.0f, dcPrevOut = 0.0f;
	unsigned char lastBusByte = 0;
	int busDecayCycles = 0, pendingCycles = 0;
	double sampleCycleAccum = 0.0;
	if (!readPod(filterCutoff) ||
	    !readPod(filterRes) ||
	    !readPod(filterRoute) ||
	    !readPod(filterMode) ||
	    !readPod(masterVolume) ||
	    !readPod(vlp) ||
	    !readPod(vbp) ||
	    !readPod(dcPrevIn) ||
	    !readPod(dcPrevOut) ||
	    !readPod(lastBusByte) ||
	    !readPod(busDecayCycles) ||
	    !readPod(pendingCycles) ||
	    !readPod(sampleCycleAccum))
	{
		return false;
	}

	FModel = (model == static_cast<uint8_t>(SidModel::MOS8580)) ? SidModel::MOS8580 : SidModel::MOS6581;
	std::memcpy(Regs, regs, sizeof(Regs));
	for (int v = 0; v < 3; v++) Voices[v] = voices[v];
	FilterCutoff = filterCutoff;
	FilterRes = filterRes;
	FilterRoute = filterRoute;
	FilterMode = filterMode;
	MasterVolume = masterVolume;
	Vlp = vlp;
	Vbp = vbp;
	DcPrevIn = dcPrevIn;
	DcPrevOut = dcPrevOut;
	LastBusByte = lastBusByte;
	BusDecayCycles = busDecayCycles;
	PendingCycles = pendingCycles;
	SampleCycleAccum = sampleCycleAccum;
	FDriftScale = 1.0;
	FSamplePos = 0;
	return true;
}
