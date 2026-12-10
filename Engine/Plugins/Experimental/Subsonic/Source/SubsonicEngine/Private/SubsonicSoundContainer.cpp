// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicSoundContainer.h"

#include "Algo/AllOf.h"
#include "Algo/IndexOf.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/StringBuilder.h"
#include "Sound/SoundWave.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicValidation.h"
#include "Templates/Tuple.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicSoundContainer)

namespace UE::Subsonic
{
	namespace SoundContainerPrivate
	{
		// Deep enough for any action's layout; stops a struct that holds an instanced struct of its own type.
		constexpr int32 MaxSearchDepth = 16;

		// Each registered consumer by its action type's path (see SoundContainer::RegisterConsumer), which a type Live Coding
		// reinstances keeps. Game thread only.
		TMap<FTopLevelAssetPath, FSoundContainerConsumer>& GetConsumers()
		{
			static TMap<FTopLevelAssetPath, FSoundContainerConsumer> Consumers;
			return Consumers;
		}

		// The wave Entry names, loaded if it is not yet. Null when it names none or the load fails.
		USoundWave* LoadEntryWave(const FSoundContainerEntry& Entry)
		{
			return Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
		}

		void VisitStruct(const UStruct& Struct, const void* Memory, TFunctionRef<void(const FSoundContainer&)> Func, int32 Depth);

		void VisitValue(const FProperty& Property, const void* Value, TFunctionRef<void(const FSoundContainer&)> Func, int32 Depth)
		{
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
			{
				if (StructProperty->Struct == FSoundContainer::StaticStruct())
				{
					Func(*static_cast<const FSoundContainer*>(Value));
				}
				else if (StructProperty->Struct == TBaseStructure<FInstancedStruct>::Get())
				{
					// The instanced value may be a container itself, or hold one among its members.
					const FInstancedStruct& Instanced = *static_cast<const FInstancedStruct*>(Value);
					if (const UScriptStruct* InstancedStruct = Instanced.GetScriptStruct(); InstancedStruct == FSoundContainer::StaticStruct())
					{
						Func(*static_cast<const FSoundContainer*>(static_cast<const void*>(Instanced.GetMemory())));
					}
					else if (InstancedStruct)
					{
						VisitStruct(*InstancedStruct, Instanced.GetMemory(), Func, Depth + 1);
					}
				}
				else if (StructProperty->Struct)
				{
					VisitStruct(*StructProperty->Struct, Value, Func, Depth + 1);
				}
			}
			else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
			{
				if (CastField<FStructProperty>(ArrayProperty->Inner))
				{
					FScriptArrayHelper Elements(ArrayProperty, Value);
					for (int32 Index = 0; Index < Elements.Num(); ++Index)
					{
						VisitValue(*ArrayProperty->Inner, Elements.GetRawPtr(Index), Func, Depth + 1);
					}
				}
			}
		}

		void VisitStruct(const UStruct& Struct, const void* Memory, TFunctionRef<void(const FSoundContainer&)> Func, int32 Depth)
		{
			if (!Memory || Depth > MaxSearchDepth)
			{
				return;
			}

			for (TFieldIterator<FProperty> PropertyIterator(&Struct); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* Property = *PropertyIterator;
				for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
				{
					VisitValue(*Property, Property->ContainerPtrToValuePtr<void>(Memory, ArrayIndex), Func, Depth);
				}
			}
		}

#if WITH_EDITOR
		void AddWarning(TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext, const FText& Message)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = Message,
				.ProducerId = "ActionConfig"
			});
		}
#endif // WITH_EDITOR
	} // namespace SoundContainerPrivate

	int32 FSoundContainerShuffle::Next(TConstArrayView<int32> Candidates, TConstArrayView<uint32> EntryWaveKeys)
	{
		const int32 NumCandidates = Candidates.Num();
		if (NumCandidates <= 0)
		{
			return INDEX_NONE;
		}

		const auto MakeSlot = [EntryWaveKeys](int32 Candidate)
		{
			return TPair<int32, uint32>(Candidate, EntryWaveKeys.IsValidIndex(Candidate) ? EntryWaveKeys[Candidate] : 0);
		};

		// Every candidate in the pass with the wave it named, so a slot whose entry is a candidate still names its wave.
		const bool bIsSamePass = Algo::AllOf(Candidates, [this, &MakeSlot](int32 Candidate)
		{
			return Order.Contains(MakeSlot(Candidate));
		});
		if (bIsSamePass)
		{
			while (NextPosition < Order.Num() && !Candidates.Contains(Order[NextPosition].Key))
			{
				++NextPosition;
			}
		}

		if (!bIsSamePass || NextPosition >= Order.Num())
		{
			Order.Reset(NumCandidates);
			for (const int32 Candidate : Candidates)
			{
				Order.Add(MakeSlot(Candidate));
			}

			for (int32 Index = NumCandidates - 1; Index > 0; --Index)
			{
				Order.Swap(Index, FMath::RandRange(0, Index));
			}

			// A later slot naming another wave, swapped to the front, keeps the pass a permutation and moves the repeat out of
			// first place. Entries can share a wave, so a slot naming the same one would not. Without such a slot every
			// candidate names the wave that played last, and the pass begins with it.
			if (NumCandidates > 1 && LastWaveKey.IsSet() && Order[0].Value == LastWaveKey.GetValue())
			{
				TArray<int32, TInlineAllocator<16>> OtherWavePositions;
				for (int32 Position = 1; Position < NumCandidates; ++Position)
				{
					if (Order[Position].Value != LastWaveKey.GetValue())
					{
						OtherWavePositions.Add(Position);
					}
				}

				if (!OtherWavePositions.IsEmpty())
				{
					Order.Swap(0, OtherWavePositions[FMath::RandRange(0, OtherWavePositions.Num() - 1)]);
				}
			}

			NextPosition = 0;
		}

		const TPair<int32, uint32>& Slot = Order[NextPosition++];
		LastWaveKey = Slot.Value;
		return Slot.Key;
	}

	void FSoundContainerMode::ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const
	{
	}

	int32 FSoundContainerMode::PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		return INDEX_NONE;
	}

	void FSoundContainerMode_Sound::ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const
	{
		Entries.SetNum(1);
	}

	int32 FSoundContainerMode_Sound::PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		return !Entries.IsEmpty() && !Entries[0].SoundWave.IsNull() ? 0 : INDEX_NONE;
	}

	void FSoundContainerMode_Selector::ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const
	{
		if (!Rules.CanSelect)
		{
			return;
		}

		for (FSoundContainerEntry& Entry : Entries)
		{
			const USoundWave* Wave = SoundContainerPrivate::LoadEntryWave(Entry);
			if (Wave && !Rules.CanSelect(*Wave))
			{
				Entry.SoundWave.Reset();
			}
		}
	}

	TArray<int32, TInlineAllocator<16>> FSoundContainerMode_Selector::GetPickableIndices(TConstArrayView<FSoundContainerEntry> Entries)
	{
		TArray<int32, TInlineAllocator<16>> Indices;
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (!Entries[Index].SoundWave.IsNull())
			{
				Indices.Add(Index);
			}
		}
		return Indices;
	}

	int32 FSoundContainerMode_Random::PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		const TArray<int32, TInlineAllocator<16>> Candidates = GetPickableIndices(Entries);
		return Candidates.IsEmpty() ? INDEX_NONE : Candidates[FMath::RandRange(0, Candidates.Num() - 1)];
	}

	int32 FSoundContainerMode_Shuffle::PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		const TArray<int32, TInlineAllocator<16>> Candidates = GetPickableIndices(Entries);
		if (Candidates.IsEmpty())
		{
			return INDEX_NONE;
		}

		TArray<uint32, TInlineAllocator<16>> WaveKeys;
		WaveKeys.Reserve(Entries.Num());
		for (const FSoundContainerEntry& Entry : Entries)
		{
			WaveKeys.Add(SoundContainer::GetWaveKey(Entry));
		}
		return GetShuffleState().Next(Candidates, WaveKeys);
	}

#if WITH_EDITOR
	void FSoundContainerMode::IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
	}

	void FSoundContainerMode_Sound::IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace SoundContainerPrivate;

		// The play judges a sound a binding supplies.
		const bool bIsBound = !Entries.IsEmpty() && IsWaveBound(0);
		if (const USoundWave* Wave = bIsBound || Entries.IsEmpty() ? nullptr : LoadEntryWave(Entries[0]))
		{
			if (Rules.CanPlayAlone && !Rules.CanPlayAlone(*Wave))
			{
				AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_CannotPlayAlone",
					"The sound is of a type this action cannot play; it will not produce audio."));
			}
		}
		else if (!bIsBound)
		{
			AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_NoSound",
				"No sound is assigned; it will not produce audio."));
		}

		if (Entries.Num() > 1)
		{
			AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_ExtraSounds",
				"Sound mode plays only its first sound; switch it to a Selector to pick among several."));
		}
	}

	void FSoundContainerMode_Selector::IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace SoundContainerPrivate;

		// An entry whose wave a binding supplies counts as one a play can pick, as the play judges the wave it gets.
		int32 NumEmpty = 0;
		int32 NumPlayable = 0;
		int32 NumUnplayable = 0;
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			const FSoundContainerEntry& Entry = Entries[Index];
			if (IsWaveBound(Index))
			{
				++NumPlayable;
			}
			else if (Entry.SoundWave.IsNull())
			{
				++NumEmpty;
			}
			else if (const USoundWave* Wave = LoadEntryWave(Entry); Wave && (!Rules.CanSelect || Rules.CanSelect(*Wave)))
			{
				++NumPlayable;
			}
			else
			{
				++NumUnplayable;
			}
		}

		if (NumPlayable == 0)
		{
			AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_NoPlayableEntries",
				"The Selector has no sound this action can play; it will not produce audio."));
			return;
		}

		if (NumEmpty > 0)
		{
			AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_EmptyEntries",
				"The Selector has empty entries; no play picks them."));
		}

		if (NumUnplayable > 0)
		{
			AddWarning(OutValidationContext, NSLOCTEXT("SubsonicEngine", "SoundContainer_UnplayableEntries",
				"The Selector has sounds this action cannot play or load; a play passes over them."));
		}
	}
#endif // WITH_EDITOR

	void FSoundContainer::Conform(const FSoundContainerRules& Rules)
	{
		if (const FSoundContainerMode* ContainerMode = Mode.GetPtr())
		{
			ContainerMode->ConformEntries(SoundData, Rules);
		}

		if (Rules.ContainerDataType && ContainerData.GetScriptStruct() != Rules.ContainerDataType)
		{
			ContainerData.InitializeAsScriptStruct(Rules.ContainerDataType);
		}

		if (Rules.EntryDataType)
		{
			for (FSoundContainerEntry& Entry : SoundData)
			{
				if (Entry.EntryData.GetScriptStruct() != Rules.EntryDataType)
				{
					Entry.EntryData.InitializeAsScriptStruct(Rules.EntryDataType);
				}
			}
		}
	}

	int32 FSoundContainer::PickIndex(TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const
	{
		const FSoundContainerMode* ContainerMode = Mode.GetPtr();
		return ContainerMode ? ContainerMode->PickIndex(SoundData, GetShuffleState) : INDEX_NONE;
	}

	void FSoundContainer::SetMode(TInstancedStruct<FSoundContainerMode> NewMode, const FSoundContainerRules& Rules)
	{
		Mode = MoveTemp(NewMode);
		Conform(Rules);
	}

#if WITH_EDITOR
	void FSoundContainer::IsDataValid(const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		if (const FSoundContainerMode* ContainerMode = Mode.GetPtr())
		{
			ContainerMode->IsDataValid(SoundData, Rules, IsWaveBound, OutValidationContext);
		}
	}
#endif // WITH_EDITOR

	namespace SoundContainerPrivate
	{
		// The amount a value with a random offset above zero moves by: anywhere within the offset, either way. None for an
		// offset of zero, which leaves the value where it is.
		float PickRandomDelta(float Offset)
		{
			return Offset > 0.0f ? FMath::FRandRange(-Offset, Offset) : 0.0f;
		}

		float RandomizeValue(float Value, float Offset)
		{
			return Value + PickRandomDelta(Offset);
		}

		// A cutoff moved by Delta while it has a random offset above zero. If it is bypassed (zero or less), then it stays
		// bypassed, since a random amount would turn its filter on; a moved cutoff stays at 20 Hz or above, since one at zero
		// or below would bypass the filter instead.
		float MoveCutoff(float Hertz, float Offset, float Delta)
		{
			constexpr float MinHertz = 20.0f;
			constexpr float MaxHertz = 20000.0f;
			return Hertz > 0.0f && Offset > 0.0f ? FMath::Clamp(Hertz + Delta, MinHertz, MaxHertz) : Hertz;
		}

		// Delta held within an Offset either way, or none for an offset of zero. A play's pick is within it already; a value
		// whose offset shrank since, as after a binding replaced the values holding it, keeps to the new one.
		float LimitDelta(float Offset, float Delta)
		{
			return Offset > 0.0f ? FMath::Clamp(Delta, -Offset, Offset) : 0.0f;
		}

		// The level, pitch and filters of Values, shared or an entry's, moved by Deltas.
		template <typename DataType>
		DataType MoveLevels(const DataType& Values, const FSoundContainerRandomDeltas& Deltas)
		{
			DataType Played = Values;
			Played.Volume = Values.Volume + LimitDelta(Values.VolumeRandomOffset, Deltas.Volume);
			Played.PitchShift = Values.PitchShift + LimitDelta(Values.PitchShiftRandomOffset, Deltas.PitchShift);
			Played.LowpassCutoff = MoveCutoff(Values.LowpassCutoff, Values.LowpassCutoffRandomOffset, LimitDelta(Values.LowpassCutoffRandomOffset, Deltas.LowpassCutoff));
			Played.HighpassCutoff = MoveCutoff(Values.HighpassCutoff, Values.HighpassCutoffRandomOffset, LimitDelta(Values.HighpassCutoffRandomOffset, Deltas.HighpassCutoff));
			return Played;
		}

		// The amounts to move the level, pitch and filters of Values, shared or an entry's, by.
		template <typename DataType>
		FSoundContainerRandomDeltas PickLevelDeltas(const DataType& Values)
		{
			return FSoundContainerRandomDeltas
			{
				.Volume = PickRandomDelta(Values.VolumeRandomOffset),
				.PitchShift = PickRandomDelta(Values.PitchShiftRandomOffset),
				.LowpassCutoff = PickRandomDelta(Values.LowpassCutoffRandomOffset),
				.HighpassCutoff = PickRandomDelta(Values.HighpassCutoffRandomOffset)
			};
		}

		// A time as RandomizeValue moves it, kept at zero or above once it moves.
		float RandomizeTime(float Seconds, float Offset)
		{
			return Offset > 0.0f ? FMath::Max(0.0f, RandomizeValue(Seconds, Offset)) : Seconds;
		}

		// The levels in the order their fields come.
		constexpr SoundContainer::ELevels LevelsInOrder[] =
		{
			SoundContainer::ELevels::Volume,
			SoundContainer::ELevels::PitchShift,
			SoundContainer::ELevels::LowpassCutoff,
			SoundContainer::ELevels::HighpassCutoff
		};

		// The name of a level's field, which the shared values and an entry's share.
		FName GetLevelFieldName(const SoundContainer::ELevels Level)
		{
			using SoundContainer::ELevels;
			switch (Level)
			{
				case ELevels::Volume:
					return GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, Volume);
				case ELevels::PitchShift:
					return GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, PitchShift);
				case ELevels::LowpassCutoff:
					return GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, LowpassCutoff);
				case ELevels::HighpassCutoff:
					return GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackData, HighpassCutoff);
				default:
					return NAME_None;
			}
		}

		// A level's value and its random offset, in the shared values or an entry's.
		struct FLevelFields
		{
			float* Value = nullptr;
			float* RandomOffset = nullptr;
		};

		template <typename DataType>
		FLevelFields GetLevelFields(DataType& Values, const SoundContainer::ELevels Level)
		{
			using SoundContainer::ELevels;
			switch (Level)
			{
				case ELevels::Volume:
					return { &Values.Volume, &Values.VolumeRandomOffset };
				case ELevels::PitchShift:
					return { &Values.PitchShift, &Values.PitchShiftRandomOffset };
				case ELevels::LowpassCutoff:
					return { &Values.LowpassCutoff, &Values.LowpassCutoffRandomOffset };
				case ELevels::HighpassCutoff:
					return { &Values.HighpassCutoff, &Values.HighpassCutoffRandomOffset };
				default:
					return { };
			}
		}

		// Sets Values' level to Value, adding the level to InOutMoved if that moves it.
		template <typename DataType>
		void SetLevel(DataType& Values, const SoundContainer::ELevels Level, const float Value, SoundContainer::ELevels& InOutMoved)
		{
			const FLevelFields Fields = GetLevelFields(Values, Level);
			if (Fields.Value && *Fields.Value != Value)
			{
				*Fields.Value = Value;
				InOutMoved |= Level;
			}
		}

		// Copies a level's random offset from From to To, and its value too if bCopyValue, adding the level to InOutMoved if
		// that moves either, as a binding that supplies what holds them can. If a nearer binding sets the value, then the
		// offset still comes from the holder, since an offset takes no binding of its own.
		template <typename DataType>
		void CopyLevel(DataType& To, const DataType& From, const SoundContainer::ELevels Level, const bool bCopyValue, SoundContainer::ELevels& InOutMoved)
		{
			const FLevelFields ToFields = GetLevelFields(To, Level);
			const FLevelFields FromFields = GetLevelFields(const_cast<DataType&>(From), Level);
			if (!ToFields.Value || !FromFields.Value)
			{
				return;
			}

			const bool bValueMoves = bCopyValue && *ToFields.Value != *FromFields.Value;
			if (bValueMoves || *ToFields.RandomOffset != *FromFields.RandomOffset)
			{
				if (bCopyValue)
				{
					*ToFields.Value = *FromFields.Value;
				}
				*ToFields.RandomOffset = *FromFields.RandomOffset;
				InOutMoved |= Level;
			}
		}

		// How near a binding of each holder sits to a level it sets, nearest lowest: the level itself, then the values holding
		// it, an entry, the entries and the container.
		int32 GetHolderRank(const SoundContainer::FBoundLevels::EHolder Holder)
		{
			using EHolder = SoundContainer::FBoundLevels::EHolder;
			switch (Holder)
			{
				case EHolder::Level:
					return 0;
				case EHolder::SharedValues:
				case EHolder::EntryValues:
					return 1;
				case EHolder::Entry:
					return 2;
				case EHolder::Entries:
					return 3;
				case EHolder::Container:
					return 4;
				default:
					return MAX_int32;
			}
		}

		// Whether a binding of Action on one of Candidates, each a path and its holder's rank, sits nearer than the holder Bound.
		bool HasNearerBinding(const Core::FSubsonicEventActionBase& Action, const SoundContainer::FBoundLevels& Bound, TConstArrayView<TPair<int32, FName>> Candidates)
		{
			const int32 BoundRank = GetHolderRank(Bound.Holder);
			for (const TPair<int32, FName>& Candidate : Candidates)
			{
				if (Candidate.Key < BoundRank && !Action.GetBoundParameterForProperty(Candidate.Value).IsNone())
				{
					return true;
				}
			}
			return false;
		}

		// Whether a binding of Action nearer the level than the holder Bound sets it instead: one on the level, or on a holder of it
		// inside Bound. The level is the shared values' for an EntryIndex of INDEX_NONE, and entry EntryIndex's otherwise.
		bool IsLevelBoundNearer(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath, const SoundContainer::FBoundLevels& Bound, const SoundContainer::ELevels Level, const int32 EntryIndex)
		{
			const FName LevelName = GetLevelFieldName(Level);
			if (EntryIndex == INDEX_NONE)
			{
				const FName Values = Core::BindingUtils::MakePathName({ ContainerPath, GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerData) });
				const TPair<int32, FName> Candidates[] = { { 0, Core::BindingUtils::MakePathName({ Values, LevelName }) }, { 1, Values } };
				return HasNearerBinding(Action, Bound, Candidates);
			}

			const FName Entry = SoundContainer::MakeEntryPropertyPath(ContainerPath, EntryIndex);
			const FName Values = Core::BindingUtils::MakePathName({ Entry, GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, EntryData) });
			const TPair<int32, FName> Candidates[] =
			{
				{ 0, Core::BindingUtils::MakePathName({ Values, LevelName }) },
				{ 1, Values },
				{ 2, Entry },
				{ 3, Core::BindingUtils::MakePathName({ ContainerPath, GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData) }) }
			};
			return HasNearerBinding(Action, Bound, Candidates);
		}

		// Whether a binding of Action nearer the wave of entry EntryIndex than the holder Bound supplies the wave instead.
		bool IsWaveBoundNearer(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath, const SoundContainer::FBoundLevels& Bound, const int32 EntryIndex)
		{
			const TPair<int32, FName> Candidates[] =
			{
				{ 0, SoundContainer::MakeWavePropertyPath(ContainerPath, EntryIndex) },
				{ 2, SoundContainer::MakeEntryPropertyPath(ContainerPath, EntryIndex) },
				{ 3, Core::BindingUtils::MakePathName({ ContainerPath, GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData) }) }
			};
			return HasNearerBinding(Action, Bound, Candidates);
		}

		// The value Context now reads for a level through the parameter its binding names, or unset when none drives it.
		TOptional<float> ReadLevel(const Core::FExecutorContext& Context, const FName ParameterName, const bool bShared, const SoundContainer::ELevels Level)
		{
			// The level fields, the shared values' and then an entry's, found once.
			static const TArray<const FProperty*> LevelProperties = []()
			{
				TArray<const FProperty*> Properties;
				for (const UScriptStruct* DataStruct : { FSoundContainerPlaybackData::StaticStruct(), FSoundContainerEntryPlaybackData::StaticStruct() })
				{
					for (const SoundContainer::ELevels OrderedLevel : LevelsInOrder)
					{
						Properties.Add(DataStruct->FindPropertyByName(GetLevelFieldName(OrderedLevel)));
					}
				}
				return Properties;
			}();

			const int32 LevelIndex = Algo::IndexOf(LevelsInOrder, Level);
			const FProperty* Property = LevelIndex != INDEX_NONE ? LevelProperties[(bShared ? 0 : UE_ARRAY_COUNT(LevelsInOrder)) + LevelIndex] : nullptr;
			float Value = 0.0f;
			if (Property && Core::BindingUtils::CopyBoundParameter(Context, ParameterName, *Property, &Value))
			{
				return Value;
			}
			return { };
		}
	} // namespace SoundContainerPrivate

	namespace SoundContainer
	{
		uint32 GetWaveKey(const FSoundContainerEntry& Entry)
		{
			return GetTypeHash(Entry.SoundWave.ToSoftObjectPath());
		}

		TOptional<FWindowEndTiming> TimeWindowEnd(const FSoundContainerEntryPlaybackData& Entry, float WaveDuration, float Position, float PitchRatio)
		{
			const float Duration = FMath::Max(0.0f, WaveDuration);
			const bool bEndsBeforeTheWave = Entry.StopTime > 0.0f && Entry.StopTime < Duration;
			if (!bEndsBeforeTheWave && Entry.DecayTime <= 0.0f)
			{
				return { };
			}

			// Along the wave, then in wall seconds at the rate the wave plays.
			const float EndPosition = bEndsBeforeTheWave ? Entry.StopTime : Duration;
			const float DecayTime = FMath::Max(0.0f, Entry.DecayTime);
			const float FadeStart = FMath::Max(EndPosition - DecayTime, Position);
			const float Rate = FMath::Max(PitchRatio, UE_KINDA_SMALL_NUMBER);
			return FWindowEndTiming
			{
				.FadeDelaySeconds = FMath::Max(0.0f, FadeStart - Position) / Rate,
				.FadeSeconds = FMath::Max(0.0f, EndPosition - FadeStart) / Rate,
				.FadeFromLevel = DecayTime > 0.0f ? FMath::Clamp((EndPosition - FadeStart) / DecayTime, 0.0f, 1.0f) : 1.0f
			};
		}

		float StackDecibels(float SharedDecibels, float EntryDecibels)
		{
			return SharedDecibels + EntryDecibels;
		}

		float StackSemitones(float SharedSemitones, float EntrySemitones)
		{
			return SharedSemitones + EntrySemitones;
		}

		float StackHighpassCutoff(float SharedHertz, float EntryHertz)
		{
			if (SharedHertz <= 0.0f)
			{
				return FMath::Max(EntryHertz, 0.0f);
			}

			return EntryHertz <= 0.0f ? SharedHertz : FMath::Max(SharedHertz, EntryHertz);
		}

		float StackLowpassCutoff(float SharedHertz, float EntryHertz)
		{
			if (SharedHertz <= 0.0f)
			{
				return FMath::Max(EntryHertz, 0.0f);
			}

			return EntryHertz <= 0.0f ? SharedHertz : FMath::Min(SharedHertz, EntryHertz);
		}

		FSoundContainerPlaybackData RandomizeSharedValues(const FSoundContainerPlaybackData& Shared, FSoundContainerRandomDeltas* OutDeltas)
		{
			const FSoundContainerRandomDeltas Deltas = SoundContainerPrivate::PickLevelDeltas(Shared);
			if (OutDeltas)
			{
				*OutDeltas = Deltas;
			}
			return SoundContainerPrivate::MoveLevels(Shared, Deltas);
		}

		FSoundContainerPlaybackData ApplyRandomDeltas(const FSoundContainerPlaybackData& Shared, const FSoundContainerRandomDeltas& Deltas)
		{
			return SoundContainerPrivate::MoveLevels(Shared, Deltas);
		}

		FSoundContainerEntryPlaybackData ApplyRandomDeltas(const FSoundContainerEntryPlaybackData& Entry, const FSoundContainerRandomDeltas& Deltas)
		{
			return SoundContainerPrivate::MoveLevels(Entry, Deltas);
		}

		bool FBoundLevels::SetsShared() const
		{
			return (Holder == EHolder::Level && bShared) || Holder == EHolder::SharedValues || Holder == EHolder::Container;
		}

		bool FBoundLevels::SetsEntry(const int32 Index) const
		{
			switch (Holder)
			{
				case EHolder::Level:
					return !bShared && EntryIndex == Index;
				case EHolder::EntryValues:
				case EHolder::Entry:
					return EntryIndex == Index;
				case EHolder::Entries:
				case EHolder::Container:
					return true;
				default:
					return false;
			}
		}

		FBoundLevels FindBoundLevels(const FName ContainerPath, const FName Path)
		{
			using EHolder = FBoundLevels::EHolder;

			TStringBuilder<256> PathString;
			Path.ToString(PathString);
			TStringBuilder<128> ContainerString;
			ContainerPath.ToString(ContainerString);

			// Names compare as FNames do, without case.
			FStringView Rest(PathString);
			if (!Rest.StartsWith(FStringView(ContainerString), ESearchCase::IgnoreCase))
			{
				return { };
			}

			Rest.RightChopInline(ContainerString.Len());
			if (Rest.IsEmpty())
			{
				return { .Holder = EHolder::Container, .Levels = ELevels::All };
			}

			if (!Rest.StartsWith(TEXT('.')))
			{
				return { };
			}
			Rest.RightChopInline(1);

			// Splits off View's first segment, leaving the rest past its dot in View.
			const auto PopSegment = [](FStringView& View)
			{
				int32 DotIndex = INDEX_NONE;
				const FStringView Segment = View.FindChar(TEXT('.'), DotIndex) ? View.Left(DotIndex) : View;
				View = DotIndex != INDEX_NONE ? View.RightChop(DotIndex + 1) : FStringView();
				return Segment;
			};

			// The level a field is, the shared values and an entry's naming theirs alike.
			const auto FindLevel = [](const FStringView Field)
			{
				for (const ELevels Level : SoundContainerPrivate::LevelsInOrder)
				{
					TStringBuilder<32> LevelName;
					SoundContainerPrivate::GetLevelFieldName(Level).ToString(LevelName);
					if (Field.Equals(FStringView(LevelName), ESearchCase::IgnoreCase))
					{
						return Level;
					}
				}
				return ELevels::None;
			};

			static const FString ContainerDataName = GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerData).ToString();
			static const FString SoundDataName = GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString();
			static const FString EntryDataName = GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, EntryData).ToString();

			const FStringView Segment = PopSegment(Rest);
			if (Segment.Equals(ContainerDataName, ESearchCase::IgnoreCase))
			{
				if (Rest.IsEmpty())
				{
					return { .Holder = EHolder::SharedValues, .Levels = ELevels::All };
				}
				const ELevels Level = FindLevel(Rest);
				return Level != ELevels::None ? FBoundLevels{ .Holder = EHolder::Level, .Levels = Level, .bShared = true } : FBoundLevels();
			}

			// The entries, "SoundData", or one of them, "SoundData[2]".
			if (!Segment.StartsWith(SoundDataName, ESearchCase::IgnoreCase))
			{
				return { };
			}
			const FStringView Index = Segment.RightChop(SoundDataName.Len());
			if (Index.IsEmpty())
			{
				return Rest.IsEmpty() ? FBoundLevels{ .Holder = EHolder::Entries, .Levels = ELevels::All } : FBoundLevels();
			}

			if (Index.Len() < 3 || !Index.StartsWith(TEXT('[')) || !Index.EndsWith(TEXT(']')))
			{
				return { };
			}
			int32 EntryIndex = 0;
			for (const TCHAR Digit : Index.Mid(1, Index.Len() - 2))
			{
				if (!FChar::IsDigit(Digit))
				{
					return { };
				}
				EntryIndex = EntryIndex * 10 + (Digit - TEXT('0'));
			}

			if (Rest.IsEmpty())
			{
				return { .Holder = EHolder::Entry, .Levels = ELevels::All, .EntryIndex = EntryIndex };
			}
			if (!PopSegment(Rest).Equals(EntryDataName, ESearchCase::IgnoreCase))
			{
				return { };
			}
			if (Rest.IsEmpty())
			{
				return { .Holder = EHolder::EntryValues, .Levels = ELevels::All, .EntryIndex = EntryIndex };
			}
			const ELevels Level = FindLevel(Rest);
			return Level != ELevels::None ? FBoundLevels{ .Holder = EHolder::Level, .Levels = Level, .EntryIndex = EntryIndex } : FBoundLevels();
		}

		uint32 FLiveValueKey::Pack() const
		{
			// The value in the top four bits, then the holder, the levels, whether a level is shared, and the entry index plus one
			// in the low 19 bits, zero for none.
			constexpr uint32 MaxEntryIndex = (1u << 19) - 2u;
			const uint32 EntryBits = Levels.EntryIndex >= 0 ? FMath::Min(static_cast<uint32>(Levels.EntryIndex), MaxEntryIndex) + 1u : 0u;
			return (static_cast<uint32>(Value) << 28)
				| (static_cast<uint32>(Levels.Holder) << 24)
				| (static_cast<uint32>(Levels.Levels) << 20)
				| (Levels.bShared ? 1u << 19 : 0u)
				| EntryBits;
		}

		FLiveValueKey FLiveValueKey::Unpack(const uint32 Key)
		{
			FLiveValueKey Unpacked;
			Unpacked.Value = static_cast<EValue>(Key >> 28);
			Unpacked.Levels.Holder = static_cast<FBoundLevels::EHolder>((Key >> 24) & 0xFu);
			Unpacked.Levels.Levels = static_cast<ELevels>((Key >> 20) & 0xFu);
			Unpacked.Levels.bShared = (Key & (1u << 19)) != 0;
			const uint32 EntryBits = Key & ((1u << 19) - 1u);
			Unpacked.Levels.EntryIndex = EntryBits != 0 ? static_cast<int32>(EntryBits) - 1 : INDEX_NONE;
			return Unpacked;
		}

		bool IsInParameterStore(const FName StorePath, const FName Path)
		{
			TStringBuilder<256> PathString;
			Path.ToString(PathString);
			TStringBuilder<128> StoreString;
			StorePath.ToString(StoreString);

			const FStringView PathView(PathString);
			return PathView.StartsWith(FStringView(StoreString), ESearchCase::IgnoreCase)
				&& (PathView.Len() == StoreString.Len() || PathView[StoreString.Len()] == TEXT('.'));
		}

		void KeepChangedParameters(const Core::FSubsonicEventActionBase& Action, FGeneratorSourceParameterStore& Store, const FName StorePath, TConstArrayView<Core::FObservedBindingChange> Changes)
		{
			// A binding on the store, "Context.SourceParameters", or on its bag, "Context.SourceParameters.Parameters", sets every
			// parameter, and one on a parameter, "Context.SourceParameters.Parameters.Frequency", or inside one, sets it.
			const FName BagPath = Core::BindingUtils::MakePathName({ StorePath, GET_MEMBER_NAME_CHECKED(FGeneratorSourceParameterStore, Parameters) });
			TStringBuilder<128> BagString;
			BagPath.ToString(BagString);
			TStringBuilder<128> StoreString;
			StorePath.ToString(StoreString);

			bool bSetsEvery = false;
			TArray<FName, TInlineAllocator<8>> KeptNames;
			for (const Core::FObservedBindingChange& Change : Changes)
			{
				TStringBuilder<256> PathString;
				Change.PropertyPath.ToString(PathString);
				const FStringView PathView(PathString);
				if (PathView.Equals(FStringView(StoreString), ESearchCase::IgnoreCase) || PathView.Equals(FStringView(BagString), ESearchCase::IgnoreCase))
				{
					bSetsEvery = true;
					continue;
				}

				if (!PathView.StartsWith(FStringView(BagString), ESearchCase::IgnoreCase) || PathView.Len() <= BagString.Len() || PathView[BagString.Len()] != TEXT('.'))
				{
					continue;
				}

				// The parameter's name ends at the next dot or bracket, past which a binding sets a value inside it.
				FStringView Name = PathView.RightChop(BagString.Len() + 1);
				int32 EndIndex = INDEX_NONE;
				if (Name.FindChar(TEXT('.'), EndIndex))
				{
					Name.LeftInline(EndIndex);
				}
				if (Name.FindChar(TEXT('['), EndIndex))
				{
					Name.LeftInline(EndIndex);
				}
				KeptNames.AddUnique(FName(Name));
			}

			// A binding on the store or its bag sets each parameter that has no binding of its own, which sets it instead.
			TArray<FName, TInlineAllocator<8>> RemovedNames;
			if (const UPropertyBag* BagStruct = Store.GetConstParameters().GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
				{
					const bool bIsKept = KeptNames.Contains(Desc.Name)
						|| (bSetsEvery && Action.GetBoundParameterForProperty(Core::BindingUtils::MakePathName({ BagPath, Desc.Name })).IsNone());
					if (!bIsKept)
					{
						RemovedNames.Add(Desc.Name);
					}
				}
			}

			if (!RemovedNames.IsEmpty())
			{
				Store.Parameters.RemovePropertiesByName(RemovedNames);
			}
		}

		FGeneratorLevels FGeneratorLevels::Make(const FSoundContainerPlay& Play, const ELevels SharedLevels, const ELevels EntryLevels)
		{
			const FSoundContainerPlaybackData Shared = ApplyRandomDeltas(Play.Shared, Play.SharedDeltas);
			const FSoundContainerEntryPlaybackData Entry = ApplyRandomDeltas(Play.Entry, Play.EntryDeltas);
			return FGeneratorLevels
			{
				.SharedLevels = SharedLevels,
				.EntryLevels = Play.bStacksEntryLevels ? EntryLevels : ELevels::None,
				.Volume = Shared.Volume,
				.PitchShift = Shared.PitchShift,
				.LowpassCutoff = Shared.LowpassCutoff,
				.HighpassCutoff = Shared.HighpassCutoff,
				.EntryVolume = Entry.Volume,
				.EntryPitchShift = Entry.PitchShift,
				.EntryLowpassCutoff = Entry.LowpassCutoff,
				.EntryHighpassCutoff = Entry.HighpassCutoff
			};
		}

		FPlayLevelUpdater::FPlayLevelUpdater(const Core::FSubsonicEventActionBase& InAction, const FName InContainerPath, const Core::FExecutorContext& InContext, TFunction<FSoundContainer()> InResolveSounds)
			: Action(InAction)
			, ContainerPath(InContainerPath)
			, Context(InContext)
			, ResolveSounds(MoveTemp(InResolveSounds))
		{
		}

		FPlayLevelUpdater::~FPlayLevelUpdater() = default;

		void FPlayLevelUpdater::Add(const Core::FObservedBindingChange& Change, const FBoundLevels& Levels)
		{
			if (Levels.Holder != FBoundLevels::EHolder::None)
			{
				Changes.Add(FChange{ .ParameterName = Change.ParameterName, .Levels = Levels });
			}
		}

		const FSoundContainer& FPlayLevelUpdater::GetSounds()
		{
			if (!Sounds.IsValid())
			{
				Sounds = MakeUnique<FSoundContainer>(ResolveSounds());
			}
			return *Sounds;
		}

		void FPlayLevelUpdater::Update(FSoundContainerPlay& Play, const USoundBase& Wave, ELevels& OutShared, ELevels& OutEntry)
		{
			using namespace SoundContainerPrivate;
			using EHolder = FBoundLevels::EHolder;

			for (FChange& Change : Changes)
			{
				const FBoundLevels& Bound = Change.Levels;

				// A binding on a level reads its parameter, once for every play, and moves another entry's level not at all.
				if (Bound.Holder == EHolder::Level)
				{
					if (!Bound.bShared && Bound.EntryIndex != Play.EntryIndex)
					{
						continue;
					}

					if (!Change.bHasRead)
					{
						Change.Value = ReadLevel(Context, Change.ParameterName, Bound.bShared, Bound.Levels);
						Change.bHasRead = true;
					}

					if (Change.Value.IsSet())
					{
						if (Bound.bShared)
						{
							SetLevel(Play.Shared, Bound.Levels, Change.Value.GetValue(), OutShared);
						}
						else
						{
							SetLevel(Play.Entry, Bound.Levels, Change.Value.GetValue(), OutEntry);
						}
					}
					continue;
				}

				// A holder supplies each level no binding nearer the level sets, and each level's random offset.
				if (Bound.SetsShared())
				{
					if (const FSoundContainerPlaybackData* Resolved = GetSounds().ContainerData.GetPtr<FSoundContainerPlaybackData>())
					{
						for (const ELevels Level : LevelsInOrder)
						{
							const bool bValueBoundNearer = IsLevelBoundNearer(Action, ContainerPath, Bound, Level, INDEX_NONE);
							CopyLevel(Play.Shared, *Resolved, Level, !bValueBoundNearer, OutShared);
						}
					}
				}

				if (Bound.SetsEntry(Play.EntryIndex))
				{
					// If the holder supplies the entry's wave and the entry no longer names the wave the play plays, as after the
					// binding replaced the container, then the entry's values are another wave's.
					const FSoundContainer& Resolved = GetSounds();
					const bool bHoldsWave = Resolved.SoundData.IsValidIndex(Play.EntryIndex) && Resolved.SoundData[Play.EntryIndex].SoundWave.Get() == &Wave;
					if (!bHoldsWave && !IsWaveBoundNearer(Action, ContainerPath, Bound, Play.EntryIndex))
					{
						continue;
					}

					if (const FSoundContainerEntryPlaybackData* ResolvedEntry = Resolved.GetEntryData<FSoundContainerEntryPlaybackData>(Play.EntryIndex))
					{
						for (const ELevels Level : LevelsInOrder)
						{
							const bool bValueBoundNearer = IsLevelBoundNearer(Action, ContainerPath, Bound, Level, Play.EntryIndex);
							CopyLevel(Play.Entry, *ResolvedEntry, Level, !bValueBoundNearer, OutEntry);
						}
					}
				}
			}
		}

		FSoundContainerEntryPlaybackData RandomizeEntryValues(const FSoundContainerEntryPlaybackData& Entry, float WaveDuration, ESubsonicPlaybackMode PlaybackMode, FSoundContainerRandomDeltas* OutDeltas)
		{
			using namespace SoundContainerPrivate;

			const FSoundContainerRandomDeltas Deltas = PickLevelDeltas(Entry);
			if (OutDeltas)
			{
				*OutDeltas = Deltas;
			}
			FSoundContainerEntryPlaybackData Played = MoveLevels(Entry, Deltas);

			// If a fade or the release moves, then it stays at zero or above, since a negative time has no length.
			Played.AttackTime = RandomizeTime(Entry.AttackTime, Entry.AttackTimeRandomOffset);
			Played.DecayTime = RandomizeTime(Entry.DecayTime, Entry.DecayTimeRandomOffset);
			Played.ReleaseTime = RandomizeTime(Entry.ReleaseTime, Entry.ReleaseTimeRandomOffset);

			// If the window's end moves, then it stays above zero, since zero would play to the end of the wave instead. An end
			// of zero stays so, as a bypassed filter does, since a random amount would cut a wave that plays to its end. If the
			// container loops, then the end stays as it is, since a loop plays the whole wave and never reaches it.
			constexpr float MinWindowSeconds = 0.01f;
			const bool bLoops = PlaybackMode == ESubsonicPlaybackMode::Loop;
			const bool bMovesStop = !bLoops && Entry.StopTime > 0.0f && Entry.StopTimeRandomOffset > 0.0f;
			if (bMovesStop)
			{
				Played.StopTime = FMath::Max(MinWindowSeconds, RandomizeValue(Entry.StopTime, Entry.StopTimeRandomOffset));
			}

			// If the window's start moves, then it stays before the window's end, which is the end of the wave for a window that
			// reaches it, or that a loop plays whole, so the play keeps something to play.
			if (Entry.StartTimeRandomOffset > 0.0f)
			{
				const float Duration = FMath::Max(0.0f, WaveDuration);
				const bool bEndsAtStop = !bLoops && Played.StopTime > 0.0f && (Duration <= 0.0f || Played.StopTime < Duration);
				const float WindowEnd = bEndsAtStop ? Played.StopTime : Duration;
				Played.StartTime = RandomizeTime(Entry.StartTime, Entry.StartTimeRandomOffset);
				if (WindowEnd > 0.0f)
				{
					Played.StartTime = FMath::Min(Played.StartTime, FMath::Max(0.0f, WindowEnd - MinWindowSeconds));
				}
			}

			// If the end moved, then it stays after the start, for the same reason.
			if (bMovesStop)
			{
				Played.StopTime = FMath::Max(Played.StopTime, Played.StartTime + MinWindowSeconds);
			}
			return Played;
		}

		FGeneratorSourceParameterStore MakeBuiltInParameterStore(const FSoundContainerPlaybackData& Shared, const FSoundContainerEntryPlaybackData& Entry)
		{
			const TPair<FName, float> Values[] =
			{
				{ BuiltInParameters::Volume, Shared.Volume },
				{ BuiltInParameters::PitchShift, Shared.PitchShift },
				{ BuiltInParameters::LowpassCutoff, Shared.LowpassCutoff },
				{ BuiltInParameters::HighpassCutoff, Shared.HighpassCutoff },
				{ BuiltInParameters::StartTime, Entry.StartTime },
				{ BuiltInParameters::StopTime, Entry.StopTime },
				{ BuiltInParameters::AttackTime, Entry.AttackTime },
				{ BuiltInParameters::DecayTime, Entry.DecayTime },
				{ BuiltInParameters::ReleaseTime, Entry.ReleaseTime }
			};

			TArray<FPropertyBagPropertyDesc> Descs;
			Descs.Reserve(UE_ARRAY_COUNT(Values));
			for (const TPair<FName, float>& Value : Values)
			{
				Descs.Emplace(Value.Key, EPropertyBagPropertyType::Float);
			}

			FGeneratorSourceParameterStore Store;
			Store.Parameters.AddProperties(Descs);
			for (const TPair<FName, float>& Value : Values)
			{
				Store.Parameters.SetValueFloat(Value.Key, Value.Value);
			}

			return Store;
		}

		void ForEachContainer(const UStruct& Struct, const void* Memory, TFunctionRef<void(const FSoundContainer&)> Func)
		{
			SoundContainerPrivate::VisitStruct(Struct, Memory, Func, 0);
		}

		void GatherWavesToLoadWithParent(const Core::FSubsonicEventCollectionDefinition& Collection, TArray<FSoftObjectPath>& OutPaths)
		{
			// A set keeps each path once without a scan of the paths gathered so far.
			TSet<FSoftObjectPath> Gathered(OutPaths);
			const auto GatherFromEvent = [&OutPaths, &Gathered](const Core::FSubsonicEvent& Event)
			{
				for (const Core::FSubsonicEventActionDefinition& Definition : Event.GetActionCollection())
				{
					// A disabled action never runs, so its waves are not asked for.
					if (!Definition.IsEnabled())
					{
						continue;
					}

					const TInstancedStruct<Core::FSubsonicEventActionBase>& Action = Definition.GetAction();
					if (const UScriptStruct* ActionStruct = Action.GetScriptStruct())
					{
						ForEachContainer(*ActionStruct, Action.GetMemory(), [&OutPaths, &Gathered](const FSoundContainer& Container)
						{
							if (Container.LoadBehavior != ESubsonicSoundContainerLoadBehavior::WithParent)
							{
								return;
							}

							for (const FSoundContainerEntry& Entry : Container.SoundData)
							{
								bool bIsGathered = false;
								if (!Entry.SoundWave.IsNull())
								{
									Gathered.Add(Entry.SoundWave.ToSoftObjectPath(), &bIsGathered);
									if (!bIsGathered)
									{
										OutPaths.Add(Entry.SoundWave.ToSoftObjectPath());
									}
								}
							}
						});
					}
				}
			};

			// Cooked collections fold their inherited events into their own at load.
#if WITH_EDITORONLY_DATA
			Collection.ForEachEffectiveEvent([&GatherFromEvent](FName /*EventName*/, const Core::FSubsonicEvent& Event, bool /*bIsInherited*/, const Core::FEventCollectionAncestorMetadata& /*Source*/)
			{
				GatherFromEvent(Event);
			});
#else
			for (const TPair<FName, Core::FSubsonicEvent>& EventPair : Collection.GetEvents())
			{
				GatherFromEvent(EventPair.Value);
			}
#endif // WITH_EDITORONLY_DATA
		}

		FName MakeEntryPropertyPath(FName ContainerPath, int32 Index)
		{
			TStringBuilder<96> Path;
			Path << ContainerPath << TEXT('.') << GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData) << TEXT('[') << Index << TEXT(']');
			return FName(Path);
		}

		FName MakeWavePropertyPath(FName ContainerPath, int32 Index)
		{
			TStringBuilder<128> Path;
			Path << MakeEntryPropertyPath(ContainerPath, Index) << TEXT('.') << GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave);
			return FName(Path);
		}

		void RegisterConsumer(const UScriptStruct& ActionStruct, const FSoundContainerConsumer& Consumer)
		{
			SoundContainerPrivate::GetConsumers().Add(ActionStruct.GetStructPathName(), Consumer);
		}

		void UnregisterConsumer(const UScriptStruct& ActionStruct)
		{
			SoundContainerPrivate::GetConsumers().Remove(ActionStruct.GetStructPathName());
		}

		const FSoundContainerConsumer* FindConsumer(const UScriptStruct& ActionStruct)
		{
			for (const UStruct* Struct = &ActionStruct; Struct; Struct = Struct->GetSuperStruct())
			{
				if (const FSoundContainerConsumer* Consumer = SoundContainerPrivate::GetConsumers().Find(Struct->GetStructPathName()))
				{
					return Consumer;
				}
			}
			return nullptr;
		}

#if WITH_EDITOR
		bool IsEntryWaveBound(const Core::FSubsonicEventActionBase& Action, FName ContainerPath, int32 EntryIndex)
		{
			TStringBuilder<96> EntriesPath;
			EntriesPath << ContainerPath << TEXT('.') << GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData);
			return !Action.GetBoundParameterForProperty(MakeWavePropertyPath(ContainerPath, EntryIndex)).IsNone()
				|| !Action.GetBoundParameterForProperty(MakeEntryPropertyPath(ContainerPath, EntryIndex)).IsNone()
				|| !Action.GetBoundParameterForProperty(FName(EntriesPath)).IsNone()
				|| !Action.GetBoundParameterForProperty(ContainerPath).IsNone();
		}

		bool RemoveBindingsPastEntries(Core::FSubsonicEventActionBase& Action, FName ContainerPath, int32 NumEntries)
		{
			// "<ContainerPath>.SoundData[<Index>]" and what follows it.
			const FString EntryPathPrefix = FString::Printf(TEXT("%s.%s["), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString());

			TArray<FName> DanglingPaths;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					const FString PathString = Path.ToString();
					if (!PathString.StartsWith(EntryPathPrefix, ESearchCase::CaseSensitive))
					{
						continue;
					}

					const int32 CloseIndex = PathString.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, EntryPathPrefix.Len());
					const FString Digits = CloseIndex == INDEX_NONE ? FString() : PathString.Mid(EntryPathPrefix.Len(), CloseIndex - EntryPathPrefix.Len());
					if (!Digits.IsEmpty() && Digits.IsNumeric() && FCString::Atoi(*Digits) >= NumEntries)
					{
						DanglingPaths.Add(Path);
					}
				}
			}

			for (const FName& Path : DanglingPaths)
			{
				Action.RemovePropertyBinding(Path);
			}

			return !DanglingPaths.IsEmpty();
		}

		bool IsContainerBound(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath)
		{
			return !Action.GetBoundParameterForProperty(ContainerPath).IsNone();
		}

		bool CanBindInContainer(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath, const FName PropertyPath)
		{
			// If the container is bound, then nothing inside it, the paths following it with a dot, takes a binding, since the
			// binding supplies all of it. Without case, as FNames compare.
			return PropertyPath == ContainerPath
				|| !IsContainerBound(Action, ContainerPath)
				|| !PropertyPath.ToString().StartsWith(ContainerPath.ToString() + TEXT("."), ESearchCase::IgnoreCase);
		}

		TArray<FName> FindBindingsInContainer(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath)
		{
			// The paths inside "<ContainerPath>", which follow it with a dot.
			const FString InsidePrefix = ContainerPath.ToString() + TEXT(".");
			TArray<FName> Paths;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					if (Path.ToString().StartsWith(InsidePrefix, ESearchCase::IgnoreCase))
					{
						Paths.Add(Path);
					}
				}
			}
			return Paths;
		}

		bool RemoveBindingsUnderBoundContainer(Core::FSubsonicEventActionBase& Action, const FName ContainerPath)
		{
			if (!IsContainerBound(Action, ContainerPath))
			{
				return false;
			}

			const TArray<FName> InsidePaths = FindBindingsInContainer(Action, ContainerPath);
			for (const FName& Path : InsidePaths)
			{
				Action.RemovePropertyBinding(Path);
			}
			return !InsidePaths.IsEmpty();
		}

		void ValidateContainerBindings(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			if (IsContainerBound(Action, ContainerPath) && !FindBindingsInContainer(Action, ContainerPath).IsEmpty())
			{
				OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
				{
					.Severity = Core::Validation::ESeverity::Warning,
					.Message = NSLOCTEXT("SubsonicEngine", "SoundContainer_BindingsUnderBoundContainer",
						"The sounds are bound to a parameter, which supplies everything in them, yet bindings inside them still override what it supplies. Remove them, or unbind the sounds."),
					.ProducerId = "ActionConfig"
				});
			}
		}

		bool IsBindingLeftOutByLoop(const FSoundContainer& Sounds, const FName ContainerPath, const FName PropertyPath)
		{
			if (Sounds.PlaybackMode != ESubsonicPlaybackMode::Loop)
			{
				return false;
			}

			// "<ContainerPath>.SoundData[<Index>].EntryData.StopTime" or ".DecayTime", the window's end and the fade
			// out to it, which a loop never reaches. Without case, as FNames compare.
			const FString EntriesPrefix = FString::Printf(TEXT("%s.%s["), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString());
			const FString PathString = PropertyPath.ToString();
			const int32 CloseIndex = PathString.StartsWith(EntriesPrefix, ESearchCase::IgnoreCase)
				? PathString.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, EntriesPrefix.Len())
				: INDEX_NONE;
			if (CloseIndex <= EntriesPrefix.Len())
			{
				return false;
			}

			const FString Digits = PathString.Mid(EntriesPrefix.Len(), CloseIndex - EntriesPrefix.Len());
			const FString ValuePrefix = FString::Printf(TEXT("].%s."), *GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, EntryData).ToString());
			const FString Rest = PathString.Mid(CloseIndex);
			return Algo::AllOf(Digits, [](const TCHAR Character) { return FChar::IsDigit(Character); })
				&& (Rest.Equals(ValuePrefix + GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, StopTime).ToString(), ESearchCase::IgnoreCase)
					|| Rest.Equals(ValuePrefix + GET_MEMBER_NAME_CHECKED(FSoundContainerEntryPlaybackData, DecayTime).ToString(), ESearchCase::IgnoreCase));
		}

		bool RemoveBindingsLeftOutByLoop(Core::FSubsonicEventActionBase& Action, const FSoundContainer& Sounds, const FName ContainerPath)
		{
			if (Sounds.PlaybackMode != ESubsonicPlaybackMode::Loop)
			{
				return false;
			}

			TArray<FName> LeftOutPaths;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					if (IsBindingLeftOutByLoop(Sounds, ContainerPath, Path))
					{
						LeftOutPaths.Add(Path);
					}
				}
			}

			for (const FName& Path : LeftOutPaths)
			{
				Action.RemovePropertyBinding(Path);
			}
			return !LeftOutPaths.IsEmpty();
		}

		TArray<FName> FindEntryValueBindings(const Core::FSubsonicEventActionBase& Action, const FName ContainerPath, const int32 EntryIndex)
		{
			// "<ContainerPath>.SoundData[<EntryIndex>].EntryData" and the paths under it, which follow it with a dot.
			const FString EntryDataPath = FString::Printf(TEXT("%s.%s[%d].%s"), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString(),
				EntryIndex, *GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, EntryData).ToString());
			TArray<FName> Paths;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					const FString PathString = Path.ToString();
					const bool bIsEntryData = PathString.Equals(EntryDataPath, ESearchCase::IgnoreCase);
					const bool bIsInsideEntryData = PathString.Len() > EntryDataPath.Len()
						&& PathString.StartsWith(EntryDataPath, ESearchCase::IgnoreCase)
						&& PathString[EntryDataPath.Len()] == TEXT('.');
					if (bIsEntryData || bIsInsideEntryData)
					{
						Paths.Add(Path);
					}
				}
			}
			return Paths;
		}

		bool ResetValuesOfBoundWaves(Core::FSubsonicEventActionBase& Action, FSoundContainer& Sounds, const FName ContainerPath)
		{
			bool bChanged = false;
			for (int32 EntryIndex = 0; EntryIndex < Sounds.SoundData.Num(); ++EntryIndex)
			{
				if (Action.GetBoundParameterForProperty(MakeWavePropertyPath(ContainerPath, EntryIndex)).IsNone())
				{
					continue;
				}

				for (const FName& Path : FindEntryValueBindings(Action, ContainerPath, EntryIndex))
				{
					Action.RemovePropertyBinding(Path);
					bChanged = true;
				}

				// The type conforming gave the values, at its defaults.
				TInstancedStruct<FSoundContainerEntryDataBase>& EntryData = Sounds.SoundData[EntryIndex].EntryData;
				const UScriptStruct* DataType = EntryData.GetScriptStruct();
				if (!DataType)
				{
					continue;
				}

				TInstancedStruct<FSoundContainerEntryDataBase> Defaults;
				Defaults.InitializeAsScriptStruct(DataType);
				if (!DataType->CompareScriptStruct(EntryData.GetMemory(), Defaults.GetMemory(), PPF_None))
				{
					EntryData = MoveTemp(Defaults);
					bChanged = true;
				}
			}
			return bChanged;
		}
#endif // WITH_EDITOR
	} // namespace SoundContainer
} // namespace UE::Subsonic
