// Copyright Epic Games, Inc. All Rights Reserved.

#include "Algo/AllOf.h"
#include "CQTest.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicNameTypes.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic::Editor::Test
{
	namespace NameTypesTestPrivate
	{
		const FName GeneratorSourceType = "GeneratorSource";
		const FName AudioComponentType = "AudioComponent";

		// Most standard actions are private to SubsonicEngine, so they are found by path.
		const UScriptStruct* FindEngineAction(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}

		// Constructed through reflection: the actions' virtuals are not exported, so a stack instance would not link.
		template <typename ActionType>
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeSourceAction(FName Name)
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(ActionType::StaticStruct());
			Action.template GetMutablePtr<ActionType>()->Name = Name;
			return Action;
		}

		TInstancedStruct<Core::FSubsonicEventActionBase> MakeReflectedAction(const UScriptStruct& ActionStruct, FName Name)
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(&ActionStruct);
			NameTypes::SetSlotName(ActionStruct, Action.GetMutableMemory(), "Name", Name);
			return Action;
		}

		void AddAction(USubsonicEventCollection& Collection, FName EventName, TInstancedStruct<Core::FSubsonicEventActionBase> Action)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			if (!Definition.ContainsEvent(EventName))
			{
				Definition.AddEvent(EventName);
			}

			const Core::FEventHandle EventHandle = { .Collection = Collection.GetHandle(), .EventName = EventName };
			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
			{
				ActionDefinition->SetAction(MoveTemp(Action));
			}
		}

		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage());
		}

		FString NamesToString(const TArray<FName>& Names)
		{
			return FString::JoinBy(Names, TEXT(", "), [](const FName& Name)
			{
				return Name.ToString();
			});
		}

		bool HasExactly(const TArray<FName>& Actual, std::initializer_list<FName> Expected)
		{
			return Actual.Num() == static_cast<int32>(Expected.size())
				&& Algo::AllOf(Expected, [&Actual](FName Name)
				{
					return Actual.Contains(Name);
				});
		}
	} // namespace NameTypesTestPrivate

	TEST_CLASS_WITH_FLAGS(NameTypesTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(StandardActionsMarkTheirNameWithTheDataTheyAddress)
		{
			using namespace NameTypesTestPrivate;

			for (const UScriptStruct* SourceStruct : { FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), FSubsonicEventAction_GeneratorSourceSetParameters::StaticStruct(), FSubsonicEventAction_GeneratorSourceStop::StaticStruct() })
			{
				const TArray<NameTypes::FNameSlot> Slots = NameTypes::FindNameSlots(*SourceStruct);
				ASSERT_THAT(AreEqual(1, Slots.Num(), SourceStruct->GetName()));
				ASSERT_THAT(AreEqual(FName("Name"), Slots[0].PropertyName));
				ASSERT_THAT(AreEqual(GeneratorSourceType, Slots[0].NameType));
			}

			// The Audio Component actions, the MetaSound Template actions that play on the same pool, and the
			// one-modifier shells, which inherit the member from their abstract base.
			for (const TCHAR* StructName : { TEXT("SubsonicEventAction_AudioComponentModify"), TEXT("SubsonicEventAction_AudioComponentPlay"), TEXT("SubsonicEventAction_AudioComponentStop"),
				TEXT("SubsonicEventAction_MetaSoundTemplatePlay"), TEXT("SubsonicEventAction_MetaSoundTemplateStop"), TEXT("SubsonicEventAction_AudioComponentSetSound") })
			{
				const UScriptStruct* ComponentStruct = FindEngineAction(StructName);
				ASSERT_THAT(IsNotNull(ComponentStruct, StructName));
				const TArray<NameTypes::FNameSlot> Slots = NameTypes::FindNameSlots(*ComponentStruct);
				ASSERT_THAT(AreEqual(1, Slots.Num(), StructName));
				ASSERT_THAT(AreEqual(AudioComponentType, Slots[0].NameType));
			}
		}

		TEST_METHOD(OnlyMarkedNameMembersAreSlots)
		{
			using namespace NameTypesTestPrivate;

			// The transient MetaSound's SoundName is a plain FName, and the delay actions are not offered names.
			const UScriptStruct* PlayTemplate = FindEngineAction(TEXT("SubsonicEventAction_MetaSoundTemplatePlay"));
			ASSERT_THAT(IsNotNull(PlayTemplate));
			ASSERT_THAT(AreEqual(1, NameTypes::FindNameSlots(*PlayTemplate).Num()));
			ASSERT_THAT(IsNotNull(FindFProperty<FNameProperty>(PlayTemplate, "SoundName")));

			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			ASSERT_THAT(IsTrue(NameTypes::FindNameSlots(*DelayEvent).IsEmpty()));
		}

		TEST_METHOD(CollectNamesSpansSiblingEventsAndReferencedCollections)
		{
			using namespace NameTypesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "ParentEvent", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("ParentSource"));

			USubsonicEventCollection* Child = MakeCollection();
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("ChildSource"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("ChildSource"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("OtherSource"));
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			// Each name once, wherever it is authored, and the parent's names do not leak the other way.
			const TArray<FName> ChildNames = NameTypes::CollectNames(Child->GetDefinition(), GeneratorSourceType);
			ASSERT_THAT(IsTrue(HasExactly(ChildNames, { "ParentSource", "ChildSource", "OtherSource" }), NamesToString(ChildNames)));

			const TArray<FName> ParentNames = NameTypes::CollectNames(Parent->GetDefinition(), GeneratorSourceType);
			ASSERT_THAT(IsTrue(HasExactly(ParentNames, { "ParentSource" })));
		}

		TEST_METHOD(CollectNamesKeepsTypesApart)
		{
			using namespace NameTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_AudioComponentPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Source"));
			AddAction(*Collection, "Play", MakeReflectedAction(*PlayComponent, "Component"));

			const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
			ASSERT_THAT(IsTrue(HasExactly(NameTypes::CollectNames(Definition, GeneratorSourceType), { "Source" })));
			ASSERT_THAT(IsTrue(HasExactly(NameTypes::CollectNames(Definition, AudioComponentType), { "Component" })));
			ASSERT_THAT(IsTrue(NameTypes::CollectNames(Definition, "ModulationMix").IsEmpty()));
		}

		TEST_METHOD(CollectNamesSkipsActionsWithNoName)
		{
			using namespace NameTypesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>(NAME_None));

			ASSERT_THAT(IsTrue(NameTypes::CollectNames(Collection->GetDefinition(), GeneratorSourceType).IsEmpty()));
		}

		TEST_METHOD(CollectNamesFollowsALocalEventOverridingAnInheritedOne)
		{
			using namespace NameTypesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("InheritedSource"));

			USubsonicEventCollection* Child = MakeCollection();
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("OverridingSource"));
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			// The executor runs the child's Play, so the name only the shadowed parent event authors names nothing.
			ASSERT_THAT(IsTrue(HasExactly(NameTypes::CollectNames(Child->GetDefinition(), GeneratorSourceType), { "OverridingSource" })));
		}

		TEST_METHOD(SlotNamesAreWrittenInSlotOrder)
		{
			using namespace NameTypesTestPrivate;

			const UScriptStruct* StopStruct = FSubsonicEventAction_GeneratorSourceStop::StaticStruct();
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(StopStruct);

			// An entry beyond the slots is ignored, as is a slot with no entry.
			NameTypes::SetSlotNames(*StopStruct, Action.GetMutableMemory(), TArray<FName> { "Source", "Surplus" });
			ASSERT_THAT(AreEqual(FName("Source"), Action.GetPtr<FSubsonicEventAction_GeneratorSourceStop>()->Name));
			ASSERT_THAT(AreEqual(FName("Source"), NameTypes::GetSlotName(*StopStruct, Action.GetMemory(), "Name")));
			ASSERT_THAT(AreEqual(FName(NAME_None), NameTypes::GetSlotName(*StopStruct, Action.GetMemory(), "NotAMember")));
		}

		TEST_METHOD(RecencyListsRecentNamesFirstThenTheRestAlphabetically)
		{
			using namespace NameTypesTestPrivate;

			NameTypes::FNameRecency Recency;
			Recency.Touch(GeneratorSourceType, "Beta");
			Recency.Touch(GeneratorSourceType, "Delta");
			Recency.Touch(GeneratorSourceType, "Beta");
			Recency.Touch(GeneratorSourceType, "Gone");

			// A recent name nothing offers is not listed, and one type's recency does not order another's.
			TArray<FName> Names = { "Echo", "Alpha", "Delta", "Beta", "Charlie" };
			Recency.Sort(GeneratorSourceType, Names);
			ASSERT_THAT(IsTrue(Names == TArray<FName> { "Beta", "Delta", "Alpha", "Charlie", "Echo" }, NamesToString(Names)));

			TArray<FName> OtherTypeNames = { "Echo", "Alpha", "Delta", "Beta", "Charlie" };
			Recency.Sort(AudioComponentType, OtherTypeNames);
			ASSERT_THAT(IsTrue(OtherTypeNames == TArray<FName> { "Alpha", "Beta", "Charlie", "Delta", "Echo" }, NamesToString(OtherTypeNames)));
		}

		TEST_METHOD(RecencyIgnoresUnnamedUse)
		{
			using namespace NameTypesTestPrivate;

			NameTypes::FNameRecency Recency;
			Recency.Touch(GeneratorSourceType, NAME_None);
			Recency.Touch(NAME_None, "Beta");

			TArray<FName> Names = { "Beta", "Alpha" };
			Recency.Sort(GeneratorSourceType, Names);
			ASSERT_THAT(IsTrue(Names == TArray<FName> { "Alpha", "Beta" }));
		}

		TEST_METHOD(RecencyListsTheSpellingOfferedNotTheOneRemembered)
		{
			using namespace NameTypesTestPrivate;

			// Equal across case, so remembered either way, but the list should read as the actions that author the name.
			NameTypes::FNameRecency Recency;
			Recency.Touch(GeneratorSourceType, "caseprobename");

			TArray<FName> Names = { "CaseProbeName" };
			Recency.Sort(GeneratorSourceType, Names);
			ASSERT_THAT(AreEqual(1, Names.Num()));
			ASSERT_THAT(AreEqual(FString("CaseProbeName"), Names[0].ToString()));
		}

		TEST_METHOD(RecencyForgetsTheLeastRecentNamesPastItsLimit)
		{
			using namespace NameTypesTestPrivate;

			NameTypes::FNameRecency Recency;
			const int32 NumTouched = NameTypes::FNameRecency::MaxRecentNames + 6;
			for (int32 Index = 0; Index < NumTouched; ++Index)
			{
				Recency.Touch(GeneratorSourceType, FName(*FString::Printf(TEXT("Name%02d"), Index)));
			}

			// The first six fell off, so they sort alphabetically; the rest are still ordered by use.
			TArray<FName> Forgotten = { "Name01", "Name00" };
			Recency.Sort(GeneratorSourceType, Forgotten);
			ASSERT_THAT(IsTrue(Forgotten == TArray<FName> { "Name00", "Name01" }));

			TArray<FName> Remembered = { "Name07", "Name06" };
			Recency.Sort(GeneratorSourceType, Remembered);
			ASSERT_THAT(IsTrue(Remembered == TArray<FName> { "Name07", "Name06" }));
		}

		TEST_METHOD(ANameCarriesOverToAnActionOfTheSameType)
		{
			using namespace NameTypesTestPrivate;

			const TInstancedStruct<Core::FSubsonicEventActionBase> Play = MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps");

			const TArray<FName> ToStop = NameTypes::GetCarriedNames(*FSubsonicEventAction_GeneratorSourceStop::StaticStruct(), &Play);
			ASSERT_THAT(IsTrue(ToStop == TArray<FName> { "Footsteps" }));

			// Another type's pool does not hold the name.
			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_AudioComponentPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));
			const TArray<FName> ToComponent = NameTypes::GetCarriedNames(*PlayComponent, &Play);
			ASSERT_THAT(IsTrue(ToComponent == TArray<FName> { NAME_None }));
		}

		TEST_METHOD(NothingCarriesOverWithoutAPreviousAction)
		{
			using namespace NameTypesTestPrivate;

			ASSERT_THAT(IsTrue(NameTypes::GetCarriedNames(*FSubsonicEventAction_GeneratorSourceStop::StaticStruct(), nullptr) == TArray<FName> { NAME_None }));

			// A type with no name member has nothing to carry into.
			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			const TInstancedStruct<Core::FSubsonicEventActionBase> Play = MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps");
			ASSERT_THAT(IsTrue(NameTypes::GetCarriedNames(*DelayEvent, &Play).IsEmpty()));
		}

		TEST_METHOD(TypedTextIsTrimmedIntoAName)
		{
			ASSERT_THAT(AreEqual(FName("Footsteps"), NameTypes::ParseName(TEXT("  Footsteps\t"))));
			ASSERT_THAT(AreEqual(FName("Foot steps"), NameTypes::ParseName(TEXT("Foot steps"))));
			ASSERT_THAT(IsTrue(NameTypes::GetNameError(TEXT("Footsteps")).IsEmpty()));
		}

		TEST_METHOD(BlankTextNamesNothingWithoutAnError)
		{
			ASSERT_THAT(IsTrue(NameTypes::ParseName(FString()).IsNone()));
			ASSERT_THAT(IsTrue(NameTypes::ParseName(TEXT("   ")).IsNone()));
			ASSERT_THAT(IsTrue(NameTypes::GetNameError(FString()).IsEmpty()));
			ASSERT_THAT(IsTrue(NameTypes::GetNameError(TEXT("   ")).IsEmpty()));
		}

		TEST_METHOD(TextThatCannotBeANameIsRejected)
		{
			// "None" is how an FName spells an unset name, in any case.
			ASSERT_THAT(IsFalse(NameTypes::GetNameError(TEXT("None")).IsEmpty()));
			ASSERT_THAT(IsFalse(NameTypes::GetNameError(TEXT(" none ")).IsEmpty()));
			ASSERT_THAT(IsTrue(NameTypes::ParseName(TEXT("None")).IsNone()));

			const FString TooLong = FString::ChrN(NAME_SIZE, TEXT('a'));
			ASSERT_THAT(IsFalse(NameTypes::GetNameError(TooLong).IsEmpty()));
			ASSERT_THAT(IsTrue(NameTypes::ParseName(TooLong).IsNone()));
		}

		TEST_METHOD(RenameReachesOnlyThePoolInTheCollectionsOwnEvents)
		{
			using namespace NameTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_AudioComponentPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "ParentEvent", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));

			USubsonicEventCollection* Child = MakeCollection();
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Music"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Other"));
			AddAction(*Child, "Play", MakeReflectedAction(*PlayComponent, "Music"));
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			ASSERT_THAT(AreEqual(2, NameTypes::RenameName(Child->GetMutableDefinition(), GeneratorSourceType, "Music", "Score")));

			// The referenced collection keeps its Music, which the child still lists, and the other type's pool keeps its own.
			const TArray<FName> ChildNames = NameTypes::CollectNames(Child->GetDefinition(), GeneratorSourceType);
			ASSERT_THAT(IsTrue(HasExactly(ChildNames, { "Score", "Other", "Music" }), NamesToString(ChildNames)));
			ASSERT_THAT(IsTrue(HasExactly(NameTypes::CollectNames(Parent->GetDefinition(), GeneratorSourceType), { "Music" })));
			ASSERT_THAT(IsTrue(HasExactly(NameTypes::CollectNames(Child->GetDefinition(), AudioComponentType), { "Music" })));
		}

		TEST_METHOD(RenameFollowsEverySpellingOfTheName)
		{
			using namespace NameTypesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("music"));
			AddAction(*Collection, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Music"));

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			ASSERT_THAT(AreEqual(2, NameTypes::RenameName(Definition, GeneratorSourceType, "MUSIC", "Score")));

			// A rename to another spelling of the same name corrects every action's.
			ASSERT_THAT(AreEqual(2, NameTypes::RenameName(Definition, GeneratorSourceType, "Score", "SCORE")));
			for (const FName EventName : { FName("Play"), FName("Stop") })
			{
				const Core::FSubsonicEvent* Event = Definition.FindEvent(EventName);
				ASSERT_THAT(IsNotNull(Event));
				const TInstancedStruct<Core::FSubsonicEventActionBase>& Action = Event->GetActionCollection()[0].GetAction();
				ASSERT_THAT(AreEqual(FString(TEXT("SCORE")), NameTypes::GetSlotName(*Action.GetScriptStruct(), Action.GetMemory(), "Name").ToString()));
			}
		}

		TEST_METHOD(RenameRefusesANameThePoolAlreadyHas)
		{
			// Renaming to it would merge two pools; another spelling of the old name is the same name.
			const TArray<FName> ExistingNames = { "Music", "Score" };
			ASSERT_THAT(IsFalse(NameTypes::GetRenameError(TEXT("Score"), "Music", ExistingNames).IsEmpty()));
			ASSERT_THAT(IsFalse(NameTypes::GetRenameError(TEXT(" score "), "Music", ExistingNames).IsEmpty()));
			ASSERT_THAT(IsTrue(NameTypes::GetRenameError(TEXT("music"), "Music", ExistingNames).IsEmpty()));
			ASSERT_THAT(IsTrue(NameTypes::GetRenameError(TEXT("Theme"), "Music", ExistingNames).IsEmpty()));
			ASSERT_THAT(IsFalse(NameTypes::GetRenameError(TEXT("None"), "Music", ExistingNames).IsEmpty()));
		}

		TEST_METHOD(NameTypesAreReadAsWords)
		{
			ASSERT_THAT(AreEqual(FString("Audio Component"), NameTypes::GetDisplayName("AudioComponent").ToString()));
			ASSERT_THAT(AreEqual(FString("Generator Source"), NameTypes::GetDisplayName("GeneratorSource").ToString()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
