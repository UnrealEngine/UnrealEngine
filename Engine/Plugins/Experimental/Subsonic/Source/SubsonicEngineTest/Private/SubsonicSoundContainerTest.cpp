// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "MetasoundSource.h"
#include "Sound/SoundWave.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace UE::Subsonic::Test
{
	namespace SoundContainerTestPrivate
	{
		USoundWave* MakeWave()
		{
			return NewObject<USoundWave>(GetTransientPackage());
		}

		FSoundContainerEntry MakeEntry(USoundWave* Wave)
		{
			FSoundContainerEntry Entry;
			Entry.SoundWave = Wave;
			return Entry;
		}

		template <typename ModeType>
		TInstancedStruct<FSoundContainerMode> MakeMode()
		{
			return TInstancedStruct<FSoundContainerMode>::Make<ModeType>();
		}

		// A consumer that lets a selector pick only plain waves, as Play Source does.
		FSoundContainerRules MakePlainWaveRules()
		{
			return FSoundContainerRules
			{
				.CanPlayAlone = [](const USoundWave&) { return true; },
				.CanSelect = [](const USoundWave& Wave) { return Wave.GetClass() == USoundWave::StaticClass(); },
				.ContainerMetadataType = FSoundContainerPlaybackMetadata::StaticStruct(),
				.EntryMetadataType = FSoundContainerEntryPlaybackMetadata::StaticStruct()
			};
		}
	} // namespace SoundContainerTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicSoundContainerTest, "Audio.Subsonic.Engine.SoundContainer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ModesPickAmongTheEntriesThatHoldAWave)
		{
			using namespace SoundContainerTestPrivate;

			FSoundContainerShuffle ShuffleState;
			bool bAskedForShuffle = false;
			const auto GetShuffleState = [&ShuffleState, &bAskedForShuffle]() -> FSoundContainerShuffle&
			{
				bAskedForShuffle = true;
				return ShuffleState;
			};

			// A new container is in Sound mode, which picks its one entry once it holds a wave. A wave a binding supplies counts,
			// as a consumer picks from the container ResolveParameter gives it.
			FSoundContainer Container;
			ASSERT_THAT(IsTrue(Container.IsMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(AreEqual(INDEX_NONE, Container.PickIndex(GetShuffleState)));
			Container.SoundData = { FSoundContainerEntry() };
			ASSERT_THAT(AreEqual(INDEX_NONE, Container.PickIndex(GetShuffleState)));
			Container.SoundData = { MakeEntry(MakeWave()) };
			ASSERT_THAT(AreEqual(0, Container.PickIndex(GetShuffleState)));
			ASSERT_THAT(IsFalse(bAskedForShuffle));

			// Without a mode nothing plays, and the selector base has no rule of its own.
			Container.Mode.Reset();
			ASSERT_THAT(AreEqual(INDEX_NONE, Container.PickIndex(GetShuffleState)));
			Container.Mode = MakeMode<FSoundContainerMode_Selector>();
			ASSERT_THAT(AreEqual(INDEX_NONE, Container.PickIndex(GetShuffleState)));

			// An empty entry is never picked, under either rule.
			Container.SoundData = { FSoundContainerEntry(), MakeEntry(MakeWave()) };
			for (const TInstancedStruct<FSoundContainerMode>& Rule : { MakeMode<FSoundContainerMode_Random>(), MakeMode<FSoundContainerMode_Shuffle>() })
			{
				Container.Mode = Rule;
				for (int32 Pick = 0; Pick < 16; ++Pick)
				{
					ASSERT_THAT(AreEqual(1, Container.PickIndex(GetShuffleState)));
				}
			}

			// Random reaches every entry: 300 picks miss one of three with odds of about 1 in 10^52. It never asks for the
			// shuffle, so the consumer keeps none for it.
			Container.Mode = MakeMode<FSoundContainerMode_Random>();
			Container.SoundData = { MakeEntry(MakeWave()), MakeEntry(MakeWave()), MakeEntry(MakeWave()) };
			bAskedForShuffle = false;
			TSet<int32> Picked;
			for (int32 Pick = 0; Pick < 300; ++Pick)
			{
				const int32 Index = Container.PickIndex(GetShuffleState);
				ASSERT_THAT(IsTrue(Container.SoundData.IsValidIndex(Index)));
				Picked.Add(Index);
			}
			ASSERT_THAT(AreEqual(3, Picked.Num()));
			ASSERT_THAT(IsFalse(bAskedForShuffle));
		}

		TEST_METHOD(ShufflePlaysEveryEntryOncePerPassAndNeverTwiceInARow)
		{
			constexpr int32 NumEntries = 5;
			constexpr int32 NumPasses = 50;
			const int32 Candidates[NumEntries] = { 0, 1, 2, 3, 4 };

			// A key per entry's wave, each entry naming a wave of its own.
			const uint32 WaveKeys[NumEntries] = { 10, 11, 12, 13, 14 };

			FSoundContainerShuffle Shuffle;
			int32 PreviousIndex = INDEX_NONE;
			TSet<FString> PassOrders;
			for (int32 Pass = 0; Pass < NumPasses; ++Pass)
			{
				TSet<int32> Played;
				FString PassOrder;
				for (int32 Play = 0; Play < NumEntries; ++Play)
				{
					const int32 Index = Shuffle.Next(Candidates, WaveKeys);
					ASSERT_THAT(IsTrue(Index >= 0 && Index < NumEntries));
					ASSERT_THAT(IsTrue(Index != PreviousIndex));
					Played.Add(Index);
					PassOrder.AppendInt(Index);
					PreviousIndex = Index;
				}

				ASSERT_THAT(AreEqual(NumEntries, Played.Num()));
				PassOrders.Add(PassOrder);
			}

			// Each pass is shuffled again: 50 passes of five entries all in one order is out of reach.
			ASSERT_THAT(IsTrue(PassOrders.Num() > 1));

			// One entry has nothing to alternate with, none gives nothing, and new candidates start a pass among them.
			const int32 OnlyEntry[] = { 3 };
			FSoundContainerShuffle OneEntry;
			ASSERT_THAT(AreEqual(3, OneEntry.Next(OnlyEntry, WaveKeys)));
			ASSERT_THAT(AreEqual(3, OneEntry.Next(OnlyEntry, WaveKeys)));
			ASSERT_THAT(AreEqual(INDEX_NONE, OneEntry.Next({ }, WaveKeys)));
			const int32 TwoEntries[] = { 0, 1 };
			const int32 Index = Shuffle.Next(TwoEntries, WaveKeys);
			ASSERT_THAT(IsTrue(Index == 0 || Index == 1));

			// The pass follows entries, not positions: once entry 1 has played, other candidates that still hold it start a
			// pass that never begins with it, though the count stays two.
			FSoundContainerShuffle Swapped;
			int32 Last = INDEX_NONE;
			for (int32 Play = 0; Play < 100 && Last != 1; ++Play)
			{
				Last = Swapped.Next(TwoEntries, WaveKeys);
			}
			ASSERT_THAT(AreEqual(1, Last));
			const int32 OtherTwoEntries[] = { 1, 2 };
			ASSERT_THAT(AreEqual(2, Swapped.Next(OtherTwoEntries, WaveKeys)));
		}

		TEST_METHOD(ShuffleNeverBeginsAPassWithTheWaveThatPlayedLastWhenEntriesShareIt)
		{
			// Entries 0 and 1 name one wave and entry 2 another, so a pass can begin with either entry of the wave that
			// just played.
			constexpr int32 NumEntries = 3;
			constexpr int32 NumPasses = 100;
			const int32 Candidates[NumEntries] = { 0, 1, 2 };
			const uint32 WaveKeys[NumEntries] = { 10, 10, 11 };

			FSoundContainerShuffle Shuffle;
			uint32 PreviousKey = 0;
			for (int32 Pass = 0; Pass < NumPasses; ++Pass)
			{
				for (int32 Play = 0; Play < NumEntries; ++Play)
				{
					const int32 Index = Shuffle.Next(Candidates, WaveKeys);
					ASSERT_THAT(IsTrue(Index >= 0 && Index < NumEntries));
					CA_ASSUME(Index >= 0 && Index < NumEntries);

					// Each pass takes the three once, so a pass begins every third play.
					if (Play == 0 && Pass > 0)
					{
						ASSERT_THAT(IsTrue(WaveKeys[Index] != PreviousKey));
					}
					PreviousKey = WaveKeys[Index];
				}
			}

			// When every entry names the wave that played last, a pass begins with it, as nothing else can.
			const uint32 OneWave[NumEntries] = { 10, 10, 10 };
			FSoundContainerShuffle SameWave;
			for (int32 Play = 0; Play < 2 * NumEntries; ++Play)
			{
				ASSERT_THAT(IsTrue(SameWave.Next(Candidates, OneWave) != INDEX_NONE));
			}
		}

		TEST_METHOD(ShuffleGoesOnPastAnEntryTakenAwayAndStartsOverWhenAnEntryNamesAnotherWave)
		{
			constexpr int32 NumEntries = 4;
			const int32 AllEntries[NumEntries] = { 0, 1, 2, 3 };
			const uint32 WaveKeys[NumEntries] = { 20, 21, 22, 23 };

			// The order of the pass under way, read off a copy, which goes on through it as the original would.
			FSoundContainerShuffle Shuffle;
			const int32 First = Shuffle.Next(AllEntries, WaveKeys);
			FSoundContainerShuffle Peek = Shuffle;
			const int32 Second = Peek.Next(AllEntries, WaveKeys);
			const int32 Third = Peek.Next(AllEntries, WaveKeys);
			const int32 Fourth = Peek.Next(AllEntries, WaveKeys);
			ASSERT_THAT(AreEqual(NumEntries, TSet<int32>({ First, Second, Third, Fourth }).Num()));

			// With the third taken away, as a binding that clears its wave does, the pass goes on past it rather than start
			// over: the next two plays are the second and the fourth.
			TArray<int32> WithoutThird(AllEntries, NumEntries);
			WithoutThird.Remove(Third);
			ASSERT_THAT(AreEqual(Second, Shuffle.Next(WithoutThird, WaveKeys)));
			ASSERT_THAT(AreEqual(Fourth, Shuffle.Next(WithoutThird, WaveKeys)));

			// The pass done, the next never begins with the wave that played last, nor does one an added entry starts.
			const int32 FiveEntries[] = { 0, 1, 2, 3, 4 };
			const uint32 FiveWaveKeys[] = { 20, 21, 22, 23, 24 };
			for (int32 Try = 0; Try < 20; ++Try)
			{
				FSoundContainerShuffle Copy = Shuffle;
				ASSERT_THAT(IsTrue(Copy.Next(AllEntries, WaveKeys) != Fourth));
				FSoundContainerShuffle Grown = Shuffle;
				ASSERT_THAT(IsTrue(Grown.Next(FiveEntries, FiveWaveKeys) != Fourth));
			}

			// The count kept, an entry that names another wave starts a new pass, which plays every entry once, beginning
			// with any but the wave that played last, wherever it moved. Here, one play into a pass, the wave that played
			// trades entries with the one the pass names next.
			FSoundContainerShuffle MidPass;
			const int32 Played = MidPass.Next(AllEntries, WaveKeys);
			FSoundContainerShuffle MidPassPeek = MidPass;
			const int32 NamedNext = MidPassPeek.Next(AllEntries, WaveKeys);
			TArray<uint32> MovedKeys(WaveKeys, NumEntries);
			const uint32 PlayedKey = MovedKeys[Played];
			MovedKeys.Swap(Played, NamedNext);
			TSet<int32> NewPass;
			for (int32 Play = 0; Play < NumEntries; ++Play)
			{
				const int32 Index = MidPass.Next(AllEntries, MovedKeys);
				ASSERT_THAT(IsTrue(MovedKeys.IsValidIndex(Index)));
				ASSERT_THAT(IsTrue(Play > 0 || MovedKeys[Index] != PlayedKey));
				NewPass.Add(Index);
			}
			ASSERT_THAT(AreEqual(NumEntries, NewPass.Num()));
		}

		TEST_METHOD(ShuffleNeverPlaysAWaveTwiceInARowWhenAnEditMovesItThoughTheCountHolds)
		{
			using namespace SoundContainerTestPrivate;

			FSoundContainerShuffle ShuffleState;
			const auto GetShuffleState = [&ShuffleState]() -> FSoundContainerShuffle&
			{
				return ShuffleState;
			};

			FSoundContainer Container;
			Container.SoundData = { MakeEntry(MakeWave()), MakeEntry(MakeWave()), MakeEntry(MakeWave()) };
			Container.Mode = MakeMode<FSoundContainerMode_Shuffle>();

			// The pass under way plays First now and Second next, as a copy of it shows.
			const int32 First = Container.PickIndex(GetShuffleState);
			ASSERT_THAT(IsTrue(Container.SoundData.IsValidIndex(First)));
			FSoundContainerShuffle Peek = ShuffleState;
			const int32 Second = Container.PickIndex([&Peek]() -> FSoundContainerShuffle& { return Peek; });
			ASSERT_THAT(IsTrue(Container.SoundData.IsValidIndex(Second) && Second != First));

			// Two waves trade entries between plays, as a removal and an addition, or a binding that swaps them, can make
			// them do: the entry the pass names next now holds the wave that just played, and the next play is another.
			const TSoftObjectPtr<USoundWave> JustPlayed = Container.SoundData[First].SoundWave;
			Swap(Container.SoundData[First].SoundWave, Container.SoundData[Second].SoundWave);
			const int32 Next = Container.PickIndex(GetShuffleState);
			ASSERT_THAT(IsTrue(Container.SoundData.IsValidIndex(Next)));
			ASSERT_THAT(IsTrue(Container.SoundData[Next].SoundWave != JustPlayed));
		}

		TEST_METHOD(ConformingFollowsTheConsumersRulesAndMetadataTypes)
		{
			using namespace SoundContainerTestPrivate;

			const FSoundContainerRules Rules = MakePlainWaveRules();
			USoundWave* Wave = MakeWave();
			USoundWave* OtherWave = MakeWave();

			// A selector empties, in place, an entry its consumer cannot select, so later entries keep the indices their
			// bindings name. Every entry, and the container, gets the metadata type the rules name.
			FSoundContainer Container;
			Container.SoundData = { MakeEntry(Wave), MakeEntry(NewObject<UMetaSoundSource>(GetTransientPackage())), MakeEntry(OtherWave) };
			Container.SetMode(MakeMode<FSoundContainerMode_Random>(), Rules);
			ASSERT_THAT(AreEqual(3, Container.SoundData.Num()));
			ASSERT_THAT(IsTrue(Container.SoundData[0].SoundWave.Get() == Wave));
			ASSERT_THAT(IsTrue(Container.SoundData[1].SoundWave.IsNull()));
			ASSERT_THAT(IsTrue(Container.SoundData[2].SoundWave.Get() == OtherWave));
			ASSERT_THAT(IsNotNull(Container.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>()));
			for (int32 Index = 0; Index < Container.SoundData.Num(); ++Index)
			{
				ASSERT_THAT(IsNotNull(Container.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(Index)));
			}

			// Metadata already of the named type keeps its values; Sound mode keeps only the first entry.
			Container.GetMutableEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)->StartTime = 0.5f;
			Container.SetMode(MakeMode<FSoundContainerMode_Sound>(), Rules);
			ASSERT_THAT(AreEqual(1, Container.SoundData.Num()));
			ASSERT_THAT(IsNear(0.5f, Container.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)->StartTime, UE_KINDA_SMALL_NUMBER));

			// Rules naming no types leave the metadata as it is: none stays none, and values stay.
			FSoundContainer Untyped;
			Untyped.SoundData = { MakeEntry(Wave) };
			Untyped.Conform(FSoundContainerRules());
			ASSERT_THAT(IsFalse(Untyped.ContainerMetadata.IsValid()));
			ASSERT_THAT(IsFalse(Untyped.SoundData[0].Metadata.IsValid()));

			Untyped.ContainerMetadata.InitializeAs<FSoundContainerPlaybackMetadata>();
			Untyped.ContainerMetadata.GetMutable<FSoundContainerPlaybackMetadata>().Volume = -3.0f;
			Untyped.SoundData[0].Metadata.InitializeAs<FSoundContainerEntryPlaybackMetadata>();
			Untyped.SoundData[0].Metadata.GetMutable<FSoundContainerEntryPlaybackMetadata>().StartTime = 0.25f;
			Untyped.Conform(FSoundContainerRules());
			ASSERT_THAT(IsNotNull(Untyped.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>()));
			ASSERT_THAT(IsNear(-3.0f, Untyped.ContainerMetadata.Get<FSoundContainerPlaybackMetadata>().Volume, UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNotNull(Untyped.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)));
			ASSERT_THAT(IsNear(0.25f, Untyped.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)->StartTime, UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(EntryValuesStackOnTheSharedOnes)
		{
			using namespace SoundContainer;

			ASSERT_THAT(IsNear(-9.0f, StackDecibels(-6.0f, -3.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(5.0f, StackSemitones(7.0f, -2.0f), UE_KINDA_SMALL_NUMBER));

			// The stricter filter wins, and a bypass, zero or less, gives way to the other cutoff.
			ASSERT_THAT(IsNear(400.0f, StackHighpassCutoff(200.0f, 400.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(400.0f, StackHighpassCutoff(400.0f, 200.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(300.0f, StackHighpassCutoff(0.0f, 300.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(300.0f, StackHighpassCutoff(300.0f, 0.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(0.0f, StackHighpassCutoff(0.0f, -10.0f), UE_KINDA_SMALL_NUMBER));

			ASSERT_THAT(IsNear(2000.0f, StackLowpassCutoff(2000.0f, 8000.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(2000.0f, StackLowpassCutoff(8000.0f, 2000.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(5000.0f, StackLowpassCutoff(0.0f, 5000.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(5000.0f, StackLowpassCutoff(5000.0f, 0.0f), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(0.0f, StackLowpassCutoff(0.0f, 0.0f), UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(BuiltInStoreTakesTheSharedLevelsAndTheEntrysWindow)
		{
			FSoundContainerPlaybackMetadata Shared;
			Shared.Volume = -6.0f;
			Shared.PitchShift = 7.0f;
			Shared.LowpassCutoff = 8000.0f;
			Shared.HighpassCutoff = 120.0f;

			// The entry's own level, pitch and cutoffs are the consumer's to stack, so none of them reaches the store.
			FSoundContainerEntryPlaybackMetadata Entry;
			Entry.Volume = -30.0f;
			Entry.PitchShift = -12.0f;
			Entry.LowpassCutoff = 50.0f;
			Entry.HighpassCutoff = 15000.0f;
			Entry.StartTime = 0.125f;
			Entry.StopTime = 2.5f;
			Entry.AttackTime = 0.25f;
			Entry.DecayTime = 0.75f;
			Entry.ReleaseTime = 1.5f;

			// Distinct values, so a field written under another's name fails.
			const TPair<FName, float> Expected[] =
			{
				{ BuiltInParameters::Volume, -6.0f },
				{ BuiltInParameters::PitchShift, 7.0f },
				{ BuiltInParameters::LowpassCutoff, 8000.0f },
				{ BuiltInParameters::HighpassCutoff, 120.0f },
				{ BuiltInParameters::StartTime, 0.125f },
				{ BuiltInParameters::StopTime, 2.5f },
				{ BuiltInParameters::AttackTime, 0.25f },
				{ BuiltInParameters::DecayTime, 0.75f },
				{ BuiltInParameters::ReleaseTime, 1.5f }
			};

			const FGeneratorSourceParameterStore Store = SoundContainer::MakeBuiltInParameterStore(Shared, Entry);
			ASSERT_THAT(AreEqual(static_cast<int32>(UE_ARRAY_COUNT(Expected)), Store.Parameters.GetNumPropertiesInBag()));

			for (const TPair<FName, float>& Value : Expected)
			{
				const FPropertyBagPropertyDesc* Desc = Store.Parameters.FindPropertyDescByName(Value.Key);
				ASSERT_THAT(IsNotNull(Desc));
				ASSERT_THAT(IsTrue(Desc->ValueType == EPropertyBagPropertyType::Float));

				const TValueOrError<float, EPropertyBagResult> Stored = Store.Parameters.GetValueFloat(Value.Key);
				ASSERT_THAT(IsTrue(Stored.HasValue()));
				ASSERT_THAT(IsNear(Value.Value, Stored.GetValue(), UE_KINDA_SMALL_NUMBER));
			}
		}

		TEST_METHOD(AContainerAnInstancedStructHoldsIsFound)
		{
			// A bag whose one member is an instanced struct holding a container itself, not a UStruct around one.
			FSoundContainer Container;
			Container.SoundData.SetNum(2);
			FInstancedPropertyBag Bag;
			Bag.AddProperty("Holder", EPropertyBagPropertyType::Struct, TBaseStructure<FInstancedStruct>::Get());
			const FInstancedStruct Holder = FInstancedStruct::Make(Container);
			Bag.SetValueStruct("Holder", FConstStructView(TBaseStructure<FInstancedStruct>::Get(), reinterpret_cast<const uint8*>(&Holder)));

			int32 NumFound = 0;
			int32 NumEntries = 0;
			SoundContainer::ForEachContainer(*Bag.GetPropertyBagStruct(), Bag.GetValue().GetMemory(), [&NumFound, &NumEntries](const FSoundContainer& Found)
			{
				++NumFound;
				NumEntries = Found.SoundData.Num();
			});
			ASSERT_THAT(AreEqual(1, NumFound));
			ASSERT_THAT(AreEqual(2, NumEntries));
		}

		TEST_METHOD(ContainersAreFoundInsideAnActionAndGatheredWhenTheyLoadWithTheCollection)
		{
			const FSoftObjectPath FirstPath(TEXT("/Game/SubsonicTest/First.First"));
			const FSoftObjectPath SecondPath(TEXT("/Game/SubsonicTest/Second.Second"));

			TInstancedStruct<Core::FSubsonicEventActionBase> Action = TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicEventAction_GeneratorSourcePlay>();
			FSoundContainer& Sounds = Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds;
			Sounds.SoundData.SetNum(3);
			Sounds.SoundData[0].SoundWave = TSoftObjectPtr<USoundWave>(FirstPath);
			Sounds.SoundData[2].SoundWave = TSoftObjectPtr<USoundWave>(SecondPath);

			// The container sits inside the action's Context, and the walk finds it there.
			TArray<const FSoundContainer*> Found;
			SoundContainer::ForEachContainer(*Action.GetScriptStruct(), Action.GetMemory(), [&Found](const FSoundContainer& Container)
			{
				Found.Add(&Container);
			});
			ASSERT_THAT(AreEqual(1, Found.Num()));
			ASSERT_THAT(IsTrue(Found[0] == &Sounds));

#if WITH_EDITOR
			// Gathering visits the collection's events, and takes each wave once, leaving out the empty entry.
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const FName EventName = "GatherTest";
			Definition.AddEvent(EventName);
			const Core::FEventHandle EventHandle = { .Collection = Collection->GetHandle(), .EventName = EventName };
			for (int32 Copy = 0; Copy < 2; ++Copy)
			{
				if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
				{
					ActionDefinition->SetAction(Action);
				}
			}

			TArray<FSoftObjectPath> Paths;
			SoundContainer::GatherWavesToLoadWithCollection(Definition, Paths);
			ASSERT_THAT(AreEqual(2, Paths.Num()));
			ASSERT_THAT(IsTrue(Paths.Contains(FirstPath) && Paths.Contains(SecondPath)));

			// A container that loads on selection asks for nothing up front.
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			for (Core::FSubsonicEventActionDefinition& ActionDefinition : Event->GetMutableActionCollection())
			{
				static_cast<FSubsonicEventAction_GeneratorSourcePlay*>(ActionDefinition.GetMutableActionBase())->Context.Sounds.LoadBehavior = ESubsonicSoundContainerLoadBehavior::OnExecution;
			}
			Paths.Reset();
			SoundContainer::GatherWavesToLoadWithCollection(Definition, Paths);
			ASSERT_THAT(AreEqual(0, Paths.Num()));

			// Nor does one on a disabled action, which never runs.
			for (Core::FSubsonicEventActionDefinition& ActionDefinition : Event->GetMutableActionCollection())
			{
				static_cast<FSubsonicEventAction_GeneratorSourcePlay*>(ActionDefinition.GetMutableActionBase())->Context.Sounds.LoadBehavior = ESubsonicSoundContainerLoadBehavior::WithCollection;
				ActionDefinition.SetEnabled(false);
			}
			Paths.Reset();
			SoundContainer::GatherWavesToLoadWithCollection(Definition, Paths);
			ASSERT_THAT(AreEqual(0, Paths.Num()));
#endif // WITH_EDITOR
		}

		TEST_METHOD(AnObjectParameterDrivesASoftWaveButASoftOneNeverDrivesAnObject)
		{
			using namespace SoundContainerTestPrivate;
			using namespace Core::BindingUtils;

			const FName ObjectName = "ObjectWave";
			const FName SoftName = "SoftWave";
			FInstancedPropertyBag Bag;
			Bag.AddProperty(ObjectName, EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Bag.AddProperty(SoftName, EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass());

			USoundWave* Wave = MakeWave();
			ASSERT_THAT(IsTrue(Bag.SetValueObject(ObjectName, Wave) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Bag.SetValueSoftPath(SoftName, Wave) == EPropertyBagResult::Success));

			const FProperty* ObjectParameter = Bag.FindPropertyDescByName(ObjectName)->CachedProperty;
			const FProperty* SoftParameter = Bag.FindPropertyDescByName(SoftName)->CachedProperty;
			const void* BagMemory = Bag.GetValue().GetMemory();

			// An object member to drive, standing in for an action's.
			const FName TargetName = "TargetWave";
			FInstancedPropertyBag Targets;
			Targets.AddProperty(TargetName, EPropertyBagPropertyType::Object, USoundWave::StaticClass());

			const FProperty* SoftTarget = FSoundContainerEntry::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave));
			const FProperty* ObjectTarget = Targets.FindPropertyDescByName(TargetName)->CachedProperty;
			ASSERT_THAT(IsTrue(SoftTarget && SoftTarget->IsA<FSoftObjectProperty>()));
			ASSERT_THAT(IsTrue(ObjectTarget && ObjectTarget->IsA<FObjectProperty>()));

			// The asserts return on a null target, which static analysis cannot see through IsTrue.
			CA_ASSUME(SoftTarget && ObjectTarget);

			// An object parameter stores its object's path in a soft wave.
			ASSERT_THAT(IsTrue(ArePropertiesBindingCompatible(ObjectParameter, SoftTarget)));
			FSoundContainerEntry FromObject;
			ASSERT_THAT(IsTrue(CopyCompatibleValue(ObjectParameter, ObjectParameter->ContainerPtrToValuePtr<void>(BagMemory), SoftTarget, SoftTarget->ContainerPtrToValuePtr<void>(&FromObject))));
			ASSERT_THAT(IsTrue(FromObject.SoundWave.Get() == Wave));

			// A soft parameter copies into a soft wave as it is.
			ASSERT_THAT(IsTrue(ArePropertiesBindingCompatible(SoftParameter, SoftTarget)));
			FSoundContainerEntry FromSoft;
			ASSERT_THAT(IsTrue(CopyCompatibleValue(SoftParameter, SoftParameter->ContainerPtrToValuePtr<void>(BagMemory), SoftTarget, SoftTarget->ContainerPtrToValuePtr<void>(&FromSoft))));
			ASSERT_THAT(IsTrue(FromSoft.SoundWave.ToSoftObjectPath() == FSoftObjectPath(Wave)));

			// A soft parameter would need a load to drive an object, so it never binds to one, and copies nothing.
			ASSERT_THAT(IsFalse(ArePropertiesBindingCompatible(SoftParameter, ObjectTarget)));
			void* TargetMemory = Targets.GetMutableValue().GetMemory();
			ASSERT_THAT(IsFalse(CopyCompatibleValue(SoftParameter, SoftParameter->ContainerPtrToValuePtr<void>(BagMemory), ObjectTarget, ObjectTarget->ContainerPtrToValuePtr<void>(TargetMemory))));
			const TValueOrError<UObject*, EPropertyBagResult> Untouched = Targets.GetValueObject(TargetName);
			ASSERT_THAT(IsTrue(Untouched.HasValue() && Untouched.GetValue() == nullptr));

			// An object parameter still drives an object target.
			ASSERT_THAT(IsTrue(ArePropertiesBindingCompatible(ObjectParameter, ObjectTarget)));
		}
	};
} // namespace UE::Subsonic::Test
