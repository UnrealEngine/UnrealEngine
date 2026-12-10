// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Subsystems/AudioEngineSubsystem.h"
#include "ActiveSoundUpdateInterface.h"
#include "MetasoundWave.h"
#include "Subtitles/SubtitlesAndClosedCaptionsTypes.h"
#include "Templates/SharedPointer.h"
#include "SubtitlesAudioSubsystem.generated.h"

#define UE_API SUBTITLESANDCLOSEDCAPTIONS_API

class UDialogueSoundWaveProxy;
class UMetaSoundSource;
struct FMetaSoundOutput;

namespace Metasound
{
	class FMetasoundGeneratorHandle;
}

/*
*	SubtitlesAudioSubsystem - AudioEngineSubsystem for automatically queueing subtitles on audio classes.
*
*	Separated from SubtitlesSubsystem, which is a UWorldSubsystem, to avoid issues with lifecycle management
*	as some parts need access to the world and others to the audio device.
*/
UCLASS(MinimalAPI, config = Game, defaultConfig)
class USubtitlesAudioSubsystem : public UAudioEngineSubsystem
	, public IActiveSoundUpdateInterface
{
	GENERATED_BODY()
public:
	USubtitlesAudioSubsystem() = default;

	//~ Begin USubsystem Interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface

	//~ Begin IActiveSoundUpdateInterface
	virtual void NotifyActiveSoundStartedPlaying(FActiveSound& ActiveSound) override;
	virtual void NotifyActiveSoundDeleting(const FActiveSound& ActiveSound) override;
	//~ End IActiveSoundUpdateInterface

private:
	// Called on the audio thread when a SoundNodeDialoguePlayer first resolves its proxy for a given active sound.
	void OnDialogueSoundWaveProxyParsed(const FActiveSound& ActiveSound, const UDialogueSoundWaveProxy* Proxy);

	// Game-thread side of the same function
	void QueueSubtitleFromParsedSoundWaveProxy(const FText Text, const float Priority, const float Duration, const float StartOffset, const uint32 PlayOrder);

	static void QueueSubtitleFromDialogueWaveProxy(const UDialogueSoundWaveProxy* DialogueWaveProxy, const FActiveSound& ActiveSound);
	static void StopSubtitleFromDialogueWaveProxy(const UDialogueSoundWaveProxy* DialogueWaveProxy, const FActiveSound& ActiveSound);

	/*
	*	One playing MetaSound that declared the "UE.Subtitles" interface. Game thread only.
	*
	*	Both outputs are values, so each reports its current state on first execute. That matters because
	*	watchers are attached once the sound is already rendering, so a trigger would have been missed.
	*/
	struct FWatchedMetaSound
	{
		TSharedPtr<Metasound::FMetasoundGeneratorHandle> GeneratorHandle;

		// Latest values of the two interface outputs.
		Metasound::FWaveAsset SubtitleWave;
		bool bIsAudible = false;

		// The wave currently reflected in QueuedSubtitles. Set even for waves with no subtitle data, so each
		// wave is resolved once per play.
		Metasound::FWaveAsset ActiveWave;
		bool bHasActiveWave = false;

		// What was queued for ActiveWave, so it can be stopped again. Empty is normal.
		TArray<FSubtitleAssetData> QueuedSubtitles;

		// Captured at detection time; the FActiveSound is not reachable from the game thread later.
		float SubtitlePriority = 0.0f;
		float StartOffset = 0.0f;
	};

	// Audio thread: the gate. Watches the sound only if it is a MetaSound declaring the interface and wanting subtitles.
	void TryWatchMetaSound(const FActiveSound& ActiveSound);

	// Game thread: set up the output watchers for a MetaSound already confirmed to declare the interface.
	void WatchMetaSoundInstance(UMetaSoundSource* Source, uint64 InstanceID, uint32 PlayOrder, float SubtitlePriority, float StartOffset);

	// Game thread: tear down watchers for an active sound and stop anything it left showing.
	void UnwatchMetaSoundInstancesForPlayOrder(uint32 PlayOrder);

	// Game thread: handlers for the two "UE.Subtitles" outputs.
	void OnSubtitleWaveChanged(uint64 InstanceID, const FMetaSoundOutput& Output);
	void OnIsSubtitleAudibleChanged(uint64 InstanceID, const FMetaSoundOutput& Output);

	// Game thread: reconcile FWatchedMetaSound's SubtitleWave and bIsAudible against ActiveWave.
	void UpdateMetaSoundSubtitles(FWatchedMetaSound& Watched);

	// Game thread: an already-loaded SoundWave's subtitles. Empty if it isn't loaded or has no subtitle data.
	static TArray<FSubtitleAssetData> FindSubtitlesForWave(const Metasound::FWaveAsset& Wave);

	// Whether the dialogue waves should use this system instead of the legacy one.
	static bool IsHandlingDialogueWaveSubtitleProperty();

	// Tracks which subtitle data is queued for each active sound. PlayOrder, the key, is monotonically incremented by FActiveSound and is thus unique.
	// Used later by NotifyActiveSoundDeleting for stopping the associated subtitles.
	TMap<uint32, TArray<FSubtitleAssetData>> QueuedSubtitlesByPlayOrder;

	// Watched MetaSound instances, keyed by the generator instance id
	// (Audio::GetTransmitterID(AudioComponentID, WaveInstanceHash, PlayOrder)). Game thread only.
	TMap<uint64, FWatchedMetaSound> WatchedMetaSounds;

	// Instance ids belonging to each active sound, so NotifyActiveSoundDeleting can find them. Game thread only.
	TMap<uint32, TArray<uint64>> MetaSoundInstancesByPlayOrder;
};

#undef UE_API
