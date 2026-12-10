// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicAction_ActiveSound.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Internationalization/Internationalization.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundGlobals.h"
#include "MetasoundSource.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundWave.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicActiveSoundDataStore.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "StandardDataStores/SubsonicSoundContainerDataStore.h"
#include "SubsonicActiveSoundModifierBase.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicValidation.h"
#include "UObject/SoftObjectPath.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "SubsonicActions"

namespace UE::Subsonic
{
	namespace ActiveSoundActionPrivate
	{
		// Warns once for each handle and wave, as every play can pick the same wave a binding supplies.
		void WarnUnplayablePick(const FName HandleName, const int32 EntryIndex, const FSoftObjectPath& WavePath)
		{
			static TSet<FString> Warned;
			bool bIsWarned = false;
			Warned.Add(FString::Printf(TEXT("%s|%s"), *HandleName.ToString(), *WavePath.ToString()), &bIsWarned);
			if (!bIsWarned)
			{
				UE_LOGF(LogSubsonic, Warning, "Play Sound '%ls': the sound of entry %d, '%ls', fails to load or is not one Play Sound plays there, so the play picks another entry.",
					*HandleName.ToString(), EntryIndex, *WavePath.ToString());
			}
		}

		// Whether a play under Limit may start on the name: only while fewer than MaxCount of its sounds play to an end of
		// their own, warning when it may not. It first brings the name within MaxCount, stopping the oldest of the sounds a
		// play under a looser policy left, so no sound plays past the policy the name plays under now.
		bool LimitPlay(USubsonicActiveSoundDataStore& DataStore, const Core::FExecutorScopeKey& ScopeKey, const FName HandleName, const int32 MaxCount)
		{
			const int32 Limit = FMath::Max(1, MaxCount);
			const int32 NumPlaying = DataStore.CountPlayingSounds(ScopeKey, HandleName);
			if (NumPlaying < Limit)
			{
				return true;
			}

			DataStore.StopOldestSounds(ScopeKey, HandleName, NumPlaying - Limit);
			UE_LOGF(LogSubsonic, Warning, "Ignoring play on sound '%ls': %d of its sounds are playing, which is its Max Count.",
				*HandleName.ToString(), Limit);
			return false;
		}

		// The built-in values a sound plays with, under their BuiltInParameters names: level, pitch and filters from Shared,
		// with Entry's own stacked on them when bIsStacked, and Entry's release, which ApplyParametersToActiveSound gives a
		// sound that exposes it and otherwise drops, as a sound has no release of its own. The window and the fade in are the
		// play's to apply, as Play(StartTime), FadeIn and the window end.
		FGeneratorSourceParameterStore MakePlayParameterStore(const FSoundContainerPlaybackData& Shared, const FSoundContainerEntryPlaybackData& Entry, const bool bIsStacked)
		{
			FSoundContainerPlaybackData Played = Shared;
			if (bIsStacked)
			{
				Played.Volume = SoundContainer::StackDecibels(Shared.Volume, Entry.Volume);
				Played.PitchShift = SoundContainer::StackSemitones(Shared.PitchShift, Entry.PitchShift);
				Played.HighpassCutoff = SoundContainer::StackHighpassCutoff(Shared.HighpassCutoff, Entry.HighpassCutoff);
				Played.LowpassCutoff = SoundContainer::StackLowpassCutoff(Shared.LowpassCutoff, Entry.LowpassCutoff);
			}

			FGeneratorSourceParameterStore Store = SoundContainer::MakeBuiltInParameterStore(Played, Entry);
			const FName WindowParameterNames[] =
			{
				BuiltInParameters::StartTime,
				BuiltInParameters::StopTime,
				BuiltInParameters::AttackTime,
				BuiltInParameters::DecayTime
			};
			Store.Parameters.RemovePropertiesByName(WindowParameterNames);
			return Store;
		}

		// The routing Action's modifiers set, in order, with the values bindings have drive them from InContext; as authored
		// with no context.
		FActiveSoundStartRouting MakeStartRouting(const FSubsonicEventAction_ActiveSoundPlay& Action, const Core::FExecutorContext* InContext)
		{
			FActiveSoundStartRouting Routing;
			static const FString ModifiersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Modifiers).ToString();
			for (int32 Index = 0; Index < Action.Modifiers.Num(); ++Index)
			{
				if (const FActiveSoundPlayModifier* Modifier = Action.Modifiers[Index].GetPtr())
				{
					Modifier->ApplyTo(Routing, Action, FName(*FString::Printf(TEXT("%s[%d]"), *ModifiersName, Index)), InContext);
				}
			}
			return Routing;
		}

		// Action-relative binding path of the store of a MetaSound's inputs, "Context.SourceParameters".
		FName MakeSourceParametersPath()
		{
			static const FName Path = Core::BindingUtils::MakePathName(
			{
				GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Context),
				GET_MEMBER_NAME_CHECKED(FActiveSoundPlayContext, SourceParameters)
			});
			return Path;
		}

		// Whether Path binds a modifier's attenuation, "Modifiers[0].Attenuation", which a playing sound takes, unlike its
		// concurrency, which only the start reads.
		bool IsAttenuationPath(const FName Path)
		{
			static const FString ModifiersPrefix = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Modifiers).ToString() + TEXT("[");
			static const FString AttenuationSuffix = TEXT("].") + GET_MEMBER_NAME_CHECKED(FActiveSoundPlayModifier_Attenuation, Attenuation).ToString();
			TStringBuilder<128> PathString;
			Path.ToString(PathString);
			const FStringView PathView(PathString);
			return PathView.StartsWith(ModifiersPrefix, ESearchCase::IgnoreCase) && PathView.EndsWith(AttenuationSuffix, ESearchCase::IgnoreCase);
		}

		// Sends Levels of the values a sound plays to it: the container's shared values, with Entry's stacked on them when
		// bIsStacked, as MakePlayParameterStore stacks them.
		void SendLevels(FSubsonicActiveSoundInstance& ActiveSound, const FSoundContainerPlaybackData& Shared, const FSoundContainerEntryPlaybackData& Entry, const bool bIsStacked, const SoundContainer::ELevels Levels)
		{
			using SoundContainer::ELevels;
			if (EnumHasAnyFlags(Levels, ELevels::Volume))
			{
				ActiveSoundPrivate::ApplyBuiltInParameter(ActiveSound, BuiltInParameters::Volume, bIsStacked ? SoundContainer::StackDecibels(Shared.Volume, Entry.Volume) : Shared.Volume);
			}
			if (EnumHasAnyFlags(Levels, ELevels::PitchShift))
			{
				ActiveSoundPrivate::ApplyBuiltInParameter(ActiveSound, BuiltInParameters::PitchShift, bIsStacked ? SoundContainer::StackSemitones(Shared.PitchShift, Entry.PitchShift) : Shared.PitchShift);
			}
			if (EnumHasAnyFlags(Levels, ELevels::LowpassCutoff))
			{
				ActiveSoundPrivate::ApplyBuiltInParameter(ActiveSound, BuiltInParameters::LowpassCutoff, bIsStacked ? SoundContainer::StackLowpassCutoff(Shared.LowpassCutoff, Entry.LowpassCutoff) : Shared.LowpassCutoff);
			}
			if (EnumHasAnyFlags(Levels, ELevels::HighpassCutoff))
			{
				ActiveSoundPrivate::ApplyBuiltInParameter(ActiveSound, BuiltInParameters::HighpassCutoff, bIsStacked ? SoundContainer::StackHighpassCutoff(Shared.HighpassCutoff, Entry.HighpassCutoff) : Shared.HighpassCutoff);
			}
		}

		// Sets the routing a sound starts with: its attenuation, and with it whether it is spatialized, its concurrency and its
		// modulation routing. Whether it is spatialized and its concurrency take effect only then.
		void SetStartRouting(FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundStartRouting& Routing)
		{
			USoundAttenuation* Attenuation = Routing.Attenuation;
			// A sound is positioned when the executor's parent gives it a transform to follow in a world, as a UAudioComponent
			// is positioned once registered with one.
			const UWorld* World = ActiveSound.GetWorld();
			const bool bIsPositioned = ActiveSound.HasTransformSource() && World != nullptr;
			UE_CLOGF(Attenuation && !bIsPositioned && World && World->WorldType != EWorldType::Editor, LogSubsonic, Warning,
				"Ignoring attenuation on sound '%ls': the owning executor has no parent carrying a world transform, so the sound stays non-spatialized.",
				*ActiveSound.GetName().ToString());

			// Marks the sound as part of game simulation, which is what the flag means to the engine: it carries no
			// spatialization of its own. Outside a game world a source is only started for a UI sound, so clearing this is what
			// leaves an attenuated audition silent.
			const bool bAttenuate = Attenuation != nullptr && bIsPositioned;
			const bool bIsGameSound = bAttenuate && World && World->IsGameWorld();
			ActiveSound.SetSpatialization(bAttenuate, /*bReverb*/ bAttenuate, /*bIsUISound*/ !bIsGameSound);
			ActiveSound.SetAttenuationSettings(Attenuation);

			ActiveSound.SetConcurrencySet(Routing.Concurrency);

			ActiveSound.SetModulationRouting(Routing.ModulationRouting);
		}

#if WITH_EDITOR
		// Sound mode's wave if it is loaded, without loading it, for a check made every frame.
		const USoundWave* GetResidentSound(const FActiveSoundPlayContext& Context)
		{
			return Context.Sounds.IsMode<FSoundContainerMode_Sound>() && !Context.Sounds.SoundData.IsEmpty() ? Context.Sounds.SoundData[0].SoundWave.Get() : nullptr;
		}

		// Play Sound's live push (see FSoundContainerConsumer::PushAuditionValues): the attenuation and modulation routing,
		// and the authored values of the entry the handle's sound plays, so a selector's wave keeps its own, with the window
		// end retimed from where the wave is now, or a MetaSound's inputs. The entry is the one the play picked, as a
		// selector can hold one wave in entries with values of their own. A sound whose entry no longer holds its wave, as
		// after its sound was replaced or the entries moved, keeps the values it has until the event plays again. StartTime
		// and AttackTime shape only the onset, and whether the sound is spatialized and its concurrency only the start.
		void PushAuditionValues(const Core::FSubsonicExecutor& Executor, const Core::FSubsonicEventActionBase& ActionBase)
		{
			const FSubsonicEventAction_ActiveSoundPlay& Action = static_cast<const FSubsonicEventAction_ActiveSoundPlay&>(ActionBase);
			const FName HandleName = Action.GetAudioHandleName(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Handle));
			if (HandleName.IsNone())
			{
				return;
			}

			const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::FindActiveSound(Core::FExecutorScopeKey(Executor), HandleName);
			const USoundBase* Playing = ActiveSound && ActiveSound->IsPlaying() ? ActiveSound->GetSound() : nullptr;
			if (!Playing)
			{
				return;
			}

			const FActiveSoundStartRouting Routing = MakeStartRouting(Action, /*InContext*/ nullptr);
			ActiveSound->SetAttenuationSettings(Routing.Attenuation);
			ActiveSound->SetModulationRouting(Routing.ModulationRouting);

			const FSoundContainer& Sounds = Action.Context.Sounds;
			const int32 EntryIndex = ActiveSound->GetContainerEntryIndex();
			if (!Sounds.SoundData.IsValidIndex(EntryIndex) || Sounds.SoundData[EntryIndex].SoundWave.Get() != Playing)
			{
				return;
			}

			const bool bIsSelector = Sounds.IsMode<FSoundContainerMode_Selector>();
			if (!bIsSelector && Playing->IsA<UMetaSoundSource>())
			{
				ActiveSoundPrivate::ApplyParametersToActiveSound(*ActiveSound, Action.Context.SourceParameters, /*bResetParameters*/ true);
				return;
			}

			// The sound keeps the random amounts its play picked, so an edit moves its values without a new pick.
			const FSoundContainerPlaybackData* SharedValues = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			const FSoundContainerEntryPlaybackData* EntryValues = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(EntryIndex);
			const FSoundContainerEntryPlaybackData Entry = EntryValues ? *EntryValues : FSoundContainerEntryPlaybackData();
			const FSoundContainerPlay* Play = ActiveSound->GetContainerPlay();
			const FSoundContainerPlaybackData PlayedShared = SoundContainer::ApplyRandomDeltas(SharedValues ? *SharedValues : FSoundContainerPlaybackData(), Play ? Play->SharedDeltas : FSoundContainerRandomDeltas());
			const FSoundContainerEntryPlaybackData PlayedEntry = SoundContainer::ApplyRandomDeltas(Entry, Play ? Play->EntryDeltas : FSoundContainerRandomDeltas());
			ActiveSoundPrivate::ApplyParametersToActiveSound(*ActiveSound, MakePlayParameterStore(PlayedShared, PlayedEntry, bIsSelector), /*bResetParameters*/ true);
			ActiveSound->UpdateWindowEnd(Entry);
		}
#endif // WITH_EDITOR
	} // namespace ActiveSoundActionPrivate

	void FActiveSoundPlayModifier_Attenuation::ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& OwnerAction, const FName PathPrefix, const Core::FExecutorContext* InContext) const
	{
		Routing.Attenuation = Attenuation;
		if (!InContext)
		{
			return;
		}

		static const FName AttenuationName = GET_MEMBER_NAME_CHECKED(FActiveSoundPlayModifier_Attenuation, Attenuation);
		const FName BoundParamName = OwnerAction.GetBoundParameterForProperty(Core::BindingUtils::MakePathName({ PathPrefix, AttenuationName }));
		if (!BoundParamName.IsNone())
		{
			if (const FProperty* AttenuationProperty = StaticStruct()->FindPropertyByName(AttenuationName))
			{
				Core::BindingUtils::CopyBoundParameter(*InContext, BoundParamName, *AttenuationProperty, &Routing.Attenuation);
			}
		}
	}

	void FActiveSoundPlayModifier_Concurrency::ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& /*OwnerAction*/, FName /*PathPrefix*/, const Core::FExecutorContext* /*InContext*/) const
	{
		Routing.Concurrency = Concurrency;
	}

	void FActiveSoundPlayModifier_ModulationRouting::ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& /*OwnerAction*/, FName /*PathPrefix*/, const Core::FExecutorContext* /*InContext*/) const
	{
		Routing.ModulationRouting = ModulationRouting;
	}

	void FSubsonicEventAction_ActiveSoundModify::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_ActiveSoundModify::Execute);

		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModify, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::FindActiveSound(Core::FExecutorScopeKey(InExecutor), HandleName))
		{
			static const FString ModifiersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModify, Modifiers).ToString();
			for (int32 Index = 0; Index < Modifiers.Num(); ++Index)
			{
				if (const FSubsonicEventAction_ActiveSoundModifierBase* ModPtr = Modifiers[Index].GetPtr())
				{
					const FName IndexedPrefix(*FString::Printf(TEXT("%s[%d]"), *ModifiersName, Index));
					const FActiveSoundModifierContext ModifierContext(*this, IndexedPrefix, InContext);
					ModPtr->Execute(InExecutor, *ActiveSound, ModifierContext);
				}
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundModify::GetDisplayInfo() const
	{
		if (Modifiers.IsEmpty())
		{
			return Super::GetDisplayInfo();
		}

		if (const UScriptStruct* ModifierStruct = Modifiers[0].GetScriptStruct())
		{
			// The modifier's name, and the value it shows beside it, such as "Set Paused (true)".
			const FSubsonicEventAction_ActiveSoundModifierBase* Modifier = Modifiers[0].GetPtr();
			const FText HeaderValue = Modifier ? Modifier->GetHeaderValue() : FText::GetEmpty();
			const FText ModifierName = HeaderValue.IsEmpty()
				? ModifierStruct->GetDisplayNameText()
				: FText::Format(LOCTEXT("ActiveSoundModifierWithValue_Format", "{0} ({1})"), ModifierStruct->GetDisplayNameText(), HeaderValue);

			if (Modifiers.Num() > 1)
			{
				return FText::Format(LOCTEXT("ActiveSoundModifierListDisplaySinglePlusInfo_Format", "'{0}' and {1} more"),
					ModifierName,
					FText::AsNumber(Modifiers.Num() - 1));
			}

			return ModifierName;
		}

		return FText::Format(LOCTEXT("ActiveSoundModifierListDisplayInfoNum_Format", "{0} modifiers"), FText::AsNumber(Modifiers.Num()));
	}

	const FSlateBrush* FSubsonicEventAction_ActiveSoundModify::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	const FSlateBrush* FSubsonicEventAction_ActiveSoundPlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	void FSubsonicEventAction_ActiveSoundPlay::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		// A binding on an entry's wave, on the entry, or on the entries or the container that hold it, can supply a wave
		// validation cannot see, which the play judges (see Execute).
		const auto IsWaveBound = [this](const int32 EntryIndex)
		{
			static const FName SoundsPath = MakeSoundsPropertyPath();
			return SoundContainer::IsEntryWaveBound(*this, SoundsPath, EntryIndex);
		};
		Context.Sounds.IsDataValid(FActiveSoundPlayContext::GetSoundRules(), IsWaveBound, OutValidationContext);
		SoundContainer::ValidateContainerBindings(*this, MakeSoundsPropertyPath(), OutValidationContext);
	}

	bool FSubsonicEventAction_ActiveSoundPlay::IsPropertyVisible(const FName PropertyName) const
	{
		const bool bIsTriggerMode = PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, TriggerMode);
		const bool bIsMaxCount = PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, MaxCount);
		if (bIsTriggerMode || bIsMaxCount)
		{
			// If a binding supplies the sound, then both show, since a play can get a sound, and a playback mode, other than
			// the binding's default.
			const FName SoundsPath = MakeSoundsPropertyPath();
			if (SoundContainer::IsContainerBound(*this, SoundsPath)
				|| (Context.Sounds.IsMode<FSoundContainerMode_Sound>() && SoundContainer::IsEntryWaveBound(*this, SoundsPath, 0)))
			{
				return true;
			}

			const USoundWave* Sound = ActiveSoundActionPrivate::GetResidentSound(Context);
			const bool bIsMetaSound = Sound && Sound->IsA<UMetaSoundSource>();

			// Neither mode applies to a sound that plays until stopped, which the next play stops.
			const bool bPlaysUntilStopped = bIsMetaSound ? !Sound->IsOneShot() : Context.Sounds.PlaybackMode == ESubsonicPlaybackMode::Loop;
			return !bPlaysUntilStopped;
		}

		return Super::IsPropertyVisible(PropertyName);
	}

	void FSubsonicEventAction_ActiveSoundPlay::OnPostLoad()
	{
		// Processes that can never execute MetaSound graphs (the cooker) can't initialize a MetaSound's resources, and
		// without them a preset may not yet list the inputs it inherits, so the parameters stay as saved.
		if (!Metasound::CanEverExecuteGraph())
		{
			return;
		}

		if (USoundWave* Sound = Context.GetSound())
		{
			Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		Context.RemoveStaleParameters();
	}

	bool FSubsonicEventAction_ActiveSoundPlay::OnPostEditChange(const Core::FActionHandle& /*InHandle*/, bool bInIsInteractive, UObject* /*InOuter*/)
	{
		// A drag step changes no Sound.
		if (bInIsInteractive)
		{
			return false;
		}

		// As OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and pruning against a partial
		// set would drop entries it still exposes.
		if (USoundWave* Sound = Context.GetSound())
		{
			Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		const bool bRemovedParameters = Context.RemoveStaleParameters();
		const FName SoundsPath = MakeSoundsPropertyPath();
		const bool bRemovedPastEntries = SoundContainer::RemoveBindingsPastEntries(*this, SoundsPath, Context.Sounds.SoundData.Num());
		const bool bRemovedUnderContainer = SoundContainer::RemoveBindingsUnderBoundContainer(*this, SoundsPath);
		const bool bResetBoundWaveValues = SoundContainer::ResetValuesOfBoundWaves(*this, Context.Sounds, SoundsPath);
		const bool bRemovedLeftOutByLoop = SoundContainer::RemoveBindingsLeftOutByLoop(*this, Context.Sounds, SoundsPath);
		return bRemovedParameters || bRemovedPastEntries || bRemovedUnderContainer || bResetBoundWaveValues || bRemovedLeftOutByLoop;
	}
#endif // WITH_EDITOR

	const FSoundContainerRules& FActiveSoundPlayContext::GetSoundRules()
	{
		// The sounds Play Source plays, which its card authors: a plain wave alone or in a selector, or a MetaSound alone.
		static const FSoundContainerRules Rules
		{
			.CanPlayAlone = FGeneratorSourcePlayContext::GetSoundRules().CanPlayAlone,
			.CanSelect = FGeneratorSourcePlayContext::GetSoundRules().CanSelect,
			.ContainerDataType = FSoundContainerPlaybackData::StaticStruct(),
			.EntryDataType = FSoundContainerEntryPlaybackData::StaticStruct(),
			.bAppliesRelease = false
		};
		return Rules;
	}

	void FActiveSoundPlayContext::ConformSoundsToMode()
	{
		Sounds.Conform(GetSoundRules());
	}

	USoundWave* FActiveSoundPlayContext::GetSound() const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FActiveSoundPlayContext::GetSound);

		if (!Sounds.IsMode<FSoundContainerMode_Sound>() || Sounds.SoundData.IsEmpty() || Sounds.SoundData[0].SoundWave.IsNull())
		{
			return nullptr;
		}

		return Sounds.SoundData[0].SoundWave.LoadSynchronous();
	}

#if WITH_EDITOR
	bool FActiveSoundPlayContext::RemoveStaleParameters()
	{
		return SourceParameters.RemoveStaleParameters(GetSound());
	}

	void FActiveSoundPlayContext::RepopulateInterfaceParameterMetadata()
	{
		SourceParameters.RepopulateInterfaceParameterMetadata(GetSound());
	}
#endif // WITH_EDITOR

	FName FSubsonicEventAction_ActiveSoundPlay::MakeSoundsPropertyPath()
	{
		const FName Segments[] =
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Context),
			GET_MEMBER_NAME_CHECKED(FActiveSoundPlayContext, Sounds)
		};
		return Core::BindingUtils::MakePathName(Segments);
	}

	const FSoundContainerConsumer& FSubsonicEventAction_ActiveSoundPlay::GetSoundContainerConsumer()
	{
		static const FSoundContainerConsumer Consumer
		{
			.ContainerPath = MakeSoundsPropertyPath(),
			.Rules = &FActiveSoundPlayContext::GetSoundRules(),
#if WITH_EDITOR
			.RemoveStaleParameters = [](Core::FSubsonicEventActionBase& Action)
			{
				return static_cast<FSubsonicEventAction_ActiveSoundPlay&>(Action).Context.RemoveStaleParameters();
			},
			.PushAuditionValues = &ActiveSoundActionPrivate::PushAuditionValues
#endif // WITH_EDITOR
		};
		return Consumer;
	}

	void FSubsonicEventAction_ActiveSoundPlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_ActiveSoundPlay::Execute);

		using namespace UE::Subsonic::Core;
		using namespace ActiveSoundActionPrivate;

		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares. Checked
		// before the pick, which loads waves.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicActiveSoundDataStore* ActiveSoundDataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(ScopeKey);
		USubsonicSoundContainerDataStore* SoundContainerDataStore = FindDeviceSubsystem<USubsonicSoundContainerDataStore>(ScopeKey);
		if (!ActiveSoundDataStore || !SoundContainerDataStore)
		{
			return;
		}

		// As Play Source reads its container: every binding nested in it applied to a copy, which the pick reads, on a copy
		// of the executor's shuffle stored only once a pick plays.
		static const FName SoundsPath = MakeSoundsPropertyPath();
		FSoundContainer Sounds = ResolveParameter<FSoundContainer>(InContext, SoundsPath);

		TOptional<FSoundContainerShuffle> PickShuffle;
		const auto GetShuffleState = [SoundContainerDataStore, &ScopeKey, &InHandle, &PickShuffle]() -> FSoundContainerShuffle&
		{
			if (!PickShuffle.IsSet())
			{
				PickShuffle.Emplace(SoundContainerDataStore->FindOrAddShuffle(ScopeKey, InHandle));
			}
			return PickShuffle.GetValue();
		};

		// A selector plays only waves, which follow both modes, so under Limit a name with as many sounds playing as Max Count
		// allows refuses any pick, found before a pick loads. Sound mode's pick can be a MetaSound, which plays as its graph
		// does, so there the sound decides once it is loaded.
		const bool bIsSelector = Sounds.IsMode<FSoundContainerMode_Selector>();
		const bool bSelectorIsLimited = Sounds.PlaybackMode != ESubsonicPlaybackMode::Loop && TriggerMode == ESubsonicTriggerMode::Limit;
		if (bIsSelector && bSelectorIsLimited && !LimitPlay(*ActiveSoundDataStore, ScopeKey, HandleName, MaxCount))
		{
			return;
		}

		// A wave a binding supplies that fails to load, or that a sound cannot play, is set aside for this play, with a
		// warning, and another picked. Each pass sets an entry aside, so the loop ends.
		const FSoundContainerRules& Rules = FActiveSoundPlayContext::GetSoundRules();
		USoundWave* Sound = nullptr;
		int32 SoundIndex = Sounds.PickIndex(GetShuffleState);
		while (SoundIndex != INDEX_NONE)
		{
			Sound = SoundContainerDataStore->LoadWave(ScopeKey, Sounds, SoundIndex);
			if (Sound && (bIsSelector ? Rules.CanSelect(*Sound) : Rules.CanPlayAlone(*Sound)))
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

		// A wave loops or plays once as the playback mode says; a MetaSound plays as its graph does, and one that does not
		// declare the OneShot interface plays until stopped. The next play stops a sound that plays until stopped, as nothing
		// would address it again otherwise. Any other follows the trigger mode once the name has Max Count sounds playing:
		// Steal stops the oldest to make room, and Limit ignores the play.
		const bool bIsMetaSound = Sound->IsA<UMetaSoundSource>();
		const bool bLoop = !bIsMetaSound && Sounds.PlaybackMode == ESubsonicPlaybackMode::Loop;
		const bool bPlaysUntilStopped = bIsMetaSound ? !Sound->IsOneShot() : bLoop;
		if (!bPlaysUntilStopped)
		{
			if (TriggerMode == ESubsonicTriggerMode::Steal)
			{
				const int32 NumPlaying = ActiveSoundDataStore->CountPlayingSounds(ScopeKey, HandleName);
				// The oldest sounds stop before the new one starts, since the device takes a stopped sound out of its
				// concurrency group at once, so the new sound is judged only against the sounds that stay. If the device
				// refuses the new sound anyway, the name is left with fewer sounds.
				ActiveSoundDataStore->StopOldestSounds(ScopeKey, HandleName, NumPlaying - FMath::Max(1, MaxCount) + 1);
			}
			else if (!bIsSelector && !LimitPlay(*ActiveSoundDataStore, ScopeKey, HandleName, MaxCount))
			{
				return;
			}
		}

		// Each play is a new sound, which takes the handle: a released sound that loops, by itself or as Loop asked, is
		// stopped, and one that ends by itself plays out.
		const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::AddActiveSound(InExecutor, HandleName);
		if (!ActiveSound)
		{
			return;
		}

		ActiveSound->SetSound(Sound);
		ActiveSound->SetContainerEntryIndex(SoundIndex);
		ActiveSoundPrivate::ResetBuiltInDefaults(*ActiveSound);

		// A wave loops or plays once as the playback mode says, whether or not it loops by itself, as Play Source's generator
		// plays it, and a MetaSound as its graph does. One that loops is the one the next play stops.
		using ELoopOverride = FActiveSound::ELoopOverride;
		ActiveSound->SetLoopOverride(bIsMetaSound ? ELoopOverride::None : (bLoop ? ELoopOverride::Loop : ELoopOverride::OneShot));

		SetStartRouting(*ActiveSound, MakeStartRouting(*this, &InContext));

		// A MetaSound in Sound mode plays with the parameters set on its inputs, as on Play Source. Any other sound plays with
		// the container's values, and in Selector mode the wave's own level, pitch and filters stacked on them, from the
		// window start of its entry, fading in, to the window's end.
		const FSoundContainerEntryPlaybackData* EntryValues = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(SoundIndex);
		const FSoundContainerEntryPlaybackData Entry = EntryValues ? *EntryValues : FSoundContainerEntryPlaybackData();

		// The sound remembers what its play resolved, so a bound value that changes while it plays reaches it, and a value its
		// event passed stays as passed (see OnBoundValuesChanged).
		FSoundContainerPlay Play
		{
			.ActionId = this,
			.EntryIndex = SoundIndex,
			.bPlaysInputs = !bIsSelector && bIsMetaSound,
			.bStacksEntryLevels = bIsSelector
		};
		if (Play.bPlaysInputs)
		{
			ActiveSound->SetContainerPlay(Play);
			ActiveSoundPrivate::ApplyParametersToActiveSound(*ActiveSound, ResolveParameter<FGeneratorSourceParameterStore>(InContext, MakeSourceParametersPath()), /*bResetParameters*/ false);
			ActiveSound->Play(0.0f);
		}
		else
		{
			// Each play picks its own shared and entry values within the offsets of those that randomize, and the sound keeps
			// the amounts picked for its level, pitch and filters.
			const FSoundContainerPlaybackData* SharedValues = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			Play.Shared = SharedValues ? *SharedValues : FSoundContainerPlaybackData();
			Play.Entry = Entry;
			const FSoundContainerPlaybackData PlayedShared = SoundContainer::RandomizeSharedValues(Play.Shared, &Play.SharedDeltas);
			const FSoundContainerEntryPlaybackData PlayedEntry = SoundContainer::RandomizeEntryValues(Entry, Sound->Duration, Sounds.PlaybackMode, &Play.EntryDeltas);
			ActiveSound->SetContainerPlay(Play);
			ActiveSoundPrivate::ApplyParametersToActiveSound(*ActiveSound, MakePlayParameterStore(PlayedShared, PlayedEntry, bIsSelector), /*bResetParameters*/ false);

			// The fade in takes AttackTime along the wave, as the window's end and fade out do, so the pitch scales it into
			// wall time.
			const float StartTime = FMath::Max(0.0f, PlayedEntry.StartTime);
			if (PlayedEntry.AttackTime > 0.0f)
			{	
				const float FadeDuration = PlayedEntry.AttackTime / FMath::Max(ActiveSound->GetPlaybackRate(), UE_KINDA_SMALL_NUMBER);
				ActiveSound->FadeIn(FadeDuration, 1.0f, StartTime, ::Audio::EFaderCurve::Linear);
			}
			else
			{
				ActiveSound->Play(StartTime);
			}
			ActiveSound->StartWindowEnd(PlayedEntry);
		}

		// A pick that played stays loaded with the executor and moves the shuffle on. One that did not, as in a world that
		// allows no audio, counts as no play.
		if (ActiveSound->IsPlaying())
		{
			SoundContainerDataStore->KeepWave(ScopeKey, *Sound);
			if (PickShuffle.IsSet())
			{
				SoundContainerDataStore->FindOrAddShuffle(ScopeKey, InHandle) = MoveTemp(PickShuffle.GetValue());
			}
		}
	}

	bool FSubsonicEventAction_ActiveSoundPlay::ObservesBoundValue(const FName PropertyPath, uint32& OutKey) const
	{
		using namespace ActiveSoundActionPrivate;
		using FLiveValueKey = SoundContainer::FLiveValueKey;

		static const FName SoundsPath = MakeSoundsPropertyPath();
		FLiveValueKey Key;
		Key.Levels = SoundContainer::FindBoundLevels(SoundsPath, PropertyPath);
		if (Key.Levels.Holder != SoundContainer::FBoundLevels::EHolder::None)
		{
			Key.Value = FLiveValueKey::EValue::Levels;
		}
		else if (SoundContainer::IsInParameterStore(MakeSourceParametersPath(), PropertyPath))
		{
			Key.Value = FLiveValueKey::EValue::SourceParameters;
		}
		else if (IsAttenuationPath(PropertyPath))
		{
			Key.Value = FLiveValueKey::EValue::Routing;
		}
		else
		{
			return false;
		}

		OutKey = Key.Pack();
		return true;
	}

	void FSubsonicEventAction_ActiveSoundPlay::OnBoundValuesChanged(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& /*InHandle*/, const Core::FExecutorContext& InContext, TConstArrayView<Core::FObservedBindingChange> Changes) const
	{
		using namespace ActiveSoundActionPrivate;
		using SoundContainer::ELevels;
		using FLiveValueKey = SoundContainer::FLiveValueKey;

		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicActiveSoundDataStore* DataStore = HandleName.IsNone() ? nullptr : FindDeviceSubsystem<USubsonicActiveSoundDataStore>(ScopeKey);
		if (!DataStore)
		{
			return;
		}

		// What the changed bindings set, by the keys ObservesBoundValue gave them.
		static const FName SoundsPath = MakeSoundsPropertyPath();
		SoundContainer::FPlayLevelUpdater LevelUpdater(*this, SoundsPath, InContext, [this, &InContext]()
		{
			return ResolveParameter<FSoundContainer>(InContext, SoundsPath);
		});
		TArray<Core::FObservedBindingChange, TInlineAllocator<4>> InputChanges;
		bool bSetsAttenuation = false;
		for (const Core::FObservedBindingChange& Change : Changes)
		{
			const FLiveValueKey Key = FLiveValueKey::Unpack(Change.Key);
			switch (Key.Value)
			{
				case FLiveValueKey::EValue::Levels:
					LevelUpdater.Add(Change, Key.Levels);
					break;
				case FLiveValueKey::EValue::SourceParameters:
					InputChanges.Add(Change);
					break;
				case FLiveValueKey::EValue::Routing:
					bSetsAttenuation = true;
					break;
				default:
					break;
			}
		}

		// Each read once, when the first sound needs it, and only if one does.
		TOptional<FGeneratorSourceParameterStore> SourceParameters;
		TOptional<USoundAttenuation*> Attenuation;
		DataStore->ForEachActiveSound(ScopeKey, HandleName, [&](FSubsonicActiveSoundInstance& ActiveSound)
		{
			// A sound another action started is left as it is.
			FSoundContainerPlay* Play = ActiveSound.GetMutableContainerPlay();
			const USoundBase* Playing = ActiveSound.IsPlaying() ? ActiveSound.GetSound() : nullptr;
			if (!Play || !Playing || Play->ActionId != this)
			{
				return;
			}

			if (bSetsAttenuation)
			{
				if (!Attenuation.IsSet())
				{
					Attenuation = MakeStartRouting(*this, &InContext).Attenuation;
				}
				ActiveSound.SetAttenuationSettings(Attenuation.GetValue());
			}

			// A MetaSound in Sound mode plays with the inputs set on it, as Execute starts it. Only the inputs whose bindings
			// changed are sent, so one an execution set from its event keeps that value.
			if (Play->bPlaysInputs)
			{
				if (!InputChanges.IsEmpty())
				{
					if (!SourceParameters.IsSet())
					{
						SourceParameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, MakeSourceParametersPath());
						SoundContainer::KeepChangedParameters(*this, SourceParameters.GetValue(), MakeSourceParametersPath(), InputChanges);
					}
					ActiveSoundPrivate::ApplyParametersToActiveSound(ActiveSound, SourceParameters.GetValue(), /*bResetParameters*/ false);
				}
				return;
			}

			// Any other sound plays the container's levels, its entry's stacked on them in a selector, moved by the random
			// amounts its play picked. Only the levels that moved are sent.
			if (!LevelUpdater.IsEmpty())
			{
				ELevels SharedMoved = ELevels::None;
				ELevels EntryMoved = ELevels::None;
				LevelUpdater.Update(*Play, *Playing, SharedMoved, EntryMoved);
				const ELevels Moved = SharedMoved | (Play->bStacksEntryLevels ? EntryMoved : ELevels::None);
				if (Moved != ELevels::None)
				{
					SendLevels(
						ActiveSound,
						SoundContainer::ApplyRandomDeltas(Play->Shared, Play->SharedDeltas),
						SoundContainer::ApplyRandomDeltas(Play->Entry, Play->EntryDeltas),
						Play->bStacksEntryLevels, Moved
					);
				}
			}
		});
	}

	void FSubsonicEventAction_ActiveSoundStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_ActiveSoundStop::Execute);

		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundStop, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		static const FName ReleaseTimePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundStop, ReleaseTime);
		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::FindActiveSound(Core::FExecutorScopeKey(InExecutor), HandleName))
		{
			// A release fades the sound to silence, at which the device ends it, as a fade out does.
			const float StopReleaseTime = bOverrideReleaseTime ? FMath::Max(0.0f, ResolveParameter<float>(InContext, ReleaseTimePath)) : 0.0f;
			if (StopReleaseTime > 0.0f)
			{
				ActiveSound->FadeOut(StopReleaseTime, 0.0f, ::Audio::EFaderCurve::Linear);
			}
			else
			{
				ActiveSound->Stop();
			}
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_ActiveSoundStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Action");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE // SubsonicActions
