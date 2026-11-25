// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSoundContainer.h"

#include "Algo/AllOf.h"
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

		if (Rules.ContainerMetadataType && ContainerMetadata.GetScriptStruct() != Rules.ContainerMetadataType)
		{
			ContainerMetadata.InitializeAsScriptStruct(Rules.ContainerMetadataType);
		}

		if (Rules.EntryMetadataType)
		{
			for (FSoundContainerEntry& Entry : SoundData)
			{
				if (Entry.Metadata.GetScriptStruct() != Rules.EntryMetadataType)
				{
					Entry.Metadata.InitializeAsScriptStruct(Rules.EntryMetadataType);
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

	namespace SoundContainer
	{
		uint32 GetWaveKey(const FSoundContainerEntry& Entry)
		{
			return GetTypeHash(Entry.SoundWave.ToSoftObjectPath());
		}

		TOptional<FWindowEndTiming> TimeWindowEnd(const FSoundContainerEntryPlaybackMetadata& Entry, float WaveDuration, float Position, float PitchRatio)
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

		FGeneratorSourceParameterStore MakeBuiltInParameterStore(const FSoundContainerPlaybackMetadata& Shared, const FSoundContainerEntryPlaybackMetadata& Entry)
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

		void GatherWavesToLoadWithCollection(const Core::FSubsonicEventCollectionDefinition& Collection, TArray<FSoftObjectPath>& OutPaths)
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
							if (Container.LoadBehavior != ESubsonicSoundContainerLoadBehavior::WithCollection)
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
#endif // WITH_EDITOR
	} // namespace SoundContainer
} // namespace UE::Subsonic
