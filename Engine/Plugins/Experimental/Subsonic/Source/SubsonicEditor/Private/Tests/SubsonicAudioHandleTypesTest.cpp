// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AllOf.h"
#include "CQTest.h"
#include "ScopedTransaction.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEditorTestTransactions.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic::Editor::Test
{
	namespace AudioHandleTypesTestPrivate
	{
		// Recency keys a handle type by its struct's path; any two keys tell types apart.
		const FName RecencyKey = "GeneratorSourceHandle";
		const FName OtherRecencyKey = "ActiveSoundHandle";

		const UScriptStruct& GeneratorSourceType()
		{
			return *FGeneratorSourceHandle::StaticStruct();
		}

		const UScriptStruct& ActiveSoundType()
		{
			return *FActiveSoundHandle::StaticStruct();
		}

		// Most standard actions are private to SubsonicEngine, so they are found by path.
		const UScriptStruct* FindEngineAction(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}

		// Constructed through reflection: the actions' virtuals are not exported, so a stack instance would not link.
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeReflectedAction(const UScriptStruct& ActionStruct, FName Name)
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(&ActionStruct);
			AudioHandleTypes::SetSlotName(Action.GetMutable(), "Handle", Name);
			return Action;
		}

		template <typename ActionType>
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeSourceAction(FName Name)
		{
			return MakeReflectedAction(*ActionType::StaticStruct(), Name);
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

		// Transactional, as the editor makes every collection it opens; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
		}

		void AddFloatParameter(USubsonicEventCollection& Collection, FName Name)
		{
			Collection.GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty(Name, EPropertyBagPropertyType::Float);
		}

		const FPropertyBagPropertyDesc* FindLocalEntry(const USubsonicEventCollection& Collection, FName Name)
		{
			return Collection.GetDefinition().GetParameters().FindPropertyDescByName(Name);
		}

		FName GetActionName(const USubsonicEventCollection& Collection, FName EventName, int32 ActionIndex = 0)
		{
			const Core::FSubsonicEvent* Event = Collection.GetDefinition().FindEvent(EventName);
			const Core::FSubsonicEventActionBase* Action = Event && Event->GetActionCollection().IsValidIndex(ActionIndex) ? Event->GetActionCollection()[ActionIndex].GetAction().GetPtr() : nullptr;
			return Action ? AudioHandleTypes::GetSlotName(*Action, "Handle") : FName();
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
	} // namespace AudioHandleTypesTestPrivate

	TEST_CLASS_WITH_FLAGS(AudioHandleTypesTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(StandardActionsNameObjectsWithTheirDataStoresHandleType)
		{
			using namespace AudioHandleTypesTestPrivate;

			for (const UScriptStruct* SourceStruct : { FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), FSubsonicEventAction_GeneratorSourceSetParameters::StaticStruct(), FSubsonicEventAction_GeneratorSourceStop::StaticStruct() })
			{
				const TArray<AudioHandleTypes::FAudioHandleSlot> Slots = AudioHandleTypes::FindAudioHandleSlots(*SourceStruct);
				ASSERT_THAT(AreEqual(1, Slots.Num(), SourceStruct->GetName()));
				ASSERT_THAT(AreEqual(FName("Handle"), Slots[0].MemberPath));
				ASSERT_THAT(IsTrue(Slots[0].HandleType == &GeneratorSourceType()));
			}

			// The Sound actions, the MetaSound Template actions that play on the same sounds, and the
			// one-modifier shells, which inherit the member from their abstract base.
			for (const TCHAR* StructName : { TEXT("SubsonicEventAction_ActiveSoundModify"), TEXT("SubsonicEventAction_ActiveSoundPlay"), TEXT("SubsonicEventAction_ActiveSoundStop"),
				TEXT("SubsonicEventAction_MetaSoundTemplatePlay"), TEXT("SubsonicEventAction_MetaSoundTemplateStop"), TEXT("SubsonicEventAction_ActiveSoundSetSound") })
			{
				const UScriptStruct* ComponentStruct = FindEngineAction(StructName);
				ASSERT_THAT(IsNotNull(ComponentStruct, StructName));
				const TArray<AudioHandleTypes::FAudioHandleSlot> Slots = AudioHandleTypes::FindAudioHandleSlots(*ComponentStruct);
				ASSERT_THAT(AreEqual(1, Slots.Num(), StructName));
				ASSERT_THAT(IsTrue(Slots[0].HandleType == &ActiveSoundType(), StructName));
			}

			for (const UScriptStruct* MixStruct : { FSubsonicEventAction_ControlBusMixActivate::StaticStruct(), FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct() })
			{
				const TArray<AudioHandleTypes::FAudioHandleSlot> Slots = AudioHandleTypes::FindAudioHandleSlots(*MixStruct);
				ASSERT_THAT(AreEqual(1, Slots.Num(), MixStruct->GetName()));
				ASSERT_THAT(IsTrue(Slots[0].HandleType == FControlBusMixHandle::StaticStruct()));
			}
		}

		TEST_METHOD(OnlyHandleTypeMembersAreSlots)
		{
			using namespace AudioHandleTypesTestPrivate;

			// The transient MetaSound's SoundName is a plain FName, and the delay actions are not offered names.
			const UScriptStruct* PlayTemplate = FindEngineAction(TEXT("SubsonicEventAction_MetaSoundTemplatePlay"));
			ASSERT_THAT(IsNotNull(PlayTemplate));
			ASSERT_THAT(AreEqual(1, AudioHandleTypes::FindAudioHandleSlots(*PlayTemplate).Num()));
			ASSERT_THAT(IsNotNull(FindFProperty<FNameProperty>(PlayTemplate, "SoundName")));

			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			ASSERT_THAT(IsTrue(AudioHandleTypes::FindAudioHandleSlots(*DelayEvent).IsEmpty()));
		}

		TEST_METHOD(NamesComeFromTheEntriesTheCollectionAndItsParentsDeclare)
		{
			using namespace AudioHandleTypesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "ParentEvent", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("ParentSource"));
			Parent->GetMutableDefinition().SyncAudioHandles();

			USubsonicEventCollection* Child = MakeCollection();
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("ChildSource"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("ChildSource"));
			AddAction(*Child, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("OtherSource"));
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			// Names live in entries, so an action adds one only once its collection syncs.
			ASSERT_THAT(IsTrue(AudioHandleTypes::CollectNames(Child->GetDefinition(), GeneratorSourceType()) == TArray<FName> { "ParentSource" }));
			ASSERT_THAT(IsTrue(Child->GetMutableDefinition().SyncAudioHandles()));

			// Each name once, and the parent's names do not leak the other way.
			const TArray<FName> ChildNames = AudioHandleTypes::CollectNames(Child->GetDefinition(), GeneratorSourceType());
			ASSERT_THAT(IsTrue(HasExactly(ChildNames, { "ParentSource", "ChildSource", "OtherSource" }), NamesToString(ChildNames)));
			ASSERT_THAT(IsTrue(HasExactly(AudioHandleTypes::CollectNames(Parent->GetDefinition(), GeneratorSourceType()), { "ParentSource" })));

			// Every name is a Private entry of its handle type, which a cook keeps.
			const FPropertyBagPropertyDesc* Entry = FindLocalEntry(*Child, "ChildSource");
			ASSERT_THAT(IsNotNull(Entry));
			ASSERT_THAT(IsTrue(Core::DataStoreNames::GetAudioHandleType(*Entry) == &GeneratorSourceType()));
			ASSERT_THAT(IsTrue(Child->GetDefinition().GetParameters().GetMemberAccess("ChildSource") == ESubsonicMemberAccess::Private));
			ASSERT_THAT(IsTrue(Child->GetDefinition().GetParameters().IsKeptByCook("ChildSource")));
			ASSERT_THAT(IsNull(FindLocalEntry(*Child, "ParentSource")));
		}

		TEST_METHOD(NamesOfDifferentTypesStayApart)
		{
			using namespace AudioHandleTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Source"));
			AddAction(*Collection, "Play", MakeReflectedAction(*PlayComponent, "Component"));
			Collection->GetMutableDefinition().SyncAudioHandles();

			const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
			ASSERT_THAT(IsTrue(HasExactly(AudioHandleTypes::CollectNames(Definition, GeneratorSourceType()), { "Source" })));
			ASSERT_THAT(IsTrue(HasExactly(AudioHandleTypes::CollectNames(Definition, ActiveSoundType()), { "Component" })));
		}

		TEST_METHOD(ANewNameAddsAnEntryAndABindingInOneUndoableEdit)
		{
			using namespace AudioHandleTypesTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>(NAME_None));
			const Core::FActionHandle ActionHandle { .Event = { .Collection = Collection->GetHandle(), .EventName = "Play" }, .Index = 0 };

			// As a name commit on a card or in the Inspector does it: bind, then the edit's rebind declares the name.
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FScopedTransaction Transaction(INVTEXT("Name Play"));
				Collection->Modify();
				Core::FSubsonicEventActionDefinition* Action = Collection->GetMutableDefinition().FindMutableAction(ActionHandle);
				ASSERT_THAT(IsNotNull(Action));
				AudioHandleTypes::SetSlotName(*Action->GetMutableActionBase(), "Handle", "Footsteps");
				Collection->GetMutableDefinition().BindAllParameters();
			}

			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(AreEqual(FName("Footsteps"), GetActionName(*Collection, "Play")));
			ASSERT_THAT(IsNotNull(FindLocalEntry(*Collection, "Footsteps")));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GetActionName(*Collection, "Play").IsNone()));
			ASSERT_THAT(IsNull(FindLocalEntry(*Collection, "Footsteps")));
		}

		TEST_METHOD(ANameGoesWithTheLastActionThatUsesIt)
		{
			using namespace AudioHandleTypesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps"));
			AddAction(*Collection, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Footsteps"));
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.SyncAudioHandles();

			const Core::FEventHandle StopHandle { .Collection = Collection->GetHandle(), .EventName = "Stop" };
			ASSERT_THAT(IsTrue(Definition.RemoveEvent(StopHandle)));
			Definition.SyncAudioHandles();
			ASSERT_THAT(IsNotNull(FindLocalEntry(*Collection, "Footsteps")));

			const Core::FActionHandle PlayHandle { .Event = { .Collection = Collection->GetHandle(), .EventName = "Play" }, .Index = 0 };
			ASSERT_THAT(IsTrue(Definition.RemoveAction(PlayHandle)));
			ASSERT_THAT(IsTrue(Definition.SyncAudioHandles()));
			ASSERT_THAT(IsNull(FindLocalEntry(*Collection, "Footsteps")));
		}

		TEST_METHOD(SlotNamesAreWrittenInSlotOrder)
		{
			using namespace AudioHandleTypesTestPrivate;

			const UScriptStruct* StopStruct = FSubsonicEventAction_GeneratorSourceStop::StaticStruct();
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(StopStruct);

			// An entry beyond the slots is ignored, as is a slot with no entry.
			AudioHandleTypes::SetSlotNames(*StopStruct, Action.GetMutable(), TArray<FName> { "Source", "Surplus" });
			ASSERT_THAT(AreEqual(FName("Source"), AudioHandleTypes::GetSlotName(Action.Get(), "Handle")));
			ASSERT_THAT(AreEqual(FName(NAME_None), AudioHandleTypes::GetSlotName(Action.Get(), "NotAMember")));
		}

		TEST_METHOD(RecencyListsRecentNamesFirstThenTheRestAlphabetically)
		{
			using namespace AudioHandleTypesTestPrivate;

			AudioHandleTypes::FNameRecency Recency;
			Recency.Touch(RecencyKey, "Beta");
			Recency.Touch(RecencyKey, "Delta");
			Recency.Touch(RecencyKey, "Beta");
			Recency.Touch(RecencyKey, "Gone");

			// A recent name nothing offers is not listed, and one type's recency does not order another's.
			TArray<FName> Names = { "Echo", "Alpha", "Delta", "Beta", "Charlie" };
			Recency.Sort(RecencyKey, Names);
			ASSERT_THAT(IsTrue(Names == TArray<FName> { "Beta", "Delta", "Alpha", "Charlie", "Echo" }, NamesToString(Names)));

			TArray<FName> OtherTypeNames = { "Echo", "Alpha", "Delta", "Beta", "Charlie" };
			Recency.Sort(OtherRecencyKey, OtherTypeNames);
			ASSERT_THAT(IsTrue(OtherTypeNames == TArray<FName> { "Alpha", "Beta", "Charlie", "Delta", "Echo" }, NamesToString(OtherTypeNames)));
		}

		TEST_METHOD(RecencyIgnoresUnnamedUse)
		{
			using namespace AudioHandleTypesTestPrivate;

			AudioHandleTypes::FNameRecency Recency;
			Recency.Touch(RecencyKey, NAME_None);
			Recency.Touch(NAME_None, "Beta");

			TArray<FName> Names = { "Beta", "Alpha" };
			Recency.Sort(RecencyKey, Names);
			ASSERT_THAT(IsTrue(Names == TArray<FName> { "Alpha", "Beta" }));
		}

		TEST_METHOD(RecencyListsTheSpellingOfferedNotTheOneRemembered)
		{
			using namespace AudioHandleTypesTestPrivate;

			// Equal across case, so remembered either way, but the list should read as the entries do.
			AudioHandleTypes::FNameRecency Recency;
			Recency.Touch(RecencyKey, "caseprobename");

			TArray<FName> Names = { "CaseProbeName" };
			Recency.Sort(RecencyKey, Names);
			ASSERT_THAT(AreEqual(1, Names.Num()));
			ASSERT_THAT(AreEqual(FString("CaseProbeName"), Names[0].ToString()));
		}

		TEST_METHOD(RecencyForgetsTheLeastRecentNamesPastItsLimit)
		{
			using namespace AudioHandleTypesTestPrivate;

			AudioHandleTypes::FNameRecency Recency;
			const int32 NumTouched = AudioHandleTypes::FNameRecency::MaxRecentNames + 6;
			for (int32 Index = 0; Index < NumTouched; ++Index)
			{
				Recency.Touch(RecencyKey, FName(*FString::Printf(TEXT("Name%02d"), Index)));
			}

			// The first six fell off, so they sort alphabetically; the rest are still ordered by use.
			TArray<FName> Forgotten = { "Name01", "Name00" };
			Recency.Sort(RecencyKey, Forgotten);
			ASSERT_THAT(IsTrue(Forgotten == TArray<FName> { "Name00", "Name01" }));

			TArray<FName> Remembered = { "Name07", "Name06" };
			Recency.Sort(RecencyKey, Remembered);
			ASSERT_THAT(IsTrue(Remembered == TArray<FName> { "Name07", "Name06" }));
		}

		TEST_METHOD(ANameCarriesOverToAnActionOfTheSameType)
		{
			using namespace AudioHandleTypesTestPrivate;

			const TInstancedStruct<Core::FSubsonicEventActionBase> Play = MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps");

			const TArray<FName> ToStop = AudioHandleTypes::GetCarriedNames(*FSubsonicEventAction_GeneratorSourceStop::StaticStruct(), &Play);
			ASSERT_THAT(IsTrue(ToStop == TArray<FName> { "Footsteps" }));

			// Another type's names do not hold it.
			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));
			const TArray<FName> ToComponent = AudioHandleTypes::GetCarriedNames(*PlayComponent, &Play);
			ASSERT_THAT(IsTrue(ToComponent == TArray<FName> { NAME_None }));
		}

		TEST_METHOD(NothingCarriesOverWithoutAPreviousAction)
		{
			using namespace AudioHandleTypesTestPrivate;

			ASSERT_THAT(IsTrue(AudioHandleTypes::GetCarriedNames(*FSubsonicEventAction_GeneratorSourceStop::StaticStruct(), nullptr) == TArray<FName> { NAME_None }));

			// A type with no handle member has nothing to carry into.
			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			const TInstancedStruct<Core::FSubsonicEventActionBase> Play = MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps");
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetCarriedNames(*DelayEvent, &Play).IsEmpty()));
		}

		TEST_METHOD(TypedTextIsTrimmedAndStoredAsABagKey)
		{
			ASSERT_THAT(AreEqual(FName("Footsteps"), AudioHandleTypes::ParseName(TEXT("  Footsteps\t"))));
			ASSERT_THAT(AreEqual(FString("Foot_steps"), AudioHandleTypes::ParseName(TEXT("Foot steps")).ToString()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetNameError(TEXT("Footsteps")).IsEmpty()));
		}

		TEST_METHOD(BlankTextNamesNothingWithoutAnError)
		{
			ASSERT_THAT(IsTrue(AudioHandleTypes::ParseName(FString()).IsNone()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::ParseName(TEXT("   ")).IsNone()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetNameError(FString()).IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetNameError(TEXT("   ")).IsEmpty()));
		}

		TEST_METHOD(TextThatCannotBeANameIsRejected)
		{
			// "None" is how an FName spells an unset name, in any case.
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNameError(TEXT("None")).IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNameError(TEXT(" none ")).IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::ParseName(TEXT("None")).IsNone()));

			const FString TooLong = FString::ChrN(NAME_SIZE, TEXT('a'));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNameError(TooLong).IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::ParseName(TooLong).IsNone()));
		}

		TEST_METHOD(ANameHeldByAnythingElseIsRefused)
		{
			using namespace AudioHandleTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Footsteps", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			AddAction(*Collection, "Footsteps", MakeReflectedAction(*PlayComponent, "Voice"));
			AddFloatParameter(*Collection, "Speed");
			Collection->GetMutableDefinition().SyncAudioHandles();
			const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();

			// An event, a loose parameter and another type's name each hold the name, in any case.
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), TEXT("footsteps")).IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), TEXT("Speed")).IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), TEXT("Voice")).IsEmpty()));

			// A name of the same type is picked, and a free one is new.
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), TEXT("Music")).IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), TEXT("Theme")).IsEmpty()));

			// A rename refuses every name in use but another spelling of its own.
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetRenameError(Definition, TEXT("Speed"), "Music").IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetRenameError(Definition, TEXT("Voice"), "Music").IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetRenameError(Definition, TEXT("Footsteps"), "Music").IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetRenameError(Definition, TEXT("MUSIC"), "Music").IsEmpty()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetRenameError(Definition, TEXT("Theme"), "Music").IsEmpty()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::GetRenameError(Definition, TEXT("None"), "Music").IsEmpty()));
		}

		TEST_METHOD(RenamingALocalNameRenamesItsEntryAndRebindsTheCollectionsActions)
		{
			using namespace AudioHandleTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("music"));
			AddAction(*Collection, "Stop", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Music"));
			AddAction(*Collection, "Voice", MakeReflectedAction(*PlayComponent, "Narrator"));
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.SyncAudioHandles();

			ASSERT_THAT(IsTrue(AudioHandleTypes::RenameHandle(Definition, GeneratorSourceType(), "MUSIC", "Score")));
			Definition.SyncAudioHandles();
			ASSERT_THAT(AreEqual(FName("Score"), GetActionName(*Collection, "Play")));
			ASSERT_THAT(AreEqual(FName("Score"), GetActionName(*Collection, "Stop")));
			ASSERT_THAT(IsNotNull(FindLocalEntry(*Collection, "Score")));
			ASSERT_THAT(IsNull(FindLocalEntry(*Collection, "Music")));
			ASSERT_THAT(AreEqual(FName("Narrator"), GetActionName(*Collection, "Voice")));

			// Another spelling of the same name corrects the entry and every action.
			ASSERT_THAT(IsTrue(AudioHandleTypes::RenameHandle(Definition, GeneratorSourceType(), "Score", "SCORE")));
			ASSERT_THAT(AreEqual(FString(TEXT("SCORE")), GetActionName(*Collection, "Play").ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("SCORE")), FindLocalEntry(*Collection, "Score")->Name.ToString()));
		}

		TEST_METHOD(AnInheritedNameIsRenamedOnlyWhereItIsDeclared)
		{
			using namespace AudioHandleTypesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "ParentEvent", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			Parent->GetMutableDefinition().SyncAudioHandles();

			USubsonicEventCollection* Child = MakeCollection();
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			Child->GetMutableDefinition().SyncAudioHandles();
			ASSERT_THAT(IsNull(FindLocalEntry(*Child, "Music")));
			ASSERT_THAT(IsTrue(AudioHandleTypes::IsLocalHandle(Parent->GetDefinition(), GeneratorSourceType(), "Music")));
			ASSERT_THAT(IsFalse(AudioHandleTypes::IsLocalHandle(Parent->GetDefinition(), ActiveSoundType(), "Music")));
			ASSERT_THAT(IsFalse(AudioHandleTypes::IsLocalHandle(Child->GetDefinition(), GeneratorSourceType(), "Music")));

			// The parent declares the name, so the child's rename changes nothing.
			ASSERT_THAT(IsFalse(AudioHandleTypes::RenameHandle(Child->GetMutableDefinition(), GeneratorSourceType(), "Music", "Score")));
			ASSERT_THAT(AreEqual(FName("Music"), GetActionName(*Child, "Play")));
			ASSERT_THAT(IsNull(FindLocalEntry(*Child, "Score")));
		}

		TEST_METHOD(ARenameLeavesALocalParameterHoldingTheNewNameAlone)
		{
			using namespace AudioHandleTypesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "ParentEvent", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			Parent->GetMutableDefinition().SyncAudioHandles();

			// The child's float shadows the parent's handle, so another spelling of the handle's name is the float's name.
			USubsonicEventCollection* Child = MakeCollection();
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			AddFloatParameter(*Child, "Music");
			ASSERT_THAT(IsFalse(AudioHandleTypes::RenameHandle(Child->GetMutableDefinition(), GeneratorSourceType(), "Music", "music")));
			const FPropertyBagPropertyDesc* Float = FindLocalEntry(*Child, "Music");
			ASSERT_THAT(IsNotNull(Float));
			ASSERT_THAT(IsTrue(Float->ValueType == EPropertyBagPropertyType::Float));

			// A local handle's rename keeps clear of another local entry too.
			AddAction(*Child, "Play", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Score"));
			Child->GetMutableDefinition().SyncAudioHandles();
			ASSERT_THAT(IsFalse(AudioHandleTypes::RenameHandle(Child->GetMutableDefinition(), GeneratorSourceType(), "Score", "Music")));
			ASSERT_THAT(AreEqual(FName("Score"), GetActionName(*Child, "Play")));
			ASSERT_THAT(IsNotNull(FindLocalEntry(*Child, "Score")));
		}

		TEST_METHOD(AudioHandleTypesReadAsTheirDisplayNames)
		{
			using namespace AudioHandleTypesTestPrivate;

			ASSERT_THAT(AreEqual(FString("Sound"), AudioHandleTypes::GetDisplayName(&ActiveSoundType()).ToString()));
			ASSERT_THAT(AreEqual(FString("Source"), AudioHandleTypes::GetDisplayName(&GeneratorSourceType()).ToString()));
		}

		TEST_METHOD(AudioHandleTypesNameTheirCategoriesInThePlural)
		{
			using namespace AudioHandleTypesTestPrivate;

			ASSERT_THAT(AreEqual(FString("Sounds"), AudioHandleTypes::GetPluralDisplayName(&ActiveSoundType()).ToString()));
			ASSERT_THAT(AreEqual(FString("Sources"), AudioHandleTypes::GetPluralDisplayName(&GeneratorSourceType()).ToString()));
			ASSERT_THAT(AreEqual(FString("Control Bus Mixes"), AudioHandleTypes::GetPluralDisplayName(FControlBusMixHandle::StaticStruct()).ToString()));

			// A handle type with no plural takes its display name.
			const UScriptStruct* BaseType = Core::FDataStoreHandle::StaticStruct();
			ASSERT_THAT(AreEqual(AudioHandleTypes::GetDisplayName(BaseType).ToString(), AudioHandleTypes::GetPluralDisplayName(BaseType).ToString()));
		}

		TEST_METHOD(ADefaultNameNumbersTheTypesDefaultNamePastTheNamesInUse)
		{
			using namespace AudioHandleTypesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
			const auto IsNameFree = [&Definition](FName Candidate)
			{
				return AudioHandleTypes::GetNewNameError(Definition, GeneratorSourceType(), Candidate.ToString()).IsEmpty();
			};
			ASSERT_THAT(AreEqual(FString(TEXT("Source_01")), AudioHandleTypes::MakeDefaultName(GeneratorSourceType(), IsNameFree).ToString()));

			// An event and a loose parameter hold names too, in any case.
			Collection->GetMutableDefinition().AddEvent("source_01");
			AddFloatParameter(*Collection, "Source_02");
			ASSERT_THAT(AreEqual(FString(TEXT("Source_03")), AudioHandleTypes::MakeDefaultName(GeneratorSourceType(), IsNameFree).ToString()));
		}

		TEST_METHOD(EachStandardHandleTypeSuggestsADefaultName)
		{
			using namespace AudioHandleTypesTestPrivate;

			const auto AnyNameIsFree = [](FName)
			{
				return true;
			};
			ASSERT_THAT(AreEqual(FString(TEXT("Sound_01")), AudioHandleTypes::MakeDefaultName(ActiveSoundType(), AnyNameIsFree).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Mix_01")), AudioHandleTypes::MakeDefaultName(*FControlBusMixHandle::StaticStruct(), AnyNameIsFree).ToString()));
		}

		TEST_METHOD(NoDefaultNameWithoutTheMetadataOrAFreeNumber)
		{
			const auto AnyNameIsFree = [](FName)
			{
				return true;
			};
			const auto NoNameIsFree = [](FName)
			{
				return false;
			};
			ASSERT_THAT(IsTrue(AudioHandleTypes::MakeDefaultName(*Core::FDataStoreHandle::StaticStruct(), AnyNameIsFree).IsNone()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::MakeDefaultName(*FGeneratorSourceHandle::StaticStruct(), NoNameIsFree).IsNone()));
		}

		TEST_METHOD(PastedActionsGiveUpANameAnEventHoldsTogether)
		{
			using namespace AudioHandleTypesTestPrivate;

			// The destination has an event Wind, and a parameter holding the first free number.
			USubsonicEventCollection* Collection = MakeCollection();
			Collection->GetMutableDefinition().AddEvent("Wind");
			AddFloatParameter(*Collection, "Wind_1");

			// Pasted: two actions sharing the object Wind, and one addressing Rain.
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Wind"));
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourceStop>("Wind"));
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Rain"));

			Core::FSubsonicEvent* Pasted = Collection->GetMutableDefinition().GetMutableEvents().Find("Pasted");
			ASSERT_THAT(IsNotNull(Pasted));
			TArray<Core::FSubsonicEventActionDefinition*> PastedActions;
			for (Core::FSubsonicEventActionDefinition& Action : Pasted->GetMutableActionCollection())
			{
				PastedActions.Add(&Action);
			}

			ASSERT_THAT(IsTrue(AudioHandleTypes::RebindClashingNames(Collection->GetDefinition(), PastedActions)));
			ASSERT_THAT(AreEqual(FString(TEXT("Wind_2")), GetActionName(*Collection, "Pasted", 0).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Wind_2")), GetActionName(*Collection, "Pasted", 1).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Rain")), GetActionName(*Collection, "Pasted", 2).ToString()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::RebindClashingNames(Collection->GetDefinition(), PastedActions)));
		}

		TEST_METHOD(PastedActionsGiveUpANameAParameterOfAnotherTypeHolds)
		{
			using namespace AudioHandleTypesTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			// The destination has a float parameter Wind, a sound Rain and a source Hail.
			USubsonicEventCollection* Collection = MakeCollection();
			AddFloatParameter(*Collection, "Wind");
			AddAction(*Collection, "Existing", MakeReflectedAction(*PlayComponent, "Rain"));
			AddAction(*Collection, "Existing", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Hail"));
			Collection->GetMutableDefinition().SyncAudioHandles();

			// Pasted: a generator source action addressing each of them.
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Wind"));
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Rain"));
			AddAction(*Collection, "Pasted", MakeSourceAction<FSubsonicEventAction_GeneratorSourcePlay>("Hail"));

			Core::FSubsonicEvent* Pasted = Collection->GetMutableDefinition().GetMutableEvents().Find("Pasted");
			ASSERT_THAT(IsNotNull(Pasted));
			TArray<Core::FSubsonicEventActionDefinition*> PastedActions;
			for (Core::FSubsonicEventActionDefinition& Action : Pasted->GetMutableActionCollection())
			{
				PastedActions.Add(&Action);
			}

			// The generator source Hail is shared, as picking it would.
			ASSERT_THAT(IsTrue(AudioHandleTypes::RebindClashingNames(Collection->GetDefinition(), PastedActions)));
			ASSERT_THAT(AreEqual(FString(TEXT("Wind_1")), GetActionName(*Collection, "Pasted", 0).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Rain_1")), GetActionName(*Collection, "Pasted", 1).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Hail")), GetActionName(*Collection, "Pasted", 2).ToString()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
