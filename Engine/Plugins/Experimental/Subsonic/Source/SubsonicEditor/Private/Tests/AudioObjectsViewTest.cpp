// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEditorTestTransactions.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditor.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "SubsonicValidation.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Editor::Test
{
	namespace AudioObjectsViewTestPrivate
	{
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
		}

		// A collection whose only action plays on the generator source Name, with the name declared, inheriting from Parent
		// when set.
		USubsonicEventCollection* MakeCollectionNaming(FName Name, USubsonicEventCollection* Parent = nullptr)
		{
			USubsonicEventCollection* Collection = MakeCollection();
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			if (Parent)
			{
				Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			}
			Definition.AddEvent("Play");

			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			AudioHandleTypes::SetSlotName(Action.GetMutable(), "Handle", Name);

			const Core::FEventHandle EventHandle = { .Collection = Collection->GetHandle(), .EventName = "Play" };
			Definition.AddAction(EventHandle)->SetAction(MoveTemp(Action));
			Definition.SyncAudioHandles();
			return Collection;
		}

		// Most standard actions are private to SubsonicEngine, so they are found by path.
		const UScriptStruct* FindEngineAction(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}

		// Adds to the event EventName, which it adds when missing, an action of ActionStruct naming Name.
		void AddActionNaming(USubsonicEventCollection& Collection, FName EventName, const UScriptStruct& ActionStruct, FName Name)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			if (!Definition.ContainsEvent(EventName))
			{
				Definition.AddEvent(EventName);
			}

			// Constructed through reflection: the actions' virtuals are not exported, so a stack instance would not link.
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(&ActionStruct);
			AudioHandleTypes::SetSlotName(Action.GetMutable(), "Handle", Name);

			const Core::FEventHandle EventHandle = { .Collection = Collection.GetHandle(), .EventName = EventName };
			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
			{
				ActionDefinition->SetAction(MoveTemp(Action));
			}
		}

		USubsonicEventCollection* MakeChild(USubsonicEventCollection& Parent)
		{
			USubsonicEventCollection* Child = MakeCollection();
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(&Parent));
			return Child;
		}

		// The tags the effective collection's name Name carries, and whether it is inherited.
		TPair<TArray<FName>, bool> FindName(const USubsonicEventCollection& Collection, FName Name)
		{
			TPair<TArray<FName>, bool> Found;
			Collection.GetDefinition().ForEachAudioHandle(*FGeneratorSourceHandle::StaticStruct(), [&Found, Name](FName VisitedName, const Core::FDataStoreHandle& Value, bool bIsInherited)
			{
				if (VisitedName == Name)
				{
					Found = { Value.Tags, bIsInherited };
				}
			});
			return Found;
		}
	} // namespace AudioObjectsViewTestPrivate

	TEST_CLASS_WITH_FLAGS(AudioObjectsViewTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(EachTagEditIsOneUndoableEditAndTagsStaySorted)
		{
			using namespace AudioObjectsViewTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			USubsonicEventCollection* Collection = MakeCollectionNaming("Music");

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleTags(*Collection, "Music", { "Loud", "Combat", "loud", NAME_None })));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(FindName(*Collection, "Music").Key == TArray<FName> { "Combat", "Loud" }));

			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleTags(*Collection, "Music", { "Combat" })));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(FindName(*Collection, "Music").Key == TArray<FName> { "Combat" }));

			// The same tags again change nothing and record nothing.
			ASSERT_THAT(IsFalse(AudioHandleTypes::SetHandleTags(*Collection, "Music", { "Combat" })));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(FindName(*Collection, "Music").Key == TArray<FName> { "Combat", "Loud" }));
		}

		TEST_METHOD(AnInheritedNamesTagsAreItsParents)
		{
			using namespace AudioObjectsViewTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			USubsonicEventCollection* Parent = MakeCollectionNaming("Music");
			AudioHandleTypes::SetHandleTags(*Parent, "Music", { "Loud" });
			USubsonicEventCollection* Child = MakeChild(*Parent);

			// The child declares nothing, so it can't set the name's tags.
			ASSERT_THAT(IsFalse(AudioHandleTypes::SetHandleTags(*Child, "Music", { "Quiet" })));
			const TPair<TArray<FName>, bool> Inherited = FindName(*Child, "Music");
			ASSERT_THAT(IsTrue(Inherited.Value));
			ASSERT_THAT(IsTrue(Inherited.Key == TArray<FName> { "Loud" }));
		}

		TEST_METHOD(AChildsEntryForAnInheritedNameGoesWhenUnused)
		{
			using namespace AudioObjectsViewTestPrivate;

			USubsonicEventCollection* Parent = MakeCollectionNaming("Music");
			USubsonicEventCollection* Child = MakeChild(*Parent);

			// An entry of the child's own for the parent's name, which no action of the child uses.
			Child->GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty("Music", EPropertyBagPropertyType::Struct, FGeneratorSourceHandle::StaticStruct());
			Child->GetMutableDefinition().SyncAudioHandles();
			ASSERT_THAT(IsFalse(Child->GetDefinition().GetParameters().HasParameter("Music")));
			ASSERT_THAT(IsTrue(FindName(*Child, "Music").Value));
		}

		TEST_METHOD(ADescriptionIsOneUndoableEditThatChildrenShow)
		{
			using namespace AudioObjectsViewTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			USubsonicEventCollection* Parent = MakeCollectionNaming("Music");

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleDescription(*Parent, "Music", INVTEXT("Plays the score"))));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(AreEqual(FString(TEXT("Plays the score")), AudioHandleTypes::GetHandleDescription(Parent->GetDefinition(), "Music").ToString()));

			// The same text again changes nothing and records nothing.
			ASSERT_THAT(IsFalse(AudioHandleTypes::SetHandleDescription(*Parent, "Music", INVTEXT("Plays the score"))));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// A child shows the parent's description and can't change it.
			USubsonicEventCollection* Child = MakeChild(*Parent);
			ASSERT_THAT(AreEqual(FString(TEXT("Plays the score")), AudioHandleTypes::GetHandleDescription(Child->GetDefinition(), "Music").ToString()));
			ASSERT_THAT(IsFalse(AudioHandleTypes::SetHandleDescription(*Child, "Music", INVTEXT("Child score"))));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// Undone in the parent, the description goes from the child too.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetHandleDescription(Child->GetDefinition(), "Music").IsEmpty()));

			// A name nothing declares has no description.
			ASSERT_THAT(IsTrue(AudioHandleTypes::GetHandleDescription(Child->GetDefinition(), "Ambience").IsEmpty()));
		}

		TEST_METHOD(TheTagsInUseSpanTheCollectionItsParentsAndTheCollectionsInheritingFromIt)
		{
			using namespace AudioObjectsViewTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			USubsonicEventCollection* Grandparent = MakeCollectionNaming("Ambience");
			USubsonicEventCollection* Parent = MakeCollectionNaming("Music", Grandparent);
			USubsonicEventCollection* Child = MakeCollectionNaming("Footsteps", Parent);
			USubsonicEventCollection* Unrelated = MakeCollectionNaming("Wind");
			AudioHandleTypes::SetHandleTags(*Grandparent, "Ambience", { "Calm" });
			AudioHandleTypes::SetHandleTags(*Parent, "Music", { "Loud" });
			AudioHandleTypes::SetHandleTags(*Child, "Footsteps", { "Combat" });
			AudioHandleTypes::SetHandleTags(*Unrelated, "Wind", { "Weather" });

			// The parent shows the grandparent's name, and the child inherits from the parent; the unrelated collection
			// is neither.
			const TArray<FName> Tags = AudioHandleTypes::CollectTagsInUse(*Parent);
			ASSERT_THAT(IsTrue(Tags == TArray<FName> { "Calm", "Combat", "Loud" }));
		}

		TEST_METHOD(TheVariablesTabGroupsAudioObjectsByTypeInNameOrder)
		{
			using namespace AudioObjectsViewTestPrivate;

			const UScriptStruct* PlayComponent = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlayComponent));

			// Named out of order, with Wind used by an action in each of two events.
			USubsonicEventCollection* Collection = MakeCollectionNaming("Wind");
			AddActionNaming(*Collection, "Play", *FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), "Ambience");
			AddActionNaming(*Collection, "Replay", *FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), "Wind");
			AddActionNaming(*Collection, "Play", *PlayComponent, "Music");
			Collection->GetMutableDefinition().SyncAudioHandles();

			// Sound comes before Source.
			const TArray<FAudioObjectGroup> Groups = CollectAudioObjects(*Collection);
			ASSERT_THAT(AreEqual(2, Groups.Num()));
			ASSERT_THAT(IsTrue(Groups[0].HandleType == FActiveSoundHandle::StaticStruct()));
			ASSERT_THAT(AreEqual(1, Groups[0].AudioObjects.Num()));
			ASSERT_THAT(IsTrue(Groups[0].AudioObjects[0].Name == "Music"));

			ASSERT_THAT(IsTrue(Groups[1].HandleType == FGeneratorSourceHandle::StaticStruct()));
			ASSERT_THAT(AreEqual(2, Groups[1].AudioObjects.Num()));
			const FAudioObject& Ambience = Groups[1].AudioObjects[0];
			const FAudioObject& Wind = Groups[1].AudioObjects[1];
			ASSERT_THAT(IsTrue(Ambience.Name == "Ambience"));
			ASSERT_THAT(AreEqual(1, Ambience.NumActions));
			ASSERT_THAT(IsTrue(Wind.Name == "Wind"));
			ASSERT_THAT(AreEqual(2, Wind.NumActions));
			ASSERT_THAT(AreEqual(2, Wind.NumLocalActions));
			ASSERT_THAT(AreEqual(2, Wind.EventNames.Num()));
			ASSERT_THAT(IsTrue(Wind.EventNames.Contains("Play") && Wind.EventNames.Contains("Replay")));
			ASSERT_THAT(IsTrue(Wind.Source == FAudioObject::ESource::Local));
		}

		TEST_METHOD(AnAudioObjectShowsWhereItComesFromAndAnEditShowsAsAChange)
		{
			using namespace AudioObjectsViewTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			USubsonicEventCollection* Parent = MakeCollectionNaming("Music");
			USubsonicEventCollection* Child = MakeChild(*Parent);

			// The child's effective events include the parent's, whose action uses the name.
			const TArray<FAudioObjectGroup> Inherited = CollectAudioObjects(*Child);
			ASSERT_THAT(AreEqual(1, Inherited.Num()));
			ASSERT_THAT(AreEqual(1, Inherited[0].AudioObjects.Num()));
			const FAudioObject& InheritedMusic = Inherited[0].AudioObjects[0];
			ASSERT_THAT(IsTrue(InheritedMusic.Source == FAudioObject::ESource::Inherited));
			ASSERT_THAT(AreEqual(Parent->GetName(), InheritedMusic.SourceCollectionName.ToString()));
			ASSERT_THAT(AreEqual(1, InheritedMusic.NumActions));

			// None of them is the child's own.
			ASSERT_THAT(AreEqual(0, InheritedMusic.NumLocalActions));

			// Collected again with nothing changed, the rows match, so the Variables tab is left as it is; a tag edit in the
			// parent changes them.
			ASSERT_THAT(IsTrue(CollectAudioObjects(*Child) == Inherited));
			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleTags(*Parent, "Music", { "Loud" })));
			ASSERT_THAT(IsTrue(CollectAudioObjects(*Child) != Inherited));
		}

		TEST_METHOD(TheVariablesTabListsOnlyTheAudioObjectsTheEventsUse)
		{
			using namespace AudioObjectsViewTestPrivate;

			// The parent's Play uses Music. The child's own Play replaces it, using Ambience instead.
			USubsonicEventCollection* Parent = MakeCollectionNaming("Music");
			USubsonicEventCollection* Child = MakeCollectionNaming("Ambience", Parent);

			const TArray<FAudioObjectGroup> Groups = CollectAudioObjects(*Child);
			ASSERT_THAT(AreEqual(1, Groups.Num()));
			ASSERT_THAT(AreEqual(1, Groups[0].AudioObjects.Num()));
			ASSERT_THAT(IsTrue(Groups[0].AudioObjects[0].Name == "Ambience"));
		}

		TEST_METHOD(AnEventsOwnPrivateParameterRaisesNoFindingAndANamespaceClashShowsOnTheVariablesRow)
		{
			using namespace AudioObjectsViewTestPrivate;

			// The event's Private Gain, which shadows the collection's Public Gain, raises no finding, on the event or on the
			// Variables tab's Gain row, since a binding reads the event's own parameter first.
			USubsonicEventCollection* Collection = MakeCollection();
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent("Play");
			FSubsonicParameterStore& Parameters = Definition.GetMutableParameters();
			Parameters.GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);
			Parameters.SetMemberAccess("Gain", ESubsonicMemberAccess::Public);

			// No public API authors event-own parameters, so the Parameters member is reached by reflection.
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent({ .Collection = Collection->GetHandle(), .EventName = "Play" });
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			const FStructProperty* EventParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			ASSERT_THAT(IsNotNull(EventParametersProperty));
			CA_ASSUME(EventParametersProperty);
			EventParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(Event)->GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);

			TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
			Core::Validation::ValidateDefinition(Definition, { }, Findings);
			ASSERT_THAT(IsFalse(Findings.ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding)
			{
				return Finding.ParameterName == "Gain";
			})));
			ASSERT_THAT(IsFalse(CollectParameterDiagnostics(*Collection).Contains("Gain")));

			// A namespace clash names the event and the collection parameter of its name, and shows on the parameter's row.
			Parameters.GetParameters().AddProperty("Play", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(CollectParameterDiagnostics(*Collection).Contains("Play")));
		}

		TEST_METHOD(AnEditInTheVariablesTabNamesTheParameterItChanged)
		{
			// The Details panel chains an edit from the collection's store through its bag and the bag's Value to the parameter,
			// and on into the parameter for a member of a UStruct one. The audition updates the bindings on the name it finds.
			FInstancedPropertyBag Bag;
			Bag.AddProperty("Pitch", EPropertyBagPropertyType::Float);
			Bag.AddProperty("Sounds", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			const FPropertyBagPropertyDesc* PitchDesc = Bag.FindPropertyDescByName("Pitch");
			const FPropertyBagPropertyDesc* SoundsDesc = Bag.FindPropertyDescByName("Sounds");
			ASSERT_THAT(IsTrue(PitchDesc && PitchDesc->CachedProperty && SoundsDesc && SoundsDesc->CachedProperty));
			CA_ASSUME(PitchDesc && SoundsDesc);

			FProperty* StoreProperty = Core::FSubsonicEventCollectionDefinition::StaticStruct()->FindPropertyByName(Core::FSubsonicEventCollectionDefinition::GetParametersPropertyName());
			FProperty* BagProperty = FSubsonicParameterStore::StaticStruct()->FindPropertyByName(FSubsonicParameterStore::GetParametersPropertyName());
			FProperty* ValueProperty = FInstancedPropertyBag::StaticStruct()->FindPropertyByName("Value");
			FProperty* ModeProperty = FSoundContainer::StaticStruct()->FindPropertyByName("Mode");
			ASSERT_THAT(IsTrue(StoreProperty && BagProperty && ValueProperty && ModeProperty));

			FProperty* Pitch = const_cast<FProperty*>(PitchDesc->CachedProperty);
			FProperty* Sounds = const_cast<FProperty*>(SoundsDesc->CachedProperty);
			const auto NameEditedBy = [](std::initializer_list<FProperty*> Properties)
			{
				FEditPropertyChain Chain;
				for (FProperty* Property : Properties)
				{
					Chain.AddTail(Property);
				}
				return FindEditedParameterName(Chain);
			};
			ASSERT_THAT(AreEqual(FName("Pitch"), NameEditedBy({ StoreProperty, BagProperty, ValueProperty, Pitch })));
			ASSERT_THAT(AreEqual(FName("Sounds"), NameEditedBy({ StoreProperty, BagProperty, ValueProperty, Sounds, ModeProperty })));
			ASSERT_THAT(AreEqual(FName("Pitch"), NameEditedBy({ StoreProperty, BagProperty, Pitch })));

			// An edit of the whole bag, as a paste over it, names none, so the audition updates the bindings on every parameter.
			ASSERT_THAT(IsTrue(NameEditedBy({ StoreProperty, BagProperty, ValueProperty }).IsNone()));
			ASSERT_THAT(IsTrue(NameEditedBy({ StoreProperty, BagProperty }).IsNone()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
