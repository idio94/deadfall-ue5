// DEADFALL UE5 - procedural PCM sound synthesizer. Every sound is generated in code; no audio assets.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DeadfallTypes.h"
#include "DeadfallSoundSynthesizer.generated.h"

class UAudioComponent;
class USoundAttenuation;

/**
 * Synthesizes short 22.05 kHz mono int16 clips (oscillators + filtered noise) and plays them
 * through USoundWaveProcedural.
 *
 * Each clip is built once and cached. Every Play* call is rate-limited per channel, the number of
 * simultaneous voices is capped, and overlapping voices are ducked, so a wall of turrets firing in
 * the same frame cannot clip or spam the mixer.
 */
UCLASS()
class DEADFALL_API UDeadfallSoundSynthesizer : public UObject
{
	GENERATED_BODY()

public:
	/** Call once before playing anything. InWorldContext is any object that lives in the game world. */
	void Initialize(UObject* InWorldContext);

	void PlayWeaponShot(EDeadfallWeaponId WeaponId);
	void PlayReload();
	void PlayHitmarker(bool bHeadshot, bool bKill);
	/** Rate-limited per type: Sentry 60 ms, Tesla 90 ms, Flamer 160 ms, Barricade 150 ms. */
	void PlayTurretShot(EDeadfallDefenseType Type, const FVector& Location);
	void PlayBuildPlace();
	void PlayBuildUpgrade();
	void PlayBuildSell();
	/** Rate-limited to once every 2.2 s. */
	void PlayCoreAlert();
	void PlayWaveHorn(bool bBoss);
	void PlayExplosion(const FVector& Location);
	/** Rate-limited to once every 280 ms across all zombies. */
	void PlayZombieVocal(EDeadfallZombieType Type, const FVector& Location);
	void PlayBuyResult(bool bSuccess);
	/** Rate-limited to once every 5.5 s. Deep rolling storm thunder rumble. */
	void PlayThunder();

	/** Muting also stops every voice that is currently playing. */
	void SetMuted(bool bInMuted);
	bool IsMuted() const { return bMuted; }

	/**
	 * Plays raw 22.05 kHz mono PCM. Volume is clamped to 0..1.
	 * When bSpatial is true the clip is attenuated and panned from Location.
	 */
	void PlayPCM(const TArray<int16>& Samples, float Volume, bool bSpatial, const FVector& Location);

	virtual UWorld* GetWorld() const override;

private:
	struct FVoice
	{
		TWeakObjectPtr<UAudioComponent> Component;
		double EndTime = 0.0;
	};

	/** Returns the cached clip for a DeadfallSynth sound key, building it on first use. */
	const TArray<int16>& GetSound(int32 SoundKey);

	/** True (and stamps the channel) if at least MinIntervalSeconds passed since the channel last played. */
	bool PassRateLimit(int32 Channel, double MinIntervalSeconds);

	/** Mute check, rate limit, pitch jitter, then PlayPCM. */
	void Trigger(int32 SoundKey, int32 Channel, double MinIntervalSeconds, float Volume, float PitchJitter, bool bSpatial, const FVector& Location);

	/** Stops and forgets voices whose clip has run out. */
	void PruneVoices(double NowSeconds);

	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> SpatialAttenuation;

	TWeakObjectPtr<UObject> WorldContext;

	TMap<int32, TArray<int16>> PcmCache;
	TMap<int32, double> LastPlayTime;
	TArray<FVoice> Voices;

	/** Pitch multiplier applied by the next PlayPCM call. */
	float PendingPitch = 1.f;

	bool bMuted = false;
};
