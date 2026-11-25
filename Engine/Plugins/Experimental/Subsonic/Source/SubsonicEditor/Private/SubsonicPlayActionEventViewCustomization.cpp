// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicPlayActionEventViewCustomization.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DSP/Dsp.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundSource.h"
#include "Misc/StringBuilder.h"
#include "Sound/SoundWave.h"
#include "SSubsonicPlayActionCard.h"
#include "SSubsonicPlayActionSourceButton.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionEventViewCustomization"


namespace UE::Subsonic::Editor::PlayActionCardModel
{
	namespace PlayActionCardModelPrivate
	{
		// Where a knob's value lives: in the container's shared values for a level knob, and in each entry's values for
		// every knob. Both structs name a value the same way.
		struct FKnobField
		{
			float FSoundContainerPlaybackMetadata::* Shared = nullptr;
			float FSoundContainerEntryPlaybackMetadata::* Entry = nullptr;
			FName FieldName;
		};

		const FKnobField& GetKnobField(EKnob Knob)
		{
			static const FKnobField Fields[] =
			{
				{ &FSoundContainerPlaybackMetadata::Volume, &FSoundContainerEntryPlaybackMetadata::Volume, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, Volume) },
				{ &FSoundContainerPlaybackMetadata::PitchShift, &FSoundContainerEntryPlaybackMetadata::PitchShift, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, PitchShift) },
				{ &FSoundContainerPlaybackMetadata::LowpassCutoff, &FSoundContainerEntryPlaybackMetadata::LowpassCutoff, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, LowpassCutoff) },
				{ &FSoundContainerPlaybackMetadata::HighpassCutoff, &FSoundContainerEntryPlaybackMetadata::HighpassCutoff, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, HighpassCutoff) },
				{ nullptr, &FSoundContainerEntryPlaybackMetadata::AttackTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, AttackTime) },
				{ nullptr, &FSoundContainerEntryPlaybackMetadata::DecayTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, DecayTime) },
				{ nullptr, &FSoundContainerEntryPlaybackMetadata::ReleaseTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, ReleaseTime) },
				{ nullptr, &FSoundContainerEntryPlaybackMetadata::StartTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, StartTime) },
				{ nullptr, &FSoundContainerEntryPlaybackMetadata::StopTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackMetadata, StopTime) }
			};
			static_assert(UE_ARRAY_COUNT(Fields) == static_cast<int32>(EKnob::Stop) + 1, "Fields are indexed by EKnob");

			return Fields[static_cast<int32>(Knob)];
		}

		// The time knobs' range while there is no wave to measure.
		constexpr float DefaultTimeLimitSeconds = 10.0f;

		// Mirrors the fields' ClampMin metadata.
		float ClampToField(EKnob Knob, float Value)
		{
			return Knob == EKnob::Volume || Knob == EKnob::Pitch ? Value : FMath::Max(0.0f, Value);
		}

		// Readout precision by range: two digits over a short range, one over a wider one, none over a range of
		// a thousand units or more.
		int32 GetFractionalDigits(const FKnobSpec& Spec)
		{
			const float Range = Spec.MaxValue - Spec.MinValue;
			if (Range >= 1000.0f)
			{
				return 0;
			}

			return Range > 20.0f ? 1 : 2;
		}

		// Sound mode's wave if it is loaded, without loading it, for a check made every frame.
		const USoundWave* GetResidentSound(const FCardAction& Action)
		{
			const FSoundContainer& Sounds = Action.Sounds;
			return Sounds.IsMode<FSoundContainerMode_Sound>() && !Sounds.SoundData.IsEmpty() ? Sounds.SoundData[0].SoundWave.Get() : nullptr;
		}

		// The container of Action, of the type ActionStruct, at the path its consumer names, and that consumer; null when the
		// type, or any it derives from, registered none.
		const FSoundContainer* FindCardSounds(const Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const FSoundContainerConsumer*& OutConsumer)
		{
			OutConsumer = SoundContainer::FindConsumer(ActionStruct);
			if (!OutConsumer)
			{
				return nullptr;
			}

			const Core::BindingUtils::FResolvedActionProperty Resolved = Core::BindingUtils::ResolvePropertyByPath(&Action, &ActionStruct, OutConsumer->ContainerPath);
			const FStructProperty* ContainerProperty = CastField<FStructProperty>(Resolved.Property);
			if (!ContainerProperty || ContainerProperty->Struct != FSoundContainer::StaticStruct() || !Resolved.ValueAddress)
			{
				OutConsumer = nullptr;
				return nullptr;
			}

			return static_cast<const FSoundContainer*>(Resolved.ValueAddress);
		}

		// The playback mode member of Action, of the type ActionStruct, that Consumer names, and where it is; null for an action
		// without one.
		const FEnumProperty* FindPlaybackModeProperty(const Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const FSoundContainerConsumer& Consumer, void*& OutValueAddress)
		{
			OutValueAddress = nullptr;
			if (Consumer.PlaybackModePath.IsNone())
			{
				return nullptr;
			}

			const Core::BindingUtils::FResolvedActionProperty Resolved = Core::BindingUtils::ResolvePropertyByPath(&Action, &ActionStruct, Consumer.PlaybackModePath);
			const FEnumProperty* Property = CastField<FEnumProperty>(Resolved.Property);
			if (!Property || Property->GetEnum() != StaticEnum<ESubsonicPlaybackMode>() || !Resolved.ValueAddress)
			{
				return nullptr;
			}

			// The address is the action's own memory, which a caller holding the mutable action may write.
			OutValueAddress = const_cast<void*>(Resolved.ValueAddress);
			return Property;
		}

		// Reads Input as one number written with Rules, refusing any text after it. Grouping is off because a knob never
		// shows it, and it would turn a point into a thousands separator in some cultures.
		bool TryParseWholeNumber(const FString& Input, const FDecimalNumberFormattingRules& Rules, float& OutValue)
		{
			int32 ParsedLength = 0;
			return FastDecimalFormat::StringToNumber(*Input, Input.Len(), Rules, FNumberParsingOptions().SetUseGrouping(false), OutValue, &ParsedLength)
				&& ParsedLength == Input.Len();
		}
	} // namespace PlayActionCardModelPrivate

	FCardAction::FCardAction(const FSubsonicEventAction_GeneratorSourcePlay& InPlay)
		: Action(InPlay)
		, ActionStruct(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct())
		, Sounds(InPlay.Context.Sounds)
		, Consumer(FSubsonicEventAction_GeneratorSourcePlay::GetSoundContainerConsumer())
	{
	}

	FCardAction::FCardAction(const Core::FSubsonicEventActionBase& InAction, const UScriptStruct& InActionStruct, const FSoundContainer& InSounds, const FSoundContainerConsumer& InConsumer)
		: Action(InAction)
		, ActionStruct(InActionStruct)
		, Sounds(InSounds)
		, Consumer(InConsumer)
	{
	}

	TOptional<FCardAction> FindCardAction(const Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		const FSoundContainer* Sounds = PlayActionCardModelPrivate::FindCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer)
		{
			return { };
		}

		return FCardAction(Action, ActionStruct, *Sounds, *Consumer);
	}

	TOptional<FCardAction> FindCardAction(const FActionEventViewContext& Context)
	{
		const TInstancedStruct<Core::FSubsonicEventActionBase>* Action = Context.FindActionStruct();
		const Core::FSubsonicEventActionBase* ActionBase = Action ? Action->GetPtr() : nullptr;
		const UScriptStruct* ActionStruct = Action ? Action->GetScriptStruct() : nullptr;
		return ActionBase && ActionStruct ? FindCardAction(*ActionBase, *ActionStruct) : TOptional<FCardAction>();
	}

	FSoundContainer* FindMutableCardSounds(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const FSoundContainerConsumer*& OutConsumer)
	{
		// The container is the mutable action's own memory.
		return const_cast<FSoundContainer*>(PlayActionCardModelPrivate::FindCardSounds(Action, ActionStruct, OutConsumer));
	}
	float ArcPositionToKnobValue(const FKnobSpec& Spec, float ArcPosition)
	{
		const float Position = FMath::Clamp(ArcPosition, 0.0f, 1.0f);
		if ((Spec.BypassEnd == EKnobBypassEnd::Min && Position <= 0.0f) || (Spec.BypassEnd == EKnobBypassEnd::Max && Position >= 1.0f))
		{
			return 0.0f;
		}

		if (Spec.Scale == EKnobScale::Decibels)
		{
			const float Linear = FMath::Lerp(::Audio::ConvertToLinear(Spec.MinValue), ::Audio::ConvertToLinear(Spec.MaxValue), Position);
			return FMath::Clamp(::Audio::ConvertToDecibels(Linear), Spec.MinValue, Spec.MaxValue);
		}

		if (Spec.Scale == EKnobScale::Frequency)
		{
			return Spec.MinValue * FMath::Pow(Spec.MaxValue / Spec.MinValue, Position);
		}

		return FMath::Lerp(Spec.MinValue, Spec.MaxValue, Position);
	}

	bool CanAcceptWave(const FCardAction& Action, bool bIsReadOnly)
	{
		return !bIsReadOnly && !IsSoundBound(Action);
	}

	bool CanSelectWave(const FCardAction& Action, const USoundWave& Wave)
	{
		const FSoundContainerRules* Rules = Action.Consumer.Rules;
		return !Rules || !Rules->CanSelect || Rules->CanSelect(Wave);
	}

	float ClampKnobValue(const FKnobSpec& Spec, float Value)
	{
		const float FieldValue = PlayActionCardModelPrivate::ClampToField(Spec.Knob, Value);
		return IsTimeKnob(Spec.Knob) ? FMath::Min(FieldValue, Spec.MaxValue) : FieldValue;
	}

	float ClampKnobToWindow(const FKnobSpec& Spec, const FSoundContainerEntryPlaybackMetadata& Entry, float Value)
	{
		const float EndSeconds = Entry.StopTime > 0.0f ? Entry.StopTime : Spec.MaxValue;
		const float FadesSeconds = FMath::Max(0.0f, Entry.AttackTime) + FMath::Max(0.0f, Entry.DecayTime);
		const float MinWindowSeconds = FMath::Max(WaveformLaneMinWindowSeconds, FadesSeconds);
		switch (Spec.Knob)
		{
			case EKnob::Start:
				return FMath::Clamp(Value, 0.0f, FMath::Max(0.0f, EndSeconds - MinWindowSeconds));

			case EKnob::Stop:
			{
				if (Value <= 0.0f)
				{
					return Value;
				}

				// With no room for the window between Start and the top of the arc, Stop plays to the end rather than
				// landing at or before Start.
				const float MinStopSeconds = Entry.StartTime + MinWindowSeconds;
				return MinStopSeconds > Spec.MaxValue ? 0.0f : FMath::Clamp(Value, MinStopSeconds, Spec.MaxValue);
			}

			case EKnob::Attack:
				return FMath::Clamp(Value, 0.0f, FMath::Max(0.0f, EndSeconds - Entry.StartTime - FMath::Max(0.0f, Entry.DecayTime)));

			case EKnob::Decay:
				return FMath::Clamp(Value, 0.0f, FMath::Max(0.0f, EndSeconds - Entry.StartTime - FMath::Max(0.0f, Entry.AttackTime)));

			default:
				return Value;
		}
	}

	FSoundContainerEntryPlaybackMetadata GetEditableEntryTimes(const FCardAction& Action, const int32 EntryIndex)
	{
		const FSoundContainerEntryPlaybackMetadata* Entry = Action.Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(EntryIndex);
		FSoundContainerEntryPlaybackMetadata Times = Entry ? *Entry : FSoundContainerEntryPlaybackMetadata();
		const auto CountsAsNone = [&Action, EntryIndex](const EKnob Knob)
		{
			return !IsKnobApplied(Action, Knob) || IsKnobBound(Action, FKnobTarget{ .Knob = Knob, .EntryIndex = EntryIndex });
		};

		if (CountsAsNone(EKnob::Start))
		{
			Times.StartTime = 0.0f;
		}
		if (CountsAsNone(EKnob::Stop))
		{
			Times.StopTime = 0.0f;
		}
		if (CountsAsNone(EKnob::Attack))
		{
			Times.AttackTime = 0.0f;
		}
		if (CountsAsNone(EKnob::Decay))
		{
			Times.DecayTime = 0.0f;
		}
		return Times;
	}

	TArray<FAssetData> FindWavesToAdd(const FCardAction& Action, TConstArrayView<FAssetData> Assets)
	{
		TSet<FSoftObjectPath> HeldPaths;
		for (const FSoundContainerEntry& Entry : Action.Sounds.SoundData)
		{
			if (!Entry.SoundWave.IsNull())
			{
				// The stored path, and the loaded object's, which a redirect from a renamed asset leads to.
				HeldPaths.Add(Entry.SoundWave.ToSoftObjectPath());
				if (const USoundWave* Loaded = Entry.SoundWave.Get())
				{
					HeldPaths.Add(FSoftObjectPath(Loaded));
				}
			}
		}

		TArray<FAssetData> WavesToAdd;
		for (const FAssetData& Asset : Assets)
		{
			bool bIsAlreadyHeld = false;
			if (IsWaveAsset(Asset))
			{
				HeldPaths.Add(Asset.GetSoftObjectPath(), &bIsAlreadyHeld);
				if (!bIsAlreadyHeld)
				{
					WavesToAdd.Add(Asset);
				}
			}
		}

		return WavesToAdd;
	}

	FText FormatKnobValue(const FKnobSpec& Spec, float Value)
	{
		if (IsKnobBypassed(Spec, Value))
		{
			return Spec.BypassText;
		}

		const int32 FractionalDigits = PlayActionCardModelPrivate::GetFractionalDigits(Spec);
		const FNumberFormattingOptions Format = FNumberFormattingOptions()
			.SetUseGrouping(false)
			.SetMinimumFractionalDigits(FractionalDigits)
			.SetMaximumFractionalDigits(FractionalDigits);

		// Adding zero turns a negative zero, which would print with its sign, into a positive one.
		return FText::Format(LOCTEXT("KnobValue", "{0} {1}"), FText::AsNumber(Value + 0.0f, &Format), Spec.Units);
	}

	TOptional<FKnobTarget> GetBankKnobTarget(const FCardAction& Action, EKnob Knob)
	{
		if (!IsKnobAppliedByRules(Action, Knob))
		{
			return { };
		}

		if (!IsTimeKnob(Knob))
		{
			return FKnobTarget{ .Knob = Knob, .EntryIndex = INDEX_NONE };
		}

		if (Action.Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			return { };
		}

		return FKnobTarget{ .Knob = Knob, .EntryIndex = 0 };
	}

	TArray<const USoundWave*> GetCardWaves(const FCardAction& Action)
	{
		TArray<const USoundWave*> Waves;
		if (Action.Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			for (int32 Index = 0; Index < Action.Sounds.SoundData.Num(); ++Index)
			{
				if (const USoundWave* Wave = GetEntryWave(Action, Index))
				{
					Waves.Add(Wave);
				}
			}
		}
		else if (const USoundWave* Sound = LoadSound(Action); ResolveSoundKind(Sound) == ESoundKind::Wave)
		{
			Waves.Add(Sound);
		}

		return Waves;
	}

	const USoundWave* GetEntryWave(const FCardAction& Action, int32 Index)
	{
		const TArray<FSoundContainerEntry>& Entries = Action.Sounds.SoundData;
		if (!Entries.IsValidIndex(Index) || Entries[Index].SoundWave.IsNull())
		{
			return nullptr;
		}

		const USoundWave* Wave = Entries[Index].SoundWave.LoadSynchronous();
		return ResolveSoundKind(Wave) == ESoundKind::Wave ? Wave : nullptr;
	}

	float GetKnobDefaultValue(EKnob Knob)
	{
		return FSoundContainerEntryPlaybackMetadata().*PlayActionCardModelPrivate::GetKnobField(Knob).Entry;
	}

	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle)
	{
		constexpr EKnob Knobs[] = { EKnob::Attack, EKnob::Decay, EKnob::Volume, EKnob::Start, EKnob::Stop };
		static_assert(UE_ARRAY_COUNT(Knobs) == static_cast<int32>(EWaveformLaneHandle::WindowEnd) + 1, "Knobs are indexed by EWaveformLaneHandle");

		return Knobs[static_cast<int32>(Handle)];
	}

	FName GetKnobPropertyPath(FName ContainerPath, const FKnobTarget& Target)
	{
		const FName FieldName = PlayActionCardModelPrivate::GetKnobField(Target.Knob).FieldName;

		TStringBuilder<160> Path;
		Path << ContainerPath << TEXT('.');
		if (Target.EntryIndex == INDEX_NONE)
		{
			Path << GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerMetadata);
		}
		else
		{
			Path << GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData) << TEXT('[') << Target.EntryIndex << TEXT("].")
				<< GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, Metadata);
		}
		Path << TEXT('.') << FieldName;
		return FName(Path);
	}

	FName GetKnobPropertyPath(const FKnobTarget& Target)
	{
		static const FName ContainerPath = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundsPropertyPath();
		return GetKnobPropertyPath(ContainerPath, Target);
	}

	const FProperty* GetKnobProperty(const FKnobTarget& Target)
	{
		const UScriptStruct* MetadataStruct = Target.EntryIndex == INDEX_NONE ? FSoundContainerPlaybackMetadata::StaticStruct() : FSoundContainerEntryPlaybackMetadata::StaticStruct();
		return MetadataStruct->FindPropertyByName(PlayActionCardModelPrivate::GetKnobField(Target.Knob).FieldName);
	}

	FKnobSpec GetKnobSpec(EKnob Knob, float TimeLimitSeconds, bool bStacked)
	{
		FKnobSpec Spec;
		Spec.Knob = Knob;

		switch (Knob)
		{
			case EKnob::Volume:
				Spec.Caption = LOCTEXT("VolumeKnobCaption", "Volume");
				Spec.Tooltip = bStacked
					? LOCTEXT("StackedVolumeKnobTooltip", "This wave's level, added to the shared Volume.")
					: LOCTEXT("VolumeKnobTooltip", "Level of the sound.");
				Spec.Units = LOCTEXT("DecibelUnits", "dB");
				Spec.Scale = EKnobScale::Decibels;
				Spec.MinValue = -60.0f;
				Spec.MaxValue = 6.0f;
				break;

			case EKnob::Pitch:
				Spec.Caption = LOCTEXT("PitchKnobCaption", "Pitch");
				Spec.Tooltip = bStacked
					? LOCTEXT("StackedPitchKnobTooltip", "This wave's pitch shift in semitones, added to the shared Pitch. Playback speeds up or slows down with it, and so do the window and the fades.")
					: LOCTEXT("PitchKnobTooltip", "Pitch shift in semitones. Playback speeds up or slows down with it, and so do the window and the fades.");
				Spec.Units = LOCTEXT("SemitoneUnits", "st");
				Spec.MinValue = -24.0f;
				Spec.MaxValue = 24.0f;
				break;

			case EKnob::LowPass:
				Spec.Caption = LOCTEXT("LowPassKnobCaption", "Low Pass");
				Spec.Tooltip = bStacked
					? LOCTEXT("StackedLowPassKnobTooltip", "This wave's low-pass cutoff: the lower of it and the shared Low Pass applies. The top of the arc bypasses this one.")
					: LOCTEXT("LowPassKnobTooltip", "Low-pass filter cutoff. The top of the arc bypasses the filter.");
				Spec.Units = LOCTEXT("HertzUnits", "Hz");
				Spec.Scale = EKnobScale::Frequency;
				Spec.MinValue = 200.0f;
				Spec.MaxValue = 20000.0f;
				Spec.BypassEnd = EKnobBypassEnd::Max;
				Spec.BypassText = LOCTEXT("FilterBypassed", "off");
				break;

			case EKnob::HighPass:
				Spec.Caption = LOCTEXT("HighPassKnobCaption", "High Pass");
				Spec.Tooltip = bStacked
					? LOCTEXT("StackedHighPassKnobTooltip", "This wave's high-pass cutoff: the higher of it and the shared High Pass applies. The bottom of the arc bypasses this one.")
					: LOCTEXT("HighPassKnobTooltip", "High-pass filter cutoff. The bottom of the arc bypasses the filter.");
				Spec.Units = LOCTEXT("HertzUnits", "Hz");
				Spec.Scale = EKnobScale::Frequency;
				Spec.MinValue = 20.0f;
				Spec.MaxValue = 8000.0f;
				Spec.BypassEnd = EKnobBypassEnd::Min;
				Spec.BypassText = LOCTEXT("FilterBypassed", "off");
				break;

			case EKnob::Attack:
				Spec.Caption = LOCTEXT("AttackKnobCaption", "Attack");
				Spec.Tooltip = LOCTEXT("AttackKnobTooltip", "Fade in from Start. A change is heard the next time the event plays.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Decay:
				Spec.Caption = LOCTEXT("DecayKnobCaption", "Decay");
				Spec.Tooltip = LOCTEXT("DecayKnobTooltip", "Fade out up to Stop, or the end of the wave, whether or not the sound is stopped.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Release:
				Spec.Caption = LOCTEXT("ReleaseKnobCaption", "Release");
				Spec.Tooltip = LOCTEXT("ReleaseKnobTooltip", "Fade taken when the sound is stopped, unless the Stop Source action sets its own. A change applies to the next stop.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Start:
				Spec.Caption = LOCTEXT("StartKnobCaption", "Start");
				Spec.Tooltip = LOCTEXT("StartKnobTooltip", "Where in the wave playback begins. A change is heard the next time the event plays.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				Spec.MaxValue = TimeLimitSeconds;
				break;

			case EKnob::Stop:
				Spec.Caption = LOCTEXT("StopKnobCaption", "Stop");
				Spec.Tooltip = LOCTEXT("StopKnobTooltip", "Where in the wave playback ends. The top of the arc plays to the end.");
				Spec.Units = LOCTEXT("SecondUnits", "s");
				// Above zero, which is the top of the arc's "end", so the bottom stops just after the wave's start.
				Spec.MinValue = WaveformLaneMinWindowSeconds;
				Spec.MaxValue = TimeLimitSeconds;
				Spec.BypassEnd = EKnobBypassEnd::Max;
				Spec.BypassText = LOCTEXT("StopAtEnd", "end");
				break;
		}

		return Spec;
	}

	float GetKnobTimeLimit(const FCardAction& Action, int32 EntryIndex)
	{
		float LongestSeconds = 0.0f;
		if (EntryIndex == INDEX_NONE)
		{
			for (const USoundWave* Wave : GetCardWaves(Action))
			{
				LongestSeconds = FMath::Max(LongestSeconds, Wave->Duration);
			}
		}
		else if (const USoundWave* Wave = GetEntryWave(Action, EntryIndex))
		{
			LongestSeconds = Wave->Duration;
		}

		return LongestSeconds > 0.0f ? LongestSeconds : PlayActionCardModelPrivate::DefaultTimeLimitSeconds;
	}

	FKnobTarget GetLaneHandleTarget(const FCardAction& Action, EWaveformLaneHandle Handle, int32 EntryIndex)
	{
		const EKnob Knob = GetKnobForLaneHandle(Handle);
		const bool bEditsSharedLevel = Knob == EKnob::Volume && !Action.Sounds.IsMode<FSoundContainerMode_Selector>();
		return FKnobTarget{ .Knob = Knob, .EntryIndex = bEditsSharedLevel ? INDEX_NONE : EntryIndex };
	}

	TArray<const UScriptStruct*> GetSelectorRuleTypes()
	{
		static const FName AbstractName = "Abstract";
		static const FName HiddenName = "Hidden";

		const UScriptStruct* SelectorStruct = FSoundContainerMode_Selector::StaticStruct();
		TArray<const UScriptStruct*> RuleTypes;
		for (TObjectIterator<UScriptStruct> StructIt; StructIt; ++StructIt)
		{
			const UScriptStruct* CandidateStruct = *StructIt;
			if (CandidateStruct->IsChildOf(SelectorStruct) && !CandidateStruct->HasMetaData(AbstractName) && !CandidateStruct->HasMetaData(HiddenName))
			{
				RuleTypes.Add(CandidateStruct);
			}
		}

		RuleTypes.Sort([](const UScriptStruct& A, const UScriptStruct& B)
		{
			return A.GetDisplayNameText().CompareTo(B.GetDisplayNameText()) < 0;
		});
		return RuleTypes;
	}

	FName GetSoundPropertyPath()
	{
		static const FName Path = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0);
		return Path;
	}

	FName GetSoundPropertyPath(const FCardAction& Action)
	{
		return SoundContainer::MakeWavePropertyPath(Action.Consumer.ContainerPath, 0);
	}

	USoundWave* LoadSound(const FCardAction& Action)
	{
		const FSoundContainer& Sounds = Action.Sounds;
		if (!Sounds.IsMode<FSoundContainerMode_Sound>() || Sounds.SoundData.IsEmpty() || Sounds.SoundData[0].SoundWave.IsNull())
		{
			return nullptr;
		}

		return Sounds.SoundData[0].SoundWave.LoadSynchronous();
	}

	const FAssetData* FindReplacementWave(const FCardAction& Action, const int32 EntryIndex, TConstArrayView<FAssetData> Assets, const bool bIsReadOnly)
	{
		if (bIsReadOnly || !Action.Sounds.IsMode<FSoundContainerMode_Selector>() || !Action.Sounds.SoundData.IsValidIndex(EntryIndex)
			|| !FindBoundParameter(Action, SoundContainer::MakeWavePropertyPath(Action.Consumer.ContainerPath, EntryIndex)).IsNone())
		{
			return nullptr;
		}

		for (const FAssetData& Asset : Assets)
		{
			if (IsWaveAsset(Asset))
			{
				return &Asset;
			}
		}
		return nullptr;
	}

	bool HasLane(const FCardAction& Action)
	{
		if (!Action.Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			return ResolveSoundKind(PlayActionCardModelPrivate::GetResidentSound(Action)) == ESoundKind::Wave;
		}

		for (const FSoundContainerEntry& Entry : Action.Sounds.SoundData)
		{
			if (ResolveSoundKind(Entry.SoundWave.Get()) == ESoundKind::Wave)
			{
				return true;
			}
		}
		return false;
	}

	bool HasCard(const FCardAction& Action)
	{
		return Action.Sounds.IsMode<FSoundContainerMode_Selector>() || ResolveSoundKind(PlayActionCardModelPrivate::GetResidentSound(Action)) != ESoundKind::Other;
	}

	FName FindBoundParameter(const FCardAction& Action, FName PropertyPath, FName* OutBoundPath)
	{
		// The path, then each that holds it up to the container: "A.B[2].C" is held by "A.B[2]", "A.B" and "A". Execute
		// resolves the container itself, so a binding on what holds the container never reaches a play.
		const FName SoundsPath = Action.Consumer.ContainerPath;
		TStringBuilder<256> Path;
		PropertyPath.ToString(Path);
		FStringView Remaining = Path.ToView();
		while (!Remaining.IsEmpty())
		{
			const FName Candidate(Remaining);
			const FName Parameter = Action.Action.GetBoundParameterForProperty(Candidate);
			if (!Parameter.IsNone())
			{
				if (OutBoundPath)
				{
					*OutBoundPath = Candidate;
				}
				return Parameter;
			}

			if (Candidate == SoundsPath)
			{
				break;
			}

			int32 CutIndex = INDEX_NONE;
			for (int32 Index = Remaining.Len() - 1; Index > 0 && CutIndex == INDEX_NONE; --Index)
			{
				if (Remaining[Index] == TEXT('.') || Remaining[Index] == TEXT('['))
				{
					CutIndex = Index;
				}
			}
			Remaining = CutIndex == INDEX_NONE ? FStringView() : Remaining.Left(CutIndex);
		}

		return NAME_None;
	}

	bool IsKnobBound(const FCardAction& Action, const FKnobTarget& Target)
	{
		return !FindBoundParameter(Action, GetKnobPropertyPath(Action.Consumer.ContainerPath, Target)).IsNone();
	}

	bool IsKnobApplied(const FCardAction& Action, EKnob Knob)
	{
		return IsKnobAppliedByRules(Action, Knob)
			&& (!Action.Consumer.AppliesEntryValue || Action.Consumer.AppliesEntryValue(Action.Action, PlayActionCardModelPrivate::GetKnobField(Knob).FieldName));
	}

	TOptional<ESubsonicPlaybackMode> GetPlaybackMode(const FCardAction& Action)
	{
		void* ValueAddress = nullptr;
		const FEnumProperty* Property = PlayActionCardModelPrivate::FindPlaybackModeProperty(Action.Action, Action.ActionStruct, Action.Consumer, ValueAddress);
		if (!Property || !Action.Action.IsPropertyVisible(Action.Consumer.PlaybackModePath))
		{
			return { };
		}

		return static_cast<ESubsonicPlaybackMode>(Property->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValueAddress));
	}

	bool WritePlaybackMode(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const ESubsonicPlaybackMode Mode)
	{
		const FSoundContainerConsumer* Consumer = SoundContainer::FindConsumer(ActionStruct);
		void* ValueAddress = nullptr;
		const FEnumProperty* Property = Consumer ? PlayActionCardModelPrivate::FindPlaybackModeProperty(Action, ActionStruct, *Consumer, ValueAddress) : nullptr;
		if (!Property)
		{
			return false;
		}

		Property->GetUnderlyingProperty()->SetIntPropertyValue(ValueAddress, static_cast<int64>(Mode));
		return true;
	}

	bool IsKnobAppliedByRules(const FCardAction& Action, EKnob Knob)
	{
		const FSoundContainerRules* Rules = Action.Consumer.Rules;
		if (Knob == EKnob::Stop)
		{
			return !Rules || Rules->bAppliesWindowEnd;
		}

		if (Knob == EKnob::Decay)
		{
			return !Rules || Rules->bAppliesFadeOut;
		}

		if (Knob == EKnob::Release)
		{
			return !Rules || Rules->bAppliesRelease;
		}

		return true;
	}

	bool IsKnobBypassed(const FKnobSpec& Spec, float Value)
	{
		return Spec.BypassEnd != EKnobBypassEnd::None && Value <= 0.0f;
	}

	bool IsKnobEdited(const FSoundContainer& Sounds, const FKnobTarget& Target)
	{
		return !FMath::IsNearlyEqual(ReadKnobValue(Sounds, Target), GetKnobDefaultValue(Target.Knob));
	}

	bool IsPlayableSoundAsset(const FAssetData& Asset)
	{
		if (IsWaveAsset(Asset))
		{
			return true;
		}

		// From the class path alone, as IsWaveAsset reads it: FAssetData::IsInstanceOf also needs the asset's path.
		const UClass* AssetClass = Asset.AssetClassPath.IsValid() ? FindObject<UClass>(Asset.AssetClassPath) : nullptr;
		return AssetClass && AssetClass->IsChildOf<UMetaSoundSource>();
	}

	bool IsWaveAsset(const FAssetData& Asset)
	{
		return Asset.AssetClassPath == USoundWave::StaticClass()->GetClassPathName();
	}

	bool IsSoundBound(const FCardAction& Action)
	{
		return !FindBoundParameter(Action, GetSoundPropertyPath(Action)).IsNone();
	}

	bool IsTimeKnob(EKnob Knob)
	{
		return Knob == EKnob::Attack || Knob == EKnob::Decay || Knob == EKnob::Release || Knob == EKnob::Start || Knob == EKnob::Stop;
	}

	float KnobValueToArcPosition(const FKnobSpec& Spec, float Value)
	{
		if (IsKnobBypassed(Spec, Value))
		{
			return Spec.BypassEnd == EKnobBypassEnd::Min ? 0.0f : 1.0f;
		}

		const float ClampedValue = FMath::Clamp(Value, Spec.MinValue, Spec.MaxValue);
		float Position = 0.0f;
		if (Spec.Scale == EKnobScale::Decibels)
		{
			Position = FMath::GetRangePct(::Audio::ConvertToLinear(Spec.MinValue), ::Audio::ConvertToLinear(Spec.MaxValue), ::Audio::ConvertToLinear(ClampedValue));
		}
		else if (Spec.Scale == EKnobScale::Frequency)
		{
			Position = FMath::Loge(ClampedValue / Spec.MinValue) / FMath::Loge(Spec.MaxValue / Spec.MinValue);
		}
		else
		{
			Position = FMath::GetRangePct(Spec.MinValue, Spec.MaxValue, ClampedValue);
		}

		return FMath::Clamp(Position, 0.0f, 1.0f);
	}

	float LaneHandleValueToKnobValue(EWaveformLaneHandle Handle, float Value, float LevelOffsetDecibels, float LevelAtPressDecibels)
	{
		if (Handle == EWaveformLaneHandle::Level)
		{
			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, 0.0f);
			return FMath::Clamp(::Audio::ConvertToDecibels(Value) - LevelOffsetDecibels, Volume.MinValue, FMath::Max(Volume.MaxValue, LevelAtPressDecibels));
		}

		return Handle == EWaveformLaneHandle::WindowEnd ? FMath::Max(0.0f, Value) : Value;
	}

	FWaveformLaneEnvelope MakeLaneEnvelope(const FSoundContainer& Sounds, int32 EntryIndex, bool bStacked)
	{
		const FSoundContainerPlaybackMetadata* SharedValues = Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>();
		const FSoundContainerEntryPlaybackMetadata* EntryValues = Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(EntryIndex);
		const FSoundContainerPlaybackMetadata Shared = SharedValues ? *SharedValues : FSoundContainerPlaybackMetadata();
		const FSoundContainerEntryPlaybackMetadata Entry = EntryValues ? *EntryValues : FSoundContainerEntryPlaybackMetadata();

		FWaveformLaneEnvelope Envelope;
		Envelope.EndSeconds = Entry.StopTime > 0.0f ? Entry.StopTime : -1.0f;
		Envelope.FadeInSeconds = FMath::Max(0.0f, Entry.AttackTime);
		Envelope.FadeOutSeconds = FMath::Max(0.0f, Entry.DecayTime);
		Envelope.LevelLinear = ::Audio::ConvertToLinear(bStacked ? SoundContainer::StackDecibels(Shared.Volume, Entry.Volume) : Shared.Volume);
		Envelope.StartSeconds = FMath::Max(0.0f, Entry.StartTime);
		return Envelope;
	}

	FWaveformLaneEnvelope MakeCardLaneEnvelope(const FCardAction& Action, int32 EntryIndex)
	{
		FWaveformLaneEnvelope Envelope = MakeLaneEnvelope(Action.Sounds, EntryIndex, Action.Sounds.IsMode<FSoundContainerMode_Selector>());
		if (!IsKnobApplied(Action, EKnob::Stop))
		{
			Envelope.EndSeconds = -1.0f;
			Envelope.bHasWindowEnd = false;
		}

		if (!IsKnobApplied(Action, EKnob::Decay))
		{
			Envelope.FadeOutSeconds = 0.0f;
			Envelope.bHasFadeOut = false;
		}

		Envelope.bPlaysBeforeStart = Action.Consumer.PlaysBeforeStart && Action.Consumer.PlaysBeforeStart(Action.Action);
		return Envelope;
	}

	TOptional<float> ParseKnobValue(const FKnobSpec& Spec, const FText& Text)
	{
		FString Input = Text.ToString().TrimStartAndEnd();
		if (Spec.BypassEnd != EKnobBypassEnd::None && Input.Equals(Spec.BypassText.ToString(), ESearchCase::IgnoreCase))
		{
			return 0.0f;
		}

		const FString Units = Spec.Units.ToString();
		if (!Units.IsEmpty() && Input.EndsWith(Units, ESearchCase::IgnoreCase))
		{
			Input.LeftChopInline(Units.Len());
			Input.TrimEndInline();
		}

		// The current culture's format, as FormatKnobValue writes it, then the invariant one, so a point typed in a comma
		// culture still reads as a decimal point.
		const FDecimalNumberFormattingRules& CultureRules = FInternationalization::Get().GetCurrentCulture()->GetDecimalNumberFormattingRules();
		float Value = 0.0f;
		if (Input.IsEmpty()
			|| !(PlayActionCardModelPrivate::TryParseWholeNumber(Input, CultureRules, Value)
				|| PlayActionCardModelPrivate::TryParseWholeNumber(Input, FastDecimalFormat::GetCultureAgnosticFormattingRules(), Value)))
		{
			return { };
		}

		return Value;
	}

	float ReadKnobValue(const FSoundContainer& Sounds, const FKnobTarget& Target)
	{
		const PlayActionCardModelPrivate::FKnobField& Field = PlayActionCardModelPrivate::GetKnobField(Target.Knob);
		if (Target.EntryIndex == INDEX_NONE)
		{
			const FSoundContainerPlaybackMetadata* Shared = Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>();
			return Field.Shared && Shared ? Shared->*Field.Shared : GetKnobDefaultValue(Target.Knob);
		}

		const FSoundContainerEntryPlaybackMetadata* Entry = Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(Target.EntryIndex);
		return Entry ? Entry->*Field.Entry : GetKnobDefaultValue(Target.Knob);
	}

	ESoundDrop ResolveSoundDrop(const FCardAction& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly)
	{
		if (bIsReadOnly)
		{
			return ESoundDrop::None;
		}

		if (Action.Sounds.IsMode<FSoundContainerMode_Sound>())
		{
			// Several waves would make a selector whose first entry keeps the binding, where the card no longer shows it.
			if (IsSoundBound(Action))
			{
				return ESoundDrop::None;
			}

			if (Assets.Num() == 1)
			{
				return IsPlayableSoundAsset(Assets[0]) ? ESoundDrop::SetSound : ESoundDrop::None;
			}
		}

		return FindWavesToAdd(Action, Assets).IsEmpty() ? ESoundDrop::None : ESoundDrop::AddWaves;
	}

	ESoundKind ResolveSoundKind(const USoundWave* Sound)
	{
		if (!Sound)
		{
			return ESoundKind::None;
		}

		return Sound->GetClass() == USoundWave::StaticClass() ? ESoundKind::Wave : ESoundKind::Other;
	}

	void ScaleEntryTimeValues(const FCardAction& Action, FSoundContainer& Sounds, const int32 EntryIndex, const float OldSeconds, const float NewSeconds)
	{
		if (!(OldSeconds > 0.0f) || !(NewSeconds > 0.0f) || OldSeconds == NewSeconds || !Sounds.SoundData.IsValidIndex(EntryIndex))
		{
			return;
		}

		const float Ratio = NewSeconds / OldSeconds;
		for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
		{
			const FKnobTarget Target{ .Knob = Knob, .EntryIndex = EntryIndex };
			if (!IsKnobBound(Action, Target))
			{
				WriteKnobValue(Sounds, Target, ReadKnobValue(Sounds, Target) * Ratio);
			}
		}
	}

	bool CanPlaySound(const USoundWave* Sound)
	{
		return !Sound || ResolveSoundKind(Sound) == ESoundKind::Wave || Sound->IsA<UMetaSoundSource>();
	}

	void ApplySound(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, USoundWave* Sound)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer || !Consumer->Rules)
		{
			return;
		}

		// A clear empties the one entry rather than removing it, so a binding on it keeps an entry to drive, and the entry
		// keeps the values it played with.
		FSoundContainerEntry Entry = Sounds->SoundData.IsEmpty() ? FSoundContainerEntry() : Sounds->SoundData[0];
		const USoundWave* OldWave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
		Entry.SoundWave = Sound;
		Sounds->Mode.InitializeAs<FSoundContainerMode_Sound>();
		Sounds->SoundData = { MoveTemp(Entry) };
		Sounds->Conform(*Consumer->Rules);

		// A wave in place of a wave keeps the window, fades and release where they were in it.
		const bool bIsWaveForWave = OldWave && Sound && ResolveSoundKind(OldWave) == ESoundKind::Wave && ResolveSoundKind(Sound) == ESoundKind::Wave;
		if (bIsWaveForWave)
		{
			const FCardAction CardAction(Action, ActionStruct, *Sounds, *Consumer);
			ScaleEntryTimeValues(CardAction, *Sounds, 0, OldWave->Duration, Sound->Duration);
		}
		if (Sound)
		{
			// As the action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and pruning
			// against a partial set would drop entries it still exposes.
			Sound->InitResources();
		}
		if (Consumer->RemoveStaleParameters)
		{
			Consumer->RemoveStaleParameters(Action);
		}
	}

	void ConformSounds(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer || !Consumer->Rules)
		{
			return;
		}
		Sounds->Conform(*Consumer->Rules);

		// As the action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized.
		const FCardAction CardAction(Action, ActionStruct, *Sounds, *Consumer);
		USoundWave* Sound = LoadSound(CardAction);
		if (Sound)
		{
			Sound->InitResources();
		}

		// A sound that is set but fails to load, or that a binding supplies, reports no parameters here, and pruning against
		// it would drop every authored one.
		const bool bIsSoundMode = Sounds->IsMode<FSoundContainerMode_Sound>();
		const bool bFailedToLoad = !Sound && bIsSoundMode && !Sounds->SoundData.IsEmpty() && !Sounds->SoundData[0].SoundWave.IsNull();
		if (!bFailedToLoad && !IsSoundBound(CardAction) && Consumer->RemoveStaleParameters)
		{
			Consumer->RemoveStaleParameters(Action);
		}
	}

	void WriteKnobValue(FSoundContainer& Sounds, const FKnobTarget& Target, float Value)
	{
		const PlayActionCardModelPrivate::FKnobField& Field = PlayActionCardModelPrivate::GetKnobField(Target.Knob);
		const float FieldValue = PlayActionCardModelPrivate::ClampToField(Target.Knob, Value);

		if (Target.EntryIndex == INDEX_NONE)
		{
			if (!Field.Shared)
			{
				return;
			}

			if (!Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>())
			{
				Sounds.ContainerMetadata.InitializeAs<FSoundContainerPlaybackMetadata>();
			}
			Sounds.ContainerMetadata.GetMutable<FSoundContainerPlaybackMetadata>().*Field.Shared = FieldValue;
			return;
		}

		// Sound mode keeps one entry, which a clear empties rather than removes, so its first value may need it made.
		if (Target.EntryIndex == 0 && Sounds.SoundData.IsEmpty() && Sounds.IsMode<FSoundContainerMode_Sound>())
		{
			Sounds.SoundData.AddDefaulted();
		}

		if (!Sounds.SoundData.IsValidIndex(Target.EntryIndex))
		{
			return;
		}

		TInstancedStruct<FSoundContainerEntryMetadataBase>& Metadata = Sounds.SoundData[Target.EntryIndex].Metadata;
		if (!Metadata.GetPtr<FSoundContainerEntryPlaybackMetadata>())
		{
			Metadata.InitializeAs<FSoundContainerEntryPlaybackMetadata>();
		}
		Metadata.GetMutable<FSoundContainerEntryPlaybackMetadata>().*Field.Entry = FieldValue;
	}
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	namespace PlayActionEventViewCustomizationPrivate
	{
		// The binding driving the sound, which only Sound mode plays.
		FName GetBoundSoundParameter(const FActionEventViewContext& Context)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && Action->Sounds.IsMode<FSoundContainerMode_Sound>() ? PlayActionCardModel::FindBoundParameter(*Action, PlayActionCardModel::GetSoundPropertyPath(*Action)) : NAME_None;
		}
	} // namespace PlayActionEventViewCustomizationPrivate

	TSharedRef<ISubsonicActionEventViewCustomization> FPlayActionEventViewCustomization::MakeInstance()
	{
		return MakeShared<FPlayActionEventViewCustomization>();
	}

	FReply FPlayActionEventViewCustomization::AcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		return SSubsonicPlayActionCard::DropSounds(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildBody(const FActionEventViewContext& Context)
	{
		return SNew(SSubsonicPlayActionCard)
			.Context(Context);
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildCollapsedSummary(const FActionEventViewContext& Context)
	{
		return SNew(SSubsonicPlayActionCardSummary)
			.Context(Context);
	}

	TSharedRef<SWidget> FPlayActionEventViewCustomization::BuildRowExtension(const FActionEventViewContext& Context)
	{
		using namespace PlayActionEventViewCustomizationPrivate;

		// Continues the header's sentence, "Play Source <name>", in the style of its words.
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("SoundLeadIn", "with"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSubsonicPlayActionSourceButton)
				.Context(Context)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([Context]()
				{
					return GetBoundSoundParameter(Context).IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.Text_Lambda([Context]()
				{
					return FText::Format(LOCTEXT("SoundDrivenByParameter", "driven by {0}"), FText::FromName(GetBoundSoundParameter(Context)));
				})
			];
	}

	TOptional<EItemDropZone> FPlayActionEventViewCustomization::CanAcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) const
	{
		if (!SSubsonicPlayActionCard::CanAcceptSoundDrop(DragDropEvent, Context))
		{
			return { };
		}

		return EItemDropZone::OntoItem;
	}

	bool FPlayActionEventViewCustomization::HasBody(const FActionEventViewContext& Context) const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		return Action && PlayActionCardModel::HasCard(*Action);
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
