//---------------------------------------------------------------------------

#ifndef Sid6581H
#define Sid6581H
//---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <vector>

struct SidAudioRing;

enum class SidModel : unsigned char
{
	MOS6581 = 0,
	MOS8580 = 1
};

class mSid6581
{
public:
	static constexpr int SampleRate = 44100;
	static constexpr int AudioBufferCount = 8;
	static constexpr int AudioBufferSamples = 512;

	mSid6581();
	~mSid6581();

	mSid6581(const mSid6581 &) = delete;
	mSid6581 &operator=(const mSid6581 &) = delete;

	void Reset();
	void WriteRegister(unsigned char reg, unsigned char val);
	unsigned char ReadRegister(unsigned char reg, unsigned char potX, unsigned char potY);
	unsigned char PeekRegister(unsigned char reg, unsigned char potX, unsigned char potY) const;
	void Clock(int phi2Cycles);
	void FlushCycles();
	void SetAudioEnabled(bool enabled);
	void StopAudio();
	void SetModel(SidModel model);
	SidModel GetModel() const { return FModel; }
	void SetClockHz(double phi2Hz);
	void SetMuted(bool muted);
	bool IsMuted() const { return FMuted; }

	void SaveState(std::vector<uint8_t> &out) const;
	bool LoadState(const uint8_t *data, size_t size);

private:
	enum EnvState
	{
		EnvAttack = 0,
		EnvDecaySustain,
		EnvRelease
	};

	struct SidVoice
	{
		unsigned short Freq;
		unsigned short PulseWidth;
		unsigned char Control;
		unsigned char Attack;
		unsigned char Decay;
		unsigned char Sustain;
		unsigned char Release;
		unsigned int Acc;
		unsigned int Lfsr;
		unsigned short LastWave;
		EnvState State;
		unsigned char Env;
		unsigned int RateCounter;
		unsigned int ExpCounter;
		unsigned int ExpPeriod;
		bool HoldZero;
	};

	void StepVoices(int delta);
	short GenerateSample();
	bool EnsureAudioOpen();
	void SubmitAudioBlock();

	SidVoice Voices[3];
	unsigned short FilterCutoff;
	unsigned char FilterRes;
	unsigned char FilterRoute;
	unsigned char FilterMode;
	unsigned char MasterVolume;
	float Vlp;
	float Vbp;
	float DcPrevIn;
	float DcPrevOut;
	unsigned char LastBusByte;
	int BusDecayCycles;
	int PendingCycles;
	double SampleCycleAccum;
	unsigned char Regs[32];

	SidAudioRing *FAudio;
	short FSampleScratch[AudioBufferSamples];
	int FSamplePos;
	bool FAudioEnabled;
	SidModel FModel;
	double FClockHz;
	double FDriftScale;
	bool FMuted;
};
//---------------------------------------------------------------------------
#endif
