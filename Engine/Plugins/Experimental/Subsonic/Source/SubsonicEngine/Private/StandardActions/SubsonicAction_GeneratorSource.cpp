// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_GeneratorSource.h"

#include "Containers/Set.h"
#include "IAudioMixerGeneratorSource.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundGlobals.h"
#include "MetasoundSource.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "StandardDataStores/SubsonicGeneratorSourceDataStore.h"
#include "StandardDataStores/SubsonicSoundContainerDataStore.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "SubsonicValidation.h"
#include "UObject/SoftObjectPath.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic
{
	namespace GeneratorSourceActionPrivate
	{
		// Warns once for each source name and wave, as every play can pick the same wave a binding supplies.
		void WarnUnplayablePick(FName SourceName, int32 EntryIndex, const FSoftObjectPath& WavePath)
		{
			static TSet<FString> Warned;
			bool bIsWarned = false;
			Warned.Add(FString::Printf(TEXT("%s|%s"), *SourceName.ToString(), *WavePath.ToString()), &bIsWarned);
			if (!bIsWarned)
			{
				UE_LOGF(LogSubsonic, Warning, "Play Source '%ls': the sound of entry %d, '%ls', fails to load or is one this mode cannot play, so the play picks another entry.",
					*SourceName.ToString(), EntryIndex, *WavePath.ToString());
			}
		}

		// The class Play Source plays with the container's playback values. A subclass is a MetaSound, which plays with its
		// own parameters, or a class a wave player cannot decode.
		bool IsPlainWave(const USoundWave* Sound)
		{
			return Sound && Sound->GetClass() == USoundWave::StaticClass();
		}

#if WITH_EDITOR
		// Sound mode's wave if it is loaded, without loading it, for a check made every frame.
		const USoundWave* GetResidentSound(const FGeneratorSourcePlayContext& Context)
		{
			return Context.IsSoundMode<FSoundContainerMode_Sound>() && !Context.Sounds.SoundData.IsEmpty() ? Context.Sounds.SoundData[0].SoundWave.Get() : nullptr;
		}

		// Play Source's live push (see FSoundContainerConsumer::PushAuditionValues): the set the action plays its sound with,
		// the built-in values for a selector's waves or a plain wave, the store otherwise. A sound's own values, its window,
		// fades and release or a MetaSound's inputs, reach it only while the source still plays the sound they are set for.
		// A selector's waves each play their own, which a push would write over, as their stop and decay are live, and a
		// sound that started under another setup, such as a selector's wave before a switch to Sound or a sound since
		// replaced, keeps its own until the event plays again. The shared values reach whatever plays, and the generator
		// stacks a selector wave's own level, pitch and filters on them.
		void PushAuditionValues(const Core::FSubsonicExecutor& Executor, const Core::FSubsonicEventActionBase& ActionBase)
		{
			const FSubsonicEventAction_GeneratorSourcePlay& PlayAction = static_cast<const FSubsonicEventAction_GeneratorSourcePlay&>(ActionBase);
			const FName SourceName = PlayAction.GetAudioHandleName(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle));
			if (SourceName.IsNone())
			{
				return;
			}

			const Core::FExecutorScopeKey ScopeKey(Executor);
			USubsonicGeneratorSourceDataStore* DataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey);
			if (!DataStore)
			{
				return;
			}

			const FSoundContainer& Sounds = PlayAction.Context.Sounds;
			const bool bIsSelector = PlayAction.Context.IsSoundMode<FSoundContainerMode_Selector>();
			const USoundWave* Sound = bIsSelector ? nullptr : PlayAction.Context.GetSound();
			const bool bPlaysSound = Sound && DataStore->FindPlayingSound(ScopeKey, SourceName) == Sound;
			FGeneratorSourceParameterStore SourceParameters;
			if (bIsSelector || IsPlainWave(Sound))
			{
				const FSoundContainerPlaybackMetadata* Shared = Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>();
				const FSoundContainerEntryPlaybackMetadata* Entry = bPlaysSound ? Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0) : nullptr;
				SourceParameters = SoundContainer::MakeBuiltInParameterStore(Shared ? *Shared : FSoundContainerPlaybackMetadata(), Entry ? *Entry : FSoundContainerEntryPlaybackMetadata());
				if (!bPlaysSound)
				{
					const FName EntryParameterNames[] =
					{
						BuiltInParameters::StartTime,
						BuiltInParameters::StopTime,
						BuiltInParameters::AttackTime,
						BuiltInParameters::DecayTime,
						BuiltInParameters::ReleaseTime
					};
					SourceParameters.GetParameters().RemovePropertiesByName(EntryParameterNames);
				}
			}
			else if (bPlaysSound)
			{
				SourceParameters = PlayAction.Context.SourceParameters;
			}
			else
			{
				// A MetaSound's inputs fit only the MetaSound they are set for.
				return;
			}

			DataStore->SetParameters(ScopeKey, SourceName, MoveTemp(SourceParameters));
		}
#endif // WITH_EDITOR
	} // namespace GeneratorSourceActionPrivate

	FGeneratorSourceTrigger FGeneratorSourceTrigger::Make(const USoundWave& Sound, const ESubsonicTriggerMode TriggerMode, const ESubsonicPlaybackMode PlaybackMode, const int32 MaxCount)
	{
		// A MetaSound plays as its graph does, so the playback mode is not its to follow. The next play stops one that plays
		// until stopped, with no limit.
		if (Sound.IsA<UMetaSoundSource>())
		{
			if (!Sound.IsOneShot())
			{
				return FGeneratorSourceTrigger{ .bStoppedByNextPlay = true };
			}

			return FGeneratorSourceTrigger{ .bSteal = TriggerMode == ESubsonicTriggerMode::Steal, .MaxCount = FMath::Max(1, MaxCount) };
		}

		return MakeForPlainWave(TriggerMode, PlaybackMode, MaxCount);
	}

	FGeneratorSourceTrigger FGeneratorSourceTrigger::MakeForPlainWave(const ESubsonicTriggerMode TriggerMode, const ESubsonicPlaybackMode PlaybackMode, const int32 MaxCount)
	{
		// A loop never ends, so the next play stops it, with no limit.
		if (PlaybackMode == ESubsonicPlaybackMode::Loop)
		{
			return FGeneratorSourceTrigger{ .bLoop = true, .bStoppedByNextPlay = true };
		}

		return FGeneratorSourceTrigger{ .bSteal = TriggerMode == ESubsonicTriggerMode::Steal, .MaxCount = FMath::Max(1, MaxCount) };
	}

	bool FGeneratorSourceTrigger::CanPlay(const int32 NumPlaying) const
	{
		return MaxCount <= 0 || bSteal || NumPlaying < MaxCount;
	}

	int32 FGeneratorSourceTrigger::CountToSteal(const int32 NumPlaying) const
	{
		return bSteal && MaxCount > 0 ? FMath::Max(0, NumPlaying - MaxCount + 1) : 0;
	}

	const FSoundContainerRules& FGeneratorSourcePlayContext::GetSoundRules()
	{
		static const FSoundContainerRules Rules
		{
			.CanPlayAlone = [](const USoundWave& Wave)
			{
				return GeneratorSourceActionPrivate::IsPlainWave(&Wave) || Wave.IsA<UMetaSoundSource>();
			},
			.CanSelect = [](const USoundWave& Wave)
			{
				return GeneratorSourceActionPrivate::IsPlainWave(&Wave);
			},
			.ContainerMetadataType = FSoundContainerPlaybackMetadata::StaticStruct(),
			.EntryMetadataType = FSoundContainerEntryPlaybackMetadata::StaticStruct()
		};
		return Rules;
	}

	void FGeneratorSourcePlayContext::ConformSoundsToMode()
	{
		Sounds.Conform(GetSoundRules());
	}

	USoundWave* FGeneratorSourcePlayContext::GetSound() const
	{
		if (!IsSoundMode<FSoundContainerMode_Sound>() || Sounds.SoundData.IsEmpty() || Sounds.SoundData[0].SoundWave.IsNull())
		{
			return nullptr;
		}

		return Sounds.SoundData[0].SoundWave.LoadSynchronous();
	}

	int32 FGeneratorSourcePlayContext::PickSoundIndex(TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		return Sounds.PickIndex(GetShuffleState);
	}

	void FGeneratorSourcePlayContext::SetSoundMode(TInstancedStruct<FSoundContainerMode> NewMode)
	{
		Sounds.SetMode(MoveTemp(NewMode), GetSoundRules());
	}

#if WITH_EDITOR
	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourcePlayContext::GetAvailableParameters() const
	{
		return SourceParameters.GetAvailableParameters(GetSound());
	}

	bool FGeneratorSourcePlayContext::RemoveStaleParameters()
	{
		return SourceParameters.RemoveStaleParameters(GetSound());
	}

	void FGeneratorSourcePlayContext::RepopulateInterfaceParameterMetadata()
	{
		SourceParameters.RepopulateInterfaceParameterMetadata(GetSound());
	}

	bool FGeneratorSourcePlayContext::ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const
	{
		return FGeneratorSourceParameterStore::ResolveDefaultValue(GetSound(), ParamName, OutValue);
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourcePlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;
		using namespace GeneratorSourceActionPrivate;

		// With no handle the action addresses nothing: NAME_None would key one source that every such action shares.
		// Checked before the pick, which loads waves.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicGeneratorSourceDataStore* GeneratorSourceDataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey);
		USubsonicSoundContainerDataStore* SoundContainerDataStore = FindDeviceSubsystem<USubsonicSoundContainerDataStore>(ScopeKey);
		if (!GeneratorSourceDataStore || !SoundContainerDataStore)
		{
			return;
		}

		// ResolveParameter overlays every binding nested in the container, on an entry's wave or one of its values or on a
		// shared value, onto a copy, converting a value of another width and an object into a soft reference. The pick
		// reads that copy, so a wave a binding supplies makes its entry eligible and one a binding clears takes it out.
		static const FName SoundsPath = MakeSoundsPropertyPath();
		FSoundContainer Sounds = ResolveParameter<FSoundContainer>(InContext, SoundsPath);

		// Picks advance a copy of the shuffle, stored only once a pick plays, so a pick set aside never counts as the entry
		// that played last, and the next pick still keeps clear of the one that did.
		TOptional<FSoundContainerShuffle> PickShuffle;
		const auto GetShuffleState = [SoundContainerDataStore, &ScopeKey, &InHandle, &PickShuffle]() -> FSoundContainerShuffle&
		{
			if (!PickShuffle.IsSet())
			{
				PickShuffle.Emplace(SoundContainerDataStore->FindOrAddShuffle(ScopeKey, InHandle));
			}
			return PickShuffle.GetValue();
		};

		// A selector plays only plain waves, so under Limit a name that already has Max Count sounds playing refuses any
		// pick, and finding that before a pick loads spares a load the play would waste. Steal refuses none. The count first
		// frees the mixer sources of the name's sounds that finished, as a play's does, so the plays after a refusal can
		// have them. Sound mode's pick can be a MetaSound, which has no such limit, so there the sound decides once it is
		// loaded. The mode is the resolved container's, the one that picks.
		const bool bIsSelector = Sounds.IsMode<FSoundContainerMode_Selector>();
		if (bIsSelector)
		{
			const int32 NumPlaying = GeneratorSourceDataStore->ReleaseFinishedAndCountPlaying(ScopeKey, HandleName);
			if (!FGeneratorSourceTrigger::MakeForPlainWave(TriggerMode, PlaybackMode, MaxCount).CanPlay(NumPlaying))
			{
				UE_LOGF(LogSubsonic, Warning, "Ignoring play on GeneratorSource '%ls': %d of its sounds are playing, which is its Max Count.",
					*HandleName.ToString(), NumPlaying);
				return;
			}
		}

		// A binding can supply a wave that fails to load, or that this mode does not play, which validation cannot see. Its
		// entry is set aside for this play, with a warning, and another picked, so a selector plays one of the waves it can.
		// Each pass sets an entry aside, so the loop ends.
		const FSoundContainerRules& Rules = FGeneratorSourcePlayContext::GetSoundRules();
		USoundWave* Sound = nullptr;
		int32 SoundIndex = Sounds.PickIndex(GetShuffleState);
		while (SoundIndex != INDEX_NONE)
		{
			Sound = SoundContainerDataStore->LoadWave(ScopeKey, Sounds, SoundIndex);
			const bool bCanPlay = Sound && (bIsSelector ? (!Rules.CanSelect || Rules.CanSelect(*Sound)) : (!Rules.CanPlayAlone || Rules.CanPlayAlone(*Sound)));
			if (bCanPlay)
			{
				break;
			}

			WarnUnplayablePick(HandleName, SoundIndex, Sounds.SoundData[SoundIndex].SoundWave.ToSoftObjectPath());
			Sounds.SoundData[SoundIndex].SoundWave.Reset();
			Sound = nullptr;
			PickShuffle.Reset();
			SoundIndex = Sounds.PickIndex(GetShuffleState);
		}

		if (!Sound)
		{
			return;
		}

		FGeneratorSourceParameterStore SourceParameters;
		TOptional<FSoundContainerEntryPlaybackMetadata> StackedValues;
		if (IsPlainWave(Sound))
		{
			const FSoundContainerPlaybackMetadata* Shared = Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>();
			const FSoundContainerEntryPlaybackMetadata* Entry = Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(SoundIndex);
			SourceParameters = SoundContainer::MakeBuiltInParameterStore(Shared ? *Shared : FSoundContainerPlaybackMetadata(), Entry ? *Entry : FSoundContainerEntryPlaybackMetadata());

			// Only a selector's waves carry level, pitch and filters of their own; Sound mode's one wave plays the shared ones.
			if (Entry && bIsSelector)
			{
				StackedValues = *Entry;
			}
		}
		else if (Sounds.IsMode<FSoundContainerMode_Sound>() && Cast<UMetaSoundSource>(Sound))
		{
			static const FName SourceParamsName = BindingUtils::MakePathName(
			{
				GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
				GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, SourceParameters)
			});
			SourceParameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);
		}
		else
		{
			// Only Sound mode plays a MetaSound, and any other subclass would reach a wave player that cannot decode it.
			return;
		}

		// A pick that starts stays loaded with the executor and moves the shuffle on; one the source refuses, as at its
		// MaxCount, is neither kept nor counted as played.
		const FGeneratorSourceTrigger Trigger = FGeneratorSourceTrigger::Make(*Sound, TriggerMode, PlaybackMode, MaxCount);
		if (GeneratorSourceDataStore->PlaySound(ScopeKey, HandleName, *Sound, SourceParameters, Trigger, StackedValues.GetPtrOrNull()))
		{
			SoundContainerDataStore->KeepWave(ScopeKey, *Sound);
			if (PickShuffle.IsSet())
			{
				SoundContainerDataStore->FindOrAddShuffle(ScopeKey, InHandle) = MoveTemp(PickShuffle.GetValue());
			}
		}
	}

	FName FSubsonicEventAction_GeneratorSourcePlay::MakeSoundsPropertyPath()
	{
		const FName Segments[] =
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, Sounds)
		};
		return Core::BindingUtils::MakePathName(Segments);
	}

	FName FSubsonicEventAction_GeneratorSourcePlay::MakeSoundEntryPropertyPath(int32 Index)
	{
		return SoundContainer::MakeEntryPropertyPath(MakeSoundsPropertyPath(), Index);
	}

	FName FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(int32 Index)
	{
		return SoundContainer::MakeWavePropertyPath(MakeSoundsPropertyPath(), Index);
	}

	const FSoundContainerConsumer& FSubsonicEventAction_GeneratorSourcePlay::GetSoundContainerConsumer()
	{
		static const FSoundContainerConsumer Consumer
		{
			.ContainerPath = MakeSoundsPropertyPath(),
			.Rules = &FGeneratorSourcePlayContext::GetSoundRules(),
#if WITH_EDITOR
			.RemoveStaleParameters = [](Core::FSubsonicEventActionBase& Action)
			{
				return static_cast<FSubsonicEventAction_GeneratorSourcePlay&>(Action).Context.RemoveStaleParameters();
			},
			.PushAuditionValues = &GeneratorSourceActionPrivate::PushAuditionValues,

			// A loop plays the whole wave, as Play Sound's does, so it has no window end, or fade out to it.
			.AppliesEntryValue = [](const Core::FSubsonicEventActionBase& Action, const FName ValueName)
			{
				return static_cast<const FSubsonicEventAction_GeneratorSourcePlay&>(Action).PlaybackMode != ESubsonicPlaybackMode::Loop
					|| (ValueName != GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, StopTime)
						&& ValueName != GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, DecayTime));
			},

			// Its later passes play the wave from its top.
			.PlaysBeforeStart = [](const Core::FSubsonicEventActionBase& Action)
			{
				return static_cast<const FSubsonicEventAction_GeneratorSourcePlay&>(Action).PlaybackMode == ESubsonicPlaybackMode::Loop;
			},
			.PlaybackModePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, PlaybackMode)
#endif // WITH_EDITOR
		};
		return Consumer;
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_GeneratorSourcePlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return Super::GetEditorIcon();
	}

	void FSubsonicEventAction_GeneratorSourcePlay::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		// A binding on an entry's wave, on the entry, or on the entries or the container that hold it, can supply a wave
		// validation cannot see, which the play judges (see Execute).
		const auto IsWaveBound = [this](int32 EntryIndex)
		{
			static const FName SoundsPath = MakeSoundsPropertyPath();
			return SoundContainer::IsEntryWaveBound(*this, SoundsPath, EntryIndex);
		};
		Context.Sounds.IsDataValid(FGeneratorSourcePlayContext::GetSoundRules(), IsWaveBound, OutValidationContext);

		// The wave player loops only a wave it can seek back to the loop's start; any other plays once.
		bool bLoopsUnseekableWave = false;
		if (PlaybackMode == ESubsonicPlaybackMode::Loop)
		{
			for (const FSoundContainerEntry& Entry : Context.Sounds.SoundData)
			{
				const USoundWave* Wave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
				if (Wave && GeneratorSourceActionPrivate::IsPlainWave(Wave) && !Wave->IsSeekable())
				{
					bLoopsUnseekableWave = true;
					break;
				}
			}
		}

		if (bLoopsUnseekableWave)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_LoopNotSeekable",
					"Play Source's Playback Mode is Loop, but a SoundWave it plays cannot seek; that wave plays once instead."),
				.ProducerId = "ActionConfig"
			});
		}
	}

	bool FSubsonicEventAction_GeneratorSourcePlay::IsPropertyVisible(FName PropertyName) const
	{
		const bool bIsTriggerMode = PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, TriggerMode);
		const bool bIsMaxCount = PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, MaxCount);
		const bool bIsPlaybackMode = PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, PlaybackMode);
		if (bIsTriggerMode || bIsMaxCount || bIsPlaybackMode)
		{
			const USoundWave* Sound = GeneratorSourceActionPrivate::GetResidentSound(Context);
			const bool bIsMetaSound = Sound && Sound->IsA<UMetaSoundSource>();
			if (bIsPlaybackMode)
			{
				return !bIsMetaSound;
			}

			// Neither mode applies to a sound that plays until stopped, which the next play stops.
			const bool bPlaysUntilStopped = bIsMetaSound ? !Sound->IsOneShot() : PlaybackMode == ESubsonicPlaybackMode::Loop;
			return !bPlaysUntilStopped;
		}

		return Super::IsPropertyVisible(PropertyName);
	}

	bool FSubsonicEventAction_GeneratorSourcePlay::OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter)
	{
		if (bInIsInteractive)
		{
			return false;
		}

		return SoundContainer::RemoveBindingsPastEntries(*this, MakeSoundsPropertyPath(), Context.Sounds.SoundData.Num());
	}

	void FSubsonicEventAction_GeneratorSourcePlay::OnPostLoad()
	{
		// Processes that can never execute MetaSound graphs (the cooker) can't initialize a MetaSound's resources, and
		// without them a preset may not yet list the inputs it inherits, so the parameters stay as saved.
		if (!Metasound::CanEverExecuteGraph())
		{
			return;
		}

		// Have to initialize parameters to ensure subsequent call to rebuild is acting with up-to-date sound instance.
		if (USoundWave* Sound = Context.GetSound())
		{
			Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		Context.RemoveStaleParameters();
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourceSetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceSetParameters, Handle);
		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceSetParameters, SourceParameters);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		// ResolveParameter (vs GetParameter) overlays any per-bag-entry bindings inside
		// SourceParameters with their store values.
		FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceDataStore* GeneratorSourceDataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey))
		{
			GeneratorSourceDataStore->SetParameters(ScopeKey, HandleName, MoveTemp(Store));
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_GeneratorSourceSetParameters::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return Super::GetEditorIcon();
	}

	FText FSubsonicEventAction_GeneratorSourceSetParameters::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "GeneratorSourceSetParameters_Header", "{Type} on {Handle}");
	}

	void FSubsonicEventAction_GeneratorSourceSetParameters::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		// The owning event name and action index are stamped onto the finding by Validation::ValidateDefinition, which
		// also reports an unset handle.
		if (SourceParameters.IsEmpty())
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourceSetParameters_NoParams", "Set Parameters (GeneratorSource) action has no parameters; it will do nothing."),
				.ProducerId = "ActionConfig"
			});
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourceStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceStop, Handle);
		static const FName ReleaseTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceStop, ReleaseTime);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		TOptional<float> StopReleaseTime;
		if (bOverrideReleaseTime)
		{
			StopReleaseTime = FMath::Max(0.0f, ResolveParameter<float>(InContext, ReleaseTimePropName));
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceDataStore* GeneratorSourceDataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey))
		{
			GeneratorSourceDataStore->StopSound(ScopeKey, HandleName, StopReleaseTime);
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_GeneratorSourceStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Action");
		}

		return Super::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
