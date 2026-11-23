// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Audio/ActiveSoundCompletion.h"
#include "AudioDeviceHandle.h"
#include "AudioParameter.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DSP/VolumeFader.h"
#include "Math/Transform.h"
#include "Sound/SoundModulationDestination.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API SUBSONICENGINE_API


// Forward Declarations
class AActor;
class FAudioDevice;
class FReferenceCollector;
class USceneComponent;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;
class USoundModulatorBase;
class UWorld;


namespace UE::Subsonic
{
	/**
	 * One named Subsonic sound: an FActiveSound the audio device plays under an audio component id of its own, with no
	 * UAudioComponent behind it.
	 *
	 * The instance holds what actions authored, and each setter both records the value and, while a sound plays, sends
	 * it to that sound through the device, by id. The recorded values are what the next start reads, so a value set
	 * while the sound is silent still reaches the next sound, as it would on a UAudioComponent.
	 *
	 * Nothing here holds the FActiveSound. The device owns it from the moment AddNewActiveSound takes it, and can
	 * virtualize, realize or destroy it at any time, so the id is the only address that stays valid.
	 *
	 * The id is created with the instance and kept across stops and replays, as a UAudioComponent keeps the id it took in
	 * its constructor. A restart therefore has two playbacks under one id until the replaced one has stopped, and the
	 * device reports a completion for each; the count of live playbacks is what tells the last one apart from the rest,
	 * as UAudioComponent's ActiveCount does. Given a completion delegate, the instance registers it under the id through
	 * Audio::RegisterOnActiveSoundComplete for its whole lifetime, so a completion that arrives inside the call that
	 * caused it, as one does with no audio thread, still finds it. The data store's delegate only records what arrives
	 * and settles it at its next tick, which is when OnFinished is raised. A finished instance is done: the data store
	 * drops it, so authored state never carries over into the next sound under the same name.
	 *
	 * Starting a sound gathers its owner's actor sound parameters, whose Blueprint can execute actions on this very
	 * instance. The start counts as live and playing from before that call, so a release keeps the instance tracked and a
	 * Stop reaches it. A start that a Stop, another start or a release overtakes during the call gives way: nothing reaches
	 * the device, and it settles as a start the device rejected. Once the data store releases the instance, it never
	 * starts a sound again, since nothing would address that sound.
	 *
	 * The sound defaults to a non-spatialized UI sound until a Set Attenuation action gives it a position.
	 */
	class UE_INTERNAL FSubsonicActiveSoundInstance : public TSharedFromThis<FSubsonicActiveSoundInstance>
	{
	public:
		/**
		 * An instance named Name, which the device's debug surfaces show it by, playing on DeviceId in World, which is null
		 * for a sound with no world.
		 * TransformSource is the scene component whose world transform the sound follows, or null for a sound with no
		 * position. Owner is the actor its sounds report as their owner, which buckets owner-limited concurrency and
		 * supplies actor sound parameters, as a UAudioComponent's owning actor does; null for none.
		 * OnPlaybackComplete, if bound, is registered for every completion the device reports under this instance's id,
		 * from before its first start until it is destroyed.
		 */
		UE_API FSubsonicActiveSoundInstance(::Audio::FDeviceId InDeviceId, FName InName, UWorld* InWorld, USceneComponent* InTransformSource, AActor* InOwner
			, ::Audio::FOnActiveSoundComplete InOnPlaybackComplete = ::Audio::FOnActiveSoundComplete());

		/** Stops whatever still plays under the id, as dropping the last reference to a UAudioComponent's sound would not. */
		UE_API ~FSubsonicActiveSoundInstance();

		FSubsonicActiveSoundInstance(const FSubsonicActiveSoundInstance&) = delete;
		FSubsonicActiveSoundInstance& operator=(const FSubsonicActiveSoundInstance&) = delete;

		/**
		 * Starts playback from StartTime seconds in, restarting a sound already playing as UAudioComponent::Play does.
		 * Does nothing with no sound set, as UAudioComponent::Play does nothing without one, or once released.
		 */
		UE_API void Play(float StartTime);

		/**
		 * Called by the data store when it stops addressing the instance by its name: a newer sound took the name, the
		 * name was removed, or the instance finished. From then on the instance only plays out a sound it already
		 * started, and never starts another.
		 */
		void MarkReleased()
		{
			bReleased = true;
		}

		/** Starts playback ramping up from silence, as UAudioComponent::FadeIn does. */
		UE_API void FadeIn(float Duration, float VolumeLevel, float StartTime, ::Audio::EFaderCurve Curve);

		UE_API void Stop();

		/**
		 * Ramps the playing sound down, letting the device end it when the ramp completes.
		 * A ramp to silence with no duration stops the sound outright, as UAudioComponent::FadeOut does.
		 */
		UE_API void FadeOut(float Duration, float VolumeLevel, ::Audio::EFaderCurve Curve);

		/** Ramps the playing sound to a new volume without ending it. */
		UE_API void AdjustVolume(float Duration, float VolumeLevel, ::Audio::EFaderCurve Curve);

		/** Holds the sound where it is rather than ending it, so a resume continues from the same position. */
		UE_API void SetPaused(bool bInIsPaused);

		/** Replaces the sound, restarting a playing one from the top on the new asset, as UAudioComponent::SetSound does. */
		UE_API void SetSound(USoundBase* InSound);

		/**
		 * Replaces the attenuation settings asset, which a playing sound takes over at once, as with
		 * UAudioComponent::SetAttenuationSettings. Whether the sound is attenuated at all is settled when it starts.
		 */
		UE_API void SetAttenuationSettings(USoundAttenuation* InAttenuationSettings);

		/** Replaces the concurrency set, which the next start reads: FActiveSound resolves concurrency once, when it starts. */
		UE_API void SetConcurrencySet(const TSet<TObjectPtr<USoundConcurrency>>& InConcurrencySet);

		/**
		 * Whether the sound is placed in the world and reverberates, and whether it is exempt from the gating that
		 * silences game sounds outside a game world. Set together because an attenuation action decides all three, and
		 * read when the sound starts.
		 */
		UE_API void SetSpatialization(bool bInAllowSpatialization, bool bInReverb, bool bInIsUISound);

		UE_API void SetVolumeMultiplier(float InVolumeMultiplier);
		UE_API void SetPitchMultiplier(float InPitchMultiplier);
		UE_API void SetLowPassFilter(bool bInEnabled, float InFrequency);
		UE_API void SetHighPassFilter(bool bInEnabled, float InFrequency);

		/** Replaces the routing of one modulation destination, as UAudioComponent::SetModulationRouting does. */
		UE_API void SetModulationRouting(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators, EModulationDestination InDestination
			, EModulationRouting InRoutingMethod);

		/** Merges the given values over the ones already authored, so a value not listed keeps what it had. */
		UE_API void SetParameters(TArray<FAudioParameter>&& InParameters);

		/** Fires one MetaSound trigger on the playing sound. Sent rather than recorded: firing twice is not the same as firing once. */
		UE_API void SetTriggerParameter(FName InTriggerName);

		/** Drops every authored parameter value, so the next sound this instance starts begins with the asset's own defaults. */
		UE_API void ResetParameters();

		/** Moves the playing sound to the transform source's current transform, if it moved. */
		UE_API void SyncTransform();

		/**
		 * Stops the sound once the actor that owns it or the scene component it follows has been destroyed, as a
		 * UAudioComponent stops with its owner. Called by the data store's tick.
		 */
		UE_API void StopIfOwnerGone();

		/**
		 * Takes one completion the device reported for this instance's id and reports whether the sound is finished.
		 * A completion belonging to a playback a restart replaced is counted and nothing else. The last one brings the
		 * authored state back to stopped, without which the instance would keep reporting itself as playing. True for an
		 * instance that never started a sound, so a report for one still settles.
		 * Raises nothing: the data store drops a finished instance from its store first, then calls BroadcastFinished.
		 */
		UE_API bool SettlePlaybackCompleted();

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnActiveSoundFinished, FSubsonicActiveSoundInstance&, bool /*bFailedToStart*/);

		/**
		 * Raised once the device reports this instance's sound finished, at the data store's next tick rather than where
		 * the report arrived. A start the device rejected is reported too, with bFailedToStart set; a listener standing in
		 * for UAudioComponent::OnAudioFinishedNative, which is not raised for one, ignores it.
		 * It is never raised while the data store walks its store, and the instance has already left the store, so a
		 * listener may execute Subsonic events, including ones that play this name again. The instance passed in is
		 * finished and is destroyed once the broadcast is over: playing it again does nothing, while an event that plays
		 * the name gets a new instance. The listeners go with it.
		 */
		FOnActiveSoundFinished& OnFinished()
		{
			return FinishedEvent;
		}

		/**
		 * Binds Listener to OnFinished on behalf of Owner, replacing what Owner bound before, so something that binds each
		 * time it runs, such as an action executed again on this sound, is heard once rather than once per run.
		 */
		UE_API void SetFinishedListener(const void* Owner, FOnActiveSoundFinished::FDelegate&& Listener);

		/** Raises OnFinished. Called by the data store once SettlePlaybackCompleted has reported the sound finished. */
		void BroadcastFinished(const bool bFailedToStart)
		{
			FinishedEvent.Broadcast(*this, bFailedToStart);
		}

		/**
		 * Whether the device still owes a completion for a sound this instance started: one playing, or stopped but not
		 * yet reported as finished. The data store keeps such an instance until the completion settles, so its OnFinished
		 * is still raised.
		 */
		bool IsAwaitingCompletion() const
		{
			return HasLivePlayback();
		}

		/** The authored playback state, which is what a sound this instance started is doing unless the device has ended it. */
		bool IsPlaying() const
		{
			return bIsPlaying;
		}

		/**
		 * Whether the sound is placed in the world, and so attenuated by whatever attenuation settings apply.
		 * The authored flag: a playing sound keeps the one it started with, which only differs after a Set Attenuation
		 * applied to a sound already playing.
		 */
		bool IsSpatialized() const
		{
			return bAllowSpatialization;
		}

		/** Whether a Set Attenuation action has anything to attenuate against. */
		bool HasTransformSource() const
		{
			return TransformSource.IsValid();
		}

		USoundBase* GetSound() const
		{
			return Sound;
		}

		USoundAttenuation* GetAttenuationSettings() const
		{
			return AttenuationSettings;
		}

		/** The name the instance was created with, which its sounds report as their component's. */
		FName GetName() const
		{
			return Name;
		}

		/** The world the sound plays in, or null for one with no world. */
		UWorld* GetWorld() const
		{
			return World.Get();
		}

		/** Where the sound plays: the transform source's transform as last synced, or identity without one. */
		const FTransform& GetTransform() const
		{
			return Transform;
		}

		/** The id the device knows this instance's sound by, created with the instance so its completions are routed before anything plays. */
		uint64 GetAudioComponentID() const
		{
			return AudioComponentID;
		}

		/** Keeps alive every object the authored values reference. */
		UE_API void AddReferencedObjects(FReferenceCollector& Collector);

	private:
		/** The device the instance plays on, or null once it is gone. */
		FAudioDevice* GetAudioDevice() const;

		/** Whether a sound started under the id may still be playing, which is when a live update has anything to reach. */
		bool HasLivePlayback() const
		{
			return LivePlaybackCount > 0;
		}

		/** Starts a sound from StartTime seconds in, ramping up as asked: the one step Play and FadeIn share. */
		void StartPlayback(float StartTime, float FadeInDuration, float FadeInVolumeLevel, ::Audio::EFaderCurve FadeInCurve);

		/**
		 * Settles a start that gave way before reaching the device. No completion will come for it, so it reports itself
		 * as a start the device rejected, through the completion delegate when there is one.
		 */
		void AbandonStart();

		/** Ramps the volume the way UAudioComponent::AdjustVolumeInternal does, which both fading out and adjusting go through. */
		void AdjustVolumeInternal(float Duration, float VolumeLevel, bool bIsFadeOut, ::Audio::EFaderCurve Curve);

		/** Sends parameter values to the playing sound, pruned to the ones its sound declares. */
		void SendParameters(TArray<FAudioParameter>&& InParameters) const;

		TObjectPtr<USoundBase> Sound;
		TObjectPtr<USoundAttenuation> AttenuationSettings;
		TSet<TObjectPtr<USoundConcurrency>> ConcurrencySet;
		FSoundModulationDefaultRoutingSettings ModulationRouting;
		TArray<FAudioParameter> Parameters;

		float VolumeMultiplier = 1.0f;
		float PitchMultiplier = 1.0f;
		float LowPassFilterFrequency = 0.0f;
		float HighPassFilterFrequency = 0.0f;
		bool bEnableLowPassFilter = false;
		bool bEnableHighPassFilter = false;
		bool bAllowSpatialization = false;
		bool bReverb = false;
		bool bIsUISound = true;
		bool bIsPaused = false;
		bool bIsPlaying = false;
		bool bReleased = false;

		/** Playbacks started under the id that the device has not reported a completion for yet. */
		int32 LivePlaybackCount = 0;

		/** Advanced by every start and stop, so a start can tell whether another ran while it gathered actor sound parameters. */
		uint32 PlaybackSerial = 0;

		/** The completion delegate registered under the id, kept so a start that gives way can settle through it too. */
		::Audio::FOnActiveSoundComplete OnPlaybackComplete;

		FTransform Transform = FTransform::Identity;

		FOnActiveSoundFinished FinishedEvent;
		TMap<const void*, FDelegateHandle> FinishedListeners;

		FName Name;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<USceneComponent> TransformSource;
		TWeakObjectPtr<AActor> Owner;
		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint64 AudioComponentID = 0;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
