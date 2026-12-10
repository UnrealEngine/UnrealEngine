// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <atomic>

#include "CoreMinimal.h"

#include "AudioDefines.h"		// For ENABLE_AUDIO_DEBUG
#include "Audio.h"

namespace Audio
{
	// enum shortener for logging.
	inline const TCHAR* ShortEnumString(const TCHAR* InString)
	{
		if (const TCHAR* DoubleColon = FCString::Strstr(InString, TEXT("::")))
		{
			return DoubleColon + 2;
		}
		return InString;
	}
	
	// Returns true if InName matches the au.debug.extra_logging_filter substring filter.
#if UE_BUILD_SHIPPING
	inline bool MatchesLogFilter(const FName InName) { return false; } // Off for shipping.
#else
	ENGINE_API bool MatchesLogFilter(const FName InName);
#endif // UE_BUILD_SHIPPING

	// Prefer this overload (or the FName one above) over constructing a new FString/FName
	// just to call this - it's only the "allocate a string from an FName" pattern that's costly.
#if UE_BUILD_SHIPPING
	inline bool MatchesLogFilter(const TCHAR* InName) { return false; } // Off for shipping.
#else
	ENGINE_API bool MatchesLogFilter(const TCHAR* InName);
#endif // UE_BUILD_SHIPPING
}

#if ENABLE_AUDIO_DEBUG

 // Forward Declarations
struct FActiveSound;
struct FAudioVirtualLoop;
struct FListener;
struct FWaveInstance;

class FSoundSource;
class FViewportClient;
class USoundSubmix;
class USoundSubmixWithParentBase;
class USoundWave;
class UWorld;


namespace Audio
{
	namespace DebugStatNames
	{
		ENGINE_API extern const FName SoundWaves;
		ENGINE_API extern const FName SoundCues;
		ENGINE_API extern const FName Sounds;
		ENGINE_API extern const FName SoundMixes;
		ENGINE_API extern const FName SoundModulation;
		ENGINE_API extern const FName SoundReverb;
		ENGINE_API extern const FName AudioStreaming;

		// TODO: Move to console variables
		ENGINE_API extern const FName DebugSounds;
		ENGINE_API extern const FName LongSoundNames;
	}

	class FAudioDebugger
	{
	public:
		ENGINE_API FAudioDebugger();

		/** Struct which contains debug names for run-time debugging of sounds. */
		struct FDebugNames
		{
			TArray<FName> SoloSoundClass;
			TArray<FName> SoloSoundWave;
			TArray<FName> SoloSoundCue;
			TArray<FName> SoloSubmix;
			TArray<FName> MuteSoundClass;
			TArray<FName> MuteSoundWave;
			TArray<FName> MuteSoundCue;
			TArray<FName> MuteSubmix;

			FString DebugAudioMixerSoundName;
			FString DebugSoundName;
			bool bDebugSoundName;

			FDebugNames()
				: bDebugSoundName(false)
			{}
		};

		static ENGINE_API void DrawDebugInfo(const FSoundSource& SoundSource);
		static ENGINE_API void DrawDebugInfo(const FActiveSound& ActiveSound, const TArray<FWaveInstance*>& ThisSoundsWaveInstances, const float DeltaTime);
		static ENGINE_API void DrawDebugInfo(UWorld& World, const TArray<FListener>& Listeners);
		static ENGINE_API void DrawDebugInfo(const FAudioVirtualLoop& VirtualLoop);
		static ENGINE_API void DrawSoundInWorld(const FActiveSound& InActiveSound, const float InDeltaTime);
		static ENGINE_API int32 DrawDebugStats(UWorld& World, FViewport* Viewport, FCanvas* Canvas, int32 Y);
		static ENGINE_API bool DrawDebugStatsEnabled();
		static ENGINE_API bool PostStatModulatorHelp(UWorld* World, FCommonViewportClient* ViewportClient, const TCHAR* Stream);
		static ENGINE_API int32 RenderStatCues(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y);
		static ENGINE_API int32 RenderStatMixes(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y);
		static ENGINE_API int32 RenderStatModulators(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y, const FVector* ViewLocation, const FRotator* ViewRotation);
		static ENGINE_API int32 RenderStatReverb(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y);
		static ENGINE_API int32 RenderStatSounds(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y);
		static ENGINE_API int32 RenderStatWaves(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y);
		static ENGINE_API int32 RenderStatStreaming(UWorld* World, FViewport* Viewport, FCanvas* Canvas, int32 X, int32 Y, const FVector* ViewLocation, const FRotator* ViewRotation);
		static ENGINE_API void RemoveDevice(const FAudioDevice& AudioDevice);
		static ENGINE_API void ResolveDesiredStats(FViewportClient* ViewportClient);
		static ENGINE_API void SendUpdateResultsToGameThread(const FAudioDevice& AudioDevice, const int32 FirstActiveIndex);
		static ENGINE_API void UpdateAudibleInactiveSounds(const uint32 FirstIndex, const TArray<FWaveInstance*>& WaveInstances);
		static ENGINE_API void LogSubtitle(const TCHAR* InCmd, USoundWave& InSoundWave);
		static ENGINE_API void ClearStats(const FName StatsToToggle, UWorld* InWorld);
		static ENGINE_API void SetStats(const TSet<FName>& StatsToToggle, UWorld* InWorld);

		static ENGINE_API bool IsVirtualLoopVisualizeEnabled();

		ENGINE_API void ClearMutesAndSolos();
		ENGINE_API void ClearSoundMuteSoloState();
		ENGINE_API bool IsMuteOrSoloActive() const;
		ENGINE_API bool IsSubmixMuteOrSoloActive() const;
		ENGINE_API void DumpActiveSounds() const;

		ENGINE_API bool IsVisualizeDebug3dEnabled() const;
		ENGINE_API void ToggleVisualizeDebug3dEnabled();

		// Per-sound in-world visualization, keyed by FActiveSound::PlayOrder. (any thread).
		ENGINE_API void AddSoundShownInWorld(uint32 InActiveSoundPlayOrder, const FColor& InColor);
		ENGINE_API void RemoveSoundShownInWorld(uint32 InActiveSoundPlayOrder);
		ENGINE_API void ClearSoundsShownInWorld();

		// Async query of an active sound's current transform, unset if the sound is not playing. The callback runs on the game thread. (any thread).
		ENGINE_API void QuerySoundTransform(uint32 InActiveSoundPlayOrder, const TFunction<void(const TOptional<FTransform>&)>& InCallback);

		// Moves the active debug camera to frame the active sound; returns false when no debug camera is running. (game thread).
		ENGINE_API bool FocusDebugCameraOnSound(uint32 InActiveSoundPlayOrder);

#if WITH_EDITOR
		static ENGINE_API void OnBeginPIE();
		static ENGINE_API void OnEndPIE();
#endif // WITH_EDITOR

		// Evaluate Mute/Solos
		ENGINE_API void QuerySoloMuteSoundClass(const FName Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;
		ENGINE_API void QuerySoloMuteSoundWave(const FName Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;
		void QuerySoloMuteSoundCue(const FName Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;
		ENGINE_API void QuerySoloMuteSubmix(const FString& Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;

		/*
		  * Extra solo and mute rules
		  * FSoundSource::GetDebugVolume() asks each registered predicate about each wave instance, on the audio thread, after the wave, cue and class checks.
		  * A predicate sets bOutIsSoloed or bOutIsMuted and OutReason (shown by Audio Insights) when its rule applies, and leaves them unchanged otherwise.
		  * A predicate runs under a lock: it must not add or remove predicates, and should be cheap when it has nothing soloed or muted.
		*/
		using FSoloMutePredicate = TFunction<void(const FWaveInstance& InWaveInstance, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason)>;

		// (any thread)
		ENGINE_API FDelegateHandle AddSoloMutePredicate(FSoloMutePredicate&& InPredicate);

		// (any thread) Waits for a query that is running, so the state that the predicate captured can be released after this returns.
		ENGINE_API void RemoveSoloMutePredicate(FDelegateHandle InHandle);

		// (any thread)
		bool HasSoloMutePredicates() const { return NumSoloMutePredicates.load(std::memory_order_relaxed) > 0; }

		// Asks each registered predicate in order (audio thread, or any thread in tests)
		ENGINE_API void QuerySoloMutePredicates(const FWaveInstance& InWaveInstance, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;

		UE_DEPRECATED(6.0, "Use the FName overload instead to avoid an FString/FName round trip.")
		ENGINE_API void QuerySoloMuteSoundClass(const FString& Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;
		UE_DEPRECATED(6.0, "Use the FName overload instead to avoid an FString/FName round trip.")
		ENGINE_API void QuerySoloMuteSoundWave(const FString& Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;
		UE_DEPRECATED(6.0, "Use the FName overload instead to avoid an FString/FName round trip.")
		ENGINE_API void QuerySoloMuteSoundCue(const FString& Name, bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;

		// Is Mute/Solos. (only audio thread). On the game thread, use the Is*Explicitly* functions instead.
		bool IsSoloSoundClass(FName InName) const { return DebugNames.SoloSoundClass.Contains(InName); }
		bool IsSoloSoundWave(FName InName) const { return DebugNames.SoloSoundWave.Contains(InName); }
		bool IsSoloSoundCue(FName InName) const { return DebugNames.SoloSoundCue.Contains(InName); }
		bool IsSoloSubmix(FName InName) const { return DebugNames.SoloSubmix.Contains(InName); }
		bool IsMuteSoundClass(FName InName) const { return DebugNames.MuteSoundClass.Contains(InName); }
		bool IsMuteSoundWave(FName InName) const { return DebugNames.MuteSoundWave.Contains(InName); }
		bool IsMuteSoundCue(FName InName) const { return DebugNames.MuteSoundCue.Contains(InName); }
		bool IsMuteSubmix(FName InName) const { return DebugNames.MuteSubmix.Contains(InName); }

		// Sound Class, Sound Wave and Sound Cue solo/mute. (game thread)
		// The audio thread's copy in DebugNames is refreshed from the explicit sets after every change.
		// If exclusive, toggle-on will clear the other solos (or mutes) first, and toggle-off will clear all.
		ENGINE_API void ToggleSoloSoundWave(const FName InName, const bool bExclusive = false);
		ENGINE_API void ToggleSoloSoundCue(const FName InName, const bool bExclusive = false);
		ENGINE_API void ToggleMuteSoundWave(const FName InName, const bool bExclusive = false);
		ENGINE_API void ToggleMuteSoundCue(const FName InName, const bool bExclusive = false);
		ENGINE_API void SetSoloSoundWave(const FName InName, const bool bInSolo);
		ENGINE_API void SetSoloSoundCue(const FName InName, const bool bInSolo);
		ENGINE_API void SetMuteSoundWave(const FName InName, const bool bInMute);
		ENGINE_API void SetMuteSoundCue(const FName InName, const bool bInMute);
		ENGINE_API bool IsSoundWaveExplicitlySoloed(const FName InName) const;
		ENGINE_API bool IsSoundWaveExplicitlyMuted(const FName InName) const;
		ENGINE_API bool IsSoundCueExplicitlySoloed(const FName InName) const;
		ENGINE_API bool IsSoundCueExplicitlyMuted(const FName InName) const;

		ENGINE_API void ToggleSoloSoundClass(const FName InName, const bool bExclusive = false);
		ENGINE_API void ToggleMuteSoundClass(const FName InName, const bool bExclusive = false);
		ENGINE_API void SetSoloSoundClass(const FName InName, const bool bInSolo);
		ENGINE_API void SetMuteSoundClass(const FName InName, const bool bInMute);
		ENGINE_API bool IsSoundClassExplicitlySoloed(const FName InName) const;
		ENGINE_API bool IsSoundClassExplicitlyMuted(const FName InName) const;

		// Submix chain solo/mute. (game thread)
		// Recomputes the solo chain by walking the USoundSubmix hierarchy from explicitly soloed submixes.
		// Submixes linked to explicitly soloed submixes in the USoundSubmix hierarchy are implicitly soloed.
		// Explicitly-muted submixes are excluded from the implicit-solo chain.
		ENGINE_API void ToggleSoloSubmixChain(const FName InSubmixName);
		ENGINE_API void SetSoloSubmixChain(const FName InSubmixName, const bool bInSolo);

		ENGINE_API void ToggleMuteSubmix(const FName InSubmixName);
		ENGINE_API void SetMuteSubmix(const FName InSubmixName, const bool bInMute);

		ENGINE_API void ClearSubmixMuteSoloState();
		ENGINE_API bool IsSubmixExplicitlySoloed(const FName InSubmixName) const;
		ENGINE_API bool IsSubmixExplicitlyMuted(const FName InSubmixName) const;

		ENGINE_API void SetAudioMixerDebugSound(const TCHAR* SoundName);
		ENGINE_API void SetAudioDebugSound(const TCHAR* SoundName);

		ENGINE_API const FString& GetAudioMixerDebugSoundName() const;
		ENGINE_API bool GetAudioDebugSound(FString& OutDebugSound);

	private:
		static ENGINE_API int32 DrawDebugStatsInternal(UWorld& World, FViewport& Viewport, FCanvas* Canvas, int32 InY);
		ENGINE_API void ExecuteCmdOnAudioThread(TFunction<void()> Cmd);

		ENGINE_API void GetDebugSoloMuteStateX(
			const FName Name, const TArray<FName>& Solos, const TArray<FName>& Mutes,
			bool& bOutIsSoloed, bool& bOutIsMuted, FString& OutReason) const;

		/** Recomputes bMuteOrSoloActive from DebugNames. Must be called (on the audio thread) after any mutation of DebugNames' mute/solo arrays. */
		ENGINE_API void UpdateMuteOrSoloActiveFlag();

		ENGINE_API void ClearStats(FDeviceId DeviceId, FName StatsToClear);

		ENGINE_API void SetStats(FDeviceId DeviceId, const TSet<FName>& StatsToSet);

		static ENGINE_API bool ToggleStats(UWorld* World, const TSet<FName>& StatToToggle);
		ENGINE_API void ToggleStats(FDeviceId DeviceId, const TSet<FName>& StatsToToggle);

		void SetExplicitSoundName(const FName InName, TSet<FName>& InNameSet, const bool bInOnOff);
		void ToggleExplicitSoundName(const FName InName, TSet<FName>& InNameSet, const bool bExclusive);
		bool IsExplicitSoundName(const FName InName, const TSet<FName>& InNameSet) const;
		void RefreshSoundMuteSoloState();
		void RefreshComputedSubmixMuteSoloChain();
		void ProcessExplicitlySoloedSubmixChains(const TObjectPtr<USoundSubmix>& InMainSubmix, const TObjectPtr<USoundSubmix>& InBaseDefaultSubmix, TSet<FName>& OutComputedSoloNames);
		void ProcessExplicitlySoloedMainSubmixChains(const TObjectPtr<USoundSubmix>& InMainSubmix, const TObjectPtr<USoundSubmix>& InBaseDefaultSubmix, TSet<FName>& OutComputedSoloNames);
		void AddImplicitSolosFromHierarchy(const TObjectPtr<USoundSubmixWithParentBase>& InSubmix, const TObjectPtr<USoundSubmix>& InMainSubmix, const TObjectPtr<USoundSubmix>& InBaseDefaultSubmix, TSet<FName>& OutComputedSoloNames);
		void CollectSubmixHierarchyNames(const TObjectPtr<USoundSubmixWithParentBase>& InSubmix, const TObjectPtr<USoundSubmix>& InMainSubmix, const TObjectPtr<USoundSubmix>& InBaseDefaultSubmix, TSet<FName>& OutNames) const;

		FDelegateHandle WorldRegisteredWithDeviceHandle;

		/** Instance of the debug names struct. */
		FDebugNames DebugNames;

		/** Cached "is anything in DebugNames muted or soloed" flag, kept up to date by UpdateMuteOrSoloActiveFlag() so IsMuteOrSoloActive() doesn't need to re-scan all 8 arrays on every call. Written on the audio thread; may be read from any thread. */
		std::atomic<bool> bMuteOrSoloActive { false };

		/** Explicit = submixes directly soloed/muted by the user. Other submixes may be soloed implicitly. */
		TSet<FName> ExplicitlySoloedSubmixes;
		TSet<FName> ExplicitlyMutedSubmixes;

		/** Sounds directly soloed/muted by the user (game thread). DebugNames holds the audio thread's copy. */
		TSet<FName> ExplicitlySoloedSoundClasses;
		TSet<FName> ExplicitlyMutedSoundClasses;
		TSet<FName> ExplicitlySoloedSoundWaves;
		TSet<FName> ExplicitlyMutedSoundWaves;
		TSet<FName> ExplicitlySoloedSoundCues;
		TSet<FName> ExplicitlyMutedSoundCues;

		// Registered solo and mute predicates (see AddSoloMutePredicate). Read on the audio thread under a read lock.
		struct FSoloMutePredicateEntry
		{
			FDelegateHandle Handle;
			FSoloMutePredicate Predicate;
		};
		TArray<FSoloMutePredicateEntry> SoloMutePredicates;
		mutable FRWLock SoloMutePredicatesLock;
		std::atomic<int32> NumSoloMutePredicates { 0 };

		/** Draw color per ActiveSound play order explicitly shown in world (audio thread). */
		TMap<uint32, FColor> SoundsShownInWorld;

		/** Whether or not 3d debug visualization is enabled. */
		uint8 bVisualize3dDebug : 1;
	};
} // namespace Audio
#endif // ENABLE_AUDIO_DEBUG
