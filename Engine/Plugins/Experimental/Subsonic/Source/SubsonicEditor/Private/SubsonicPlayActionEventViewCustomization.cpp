// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicPlayActionEventViewCustomization.h"

#include "Algo/AnyOf.h"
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
			float FSoundContainerPlaybackData::* Shared = nullptr;
			float FSoundContainerEntryPlaybackData::* Entry = nullptr;
			FName FieldName;
		};

		const FKnobField& GetKnobField(EKnob Knob)
		{
			static const FKnobField Fields[] =
			{
				{ &FSoundContainerPlaybackData::Volume, &FSoundContainerEntryPlaybackData::Volume, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, Volume) },
				{ &FSoundContainerPlaybackData::PitchShift, &FSoundContainerEntryPlaybackData::PitchShift, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, PitchShift) },
				{ &FSoundContainerPlaybackData::LowpassCutoff, &FSoundContainerEntryPlaybackData::LowpassCutoff, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, LowpassCutoff) },
				{ &FSoundContainerPlaybackData::HighpassCutoff, &FSoundContainerEntryPlaybackData::HighpassCutoff, GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, HighpassCutoff) },
				{ nullptr, &FSoundContainerEntryPlaybackData::AttackTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, AttackTime) },
				{ nullptr, &FSoundContainerEntryPlaybackData::DecayTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, DecayTime) },
				{ nullptr, &FSoundContainerEntryPlaybackData::ReleaseTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, ReleaseTime) },
				{ nullptr, &FSoundContainerEntryPlaybackData::StartTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, StartTime) },
				{ nullptr, &FSoundContainerEntryPlaybackData::StopTime, GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, StopTime) }
			};
			static_assert(UE_ARRAY_COUNT(Fields) == static_cast<int32>(EKnob::Stop) + 1, "Fields are indexed by EKnob");

			return Fields[static_cast<int32>(Knob)];
		}

		// Where a knob's randomizing lives, beside its value (see FKnobField): how far, which alone randomizes a play, and the
		// editor-only toggle that keeps a zero offset shown, in the container's shared values for a level knob and in each
		// entry's values for every knob. Both structs name them the same way.
		struct FKnobRandomField
		{
			bool FSoundContainerPlaybackData::* SharedFlag = nullptr;
			float FSoundContainerPlaybackData::* SharedOffset = nullptr;
			bool FSoundContainerEntryPlaybackData::* EntryFlag = nullptr;
			float FSoundContainerEntryPlaybackData::* EntryOffset = nullptr;
		};

		const FKnobRandomField& GetKnobRandomField(EKnob Knob)
		{
			using FShared = FSoundContainerPlaybackData;
			using FEntry = FSoundContainerEntryPlaybackData;
			static const FKnobRandomField Fields[] =
			{
				{ &FShared::bRandomizeVolume, &FShared::VolumeRandomOffset, &FEntry::bRandomizeVolume, &FEntry::VolumeRandomOffset },
				{ &FShared::bRandomizePitchShift, &FShared::PitchShiftRandomOffset, &FEntry::bRandomizePitchShift, &FEntry::PitchShiftRandomOffset },
				{ &FShared::bRandomizeLowpassCutoff, &FShared::LowpassCutoffRandomOffset, &FEntry::bRandomizeLowpassCutoff, &FEntry::LowpassCutoffRandomOffset },
				{ &FShared::bRandomizeHighpassCutoff, &FShared::HighpassCutoffRandomOffset, &FEntry::bRandomizeHighpassCutoff, &FEntry::HighpassCutoffRandomOffset },
				{ nullptr, nullptr, &FEntry::bRandomizeAttackTime, &FEntry::AttackTimeRandomOffset },
				{ nullptr, nullptr, &FEntry::bRandomizeDecayTime, &FEntry::DecayTimeRandomOffset },
				{ nullptr, nullptr, &FEntry::bRandomizeReleaseTime, &FEntry::ReleaseTimeRandomOffset },
				{ nullptr, nullptr, &FEntry::bRandomizeStartTime, &FEntry::StartTimeRandomOffset },
				{ nullptr, nullptr, &FEntry::bRandomizeStopTime, &FEntry::StopTimeRandomOffset }
			};
			static_assert(UE_ARRAY_COUNT(Fields) == static_cast<int32>(EKnob::Stop) + 1, "Fields are indexed by EKnob");

			return Fields[static_cast<int32>(Knob)];
		}

		// The binding path of FieldName in the container's shared values, or with an EntryIndex, in that entry's values:
		// "Sounds.ContainerData.Volume", "Sounds.SoundData[2].EntryData.AttackTime".
		FName MakeValuePath(FName ContainerPath, int32 EntryIndex, FName FieldName)
		{
			TStringBuilder<160> Path;
			Path << ContainerPath << TEXT('.');
			if (EntryIndex == INDEX_NONE)
			{
				Path << GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerData);
			}
			else
			{
				Path << GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData) << TEXT('[') << EntryIndex << TEXT("].")
					<< GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, EntryData);
			}
			Path << TEXT('.') << FieldName;
			return FName(Path);
		}

		// The shared values, made at their defaults first if the container has none.
		FSoundContainerPlaybackData& FindOrMakeSharedValues(FSoundContainer& Sounds)
		{
			if (!Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>())
			{
				Sounds.ContainerData.InitializeAs<FSoundContainerPlaybackData>();
			}
			return Sounds.ContainerData.GetMutable<FSoundContainerPlaybackData>();
		}

		// The values of the entry at EntryIndex, made at their defaults first if it has none. Sound mode keeps one entry, which
		// a clear empties rather than removes, so its first value may need the entry made too. Null for any other entry the
		// container does not hold.
		FSoundContainerEntryPlaybackData* FindOrMakeEntryValues(FSoundContainer& Sounds, int32 EntryIndex)
		{
			if (EntryIndex == 0 && Sounds.SoundData.IsEmpty() && Sounds.IsMode<FSoundContainerMode_Sound>())
			{
				Sounds.SoundData.AddDefaulted();
			}

			if (!Sounds.SoundData.IsValidIndex(EntryIndex))
			{
				return nullptr;
			}

			TInstancedStruct<FSoundContainerEntryDataBase>& EntryData = Sounds.SoundData[EntryIndex].EntryData;
			if (!EntryData.GetPtr<FSoundContainerEntryPlaybackData>())
			{
				EntryData.InitializeAs<FSoundContainerEntryPlaybackData>();
			}
			return &EntryData.GetMutable<FSoundContainerEntryPlaybackData>();
		}

		// Spec without its bypass end, so the top of a low-pass arc maps to its highest cutoff rather than to off, for a span
		// that reaches it.
		FKnobSpec WithoutBypass(const FKnobSpec& Spec)
		{
			FKnobSpec Unbypassed = Spec;
			Unbypassed.BypassEnd = EKnobBypassEnd::None;
			return Unbypassed;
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

		// Whether a play of Sounds applies ValueName, a member of FSoundContainerEntryPlaybackData: a loop plays
		// the whole wave, so it never reaches its window's end, or the fade out to it.
		bool AppliesEntryValue(const FSoundContainer& Sounds, const FName ValueName)
		{
			return Sounds.PlaybackMode != ESubsonicPlaybackMode::Loop
				|| (ValueName != GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, StopTime)
					&& ValueName != GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, DecayTime));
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
		: Action(&InPlay)
		, ActionStruct(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct())
		, Sounds(InPlay.Context.Sounds)
		, Consumer(FSubsonicEventAction_GeneratorSourcePlay::GetSoundContainerConsumer())
	{
	}

	FCardAction::FCardAction(const Core::FSubsonicEventActionBase& InAction, const UScriptStruct& InActionStruct, const FSoundContainer& InSounds, const FSoundContainerConsumer& InConsumer)
		: Action(&InAction)
		, ActionStruct(&InActionStruct)
		, Sounds(InSounds)
		, Consumer(InConsumer)
	{
	}

	FCardAction::FCardAction(const FSoundContainer& InSounds)
		: Sounds(InSounds)
		, Consumer(GetConsumerWithoutAction())
	{
	}

	const FSoundContainerConsumer& GetConsumerWithoutAction()
	{
		static const FSoundContainerConsumer Consumer
		{
			.ContainerPath = NAME_None,
			.Rules = &FGeneratorSourcePlayContext::GetSoundRules()
		};
		return Consumer;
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
	float ArcPositionToKnobRandomOffset(const FKnobSpec& Spec, float Value, float UpperArcPosition)
	{
		const float Upper = ArcPositionToKnobValue(PlayActionCardModelPrivate::WithoutBypass(Spec), UpperArcPosition);
		return FMath::Max(0.0f, Upper - FMath::Clamp(Value, Spec.MinValue, Spec.MaxValue));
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

	bool CanRandomizeKnob(const FKnobTarget& Target)
	{
		const PlayActionCardModelPrivate::FKnobRandomField& Field = PlayActionCardModelPrivate::GetKnobRandomField(Target.Knob);
		return Target.EntryIndex == INDEX_NONE ? Field.SharedFlag != nullptr : Field.EntryFlag != nullptr;
	}

	bool CanSelectWave(const FCardAction& Action, const USoundWave& Wave)
	{
		const FSoundContainerRules* Rules = Action.Consumer.Rules;
		return !Rules || !Rules->CanSelect || Rules->CanSelect(Wave);
	}

	float ClampKnobToBounds(const FKnobSpec& Spec, float Value)
	{
		return IsKnobBypassed(Spec, Value) ? 0.0f : FMath::Clamp(Value, Spec.MinValue, Spec.MaxValue);
	}

	float ClampKnobRandomOffset(const FKnobSpec& Spec, float Offset)
	{
		return FMath::Clamp(Offset, 0.0f, FMath::Max(0.0f, Spec.MaxValue - Spec.MinValue));
	}

	float ClampKnobValue(const FKnobSpec& Spec, float Value)
	{
		const float FieldValue = PlayActionCardModelPrivate::ClampToField(Spec.Knob, Value);
		return IsTimeKnob(Spec.Knob) ? FMath::Min(FieldValue, Spec.MaxValue) : FieldValue;
	}

	float ClampKnobToWindow(const FKnobSpec& Spec, const FSoundContainerEntryPlaybackData& Entry, float Value)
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

	FSoundContainerEntryPlaybackData GetEditableEntryTimes(const FCardAction& Action, const int32 EntryIndex)
	{
		const FSoundContainerEntryPlaybackData* Entry = Action.Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(EntryIndex);
		FSoundContainerEntryPlaybackData Times = Entry ? *Entry : FSoundContainerEntryPlaybackData();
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

	FText FormatKnobRandomOffset(const FKnobSpec& Spec, float Offset)
	{
		const int32 FractionalDigits = PlayActionCardModelPrivate::GetFractionalDigits(Spec);
		const FNumberFormattingOptions Format = FNumberFormattingOptions()
			.SetUseGrouping(false)
			.SetMinimumFractionalDigits(FractionalDigits)
			.SetMaximumFractionalDigits(FractionalDigits);

		return FText::Format(LOCTEXT("KnobRandomOffset", "\u00B1{0} {1}"), FText::AsNumber(FMath::Max(0.0f, Offset), &Format), Spec.Units);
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
		return FSoundContainerEntryPlaybackData().*PlayActionCardModelPrivate::GetKnobField(Knob).Entry;
	}

	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle)
	{
		constexpr EKnob Knobs[] = { EKnob::Attack, EKnob::Decay, EKnob::Volume, EKnob::Start, EKnob::Stop };
		static_assert(UE_ARRAY_COUNT(Knobs) == static_cast<int32>(EWaveformLaneHandle::WindowEnd) + 1, "Knobs are indexed by EWaveformLaneHandle");

		return Knobs[static_cast<int32>(Handle)];
	}

	FName GetKnobPropertyPath(FName ContainerPath, const FKnobTarget& Target)
	{
		return PlayActionCardModelPrivate::MakeValuePath(ContainerPath, Target.EntryIndex, PlayActionCardModelPrivate::GetKnobField(Target.Knob).FieldName);
	}

	FName GetKnobPropertyPath(const FKnobTarget& Target)
	{
		static const FName ContainerPath = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundsPropertyPath();
		return GetKnobPropertyPath(ContainerPath, Target);
	}

	const FProperty* GetKnobProperty(const FKnobTarget& Target)
	{
		const UScriptStruct* DataStruct = Target.EntryIndex == INDEX_NONE ? FSoundContainerPlaybackData::StaticStruct() : FSoundContainerEntryPlaybackData::StaticStruct();
		return DataStruct->FindPropertyByName(PlayActionCardModelPrivate::GetKnobField(Target.Knob).FieldName);
	}

	TOptional<FVector2f> GetKnobRandomArcSpan(const FKnobSpec& Spec, float Value, float Offset)
	{
		// If the filter is bypassed, then a play leaves it so, and there is no span to show.
		if (!(Offset > 0.0f) || IsKnobBypassed(Spec, Value))
		{
			return { };
		}

		const FKnobSpec Unbypassed = PlayActionCardModelPrivate::WithoutBypass(Spec);
		const float Low = KnobValueToArcPosition(Unbypassed, Value - Offset);
		const float High = KnobValueToArcPosition(Unbypassed, Value + Offset);
		return High > Low ? FVector2f(Low, High) : TOptional<FVector2f>();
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
		if (EntryIndex != INDEX_NONE)
		{
			return GetWaveTimeLimit(GetEntryWave(Action, EntryIndex));
		}

		float LongestSeconds = 0.0f;
		for (const USoundWave* Wave : GetCardWaves(Action))
		{
			LongestSeconds = FMath::Max(LongestSeconds, Wave->Duration);
		}
		return LongestSeconds > 0.0f ? LongestSeconds : PlayActionCardModelPrivate::DefaultTimeLimitSeconds;
	}

	float GetWaveTimeLimit(const USoundWave* Wave)
	{
		return Wave && Wave->Duration > 0.0f ? Wave->Duration : PlayActionCardModelPrivate::DefaultTimeLimitSeconds;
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
		if (!Action.Action)
		{
			return NAME_None;
		}

		// The path, then each that holds it up to the container: "A.B[2].C" is held by "A.B[2]", "A.B" and "A". Execute
		// resolves the container itself, so a binding on what holds the container never reaches a play.
		const FName SoundsPath = Action.Consumer.ContainerPath;
		TStringBuilder<256> Path;
		PropertyPath.ToString(Path);
		FStringView Remaining = Path.ToView();
		while (!Remaining.IsEmpty())
		{
			const FName Candidate(Remaining);
			const FName Parameter = Action.Action->GetBoundParameterForProperty(Candidate);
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
			&& PlayActionCardModelPrivate::AppliesEntryValue(Action.Sounds, PlayActionCardModelPrivate::GetKnobField(Knob).FieldName);
	}

	TOptional<ESubsonicPlaybackMode> GetPlaybackMode(const FCardAction& Action)
	{
		// Only a loaded sound, so it can be asked per frame.
		const bool bIsSoundMode = Action.Sounds.IsMode<FSoundContainerMode_Sound>();
		const USoundWave* Sound = bIsSoundMode && !Action.Sounds.SoundData.IsEmpty() ? Action.Sounds.SoundData[0].SoundWave.Get() : nullptr;
		if (Sound && Sound->IsA<UMetaSoundSource>())
		{
			return { };
		}

		return Action.Sounds.PlaybackMode;
	}

	bool WritePlaybackMode(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const ESubsonicPlaybackMode Mode)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds)
		{
			return false;
		}

		Sounds->PlaybackMode = Mode;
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

	bool IsContainerBound(const FCardAction& Action)
	{
		return Action.Action && SoundContainer::IsContainerBound(*Action.Action, Action.Consumer.ContainerPath);
	}

	bool IsEntryBound(const FCardAction& Action, int32 EntryIndex)
	{
		if (!Action.Action)
		{
			return false;
		}

		// The entry's own path, "<Container>.SoundData[N]", or one under it, such as its wave's or a value's.
		const FString EntryPath = SoundContainer::MakeEntryPropertyPath(Action.Consumer.ContainerPath, EntryIndex).ToString();
		const FString EntryPathPrefix = EntryPath + TEXT(".");
		for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.Action->GetBindings())
		{
			for (const FName& Path : Binding.Value.Properties)
			{
				const FString PathString = Path.ToString();
				if (PathString.Equals(EntryPath, ESearchCase::CaseSensitive) || PathString.StartsWith(EntryPathPrefix, ESearchCase::CaseSensitive))
				{
					return true;
				}
			}
		}
		return false;
	}

	FName FindSoundsParameter(const FCardAction& Action)
	{
		if (!Action.Action)
		{
			return NAME_None;
		}

		// If the whole container is bound, then its parameter is named over any leftover binding on a wave, since a play
		// resolves the container's.
		const FName ContainerParameter = Action.Action->GetBoundParameterForProperty(Action.Consumer.ContainerPath);
		if (!ContainerParameter.IsNone() || !Action.Sounds.IsMode<FSoundContainerMode_Sound>())
		{
			return ContainerParameter;
		}

		return FindBoundParameter(Action, GetSoundPropertyPath(Action));
	}

	bool IsKnobHeldAtDefault(const FCardAction& Action, const FKnobTarget& Target)
	{
		return Target.EntryIndex != INDEX_NONE && Action.Action
			&& !Action.Action->GetBoundParameterForProperty(SoundContainer::MakeWavePropertyPath(Action.Consumer.ContainerPath, Target.EntryIndex)).IsNone();
	}

	bool IsKnobRandomized(const FSoundContainer& Sounds, const FKnobTarget& Target)
	{
		const PlayActionCardModelPrivate::FKnobRandomField& Field = PlayActionCardModelPrivate::GetKnobRandomField(Target.Knob);
		if (Target.EntryIndex == INDEX_NONE)
		{
			const FSoundContainerPlaybackData* Shared = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			return Field.SharedFlag && Shared && (Shared->*Field.SharedFlag || Shared->*Field.SharedOffset > 0.0f);
		}

		const FSoundContainerEntryPlaybackData* Entry = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(Target.EntryIndex);
		return Entry && (Entry->*Field.EntryFlag || Entry->*Field.EntryOffset > 0.0f);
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
		const FSoundContainerPlaybackData* SharedValues = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
		const FSoundContainerEntryPlaybackData* EntryValues = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(EntryIndex);
		const FSoundContainerPlaybackData Shared = SharedValues ? *SharedValues : FSoundContainerPlaybackData();
		const FSoundContainerEntryPlaybackData Entry = EntryValues ? *EntryValues : FSoundContainerEntryPlaybackData();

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

		Envelope.bPlaysBeforeStart = Action.Sounds.PlaybackMode == ESubsonicPlaybackMode::Loop;
		return Envelope;
	}

	TOptional<float> ParseKnobRandomOffset(const FKnobSpec& Spec, const FText& Text)
	{
		// If the text starts with the sign the readout shows, or a plus typed in its place, then the sign comes off first, since
		// the number reader takes neither. A minus stays for the reader, and the size is the offset.
		FString Input = Text.ToString().TrimStartAndEnd();
		if (Input.StartsWith(TEXT("\u00B1")) || Input.StartsWith(TEXT("+")))
		{
			Input.RightChopInline(1);
		}

		const TOptional<float> Value = ParseKnobValue(PlayActionCardModelPrivate::WithoutBypass(Spec), FText::FromString(Input));
		return Value.IsSet() ? FMath::Abs(*Value) : TOptional<float>();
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

	float ReadKnobRandomOffset(const FSoundContainer& Sounds, const FKnobTarget& Target)
	{
		const PlayActionCardModelPrivate::FKnobRandomField& Field = PlayActionCardModelPrivate::GetKnobRandomField(Target.Knob);
		if (Target.EntryIndex == INDEX_NONE)
		{
			const FSoundContainerPlaybackData* Shared = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			return Field.SharedOffset && Shared ? Shared->*Field.SharedOffset : 0.0f;
		}

		const FSoundContainerEntryPlaybackData* Entry = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(Target.EntryIndex);
		return Entry ? Entry->*Field.EntryOffset : 0.0f;
	}

	float ReadKnobValue(const FSoundContainer& Sounds, const FKnobTarget& Target)
	{
		const PlayActionCardModelPrivate::FKnobField& Field = PlayActionCardModelPrivate::GetKnobField(Target.Knob);
		if (Target.EntryIndex == INDEX_NONE)
		{
			const FSoundContainerPlaybackData* Shared = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			return Field.Shared && Shared ? Shared->*Field.Shared : GetKnobDefaultValue(Target.Knob);
		}

		const FSoundContainerEntryPlaybackData* Entry = Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(Target.EntryIndex);
		return Entry ? Entry->*Field.Entry : GetKnobDefaultValue(Target.Knob);
	}

	ESoundDrop ResolveSoundDrop(const FCardAction& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly)
	{
		// If a binding drives the whole container, then a drop adds nothing, since the binding supplies every entry.
		if (bIsReadOnly || IsContainerBound(Action))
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

		// If a value is zero, then it stays so without a write, since scaling leaves it there, so an entry without playback
		// values of its own gains none.
		const float Ratio = NewSeconds / OldSeconds;
		for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
		{
			const FKnobTarget Target{ .Knob = Knob, .EntryIndex = EntryIndex };
			const float Value = ReadKnobValue(Sounds, Target);
			if (Value != 0.0f && !IsKnobBound(Action, Target))
			{
				WriteKnobValue(Sounds, Target, Value * Ratio);
			}

			// The random offset keeps its share of the wave too, so the span a play picks within covers the same part of the new
			// wave.
			const float Offset = ReadKnobRandomOffset(Sounds, Target);
			if (Offset != 0.0f)
			{
				WriteKnobRandomOffset(Sounds, Target, Offset * Ratio);
			}
		}
	}

	bool CanPlaySound(const USoundWave* Sound)
	{
		return !Sound || ResolveSoundKind(Sound) == ESoundKind::Wave || Sound->IsA<UMetaSoundSource>();
	}

	namespace PlayActionCardModelPrivate
	{
		// Makes Sound the one sound of Sounds in Sound mode, under the rules of Action's consumer. Action is the card action of
		// Sounds, whose bindings keep the values they drive.
		void SetOnlySound(const FCardAction& Action, FSoundContainer& Sounds, USoundWave* Sound)
		{
			// A clear empties the one entry rather than removing it, so a binding on it keeps an entry to drive, and the entry
			// keeps the values it played with.
			FSoundContainerEntry Entry = Sounds.SoundData.IsEmpty() ? FSoundContainerEntry() : Sounds.SoundData[0];
			const USoundWave* OldWave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
			Entry.SoundWave = Sound;
			Sounds.Mode.InitializeAs<FSoundContainerMode_Sound>();
			Sounds.SoundData = { MoveTemp(Entry) };
			Sounds.Conform(*Action.Consumer.Rules);

			// A wave in place of a wave, or of no sound, keeps the window, fades and release where they were on the knobs, which
			// span the old wave, or with no sound the default limit (see GetWaveTimeLimit).
			if (Sound && ResolveSoundKind(Sound) == ESoundKind::Wave && (!OldWave || ResolveSoundKind(OldWave) == ESoundKind::Wave))
			{
				ScaleEntryTimeValues(Action, Sounds, 0, GetWaveTimeLimit(OldWave), Sound->Duration);
			}
		}
	} // namespace PlayActionCardModelPrivate

	void ApplySound(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, USoundWave* Sound)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer || !Consumer->Rules)
		{
			return;
		}

		PlayActionCardModelPrivate::SetOnlySound(FCardAction(Action, ActionStruct, *Sounds, *Consumer), *Sounds, Sound);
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

	void ApplySound(FSoundContainer& Sounds, USoundWave* Sound)
	{
		PlayActionCardModelPrivate::SetOnlySound(FCardAction(Sounds), Sounds, Sound);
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

	void SwitchMode(const FCardAction& Action, FSoundContainer& Sounds, const UScriptStruct& ModeType)
	{
		const FSoundContainerRules* Rules = Action.Consumer.Rules;
		if (!Rules)
		{
			return;
		}

		const bool bWasSoundMode = Sounds.IsMode<FSoundContainerMode_Sound>();
		if (Sounds.Mode.GetScriptStruct() != &ModeType)
		{
			TInstancedStruct<FSoundContainerMode> NewMode;
			NewMode.InitializeAsScriptStruct(&ModeType);
			Sounds.SetMode(MoveTemp(NewMode), *Rules);
		}
		else
		{
			Sounds.Conform(*Rules);
		}

		// Sound mode's entry is left empty by a clear, and conforming empties a MetaSound in place; either would stay first in
		// the selector as a row that never plays.
		TArray<FSoundContainerEntry>& Entries = Sounds.SoundData;
		if (bWasSoundMode && Sounds.IsMode<FSoundContainerMode_Selector>() && Entries.Num() == 1 && Entries[0].SoundWave.IsNull()
			&& !IsEntryBound(Action, 0))
		{
			Entries.Reset();
		}
	}

	void WriteEntryWave(const FCardAction& Action, FSoundContainer& Sounds, int32 Index, USoundWave* Wave)
	{
		if (!Sounds.SoundData.IsValidIndex(Index))
		{
			return;
		}

		FSoundContainerEntry& Entry = Sounds.SoundData[Index];
		const USoundWave* OldWave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
		Entry.SoundWave = Wave;

		// The new wave keeps the window, fades and release where they were on the knobs, over the old wave or, for an entry with
		// none, the default limit.
		if (Wave && ResolveSoundKind(Wave) == ESoundKind::Wave && (!OldWave || ResolveSoundKind(OldWave) == ESoundKind::Wave))
		{
			ScaleEntryTimeValues(Action, Sounds, Index, GetWaveTimeLimit(OldWave), Wave->Duration);
		}
	}

	bool ParseEntryBindingPath(FName ContainerPath, FName Path, int32& OutEntryIndex, FString& OutRest)
	{
		const FString Prefix = FString::Printf(TEXT("%s.%s["), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString());

		const FString PathString = Path.ToString();
		if (!PathString.StartsWith(Prefix, ESearchCase::CaseSensitive))
		{
			return false;
		}

		const int32 CloseIndex = PathString.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Prefix.Len());
		const FString Digits = CloseIndex == INDEX_NONE ? FString() : PathString.Mid(Prefix.Len(), CloseIndex - Prefix.Len());
		if (Digits.IsEmpty() || !Digits.IsNumeric())
		{
			return false;
		}

		OutEntryIndex = FCString::Atoi(*Digits);
		OutRest = PathString.RightChop(CloseIndex + 1);
		return true;
	}

	TArray<USoundWave*> FindNewWaves(const FCardAction& Action, TConstArrayView<USoundWave*> Waves)
	{
		TArray<USoundWave*> NewWaves;
		for (USoundWave* Wave : Waves)
		{
			// By the loaded object too, which a redirect from a renamed asset leads to where the stored path does not.
			const bool bIsHeld = Algo::AnyOf(Action.Sounds.SoundData, [Wave](const FSoundContainerEntry& Entry)
			{
				return Entry.SoundWave.Get() == Wave || Entry.SoundWave.ToSoftObjectPath() == FSoftObjectPath(Wave);
			});
			if (ResolveSoundKind(Wave) == ESoundKind::Wave && !bIsHeld && !NewWaves.Contains(Wave))
			{
				NewWaves.Add(Wave);
			}
		}
		return NewWaves;
	}

	void AddWaves(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, TConstArrayView<USoundWave*> NewWaves)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer || !Consumer->Rules)
		{
			return;
		}

		const UScriptStruct* SelectorType = Sounds->IsMode<FSoundContainerMode_Selector>()
			? Sounds->Mode.GetScriptStruct()
			: FSoundContainerMode_Random::StaticStruct();
		SwitchSoundMode(Action, ActionStruct, *SelectorType);

		// An empty entry, which no play picks, takes a new wave before any is appended, keeping its values and any binding
		// on them. One whose wave a binding supplies keeps it.
		const FCardAction CardAction(Action, ActionStruct, *Sounds, *Consumer);
		TArray<FSoundContainerEntry>& Entries = Sounds->SoundData;
		const auto IsOpenEntry = [&CardAction, &Entries, Consumer](int32 Index)
		{
			const FName WavePath = SoundContainer::MakeWavePropertyPath(Consumer->ContainerPath, Index);
			const FName BoundParameter = FindBoundParameter(CardAction, WavePath);
			return Entries[Index].SoundWave.IsNull() && BoundParameter.IsNone();
		};
		int32 NextOpen = 0;
		for (USoundWave* Wave : NewWaves)
		{
			while (NextOpen < Entries.Num() && !IsOpenEntry(NextOpen))
			{
				++NextOpen;
			}

			// An empty entry's values stay where they were on its knobs, which spanned the default limit with no wave.
			if (NextOpen < Entries.Num())
			{
				WriteEntryWave(CardAction, *Sounds, NextOpen, Wave);
				++NextOpen;
			}
			else
			{
				Entries.AddDefaulted_GetRef().SoundWave = Wave;
			}
		}

		// Each new entry takes the playback values the action reads.
		Sounds->Conform(*Consumer->Rules);
	}

	void RemoveWave(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, int32 Index)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer || !Sounds->SoundData.IsValidIndex(Index))
		{
			return;
		}

		// A binding names its entry by index, so the removed entry's bindings go with it and each later entry's move down
		// with it, in index order, so a move never lands on a binding still to move.
		struct FEntryBinding
		{
			FName Parameter;
			FName Path;
			int32 EntryIndex = INDEX_NONE;
			FString Rest;
		};

		TArray<FEntryBinding> EntryBindings;
		for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.GetBindings())
		{
			for (const FName& Path : Binding.Value.Properties)
			{
				FEntryBinding EntryBinding{ .Parameter = Binding.Key, .Path = Path };
				if (ParseEntryBindingPath(Consumer->ContainerPath, Path, EntryBinding.EntryIndex, EntryBinding.Rest) && EntryBinding.EntryIndex >= Index)
				{
					EntryBindings.Add(MoveTemp(EntryBinding));
				}
			}
		}

		EntryBindings.Sort([](const FEntryBinding& A, const FEntryBinding& B)
		{
			return A.EntryIndex < B.EntryIndex;
		});

		for (const FEntryBinding& EntryBinding : EntryBindings)
		{
			Action.RemovePropertyBinding(EntryBinding.Path);
			if (EntryBinding.EntryIndex > Index)
			{
				const FString MovedPath = SoundContainer::MakeEntryPropertyPath(Consumer->ContainerPath, EntryBinding.EntryIndex - 1).ToString() + EntryBinding.Rest;
				Action.AddPropertyBinding(EntryBinding.Parameter, FName(*MovedPath));
			}
		}

		Sounds->SoundData.RemoveAt(Index);
	}

	void SwitchSoundMode(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const UScriptStruct& ModeType)
	{
		const FSoundContainerConsumer* Consumer = nullptr;
		FSoundContainer* Sounds = FindMutableCardSounds(Action, ActionStruct, Consumer);
		if (!Sounds || !Consumer)
		{
			return;
		}

		const FCardAction CardAction(Action, ActionStruct, *Sounds, *Consumer);
		SwitchMode(CardAction, *Sounds, ModeType);

		// So a MetaSound cleared on the way into Selector mode takes its graph inputs, and any assets they hold, with it.
		if (Consumer->RemoveStaleParameters)
		{
			Consumer->RemoveStaleParameters(Action);
		}
	}

	void WriteKnobRandomized(FSoundContainer& Sounds, const FKnobTarget& Target, bool bRandomize)
	{
		// If randomizing stops, then the offset goes back to zero too, since a play reads only the offset.
		const PlayActionCardModelPrivate::FKnobRandomField& Field = PlayActionCardModelPrivate::GetKnobRandomField(Target.Knob);
		if (Target.EntryIndex == INDEX_NONE)
		{
			if (Field.SharedFlag)
			{
				FSoundContainerPlaybackData& Shared = PlayActionCardModelPrivate::FindOrMakeSharedValues(Sounds);
				Shared.*Field.SharedFlag = bRandomize;
				if (!bRandomize)
				{
					Shared.*Field.SharedOffset = 0.0f;
				}
			}
		}
		else if (FSoundContainerEntryPlaybackData* Entry = PlayActionCardModelPrivate::FindOrMakeEntryValues(Sounds, Target.EntryIndex))
		{
			Entry->*Field.EntryFlag = bRandomize;
			if (!bRandomize)
			{
				Entry->*Field.EntryOffset = 0.0f;
			}
		}
	}

	void WriteKnobRandomOffset(FSoundContainer& Sounds, const FKnobTarget& Target, float Offset)
	{
		const PlayActionCardModelPrivate::FKnobRandomField& Field = PlayActionCardModelPrivate::GetKnobRandomField(Target.Knob);
		const float FieldOffset = FMath::Max(0.0f, Offset);
		if (Target.EntryIndex == INDEX_NONE)
		{
			if (Field.SharedOffset)
			{
				PlayActionCardModelPrivate::FindOrMakeSharedValues(Sounds).*Field.SharedOffset = FieldOffset;
			}
		}
		else if (FSoundContainerEntryPlaybackData* Entry = PlayActionCardModelPrivate::FindOrMakeEntryValues(Sounds, Target.EntryIndex))
		{
			Entry->*Field.EntryOffset = FieldOffset;
		}
	}

	void WriteKnobValue(FSoundContainer& Sounds, const FKnobTarget& Target, float Value)
	{
		const PlayActionCardModelPrivate::FKnobField& Field = PlayActionCardModelPrivate::GetKnobField(Target.Knob);
		const float FieldValue = PlayActionCardModelPrivate::ClampToField(Target.Knob, Value);
		if (Target.EntryIndex == INDEX_NONE)
		{
			if (Field.Shared)
			{
				PlayActionCardModelPrivate::FindOrMakeSharedValues(Sounds).*Field.Shared = FieldValue;
			}
		}
		else if (FSoundContainerEntryPlaybackData* Entry = PlayActionCardModelPrivate::FindOrMakeEntryValues(Sounds, Target.EntryIndex))
		{
			Entry->*Field.Entry = FieldValue;
		}
	}
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	namespace PlayActionEventViewCustomizationPrivate
	{
		// The parameter supplying what the drop-down would set (see PlayActionCardModel::FindSoundsParameter).
		FName GetSoundsParameter(const FActionEventViewContext& Context)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? PlayActionCardModel::FindSoundsParameter(*Action) : NAME_None;
		}

		// Visible while the drop-down sets the sounds, for "with" and the drop-down itself.
		EVisibility GetSourceButtonVisibility(const FActionEventViewContext& Context)
		{
			return GetSoundsParameter(Context).IsNone() ? EVisibility::Visible : EVisibility::Collapsed;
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

		// Continues the header's sentence, "Play Source <name>", in the style of its words. If a binding supplies what the
		// drop-down would set, then the parameter's name stands in for "with" and the drop-down, since the drop-down could
		// set none of it.
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([Context]()
				{
					return GetSourceButtonVisibility(Context);
				})
				.Text(LOCTEXT("SoundLeadIn", "with"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSubsonicPlayActionSourceButton)
				.Context(Context)
				.Visibility_Lambda([Context]()
				{
					return GetSourceButtonVisibility(Context);
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([Context]()
				{
					return GetSoundsParameter(Context).IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.Text_Lambda([Context]()
				{
					return FText::Format(LOCTEXT("SoundDrivenByParameter", "driven by '{0}'"), FText::FromName(GetSoundsParameter(Context)));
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
