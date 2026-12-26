// DEADFALL UE5 - procedural PCM sound synthesizer. Every sound is generated in code; no audio assets.

#include "DeadfallSoundSynthesizer.h"

#include "Components/AudioComponent.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Deadfall.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/TimerHandle.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Math/UnrealMathUtility.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundGroups.h"
#include "Sound/SoundWaveProcedural.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"

// ---------------------------------------------------------------------------------------------
// Synthesis toolkit (file-private; a named namespace keeps it safe in unity builds)
// ---------------------------------------------------------------------------------------------

namespace DeadfallSynth
{
	// --- Constants ----------------------------------------------------------------------------

	constexpr int32 SampleRate = 22050;
	constexpr float SampleRateF = 22050.f;
	constexpr float InvSampleRate = 1.f / 22050.f;

	/** Hard cap on simultaneously playing clips. */
	constexpr int32 MaxVoices = 20;

	/** Silence appended to every clip so a short final mixer block can never truncate audible audio. */
	constexpr int32 TailPadSamples = 2048;

	/** Longest clip PlayPCM accepts (12 s). */
	constexpr int32 MaxClipSamples = SampleRate * 12;

	/** Headroom left on the master so stacked voices stay below full scale. */
	constexpr float MasterGain = 0.9f;

	/** Each already-playing voice lowers the next one: Gain = 1 / sqrt(1 + DuckPerVoice * N). */
	constexpr float DuckPerVoice = 0.32f;
	constexpr float MinDuck = 0.4f;

	/** Extra real time a voice is kept alive after its clip, covering mixer start latency. */
	constexpr double VoiceTailSeconds = 0.2;

	// --- Sound keys ---------------------------------------------------------------------------

	enum ESoundKey : int32
	{
		Key_WeaponM9 = 0,
		Key_WeaponMP7,
		Key_WeaponMK18,
		Key_WeaponM870,
		Key_WeaponM249,
		Key_WeaponM110,
		Key_Reload,
		Key_Hit,
		Key_Headshot,
		Key_Kill,
		Key_KillHeadshot,
		Key_TurretSentry,
		Key_TurretBarricade,
		Key_TurretFlamer,
		Key_TurretTesla,
		Key_BuildPlace,
		Key_BuildUpgrade,
		Key_BuildSell,
		Key_CoreAlert,
		Key_WaveHorn,
		Key_BossHorn,
		Key_Explosion,
		Key_ZombieWalker,
		Key_ZombieRunner,
		Key_ZombieSpitter,
		Key_ZombieBrute,
		Key_ZombieBoss,
		Key_BuySuccess,
		Key_BuyDenied,
		Key_Thunder,
		Key_Count
	};

	// --- Rate-limit channels ------------------------------------------------------------------

	enum EChannel : int32
	{
		Chan_WeaponBase = 0,   // + EDeadfallWeaponId
		Chan_Reload = 16,
		Chan_Hit,
		Chan_Kill,
		Chan_TurretBase = 32,  // + EDeadfallDefenseType
		Chan_BuildPlace = 48,
		Chan_BuildUpgrade,
		Chan_BuildSell,
		Chan_CoreAlert,
		Chan_WaveHorn,
		Chan_Explosion,
		Chan_Zombie,
		Chan_Buy,
		Chan_Thunder
	};

	// --- Deterministic noise ------------------------------------------------------------------

	/** Small xorshift generator so every clip is identical from run to run. */
	struct FRng
	{
		uint32 State;

		explicit FRng(uint32 Seed)
			: State(Seed * 2654435761u + 0x9E3779B9u)
		{
			if (State == 0u)
			{
				State = 0x1234567u;
			}
		}

		uint32 NextBits()
		{
			State ^= State << 13;
			State ^= State >> 17;
			State ^= State << 5;
			return State;
		}

		/** 0..1 */
		float Unit()
		{
			return static_cast<float>(NextBits() >> 8) * (1.f / 16777216.f);
		}

		/** -1..1 */
		float Bipolar()
		{
			return Unit() * 2.f - 1.f;
		}
	};

	// --- Buffers and oscillators --------------------------------------------------------------

	typedef TArray<float> FBuffer;

	enum class EWave : uint8
	{
		Sine,
		Triangle,
		Saw,
		Square
	};

	static int32 ToSamples(float Seconds)
	{
		return FMath::Max(1, FMath::RoundToInt(Seconds * SampleRateF));
	}

	static FBuffer NewBuffer(float Seconds)
	{
		FBuffer Out;
		Out.SetNumZeroed(ToSamples(Seconds));
		return Out;
	}

	/** Phase is 0..1. Triangle and saw are phase-shifted so they start at zero. */
	static float Oscillator(EWave Wave, float Phase)
	{
		switch (Wave)
		{
		case EWave::Triangle:
		{
			float Shifted = Phase + 0.75f;
			Shifted -= FMath::FloorToFloat(Shifted);
			return 4.f * FMath::Abs(Shifted - 0.5f) - 1.f;
		}
		case EWave::Saw:
		{
			float Shifted = Phase + 0.5f;
			Shifted -= FMath::FloorToFloat(Shifted);
			return 2.f * Shifted - 1.f;
		}
		case EWave::Square:
			return Phase < 0.5f ? 1.f : -1.f;
		case EWave::Sine:
		default:
			return FMath::Sin(UE_TWO_PI * Phase);
		}
	}

	static FBuffer MakeNoise(float Seconds, FRng& Rng)
	{
		FBuffer Out;
		Out.SetNumUninitialized(ToSamples(Seconds));
		for (float& Sample : Out)
		{
			Sample = Rng.Bipolar();
		}
		return Out;
	}

	/**
	 * Swept oscillator.
	 * SweepTau > 0: frequency approaches EndHz exponentially with that time constant.
	 * SweepTau <= 0: frequency moves linearly from StartHz to EndHz over the whole buffer.
	 */
	static FBuffer MakeTone(float Seconds, EWave Wave, float StartHz, float EndHz, float SweepTau)
	{
		const int32 Num = ToSamples(Seconds);

		FBuffer Out;
		Out.SetNumUninitialized(Num);

		const bool bExponential = SweepTau > 0.f;
		const float SweepCoef = bExponential ? FMath::Exp(-InvSampleRate / SweepTau) : 0.f;
		const float InvNum = 1.f / static_cast<float>(Num);

		float Offset = StartHz - EndHz;
		float Phase = 0.f;

		for (int32 Index = 0; Index < Num; ++Index)
		{
			float Hz;
			if (bExponential)
			{
				Hz = EndHz + Offset;
				Offset *= SweepCoef;
			}
			else
			{
				Hz = FMath::Lerp(StartHz, EndHz, static_cast<float>(Index) * InvNum);
			}

			Out[Index] = Oscillator(Wave, Phase);

			Phase += Hz * InvSampleRate;
			Phase -= FMath::FloorToFloat(Phase);
		}

		return Out;
	}

	// --- Filters ------------------------------------------------------------------------------

	/** RBJ biquad, transposed direct form II. */
	struct FBiquad
	{
		enum class EType : uint8
		{
			Lowpass,
			Highpass,
			Bandpass
		};

		float B0 = 1.f;
		float B1 = 0.f;
		float B2 = 0.f;
		float A1 = 0.f;
		float A2 = 0.f;
		float Z1 = 0.f;
		float Z2 = 0.f;

		FBiquad(EType Type, float Hz, float Q)
		{
			const float SafeHz = FMath::Clamp(Hz, 20.f, SampleRateF * 0.45f);
			const float SafeQ = FMath::Max(Q, 0.1f);
			const float Omega = UE_TWO_PI * SafeHz * InvSampleRate;
			const float CosOmega = FMath::Cos(Omega);
			const float Alpha = FMath::Sin(Omega) / (2.f * SafeQ);
			const float InvA0 = 1.f / (1.f + Alpha);

			switch (Type)
			{
			case EType::Highpass:
				B0 = (1.f + CosOmega) * 0.5f * InvA0;
				B1 = -(1.f + CosOmega) * InvA0;
				B2 = B0;
				break;
			case EType::Bandpass:
				B0 = Alpha * InvA0;
				B1 = 0.f;
				B2 = -Alpha * InvA0;
				break;
			case EType::Lowpass:
			default:
				B0 = (1.f - CosOmega) * 0.5f * InvA0;
				B1 = (1.f - CosOmega) * InvA0;
				B2 = B0;
				break;
			}

			A1 = -2.f * CosOmega * InvA0;
			A2 = (1.f - Alpha) * InvA0;
		}

		float Tick(float In)
		{
			const float Out = B0 * In + Z1;
			Z1 = B1 * In - A1 * Out + Z2;
			Z2 = B2 * In - A2 * Out;
			return Out;
		}
	};

	static void Filter(FBuffer& Buffer, FBiquad::EType Type, float Hz, float Q)
	{
		FBiquad Biquad(Type, Hz, Q);
		for (float& Sample : Buffer)
		{
			Sample = Biquad.Tick(Sample);
		}
	}

	static void Lowpass(FBuffer& Buffer, float Hz, float Q)
	{
		Filter(Buffer, FBiquad::EType::Lowpass, Hz, Q);
	}

	static void Highpass(FBuffer& Buffer, float Hz, float Q)
	{
		Filter(Buffer, FBiquad::EType::Highpass, Hz, Q);
	}

	static void Bandpass(FBuffer& Buffer, float Hz, float Q)
	{
		Filter(Buffer, FBiquad::EType::Bandpass, Hz, Q);
	}

	// --- Envelopes and modulation -------------------------------------------------------------

	/** Linear attack followed by an exponential decay with time constant Tau. */
	static void Decay(FBuffer& Buffer, float AttackSeconds, float Tau)
	{
		const float Coef = FMath::Exp(-InvSampleRate / FMath::Max(Tau, 0.0001f));
		const int32 AttackSamples = FMath::RoundToInt(AttackSeconds * SampleRateF);
		const float InvAttack = AttackSamples > 0 ? 1.f / static_cast<float>(AttackSamples) : 0.f;

		float Gain = 1.f;
		for (int32 Index = 0; Index < Buffer.Num(); ++Index)
		{
			float Applied = Gain;
			if (Index < AttackSamples)
			{
				Applied *= static_cast<float>(Index) * InvAttack;
			}

			Buffer[Index] *= Applied;
			Gain *= Coef;
		}
	}

	/** Smooth attack at the start and smooth release at the end; full level in between. */
	static void Shape(FBuffer& Buffer, float AttackSeconds, float ReleaseSeconds)
	{
		const int32 Num = Buffer.Num();
		const int32 AttackSamples = FMath::Clamp(FMath::RoundToInt(AttackSeconds * SampleRateF), 0, Num);
		const int32 ReleaseSamples = FMath::Clamp(FMath::RoundToInt(ReleaseSeconds * SampleRateF), 0, Num);

		for (int32 Index = 0; Index < AttackSamples; ++Index)
		{
			Buffer[Index] *= FMath::SmoothStep(0.f, 1.f, static_cast<float>(Index) / static_cast<float>(AttackSamples));
		}

		for (int32 Index = 0; Index < ReleaseSamples; ++Index)
		{
			Buffer[Num - 1 - Index] *= FMath::SmoothStep(0.f, 1.f, static_cast<float>(Index) / static_cast<float>(ReleaseSamples));
		}
	}

	/** Sine amplitude modulation. Depth 0 = none, 1 = dips to silence. */
	static void Tremolo(FBuffer& Buffer, float RateHz, float Depth)
	{
		float Phase = 0.f;
		const float Step = RateHz * InvSampleRate;

		for (float& Sample : Buffer)
		{
			Sample *= 1.f - Depth * (0.5f + 0.5f * FMath::Sin(UE_TWO_PI * Phase));
			Phase += Step;
			Phase -= FMath::FloorToFloat(Phase);
		}
	}

	/** Square amplitude modulation (mains-style electrical buzz). */
	static void Buzz(FBuffer& Buffer, float RateHz, float FloorGain)
	{
		float Phase = 0.f;
		const float Step = RateHz * InvSampleRate;

		for (float& Sample : Buffer)
		{
			if (Phase >= 0.5f)
			{
				Sample *= FloorGain;
			}

			Phase += Step;
			Phase -= FMath::FloorToFloat(Phase);
		}
	}

	/** Random block gating: turns smooth noise into sparks, crackle or debris. */
	static void Crackle(FBuffer& Buffer, int32 BlockSamples, float Density, FRng& Rng)
	{
		const int32 Block = FMath::Max(1, BlockSamples);

		float Gate = 1.f;
		for (int32 Index = 0; Index < Buffer.Num(); ++Index)
		{
			if (Index % Block == 0)
			{
				Gate = Rng.Unit() < Density ? 1.f : 0.05f;
			}

			Buffer[Index] *= Gate;
		}
	}

	static void Mix(FBuffer& Dest, const FBuffer& Src, float StartSeconds, float Gain)
	{
		const int32 Start = FMath::Max(0, FMath::RoundToInt(StartSeconds * SampleRateF));
		const int32 Count = FMath::Min(Src.Num(), Dest.Num() - Start);

		for (int32 Index = 0; Index < Count; ++Index)
		{
			Dest[Start + Index] += Src[Index] * Gain;
		}
	}

	static void Normalize(FBuffer& Buffer)
	{
		float Peak = 0.f;
		for (const float Sample : Buffer)
		{
			Peak = FMath::Max(Peak, FMath::Abs(Sample));
		}

		if (Peak > 1.e-6f)
		{
			const float Scale = 1.f / Peak;
			for (float& Sample : Buffer)
			{
				Sample *= Scale;
			}
		}
	}

	/** Normalizes, then soft-clips with tanh. This is what makes the shots dense and punchy. */
	static void Saturate(FBuffer& Buffer, float Drive)
	{
		Normalize(Buffer);

		if (Drive <= 0.01f)
		{
			return;
		}

		const float InvRange = 1.f / FMath::Tanh(Drive);
		for (float& Sample : Buffer)
		{
			Sample = FMath::Tanh(Sample * Drive) * InvRange;
		}
	}

	/** Normalizes to Peak (0..0.95 of full scale), de-clicks both ends and converts to int16. */
	static TArray<int16> Finalize(FBuffer& Buffer, float Peak)
	{
		Normalize(Buffer);

		const int32 Num = Buffer.Num();
		const int32 FadeIn = FMath::Min(Num, 6);
		const int32 FadeOut = FMath::Min(Num, SampleRate / 150);

		for (int32 Index = 0; Index < FadeIn; ++Index)
		{
			Buffer[Index] *= static_cast<float>(Index) / static_cast<float>(FadeIn);
		}

		for (int32 Index = 0; Index < FadeOut; ++Index)
		{
			Buffer[Num - 1 - Index] *= static_cast<float>(Index) / static_cast<float>(FadeOut);
		}

		const float Scale = FMath::Clamp(Peak, 0.f, 0.95f) * 32767.f;

		TArray<int16> Out;
		Out.SetNumUninitialized(Num);

		for (int32 Index = 0; Index < Num; ++Index)
		{
			const float Sample = Buffer[Index];
			const int32 Quantized = FMath::IsFinite(Sample) ? FMath::RoundToInt(Sample * Scale) : 0;
			Out[Index] = static_cast<int16>(FMath::Clamp(Quantized, -32767, 32767));
		}

		return Out;
	}

	// --- Building blocks ----------------------------------------------------------------------

	/** Short metallic tick: resonant noise plus a ring below the resonance. */
	static FBuffer MakeClick(float Hz, float Tau, FRng& Rng)
	{
		const float Seconds = FMath::Max(0.01f, Tau * 7.f);

		FBuffer Out = MakeNoise(Seconds, Rng);
		Bandpass(Out, Hz, 2.2f);
		for (float& Sample : Out)
		{
			Sample *= 3.f;
		}

		Mix(Out, MakeTone(Seconds, EWave::Sine, Hz * 0.62f, Hz * 0.62f, 0.f), 0.f, 0.35f);
		Decay(Out, 0.f, Tau);
		return Out;
	}

	/** Pitch-dropping sine: the chest hit under a shot or impact. */
	static FBuffer MakeThump(float StartHz, float EndHz, float Tau)
	{
		FBuffer Out = MakeTone(Tau * 7.f, EWave::Sine, StartHz, EndHz, Tau * 0.6f);
		Decay(Out, 0.0008f, Tau);
		return Out;
	}

	/** Plucked note for UI stings. */
	static FBuffer MakeBlip(EWave Wave, float Hz, float Tau)
	{
		FBuffer Out = MakeTone(Tau * 7.f, Wave, Hz, Hz, 0.f);
		Decay(Out, 0.002f, Tau);
		return Out;
	}

	/** Gunshot recipe: muzzle crack + band-limited body + low thump + filtered tail. */
	struct FShotSpec
	{
		float Seconds;

		float CrackHz;
		float CrackTau;
		float CrackGain;

		float BodyLowHz;
		float BodyHighHz;
		float BodyTau;
		float BodyGain;

		float ThumpStartHz;
		float ThumpEndHz;
		float ThumpTau;
		float ThumpGain;

		float TailHz;
		float TailTau;
		float TailGain;
	};

	static FBuffer MakeShot(const FShotSpec& Spec, FRng& Rng)
	{
		FBuffer Out = NewBuffer(Spec.Seconds);

		// Muzzle crack: bright noise that is gone within a few milliseconds.
		{
			FBuffer Layer = MakeNoise(FMath::Min(Spec.Seconds, Spec.CrackTau * 8.f), Rng);
			Highpass(Layer, Spec.CrackHz, 0.7f);
			Decay(Layer, 0.f, Spec.CrackTau);
			Mix(Out, Layer, 0.f, Spec.CrackGain);
		}

		// Body: the mid-band bark that gives each weapon its voice.
		{
			FBuffer Layer = MakeNoise(FMath::Min(Spec.Seconds, Spec.BodyTau * 8.f), Rng);
			Highpass(Layer, Spec.BodyLowHz, 0.7f);
			Lowpass(Layer, Spec.BodyHighHz, 0.7f);
			Decay(Layer, 0.0004f, Spec.BodyTau);
			Mix(Out, Layer, 0.f, Spec.BodyGain);
		}

		// Thump: falling sine for weight.
		Mix(Out, MakeThump(Spec.ThumpStartHz, Spec.ThumpEndHz, Spec.ThumpTau), 0.f, Spec.ThumpGain);

		// Tail: dull noise standing in for the room.
		{
			FBuffer Layer = MakeNoise(Spec.Seconds, Rng);
			Lowpass(Layer, Spec.TailHz, 0.6f);
			Decay(Layer, 0.004f, Spec.TailTau);
			Mix(Out, Layer, 0.f, Spec.TailGain);
		}

		return Out;
	}

	/** Zombie voice: jittery saw + sub-octave through two formant bands. */
	struct FGrowlSpec
	{
		float Seconds;
		float StartHz;
		float EndHz;
		float Jitter;
		float RoughHz;
		float RoughDepth;
		float Formant1Hz;
		float Formant2Hz;
		float Breath;
		float AttackSeconds;
		float ReleaseSeconds;
	};

	static FBuffer MakeGrowl(const FGrowlSpec& Spec, FRng& Rng)
	{
		const int32 Num = ToSamples(Spec.Seconds);
		const float InvNum = 1.f / static_cast<float>(Num);

		FBuffer Source;
		Source.SetNumUninitialized(Num);

		float Phase = 0.f;
		float SubPhase = 0.f;
		float RoughPhase = 0.f;
		float Wander = 0.f;
		float WanderTarget = 0.f;

		for (int32 Index = 0; Index < Num; ++Index)
		{
			if ((Index & 127) == 0)
			{
				WanderTarget = Rng.Bipolar();
			}
			Wander += (WanderTarget - Wander) * 0.012f;

			const float Hz = FMath::Lerp(Spec.StartHz, Spec.EndHz, static_cast<float>(Index) * InvNum) * (1.f + Spec.Jitter * Wander);
			const float Rough = 1.f - Spec.RoughDepth * (0.5f + 0.5f * FMath::Sin(UE_TWO_PI * RoughPhase + 2.5f * Wander));
			const float Voice = Oscillator(EWave::Saw, Phase) + 0.5f * Oscillator(EWave::Square, SubPhase);

			Source[Index] = (Voice * 0.7f + Rng.Bipolar() * Spec.Breath) * Rough;

			Phase += Hz * InvSampleRate;
			Phase -= FMath::FloorToFloat(Phase);
			SubPhase += 0.5f * Hz * InvSampleRate;
			SubPhase -= FMath::FloorToFloat(SubPhase);
			RoughPhase += Spec.RoughHz * InvSampleRate;
			RoughPhase -= FMath::FloorToFloat(RoughPhase);
		}

		FBuffer Formant1 = Source;
		Bandpass(Formant1, Spec.Formant1Hz, 3.5f);

		FBuffer Formant2 = Source;
		Bandpass(Formant2, Spec.Formant2Hz, 4.5f);

		Lowpass(Source, 320.f, 0.7f);

		FBuffer Out;
		Out.SetNumZeroed(Num);
		Mix(Out, Formant1, 0.f, 1.f);
		Mix(Out, Formant2, 0.f, 0.65f);
		Mix(Out, Source, 0.f, 0.35f);
		Shape(Out, Spec.AttackSeconds, Spec.ReleaseSeconds);
		return Out;
	}

	// --- Clip recipes -------------------------------------------------------------------------

	static TArray<int16> BuildSound(int32 Key)
	{
		FRng Rng(0x5EED0000u + static_cast<uint32>(Key) * 7919u);

		FBuffer Out;
		float Peak = 0.6f;

		switch (Key)
		{
		// --- Weapons --------------------------------------------------------------------------

		case Key_WeaponM9:
		{
			// 9 mm sidearm: quick snappy pop, little low end, slide tick.
			const FShotSpec Spec =
			{
				0.30f,
				1900.f, 0.0045f, 1.0f,
				450.f, 3600.f, 0.026f, 1.7f,
				230.f, 70.f, 0.026f, 0.8f,
				1500.f, 0.075f, 0.8f
			};
			Out = MakeShot(Spec, Rng);
			Saturate(Out, 2.4f);
			Mix(Out, MakeClick(3200.f, 0.004f, Rng), 0.062f, 0.10f);
			Peak = 0.80f;
			break;
		}

		case Key_WeaponMP7:
		{
			// 4.6 mm SMG: very short and bright so 920 RPM stays articulate.
			const FShotSpec Spec =
			{
				0.17f,
				2700.f, 0.0030f, 1.0f,
				900.f, 4800.f, 0.014f, 1.6f,
				320.f, 120.f, 0.013f, 0.5f,
				2200.f, 0.035f, 0.6f
			};
			Out = MakeShot(Spec, Rng);
			Saturate(Out, 2.0f);
			Mix(Out, MakeClick(4200.f, 0.002f, Rng), 0.030f, 0.09f);
			Peak = 0.72f;
			break;
		}

		case Key_WeaponMK18:
		{
			// 5.56 carbine: hard crack with a solid mid bark.
			const FShotSpec Spec =
			{
				0.30f,
				2100.f, 0.0045f, 1.0f,
				380.f, 3300.f, 0.030f, 1.8f,
				180.f, 55.f, 0.034f, 0.95f,
				1250.f, 0.090f, 0.9f
			};
			Out = MakeShot(Spec, Rng);
			Saturate(Out, 2.8f);
			Mix(Out, MakeClick(2800.f, 0.004f, Rng), 0.050f, 0.09f);
			Peak = 0.82f;
			break;
		}

		case Key_WeaponM870:
		{
			// 12 gauge: wide low boom, long tail, then the pump cycling.
			const FShotSpec Spec =
			{
				0.78f,
				1300.f, 0.008f, 0.9f,
				140.f, 1900.f, 0.065f, 2.0f,
				125.f, 34.f, 0.085f, 1.25f,
				700.f, 0.210f, 1.3f
			};
			Out = MakeShot(Spec, Rng);

			FBuffer Sub = MakeTone(0.6f, EWave::Sine, 62.f, 30.f, 0.09f);
			Decay(Sub, 0.002f, 0.12f);
			Mix(Out, Sub, 0.f, 0.7f);

			Saturate(Out, 3.4f);

			// Pump back, pump forward.
			Mix(Out, MakeClick(1500.f, 0.009f, Rng), 0.40f, 0.20f);
			Mix(Out, MakeThump(210.f, 110.f, 0.012f), 0.40f, 0.10f);
			Mix(Out, MakeClick(2100.f, 0.007f, Rng), 0.53f, 0.24f);
			Mix(Out, MakeThump(260.f, 130.f, 0.010f), 0.53f, 0.10f);
			Peak = 0.86f;
			break;
		}

		case Key_WeaponM249:
		{
			// Belt-fed LMG: heavy chest thump plus link and action rattle after every round.
			const FShotSpec Spec =
			{
				0.34f,
				1600.f, 0.006f, 1.0f,
				240.f, 2700.f, 0.038f, 2.0f,
				145.f, 44.f, 0.045f, 1.15f,
				950.f, 0.100f, 1.0f
			};
			Out = MakeShot(Spec, Rng);
			Saturate(Out, 3.2f);

			Mix(Out, MakeClick(3600.f, 0.0025f, Rng), 0.034f, 0.09f);
			Mix(Out, MakeClick(900.f, 0.008f, Rng), 0.045f, 0.10f);
			Mix(Out, MakeClick(4700.f, 0.0020f, Rng), 0.061f, 0.07f);
			Mix(Out, MakeClick(2900.f, 0.0030f, Rng), 0.088f, 0.06f);
			Peak = 0.84f;
			break;
		}

		case Key_WeaponM110:
		{
			// 7.62 marksman rifle: razor crack, supersonic snap and a long slapback tail.
			const FShotSpec Spec =
			{
				0.90f,
				3000.f, 0.003f, 1.25f,
				550.f, 4200.f, 0.028f, 1.7f,
				160.f, 46.f, 0.050f, 1.0f,
				1150.f, 0.260f, 1.2f
			};
			Out = MakeShot(Spec, Rng);

			FBuffer Snap = MakeTone(0.03f, EWave::Sine, 5200.f, 900.f, 0.004f);
			Decay(Snap, 0.f, 0.004f);
			Mix(Out, Snap, 0.f, 0.7f);

			Saturate(Out, 3.0f);

			FBuffer Echo = Out;
			Lowpass(Echo, 1800.f, 0.7f);
			Mix(Out, Echo, 0.13f, 0.16f);
			Mix(Out, Echo, 0.27f, 0.08f);
			Peak = 0.86f;
			break;
		}

		// --- Player feedback ------------------------------------------------------------------

		case Key_Reload:
		{
			// Mag release, mag slide, mag seat, bolt back, bolt home.
			Out = NewBuffer(0.62f);

			Mix(Out, MakeClick(2600.f, 0.005f, Rng), 0.f, 0.7f);

			FBuffer Slide = MakeNoise(0.09f, Rng);
			Bandpass(Slide, 1800.f, 1.f);
			Shape(Slide, 0.02f, 0.05f);
			Mix(Out, Slide, 0.02f, 0.5f);

			Mix(Out, MakeClick(1100.f, 0.012f, Rng), 0.24f, 1.0f);
			Mix(Out, MakeThump(190.f, 90.f, 0.020f), 0.24f, 0.6f);

			Mix(Out, MakeClick(3400.f, 0.004f, Rng), 0.44f, 0.6f);
			Mix(Out, MakeClick(2200.f, 0.007f, Rng), 0.50f, 0.9f);
			Mix(Out, MakeThump(240.f, 120.f, 0.014f), 0.50f, 0.35f);

			Saturate(Out, 1.5f);
			Peak = 0.62f;
			break;
		}

		case Key_Hit:
		{
			Out = NewBuffer(0.09f);
			Mix(Out, MakeClick(2400.f, 0.004f, Rng), 0.f, 0.8f);
			Mix(Out, MakeBlip(EWave::Triangle, 1750.f, 0.012f), 0.f, 0.6f);
			Peak = 0.55f;
			break;
		}

		case Key_Headshot:
		{
			Out = NewBuffer(0.24f);
			Mix(Out, MakeClick(3400.f, 0.003f, Rng), 0.f, 0.7f);
			Mix(Out, MakeBlip(EWave::Sine, 2637.f, 0.032f), 0.f, 0.6f);
			Mix(Out, MakeBlip(EWave::Sine, 3951.f, 0.028f), 0.012f, 0.4f);
			Peak = 0.60f;
			break;
		}

		case Key_Kill:
		{
			Out = NewBuffer(0.30f);
			Mix(Out, MakeThump(320.f, 120.f, 0.030f), 0.f, 0.9f);
			Mix(Out, MakeBlip(EWave::Triangle, 880.f, 0.030f), 0.f, 0.5f);
			Mix(Out, MakeBlip(EWave::Sine, 1320.f, 0.034f), 0.06f, 0.5f);
			Saturate(Out, 1.4f);
			Peak = 0.66f;
			break;
		}

		case Key_KillHeadshot:
		{
			Out = NewBuffer(0.38f);
			Mix(Out, MakeThump(340.f, 120.f, 0.030f), 0.f, 0.9f);
			Mix(Out, MakeBlip(EWave::Triangle, 880.f, 0.028f), 0.f, 0.45f);
			Mix(Out, MakeBlip(EWave::Sine, 1760.f, 0.030f), 0.05f, 0.5f);
			Mix(Out, MakeBlip(EWave::Sine, 2637.f, 0.038f), 0.11f, 0.5f);
			Mix(Out, MakeBlip(EWave::Sine, 3951.f, 0.034f), 0.12f, 0.22f);
			Saturate(Out, 1.4f);
			Peak = 0.68f;
			break;
		}

		// --- Defenses -------------------------------------------------------------------------

		case Key_TurretSentry:
		{
			// Small, dry and short: several sentries overlap constantly.
			const FShotSpec Spec =
			{
				0.13f,
				2400.f, 0.0028f, 0.9f,
				700.f, 4000.f, 0.011f, 1.6f,
				280.f, 120.f, 0.010f, 0.6f,
				1900.f, 0.030f, 0.5f
			};
			Out = MakeShot(Spec, Rng);
			Saturate(Out, 2.0f);
			Peak = 0.60f;
			break;
		}

		case Key_TurretBarricade:
		{
			// Shock barricade: electric bite on top of a metal impact.
			Out = NewBuffer(0.24f);

			FBuffer Hum = MakeTone(0.2f, EWave::Square, 120.f, 120.f, 0.f);
			Lowpass(Hum, 1400.f, 0.8f);
			Decay(Hum, 0.001f, 0.045f);
			Mix(Out, Hum, 0.f, 0.55f);

			FBuffer Sparks = MakeNoise(0.2f, Rng);
			Highpass(Sparks, 2600.f, 0.7f);
			Crackle(Sparks, 24, 0.5f, Rng);
			Decay(Sparks, 0.f, 0.030f);
			Mix(Out, Sparks, 0.f, 0.8f);

			Mix(Out, MakeThump(130.f, 55.f, 0.035f), 0.f, 0.9f);
			Mix(Out, MakeClick(900.f, 0.012f, Rng), 0.f, 0.4f);

			Saturate(Out, 2.0f);
			Peak = 0.62f;
			break;
		}

		case Key_TurretFlamer:
		{
			// Fuel jet: soft-edged so consecutive bursts blend into one stream.
			const float Seconds = 0.34f;
			Out = NewBuffer(Seconds);

			FBuffer Jet = MakeNoise(Seconds, Rng);
			Highpass(Jet, 260.f, 0.7f);
			Lowpass(Jet, 2300.f, 0.8f);
			Tremolo(Jet, 34.f, 0.35f);
			Mix(Out, Jet, 0.f, 1.0f);

			FBuffer Roar = MakeNoise(Seconds, Rng);
			Lowpass(Roar, 380.f, 1.2f);
			Mix(Out, Roar, 0.f, 1.8f);

			FBuffer Hiss = MakeNoise(Seconds, Rng);
			Highpass(Hiss, 4500.f, 0.7f);
			Mix(Out, Hiss, 0.f, 0.18f);

			Shape(Out, 0.05f, 0.17f);
			Saturate(Out, 1.2f);
			Peak = 0.50f;
			break;
		}

		case Key_TurretTesla:
		{
			// Arc discharge: buzzing downward sweep, spark crackle, low zap.
			const float Seconds = 0.34f;
			Out = NewBuffer(Seconds);

			FBuffer Arc = MakeTone(Seconds, EWave::Saw, 2600.f, 420.f, 0.05f);
			Buzz(Arc, 118.f, 0.3f);
			Highpass(Arc, 500.f, 0.7f);
			Decay(Arc, 0.001f, 0.085f);
			Mix(Out, Arc, 0.f, 0.7f);

			FBuffer Sparks = MakeNoise(Seconds, Rng);
			Highpass(Sparks, 3000.f, 0.7f);
			Crackle(Sparks, 28, 0.42f, Rng);
			Decay(Sparks, 0.f, 0.11f);
			Mix(Out, Sparks, 0.f, 0.9f);

			Mix(Out, MakeThump(190.f, 90.f, 0.040f), 0.f, 0.5f);

			Saturate(Out, 1.8f);
			Peak = 0.62f;
			break;
		}

		// --- Building -------------------------------------------------------------------------

		case Key_BuildPlace:
		{
			// Heavy clunk, ratchet, confirm blip.
			Out = NewBuffer(0.50f);
			Mix(Out, MakeThump(170.f, 60.f, 0.040f), 0.f, 1.0f);
			Mix(Out, MakeClick(1300.f, 0.014f, Rng), 0.f, 0.7f);
			Mix(Out, MakeClick(2600.f, 0.003f, Rng), 0.09f, 0.3f);
			Mix(Out, MakeClick(2600.f, 0.003f, Rng), 0.12f, 0.3f);
			Mix(Out, MakeClick(2600.f, 0.003f, Rng), 0.15f, 0.3f);
			Mix(Out, MakeBlip(EWave::Triangle, 880.f, 0.040f), 0.19f, 0.45f);
			Saturate(Out, 1.6f);
			Peak = 0.62f;
			break;
		}

		case Key_BuildUpgrade:
		{
			// Rising C major arpeggio over a servo whir.
			Out = NewBuffer(0.90f);

			const float Notes[4] = { 523.25f, 659.25f, 783.99f, 1046.5f };
			for (int32 Note = 0; Note < 4; ++Note)
			{
				const float Tau = (Note == 3) ? 0.09f : 0.05f;
				const float Start = 0.075f * static_cast<float>(Note);
				Mix(Out, MakeBlip(EWave::Triangle, Notes[Note], Tau), Start, 0.5f);
				Mix(Out, MakeBlip(EWave::Sine, Notes[Note] * 2.f, Tau), Start, 0.2f);
			}

			FBuffer Shimmer = MakeNoise(0.5f, Rng);
			Highpass(Shimmer, 5000.f, 0.7f);
			Decay(Shimmer, 0.02f, 0.08f);
			Mix(Out, Shimmer, 0.225f, 0.08f);

			FBuffer Servo = MakeTone(0.25f, EWave::Saw, 180.f, 520.f, 0.f);
			Lowpass(Servo, 1200.f, 0.8f);
			Shape(Servo, 0.02f, 0.06f);
			Mix(Out, Servo, 0.f, 0.12f);

			Peak = 0.58f;
			break;
		}

		case Key_BuildSell:
		{
			// Falling notes, then a coin ting for the refund.
			Out = NewBuffer(0.80f);
			Mix(Out, MakeThump(140.f, 60.f, 0.030f), 0.f, 0.5f);
			Mix(Out, MakeBlip(EWave::Triangle, 783.99f, 0.045f), 0.f, 0.5f);
			Mix(Out, MakeBlip(EWave::Triangle, 587.33f, 0.045f), 0.09f, 0.5f);
			Mix(Out, MakeBlip(EWave::Triangle, 392.f, 0.055f), 0.18f, 0.5f);
			Mix(Out, MakeBlip(EWave::Sine, 2093.f, 0.065f), 0.27f, 0.35f);
			Mix(Out, MakeBlip(EWave::Sine, 3136.f, 0.050f), 0.27f, 0.2f);
			Peak = 0.58f;
			break;
		}

		// --- World events ---------------------------------------------------------------------

		case Key_CoreAlert:
		{
			// Two-tone klaxon, four beeps.
			Out = NewBuffer(1.0f);

			for (int32 Beep = 0; Beep < 4; ++Beep)
			{
				const float Hz = (Beep % 2 == 0) ? 932.33f : 698.46f;

				FBuffer Tone = MakeTone(0.19f, EWave::Square, Hz, Hz, 0.f);
				Lowpass(Tone, 2600.f, 0.8f);
				Mix(Tone, MakeTone(0.19f, EWave::Sine, Hz * 0.5f, Hz * 0.5f, 0.f), 0.f, 0.5f);
				Tremolo(Tone, 38.f, 0.25f);
				Shape(Tone, 0.008f, 0.035f);
				Mix(Out, Tone, 0.24f * static_cast<float>(Beep), 0.6f);
			}

			Saturate(Out, 1.4f);
			Peak = 0.68f;
			break;
		}

		case Key_WaveHorn:
		{
			// Brass-like war horn on A2: detuned saws + fifth, scooping up into pitch.
			const float Seconds = 1.7f;
			const float Root = 110.f;
			const float Scoop = 0.93f;
			const float ScoopTau = 0.07f;

			Out = NewBuffer(Seconds);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * Scoop, Root, ScoopTau), 0.f, 0.5f);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * 1.006f * Scoop, Root * 1.006f, ScoopTau), 0.f, 0.5f);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * 1.5f * Scoop, Root * 1.5f, ScoopTau), 0.f, 0.32f);
			Mix(Out, MakeTone(Seconds, EWave::Square, Root * 2.f * Scoop, Root * 2.f, ScoopTau), 0.f, 0.12f);
			Lowpass(Out, 1150.f, 1.1f);

			Mix(Out, MakeTone(Seconds, EWave::Sine, Root * 0.5f * Scoop, Root * 0.5f, ScoopTau), 0.f, 0.45f);

			FBuffer Breath = MakeNoise(Seconds, Rng);
			Bandpass(Breath, 800.f, 1.2f);
			Mix(Out, Breath, 0.f, 0.12f);

			Tremolo(Out, 5.5f, 0.12f);
			Shape(Out, 0.07f, 0.5f);
			Saturate(Out, 1.6f);
			Peak = 0.74f;
			break;
		}

		case Key_BossHorn:
		{
			// Lower, longer and dissonant: D2 with a tritone, bending down, growling.
			const float Seconds = 2.6f;
			const float Root = 73.42f;
			const float Bend = 1.10f;
			const float BendTau = 0.30f;

			Out = NewBuffer(Seconds);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * Bend, Root, BendTau), 0.f, 0.5f);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * 1.008f * Bend, Root * 1.008f, BendTau), 0.f, 0.5f);
			Mix(Out, MakeTone(Seconds, EWave::Saw, Root * 1.4142f * Bend, Root * 1.4142f, BendTau), 0.f, 0.34f);
			Mix(Out, MakeTone(Seconds, EWave::Square, Root * 2.f * Bend, Root * 2.f, BendTau), 0.f, 0.10f);
			Lowpass(Out, 950.f, 1.2f);

			Mix(Out, MakeTone(Seconds, EWave::Sine, Root * 0.5f * Bend, Root * 0.5f, BendTau), 0.f, 0.6f);

			FBuffer Rumble = MakeNoise(Seconds, Rng);
			Lowpass(Rumble, 170.f, 0.8f);
			Mix(Out, Rumble, 0.f, 1.6f);

			Tremolo(Out, 27.f, 0.40f);
			Tremolo(Out, 1.3f, 0.18f);
			Shape(Out, 0.14f, 0.9f);
			Saturate(Out, 2.4f);
			Peak = 0.82f;
			break;
		}

		case Key_Explosion:
		{
			const float Seconds = 1.4f;
			Out = NewBuffer(Seconds);

			FBuffer Crack = MakeNoise(0.1f, Rng);
			Highpass(Crack, 900.f, 0.7f);
			Decay(Crack, 0.f, 0.012f);
			Mix(Out, Crack, 0.f, 1.0f);

			FBuffer Body = MakeNoise(Seconds, Rng);
			Lowpass(Body, 1400.f, 0.7f);
			Highpass(Body, 60.f, 0.7f);
			Decay(Body, 0.002f, 0.17f);
			Mix(Out, Body, 0.f, 2.2f);

			FBuffer Sub = MakeTone(Seconds, EWave::Sine, 95.f, 27.f, 0.16f);
			Decay(Sub, 0.003f, 0.30f);
			Mix(Out, Sub, 0.f, 1.4f);

			FBuffer Rumble = MakeNoise(Seconds, Rng);
			Lowpass(Rumble, 240.f, 0.8f);
			Decay(Rumble, 0.03f, 0.42f);
			Mix(Out, Rumble, 0.f, 3.0f);

			FBuffer Debris = MakeNoise(1.0f, Rng);
			Bandpass(Debris, 2500.f, 0.9f);
			Crackle(Debris, 40, 0.3f, Rng);
			Decay(Debris, 0.05f, 0.30f);
			Mix(Out, Debris, 0.08f, 0.35f);

			Saturate(Out, 3.2f);
			Peak = 0.88f;
			break;
		}

		// --- Zombies --------------------------------------------------------------------------

		case Key_ZombieWalker:
		{
			// Tired, sagging groan.
			const FGrowlSpec Spec = { 0.60f, 98.f, 74.f, 0.05f, 23.f, 0.50f, 620.f, 1150.f, 0.12f, 0.06f, 0.25f };
			Out = MakeGrowl(Spec, Rng);
			Saturate(Out, 1.4f);
			Peak = 0.56f;
			break;
		}

		case Key_ZombieRunner:
		{
			// Short rising shriek.
			const FGrowlSpec Spec = { 0.38f, 230.f, 340.f, 0.08f, 41.f, 0.45f, 950.f, 2100.f, 0.20f, 0.02f, 0.12f };
			Out = MakeGrowl(Spec, Rng);
			Saturate(Out, 1.6f);
			Peak = 0.56f;
			break;
		}

		case Key_ZombieSpitter:
		{
			// Wet gurgle with a hiss on top.
			const FGrowlSpec Spec = { 0.45f, 150.f, 120.f, 0.10f, 31.f, 0.80f, 500.f, 1700.f, 0.50f, 0.04f, 0.16f };
			Out = MakeGrowl(Spec, Rng);

			FBuffer Hiss = MakeNoise(0.45f, Rng);
			Highpass(Hiss, 3500.f, 0.7f);
			Shape(Hiss, 0.10f, 0.15f);
			Mix(Out, Hiss, 0.f, 0.3f);

			Saturate(Out, 1.4f);
			Peak = 0.52f;
			break;
		}

		case Key_ZombieBrute:
		{
			// Deep chesty roar.
			const FGrowlSpec Spec = { 0.75f, 66.f, 50.f, 0.04f, 17.f, 0.55f, 420.f, 900.f, 0.10f, 0.07f, 0.30f };
			Out = MakeGrowl(Spec, Rng);

			FBuffer Sub = MakeTone(0.75f, EWave::Sine, 56.f, 46.f, 0.f);
			Shape(Sub, 0.07f, 0.30f);
			Mix(Out, Sub, 0.f, 0.4f);

			Saturate(Out, 2.0f);
			Peak = 0.68f;
			break;
		}

		case Key_ZombieBoss:
		{
			// Two stacked voices an octave apart, sub and a noise roar.
			const float Seconds = 1.2f;
			const FGrowlSpec Low = { Seconds, 52.f, 38.f, 0.05f, 13.f, 0.60f, 360.f, 780.f, 0.15f, 0.09f, 0.45f };
			const FGrowlSpec High = { Seconds, 104.f, 80.f, 0.07f, 19.f, 0.50f, 520.f, 1300.f, 0.10f, 0.12f, 0.45f };

			Out = MakeGrowl(Low, Rng);
			Mix(Out, MakeGrowl(High, Rng), 0.f, 0.4f);

			FBuffer Sub = MakeTone(Seconds, EWave::Sine, 42.f, 30.f, 0.f);
			Shape(Sub, 0.09f, 0.45f);
			Mix(Out, Sub, 0.f, 0.6f);

			FBuffer Roar = MakeNoise(Seconds, Rng);
			Lowpass(Roar, 500.f, 0.9f);
			Tremolo(Roar, 13.f, 0.5f);
			Shape(Roar, 0.12f, 0.5f);
			Mix(Out, Roar, 0.f, 0.5f);

			Saturate(Out, 2.6f);
			Peak = 0.80f;
			break;
		}

		// --- Armory ---------------------------------------------------------------------------

		case Key_BuySuccess:
		{
			// Register chime: C6 then G6.
			Out = NewBuffer(0.50f);
			Mix(Out, MakeClick(4200.f, 0.003f, Rng), 0.f, 0.2f);
			Mix(Out, MakeBlip(EWave::Sine, 1046.5f, 0.040f), 0.f, 0.5f);
			Mix(Out, MakeBlip(EWave::Triangle, 1046.5f, 0.030f), 0.f, 0.2f);
			Mix(Out, MakeBlip(EWave::Sine, 1567.98f, 0.058f), 0.07f, 0.5f);
			Mix(Out, MakeBlip(EWave::Triangle, 1567.98f, 0.040f), 0.07f, 0.2f);
			Peak = 0.55f;
			break;
		}

		case Key_BuyDenied:
		{
			// Two falling buzzes.
			Out = NewBuffer(0.30f);

			FBuffer First = MakeTone(0.10f, EWave::Square, 196.f, 196.f, 0.f);
			Shape(First, 0.004f, 0.02f);
			Mix(Out, First, 0.f, 0.6f);

			FBuffer Second = MakeTone(0.15f, EWave::Square, 146.83f, 146.83f, 0.f);
			Shape(Second, 0.004f, 0.04f);
			Mix(Out, Second, 0.13f, 0.6f);

			Lowpass(Out, 1500.f, 0.8f);
			Peak = 0.50f;
			break;
		}

		case Key_Thunder:
		{
			// 2.6 s rolling storm thunder: initial sharp crack + layered low-pass rumbles + sub-bass swell.
			Out = NewBuffer(2.60f);
			FRng ThunderRng(90127u);

			// Sharp atmospheric crack at onset.
			FBuffer Crack = MakeNoise(0.28f, ThunderRng);
			Bandpass(Crack, 620.f, 0.9f);
			Shape(Crack, 0.008f, 0.22f);
			Mix(Out, Crack, 0.00f, 0.42f);

			// Primary deep rumble body.
			FBuffer RumbleA = MakeNoise(2.40f, ThunderRng);
			Lowpass(RumbleA, 125.f, 0.7f);
			Lowpass(RumbleA, 165.f, 0.6f);
			Shape(RumbleA, 0.14f, 1.85f);
			Mix(Out, RumbleA, 0.03f, 0.95f);

			// Secondary rolling crest echoing off the downtown concrete.
			FBuffer RumbleB = MakeNoise(1.75f, ThunderRng);
			Lowpass(RumbleB, 92.f, 0.8f);
			Shape(RumbleB, 0.35f, 1.25f);
			Mix(Out, RumbleB, 0.68f, 0.68f);

			// Low sub-bass pressure drop (42 Hz -> 26 Hz).
			FBuffer Sub = MakeTone(1.80f, EWave::Sine, 42.f, 26.f, 0.f);
			Shape(Sub, 0.18f, 1.45f);
			Mix(Out, Sub, 0.06f, 0.48f);

			Peak = 0.78f;
			break;
		}

		default:
			return TArray<int16>();
		}

		return Finalize(Out, Peak);
	}

	// --- Playback helpers ---------------------------------------------------------------------

	/** Arena-sized falloff: full level inside 4.5 m, silent beyond roughly 95 m. */
	static USoundAttenuation* CreateAttenuation(UObject* Outer)
	{
		USoundAttenuation* Asset = NewObject<USoundAttenuation>(Outer, NAME_None, RF_Transient);
		if (Asset != nullptr)
		{
			Asset->Attenuation.bAttenuate = true;
			Asset->Attenuation.bSpatialize = true;
			Asset->Attenuation.AttenuationShapeExtents = FVector(450.f, 0.f, 0.f);
			Asset->Attenuation.FalloffDistance = 9000.f;
		}

		return Asset;
	}
}

// ---------------------------------------------------------------------------------------------
// UDeadfallSoundSynthesizer
// ---------------------------------------------------------------------------------------------

void UDeadfallSoundSynthesizer::Initialize(UObject* InWorldContext)
{
	WorldContext = (InWorldContext != this) ? InWorldContext : nullptr;

	if (SpatialAttenuation == nullptr)
	{
		SpatialAttenuation = DeadfallSynth::CreateAttenuation(this);
	}

	LastPlayTime.Reset();
	PendingPitch = 1.f;

	// Build every clip up front so the first shot of a match never hitches.
	int32 TotalSamples = 0;
	for (int32 Key = 0; Key < DeadfallSynth::Key_Count; ++Key)
	{
		TotalSamples += GetSound(Key).Num();
	}

	UE_LOG(LogDeadfall, Log, TEXT("Sound synthesizer ready: %d clips, %.1f s of PCM at %d Hz mono."),
		PcmCache.Num(), static_cast<float>(TotalSamples) * DeadfallSynth::InvSampleRate, DeadfallSynth::SampleRate);
}

void UDeadfallSoundSynthesizer::PlayWeaponShot(EDeadfallWeaponId WeaponId)
{
	int32 Key = INDEX_NONE;
	float Volume = 0.f;

	switch (WeaponId)
	{
	case EDeadfallWeaponId::M9:
		Key = DeadfallSynth::Key_WeaponM9;
		Volume = 0.80f;
		break;
	case EDeadfallWeaponId::MP7:
		Key = DeadfallSynth::Key_WeaponMP7;
		Volume = 0.70f;
		break;
	case EDeadfallWeaponId::MK18:
		Key = DeadfallSynth::Key_WeaponMK18;
		Volume = 0.82f;
		break;
	case EDeadfallWeaponId::M870:
		Key = DeadfallSynth::Key_WeaponM870;
		Volume = 1.00f;
		break;
	case EDeadfallWeaponId::M249:
		Key = DeadfallSynth::Key_WeaponM249;
		Volume = 0.88f;
		break;
	case EDeadfallWeaponId::M110:
		Key = DeadfallSynth::Key_WeaponM110;
		Volume = 1.00f;
		break;
	default:
		return;
	}

	// 20 ms only swallows duplicate calls for the same shot; the fastest weapon fires every 65 ms.
	Trigger(Key, DeadfallSynth::Chan_WeaponBase + static_cast<int32>(WeaponId), 0.020, Volume, 0.04f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayReload()
{
	Trigger(DeadfallSynth::Key_Reload, DeadfallSynth::Chan_Reload, 0.150, 0.60f, 0.03f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayHitmarker(bool bHeadshot, bool bKill)
{
	// The limits collapse a shotgun blast (8 pellets in one frame) into a single tick.
	if (bKill)
	{
		const int32 Key = bHeadshot ? DeadfallSynth::Key_KillHeadshot : DeadfallSynth::Key_Kill;
		Trigger(Key, DeadfallSynth::Chan_Kill, 0.045, 0.72f, 0.02f, false, FVector::ZeroVector);
	}
	else
	{
		const int32 Key = bHeadshot ? DeadfallSynth::Key_Headshot : DeadfallSynth::Key_Hit;
		Trigger(Key, DeadfallSynth::Chan_Hit, 0.035, bHeadshot ? 0.62f : 0.50f, 0.03f, false, FVector::ZeroVector);
	}
}

void UDeadfallSoundSynthesizer::PlayTurretShot(EDeadfallDefenseType Type, const FVector& Location)
{
	int32 Key = INDEX_NONE;
	double MinInterval = 0.0;
	float Volume = 0.f;
	float PitchJitter = 0.f;

	switch (Type)
	{
	case EDeadfallDefenseType::Sentry:
		Key = DeadfallSynth::Key_TurretSentry;
		MinInterval = 0.060;
		Volume = 0.50f;
		PitchJitter = 0.06f;
		break;
	case EDeadfallDefenseType::Tesla:
		Key = DeadfallSynth::Key_TurretTesla;
		MinInterval = 0.090;
		Volume = 0.60f;
		PitchJitter = 0.08f;
		break;
	case EDeadfallDefenseType::Flamer:
		Key = DeadfallSynth::Key_TurretFlamer;
		MinInterval = 0.160;
		Volume = 0.45f;
		PitchJitter = 0.06f;
		break;
	case EDeadfallDefenseType::Barricade:
		Key = DeadfallSynth::Key_TurretBarricade;
		MinInterval = 0.150;
		Volume = 0.55f;
		PitchJitter = 0.06f;
		break;
	default:
		return;
	}

	Trigger(Key, DeadfallSynth::Chan_TurretBase + static_cast<int32>(Type), MinInterval, Volume, PitchJitter, true, Location);
}

void UDeadfallSoundSynthesizer::PlayBuildPlace()
{
	Trigger(DeadfallSynth::Key_BuildPlace, DeadfallSynth::Chan_BuildPlace, 0.050, 0.70f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayBuildUpgrade()
{
	Trigger(DeadfallSynth::Key_BuildUpgrade, DeadfallSynth::Chan_BuildUpgrade, 0.050, 0.70f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayBuildSell()
{
	Trigger(DeadfallSynth::Key_BuildSell, DeadfallSynth::Chan_BuildSell, 0.050, 0.70f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayCoreAlert()
{
	Trigger(DeadfallSynth::Key_CoreAlert, DeadfallSynth::Chan_CoreAlert, 2.2, 0.80f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayWaveHorn(bool bBoss)
{
	const int32 Key = bBoss ? DeadfallSynth::Key_BossHorn : DeadfallSynth::Key_WaveHorn;
	Trigger(Key, DeadfallSynth::Chan_WaveHorn, 0.500, bBoss ? 1.00f : 0.85f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayExplosion(const FVector& Location)
{
	Trigger(DeadfallSynth::Key_Explosion, DeadfallSynth::Chan_Explosion, 0.060, 1.00f, 0.08f, true, Location);
}

void UDeadfallSoundSynthesizer::PlayZombieVocal(EDeadfallZombieType Type, const FVector& Location)
{
	int32 Key = INDEX_NONE;
	float Volume = 0.55f;

	switch (Type)
	{
	case EDeadfallZombieType::Walker:
		Key = DeadfallSynth::Key_ZombieWalker;
		break;
	case EDeadfallZombieType::Runner:
		Key = DeadfallSynth::Key_ZombieRunner;
		break;
	case EDeadfallZombieType::Spitter:
		Key = DeadfallSynth::Key_ZombieSpitter;
		break;
	case EDeadfallZombieType::Brute:
		Key = DeadfallSynth::Key_ZombieBrute;
		Volume = 0.70f;
		break;
	case EDeadfallZombieType::AlphaBoss:
		Key = DeadfallSynth::Key_ZombieBoss;
		Volume = 0.90f;
		break;
	default:
		return;
	}

	// One channel for every zombie type: the horde as a whole speaks at most once per 280 ms.
	Trigger(Key, DeadfallSynth::Chan_Zombie, 0.280, Volume, 0.12f, true, Location);
}

void UDeadfallSoundSynthesizer::PlayBuyResult(bool bSuccess)
{
	const int32 Key = bSuccess ? DeadfallSynth::Key_BuySuccess : DeadfallSynth::Key_BuyDenied;
	Trigger(Key, DeadfallSynth::Chan_Buy, 0.080, 0.65f, 0.f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::PlayThunder()
{
	Trigger(DeadfallSynth::Key_Thunder, DeadfallSynth::Chan_Thunder, 5.5, 0.58f, 0.14f, false, FVector::ZeroVector);
}

void UDeadfallSoundSynthesizer::SetMuted(bool bInMuted)
{
	bMuted = bInMuted;

	if (!bMuted)
	{
		return;
	}

	for (const FVoice& Voice : Voices)
	{
		if (UAudioComponent* Component = Voice.Component.Get())
		{
			Component->Stop();
		}
	}

	Voices.Reset();
	PendingPitch = 1.f;
}

void UDeadfallSoundSynthesizer::PlayPCM(const TArray<int16>& Samples, float Volume, bool bSpatial, const FVector& Location)
{
	// Consume the pending pitch even on early-out so it can never leak into a later clip.
	const float Pitch = FMath::Clamp(PendingPitch, 0.5f, 2.f);
	PendingPitch = 1.f;

	if (bMuted || Samples.Num() == 0)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	PruneVoices(Now);

	// Voice cap: steal the voice that is closest to finishing.
	while (Voices.Num() >= DeadfallSynth::MaxVoices)
	{
		int32 StealIndex = 0;
		for (int32 Index = 1; Index < Voices.Num(); ++Index)
		{
			if (Voices[Index].EndTime < Voices[StealIndex].EndTime)
			{
				StealIndex = Index;
			}
		}

		if (UAudioComponent* Component = Voices[StealIndex].Component.Get())
		{
			Component->FadeOut(0.015f, 0.f);
		}

		Voices.RemoveAtSwap(StealIndex);
	}

	// Duck against whatever is already playing so stacked voices cannot sum past full scale.
	const float Duck = FMath::Max(
		DeadfallSynth::MinDuck,
		1.f / FMath::Sqrt(1.f + DeadfallSynth::DuckPerVoice * static_cast<float>(Voices.Num())));
	const float FinalVolume = FMath::Clamp(Volume, 0.f, 1.f) * Duck * DeadfallSynth::MasterGain;
	if (FinalVolume <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	const int32 NumSamples = FMath::Min(Samples.Num(), DeadfallSynth::MaxClipSamples);
	const float ClipSeconds = static_cast<float>(NumSamples) * DeadfallSynth::InvSampleRate;
	const float PadSeconds = static_cast<float>(DeadfallSynth::TailPadSamples) * DeadfallSynth::InvSampleRate;

	USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this, NAME_None, RF_Transient);
	if (Wave == nullptr)
	{
		return;
	}

	Wave->SetSampleRate(static_cast<uint32>(DeadfallSynth::SampleRate));
	Wave->NumChannels = 1;
	Wave->Duration = ClipSeconds + PadSeconds;
	Wave->SoundGroup = ESoundGroup::SOUNDGROUP_Effects;
	Wave->bLooping = false;

	static const int16 TailPad[DeadfallSynth::TailPadSamples] = { 0 };
	Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()), NumSamples * static_cast<int32>(sizeof(int16)));
	Wave->QueueAudio(reinterpret_cast<const uint8*>(TailPad), DeadfallSynth::TailPadSamples * static_cast<int32>(sizeof(int16)));

	UAudioComponent* Component = nullptr;
	if (bSpatial)
	{
		if (SpatialAttenuation == nullptr)
		{
			SpatialAttenuation = DeadfallSynth::CreateAttenuation(this);
		}

		Component = UGameplayStatics::SpawnSoundAtLocation(
			World, Wave, Location, FRotator::ZeroRotator, FinalVolume, Pitch, 0.f, SpatialAttenuation.Get(), nullptr, true);
	}
	else
	{
		Component = UGameplayStatics::SpawnSound2D(World, Wave, FinalVolume, Pitch, 0.f, nullptr, false, true);
	}

	// Null when audio is disabled or a spatial clip is out of earshot.
	if (Component == nullptr)
	{
		return;
	}

	// A procedural wave never reports that it finished (it underruns into silence), so every
	// voice gets a real-time deadline and is stopped by PruneVoices.
	const double LifeSeconds = static_cast<double>(ClipSeconds / Pitch) + DeadfallSynth::VoiceTailSeconds;

	FVoice Voice;
	Voice.Component = Component;
	Voice.EndTime = Now + LifeSeconds;
	Voices.Add(Voice);

	// Also prune from a timer, so the last voices are released when nothing else plays afterwards.
	FTimerHandle PruneHandle;
	World->GetTimerManager().SetTimer(
		PruneHandle,
		FTimerDelegate::CreateWeakLambda(this, [this]()
		{
			PruneVoices(FPlatformTime::Seconds());
		}),
		static_cast<float>(LifeSeconds) + 0.05f,
		false);
}

UWorld* UDeadfallSoundSynthesizer::GetWorld() const
{
	// The class default object must answer nullptr (the editor probes it to detect this override).
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return nullptr;
	}

	const UObject* Context = WorldContext.Get();
	if (Context != nullptr && Context != this)
	{
		return Context->GetWorld();
	}

	if (const UObject* Outer = GetOuter())
	{
		return Outer->GetWorld();
	}

	return nullptr;
}

const TArray<int16>& UDeadfallSoundSynthesizer::GetSound(int32 SoundKey)
{
	if (const TArray<int16>* Found = PcmCache.Find(SoundKey))
	{
		return *Found;
	}

	// Unknown keys cache an empty clip, which Trigger and PlayPCM both ignore.
	return PcmCache.Add(SoundKey, DeadfallSynth::BuildSound(SoundKey));
}

bool UDeadfallSoundSynthesizer::PassRateLimit(int32 Channel, double MinIntervalSeconds)
{
	const double Now = FPlatformTime::Seconds();

	if (MinIntervalSeconds > 0.0)
	{
		if (const double* Last = LastPlayTime.Find(Channel))
		{
			if (Now - *Last < MinIntervalSeconds)
			{
				return false;
			}
		}
	}

	LastPlayTime.Add(Channel, Now);
	return true;
}

void UDeadfallSoundSynthesizer::Trigger(int32 SoundKey, int32 Channel, double MinIntervalSeconds, float Volume, float PitchJitter, bool bSpatial, const FVector& Location)
{
	if (bMuted)
	{
		return;
	}

	if (!PassRateLimit(Channel, MinIntervalSeconds))
	{
		return;
	}

	const TArray<int16>& Samples = GetSound(SoundKey);
	if (Samples.Num() == 0)
	{
		return;
	}

	PendingPitch = (PitchJitter > 0.f) ? 1.f + FMath::FRandRange(-PitchJitter, PitchJitter) : 1.f;
	PlayPCM(Samples, Volume, bSpatial, Location);
}

void UDeadfallSoundSynthesizer::PruneVoices(double NowSeconds)
{
	for (int32 Index = Voices.Num() - 1; Index >= 0; --Index)
	{
		UAudioComponent* Component = Voices[Index].Component.Get();

		if (Component == nullptr)
		{
			Voices.RemoveAtSwap(Index);
			continue;
		}

		if (NowSeconds >= Voices[Index].EndTime)
		{
			// Spawned with bAutoDestroy, so stopping also destroys the component.
			Component->Stop();
			Voices.RemoveAtSwap(Index);
		}
	}
}
