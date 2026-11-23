// Copyright Epic Games, Inc. All Rights Reserved.
#include "StandardDataStores/SubsonicActiveSoundInstance.h"

#include "ActiveSound.h"
#include "Audio/ActorSoundParameterInterface.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioThread.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "IAudioParameterTransmitter.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "UObject/GCObject.h"


namespace UE::Subsonic
{
	namespace ActiveSoundInstancePrivate
	{
		// The feature name parameters are initialized under, which the parameter log surfaces read.
		static const FName ParameterFeatureName = "SubsonicActiveSound";
	} // namespace ActiveSoundInstancePrivate

	FSubsonicActiveSoundInstance::FSubsonicActiveSoundInstance(const ::Audio::FDeviceId InDeviceId, const FName InName, UWorld* InWorld, USceneComponent* InTransformSource
		, AActor* InOwner, ::Audio::FOnActiveSoundComplete InOnPlaybackComplete)
		: Name(InName)
		, World(InWorld)
		, TransformSource(InTransformSource)
		, Owner(InOwner)
		, DeviceId(InDeviceId)
	{
		if (InTransformSource)
		{
			Transform = InTransformSource->GetComponentTransform();
		}

		// The id exists before anything plays under it, so the completion of a first start that fails, which with no
		// audio thread is reported from inside the start itself, already has a registration to reach.
		AudioComponentID = FActiveSound::CreateComponentlessAudioComponentID();
		OnPlaybackComplete = InOnPlaybackComplete;
		if (InOnPlaybackComplete.IsBound())
		{
			::Audio::RegisterOnActiveSoundComplete(AudioComponentID, MoveTemp(InOnPlaybackComplete));
		}
	}

	FSubsonicActiveSoundInstance::~FSubsonicActiveSoundInstance()
	{
		// A completion still owed for the id, such as the stop below, has nothing left to settle.
		::Audio::UnregisterOnActiveSoundComplete(AudioComponentID);

		if (HasLivePlayback())
		{
			if (FAudioDevice* AudioDevice = GetAudioDevice())
			{
				AudioDevice->StopActiveSound(AudioComponentID);
			}
		}
	}

	void FSubsonicActiveSoundInstance::Play(const float StartTime)
	{
		StartPlayback(StartTime, 0.0f, 1.0f, ::Audio::EFaderCurve::Linear);
	}

	void FSubsonicActiveSoundInstance::FadeIn(const float Duration, const float VolumeLevel, const float StartTime, const ::Audio::EFaderCurve Curve)
	{
		StartPlayback(StartTime, Duration, VolumeLevel, Curve);
	}

	void FSubsonicActiveSoundInstance::StartPlayback(const float StartTime, const float FadeInDuration, const float FadeInVolumeLevel
		, const ::Audio::EFaderCurve FadeInCurve)
	{
		// A released instance only plays out what it already started: nothing would address a sound started now.
		if (bReleased)
		{
			return;
		}

		// A sound already playing stops first, as UAudioComponent::PlayInternal stops an active component before anything
		// else, so a play that goes on to start nothing still ends it. The replaced playback reports its own completion,
		// which the live count absorbs.
		FAudioDevice* AudioDevice = GetAudioDevice();
		if (HasLivePlayback() && AudioDevice)
		{
			AudioDevice->StopActiveSound(AudioComponentID);
		}
		bIsPlaying = false;

		// UAudioComponent::PlayInternal bails the same ways. Authored as playing, a sound the device never got would claim
		// to play with no completion ever coming back to say otherwise.
		UWorld* SoundWorld = World.Get();
		if (!Sound || !AudioDevice || (SoundWorld && !SoundWorld->bAllowAudioPlayback))
		{
			return;
		}

		SyncTransform();

		const FSoundAttenuationSettings* AttenuationSettingsToApply = nullptr;
		if (bAllowSpatialization)
		{
			// Resolved as UAudioComponent::GetAttenuationSettingsToApply resolves it: the instance's own asset, else the sound's.
			AttenuationSettingsToApply = AttenuationSettings ? &AttenuationSettings->Attenuation : Sound->GetAttenuationSettingsToApply();
		}

		float MaxDistance = 0.0f;
		float FocusFactor = 1.0f;
		AudioDevice->GetMaxDistanceAndFocusFactor(Sound, SoundWorld, Transform.GetLocation(), AttenuationSettingsToApply, MaxDistance, FocusFactor);

		const TSharedRef<FActiveSound> NewActiveSoundRef = MakeShared<FActiveSound>();
		FActiveSound& NewActiveSound = NewActiveSoundRef.Get();
		NewActiveSound.SetComponentlessAudioComponentID(AudioComponentID, Name);
		NewActiveSound.SetWorld(SoundWorld);
		NewActiveSound.SetSound(Sound);
		NewActiveSound.SetAttenuationSettingsAsset(AttenuationSettings);
		NewActiveSound.ConcurrencySet = ConcurrencySet;
		NewActiveSound.SetVolume(VolumeMultiplier);
		NewActiveSound.SetPitch(PitchMultiplier);
		NewActiveSound.Priority = Sound->Priority;
		NewActiveSound.SubtitlePriority = Sound->GetSubtitlePriority();

		// True with no component behind the id: FSubtitleManager::QueueSubtitles falls through to the subtitle display
		// when the id resolves to nothing.
		NewActiveSound.bHandleSubtitles = true;
		NewActiveSound.bLocationDefined = true;
		NewActiveSound.Transform = Transform;
		NewActiveSound.bHasAttenuationSettings = AttenuationSettingsToApply != nullptr;
		if (AttenuationSettingsToApply)
		{
			NewActiveSound.AttenuationSettings = *AttenuationSettingsToApply;
			NewActiveSound.FocusData.PriorityScale = AttenuationSettingsToApply->GetFocusPriorityScale(AudioDevice->GetGlobalFocusSettings(), FocusFactor);
		}
		NewActiveSound.MaxDistance = MaxDistance;
		NewActiveSound.RequestedStartTime = FMath::Max(0.0f, StartTime);
		NewActiveSound.bEnableLowPassFilter = bEnableLowPassFilter;
		NewActiveSound.LowPassFilterFrequency = LowPassFilterFrequency;
		NewActiveSound.bEnableHighPassFilter = bEnableHighPassFilter;
		NewActiveSound.HighPassFilterFrequency = HighPassFilterFrequency;
		NewActiveSound.bIsPaused = bIsPaused;
		NewActiveSound.bIsUISound = bIsUISound;
		NewActiveSound.bReverb = bReverb;
		NewActiveSound.bAllowSpatialization = bAllowSpatialization;
		NewActiveSound.ModulationRouting = ModulationRouting;

		// The fader is set back to silence before the fade so a start that asks for one ramps up rather than stepping.
		// Play's defaults reach full volume on the first buffer.
		::Audio::FVolumeFader& Fader = NewActiveSound.ComponentVolumeFader;
		Fader.SetVolume(0.0f);
		Fader.StartFade(FadeInVolumeLevel, FMath::Max(0.0f, FadeInDuration), FadeInCurve);

		// Counted before the device takes the sound rather than after: with no audio thread, a start the device rejects
		// reports its completion from inside AddNewActiveSound. Counted before the owner's actor sound parameters are
		// gathered, too: their Blueprint can execute actions on this instance, which must find it playing, so that a
		// release keeps it tracked and a Stop reaches it.
		const uint32 StartSerial = ++PlaybackSerial;
		++LivePlaybackCount;
		bIsPlaying = true;

		// The owner buckets owner-limited concurrency and supplies actor sound parameters, under the instance's values,
		// as UAudioComponent::PlayInternal merges them.
		TArray<FAudioParameter> SoundParameters;
		if (const AActor* OwnerActor = Owner.Get())
		{
			UActorSoundParameterInterface::Fill(OwnerActor, SoundParameters);
			NewActiveSound.SetOwner(OwnerActor);
		}

		// An action run from that call stopped this instance, started it again or released it, which overtakes this start.
		if (bReleased || PlaybackSerial != StartSerial)
		{
			AbandonStart();
			return;
		}

		TArray<FAudioParameter> InstanceParameters = Parameters;
		FAudioParameter::Merge(MoveTemp(InstanceParameters), SoundParameters);
		AudioDevice->AddNewActiveSound(NewActiveSoundRef, MoveTemp(SoundParameters));
	}

	void FSubsonicActiveSoundInstance::AbandonStart()
	{
		if (!OnPlaybackComplete.ExecuteIfBound(AudioComponentID, /*bFailedToStart*/ true))
		{
			SettlePlaybackCompleted();
		}
	}

	void FSubsonicActiveSoundInstance::Stop()
	{
		++PlaybackSerial;
		bIsPlaying = false;
		if (HasLivePlayback())
		{
			if (FAudioDevice* AudioDevice = GetAudioDevice())
			{
				AudioDevice->StopActiveSound(AudioComponentID);
			}
		}
	}

	void FSubsonicActiveSoundInstance::FadeOut(const float Duration, const float VolumeLevel, const ::Audio::EFaderCurve Curve)
	{
		AdjustVolumeInternal(Duration, VolumeLevel, /*bIsFadeOut*/ true, Curve);
	}

	void FSubsonicActiveSoundInstance::AdjustVolume(const float Duration, const float VolumeLevel, const ::Audio::EFaderCurve Curve)
	{
		AdjustVolumeInternal(Duration, VolumeLevel, /*bIsFadeOut*/ false, Curve);
	}

	void FSubsonicActiveSoundInstance::AdjustVolumeInternal(float Duration, float VolumeLevel, const bool bIsFadeOut, const ::Audio::EFaderCurve Curve)
	{
		if (!bIsPlaying)
		{
			return;
		}

		Duration = FMath::Max(0.0f, Duration);
		VolumeLevel = FMath::Max(0.0f, VolumeLevel);

		// An immediate ramp to silence is a stop when the sound cannot virtualize: it has nothing to stay alive for.
		// UAudioComponent::AdjustVolumeInternal takes the same shortcut for the same reason.
		if (Sound && Sound->VirtualizationMode == EVirtualizationMode::Disabled && FMath::IsNearlyZero(Duration) && FMath::IsNearlyZero(VolumeLevel))
		{
			Stop();
			return;
		}

		FAudioDevice* AudioDevice = GetAudioDevice();
		if (!AudioDevice)
		{
			return;
		}

		// The body below is UAudioComponent::AdjustVolumeInternal's, which owns the rules about which of two competing fades wins.
		AudioDevice->SendCommandToActiveSounds(AudioComponentID, [Duration, VolumeLevel, bIsFadeOut, Curve](FActiveSound& ActiveSound)
		{
			::Audio::FVolumeFader& Fader = ActiveSound.ComponentVolumeFader;
			if (bIsFadeOut && VolumeLevel >= Fader.GetTargetVolume())
			{
				return;
			}

			const bool bIsToSilence = FMath::IsNearlyZero(VolumeLevel);
			if (ActiveSound.FadeOut == FActiveSound::EFadeOut::Concurrency)
			{
				// A concurrency fade is the device stealing the voice, and only a shorter fade to silence may cut in front of it.
				if (!bIsToSilence || Duration > Fader.GetFadeDuration())
				{
					return;
				}
			}
			else
			{
				ActiveSound.FadeOut = bIsFadeOut || bIsToSilence ? FActiveSound::EFadeOut::User : FActiveSound::EFadeOut::None;
			}

			if (bIsFadeOut || bIsToSilence)
			{
				// A negative active duration means indefinite, so it always loses to the requested one.
				const float OldActiveDuration = Fader.GetActiveDuration();
				const float NewActiveDuration = OldActiveDuration < 0.0f ? Duration : FMath::Min(OldActiveDuration, Duration);
				Fader.SetActiveDuration(NewActiveDuration);
			}

			Fader.StartFade(VolumeLevel, Duration, Curve);
		});
	}

	void FSubsonicActiveSoundInstance::SetPaused(const bool bInIsPaused)
	{
		bIsPaused = bInIsPaused;
		if (!HasLivePlayback())
		{
			return;
		}

		FAudioDevice* AudioDevice = GetAudioDevice();
		if (!AudioDevice)
		{
			return;
		}

		// PauseActiveSound expects the audio thread, which is why UAudioComponent::SetPaused hops before calling it too.
		const uint64 PausedAudioComponentID = AudioComponentID;
		FAudioThread::RunCommandOnAudioThread([AudioDevice, PausedAudioComponentID, bInIsPaused]()
		{
			AudioDevice->PauseActiveSound(PausedAudioComponentID, bInIsPaused);
		});
	}

	void FSubsonicActiveSoundInstance::SetSound(USoundBase* InSound)
	{
		Sound = InSound;

		// A playing sound restarts on the new asset from the top, as UAudioComponent::SetSound stops and plays a component
		// limited to one sound. FActiveSound captures its sound when it starts, so nothing short of a restart would reach it.
		if (bIsPlaying)
		{
			Play(0.0f);
		}
	}

	void FSubsonicActiveSoundInstance::SetAttenuationSettings(USoundAttenuation* InAttenuationSettings)
	{
		AttenuationSettings = InAttenuationSettings;
		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			// UAudioComponent::SetAttenuationSettings's body: the live sound reads the asset on every update it is attenuated for.
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [Attenuation = TObjectPtr<USoundAttenuation>(InAttenuationSettings)](FActiveSound& ActiveSound)
			{
				ActiveSound.SetAttenuationSettingsAsset(Attenuation);
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetConcurrencySet(const TSet<TObjectPtr<USoundConcurrency>>& InConcurrencySet)
	{
		ConcurrencySet = InConcurrencySet;
	}

	void FSubsonicActiveSoundInstance::SetSpatialization(const bool bInAllowSpatialization, const bool bInReverb, const bool bInIsUISound)
	{
		bAllowSpatialization = bInAllowSpatialization;
		bReverb = bInReverb;
		bIsUISound = bInIsUISound;
	}

	void FSubsonicActiveSoundInstance::SetVolumeMultiplier(const float InVolumeMultiplier)
	{
		VolumeMultiplier = InVolumeMultiplier;
		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [InVolumeMultiplier](FActiveSound& ActiveSound)
			{
				ActiveSound.SetVolume(InVolumeMultiplier);
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetPitchMultiplier(const float InPitchMultiplier)
	{
		PitchMultiplier = InPitchMultiplier;
		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [InPitchMultiplier](FActiveSound& ActiveSound)
			{
				ActiveSound.SetPitch(InPitchMultiplier);
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetLowPassFilter(const bool bInEnabled, const float InFrequency)
	{
		bEnableLowPassFilter = bInEnabled;
		if (bInEnabled)
		{
			LowPassFilterFrequency = InFrequency;
		}

		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [bInEnabled, Frequency = LowPassFilterFrequency](FActiveSound& ActiveSound)
			{
				ActiveSound.bEnableLowPassFilter = bInEnabled;
				ActiveSound.LowPassFilterFrequency = Frequency;
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetHighPassFilter(const bool bInEnabled, const float InFrequency)
	{
		bEnableHighPassFilter = bInEnabled;
		if (bInEnabled)
		{
			HighPassFilterFrequency = InFrequency;
		}

		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [bInEnabled, Frequency = HighPassFilterFrequency](FActiveSound& ActiveSound)
			{
				ActiveSound.bEnableHighPassFilter = bInEnabled;
				ActiveSound.HighPassFilterFrequency = Frequency;
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetModulationRouting(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators
		, const EModulationDestination InDestination, const EModulationRouting InRoutingMethod)
	{
		// One destination at a time, leaving the others as authored, which is how UAudioComponent::SetModulationRouting
		// accumulates a routing set across calls.
		switch (InDestination)
		{
			case EModulationDestination::Volume:
				ModulationRouting.VolumeRouting = InRoutingMethod;
				ModulationRouting.VolumeModulationDestination.Modulators = InModulators;
				break;

			case EModulationDestination::Pitch:
				ModulationRouting.PitchRouting = InRoutingMethod;
				ModulationRouting.PitchModulationDestination.Modulators = InModulators;
				break;

			case EModulationDestination::Lowpass:
				ModulationRouting.LowpassRouting = InRoutingMethod;
				ModulationRouting.LowpassModulationDestination.Modulators = InModulators;
				break;

			case EModulationDestination::Highpass:
				ModulationRouting.HighpassRouting = InRoutingMethod;
				ModulationRouting.HighpassModulationDestination.Modulators = InModulators;
				break;

			default:
				static_assert(static_cast<int32>(EModulationDestination::Count) == 4, "Possible missing EModulationDestination case coverage.");
				ensureMsgf(false, TEXT("Unsupported modulation destination"));
				return;
		}

		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			// The modulators are kept alive by AddReferencedObjects, so the copy the command carries names live objects.
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [Routing = ModulationRouting](FActiveSound& ActiveSound)
			{
				ActiveSound.SetNewModulationRouting(Routing);
			});
		}
	}

	void FSubsonicActiveSoundInstance::SetParameters(TArray<FAudioParameter>&& InParameters)
	{
		if (HasLivePlayback())
		{
			SendParameters(TArray<FAudioParameter>(InParameters));
		}

		// Merged rather than appended, so the instance holds the latest value per name and a sound restarting after a
		// stop begins with the values authored while it was silent.
		FAudioParameter::Merge(MoveTemp(InParameters), Parameters);
	}

	void FSubsonicActiveSoundInstance::SetTriggerParameter(const FName InTriggerName)
	{
		if (InTriggerName.IsNone() || !HasLivePlayback())
		{
			return;
		}

		// One command per trigger rather than one array: a trigger is an event, and merging repeats of the same name
		// would collapse them into one firing.
		SendParameters({ FAudioParameter(InTriggerName, EAudioParameterType::Trigger) });
	}

	void FSubsonicActiveSoundInstance::ResetParameters()
	{
		Parameters.Reset();
	}

	void FSubsonicActiveSoundInstance::SendParameters(TArray<FAudioParameter>&& InParameters) const
	{
		FAudioDevice* AudioDevice = GetAudioDevice();
		if (!AudioDevice || InParameters.IsEmpty())
		{
			return;
		}

		// The sound prunes the parameters it does not declare, so a MetaSound never sees a name it has no input for.
		if (Sound)
		{
			Sound->InitParameters(InParameters, ActiveSoundInstancePrivate::ParameterFeatureName);
			if (InParameters.IsEmpty())
			{
				return;
			}
		}

		AudioDevice->SendCommandToActiveSounds(AudioComponentID, [SentParameters = MoveTemp(InParameters)](FActiveSound& ActiveSound)
		{
			if (::Audio::IParameterTransmitter* Transmitter = ActiveSound.GetTransmitter())
			{
				// Copied per active sound: the command can run for more than one and SetParameters consumes what it is given.
				TArray<FAudioParameter> ParametersForThisSound = SentParameters;
				Transmitter->SetParameters(MoveTemp(ParametersForThisSound));
			}
		});
	}

	void FSubsonicActiveSoundInstance::SyncTransform()
	{
		const USceneComponent* Source = TransformSource.Get();
		if (!Source)
		{
			return;
		}

		const FTransform SourceTransform = Source->GetComponentTransform();
		if (SourceTransform.Equals(Transform))
		{
			return;
		}

		Transform = SourceTransform;
		if (!HasLivePlayback())
		{
			return;
		}

		if (FAudioDevice* AudioDevice = GetAudioDevice())
		{
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [SourceTransform](FActiveSound& ActiveSound)
			{
				ActiveSound.bLocationDefined = true;
				ActiveSound.Transform = SourceTransform;
			});
		}
	}

	void FSubsonicActiveSoundInstance::StopIfOwnerGone()
	{
		// Stale only once set and since destroyed: a sound created with no owner or transform source has neither to lose.
		if (bIsPlaying && (Owner.IsStale() || TransformSource.IsStale()))
		{
			Stop();
		}
	}

	bool FSubsonicActiveSoundInstance::SettlePlaybackCompleted()
	{
		check(IsInGameThread());

		// An instance that never handed a sound over has no playback for this to be the last of.
		if (!HasLivePlayback())
		{
			return true;
		}

		--LivePlaybackCount;
		if (HasLivePlayback())
		{
			// The completion of a playback a restart replaced: the newer one still plays.
			return false;
		}

		// The device has already ended the sound, so this only brings the authored state back in line.
		bIsPlaying = false;
		return true;
	}

	void FSubsonicActiveSoundInstance::SetFinishedListener(const void* InOwner, FOnActiveSoundFinished::FDelegate&& Listener)
	{
		if (FDelegateHandle* ExistingHandle = FinishedListeners.Find(InOwner))
		{
			FinishedEvent.Remove(*ExistingHandle);
		}
		FinishedListeners.Add(InOwner, FinishedEvent.Add(MoveTemp(Listener)));
	}

	void FSubsonicActiveSoundInstance::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Sound);
		Collector.AddReferencedObject(AttenuationSettings);
		Collector.AddReferencedObjects(ConcurrencySet);

		// Walked by reflection, which keeps the objects inside the routing's TSets and inside each FAudioParameter
		// reachable without this having to know how either stores them.
		Collector.AddPropertyReferences(FSoundModulationDefaultRoutingSettings::StaticStruct(), &ModulationRouting);
		for (FAudioParameter& Parameter : Parameters)
		{
			Collector.AddPropertyReferences(FAudioParameter::StaticStruct(), &Parameter);
		}
	}

	FAudioDevice* FSubsonicActiveSoundInstance::GetAudioDevice() const
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		return DeviceManager ? DeviceManager->GetAudioDeviceRaw(DeviceId) : nullptr;
	}
} // namespace UE::Subsonic
