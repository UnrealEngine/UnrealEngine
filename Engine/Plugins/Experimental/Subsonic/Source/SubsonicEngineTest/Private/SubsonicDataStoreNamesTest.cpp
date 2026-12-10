// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Containers/Map.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicDataStoreInterface.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR

namespace UE::Subsonic::Test
{
	namespace DataStoreNamesTestPrivate
	{
		using FActionStruct = TInstancedStruct<Core::FSubsonicEventActionBase>;

		const FName HandlePath = "Handle";

		template <typename ActionType>
		FActionStruct MakeNamedAction(FName Name)
		{
			FActionStruct Action = FActionStruct::Make<ActionType>();
			Action.GetMutable().SetAudioHandleName(HandlePath, Name);
			return Action;
		}

		void AddAction(USubsonicEventCollection& Collection, FName EventName, FActionStruct Action)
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

		void AddFloatParameter(USubsonicEventCollection& Collection, FName Name)
		{
			Collection.GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty(Name, EPropertyBagPropertyType::Float);
		}

		void AddHandleParameter(USubsonicEventCollection& Collection, FName Name, const UScriptStruct* HandleType)
		{
			Collection.GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty(Name, EPropertyBagPropertyType::Struct, HandleType);
		}

		void AddObjectParameter(USubsonicEventCollection& Collection, FName Name, const UClass* ObjectClass)
		{
			Collection.GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty(Name, EPropertyBagPropertyType::Object, ObjectClass);
		}

		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage());
		}

		USubsonicEventCollection* MakeChild(USubsonicEventCollection& Parent)
		{
			USubsonicEventCollection* Child = MakeCollection();
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(&Parent));
			return Child;
		}

		void SetTags(USubsonicEventCollection& Collection, FName Name, TArray<FName> Tags)
		{
			FInstancedPropertyBag& Bag = Collection.GetMutableDefinition().GetMutableParameters().GetParameters();
			const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(Name);
			if (Desc && Desc->CachedProperty)
			{
				Desc->CachedProperty->ContainerPtrToValuePtr<Core::FDataStoreHandle>(Bag.GetMutableValue().GetMemory())->Tags = MoveTemp(Tags);
			}
		}

		TArray<Core::Validation::FSubsonicDataValidationContext> Validate(const USubsonicEventCollection& Collection, FName ProducerId)
		{
			Core::Validation::FPassContext PassContext;
			PassContext.bCheckInheritance = true;

			TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
			Core::Validation::ValidateDefinition(Collection.GetDefinition(), PassContext, Findings);
			return Findings.FilterByPredicate([ProducerId](const Core::Validation::FSubsonicDataValidationContext& Finding)
			{
				return Finding.ProducerId == ProducerId;
			});
		}
	} // namespace DataStoreNamesTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicDataStoreNamesTest, "Audio.Subsonic.Engine.DataStoreNames",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(AnEventAndALocalParameterCannotShareAName)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			Collection->GetMutableDefinition().AddEvent("Footsteps");
			AddFloatParameter(*Collection, "Footsteps");

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Collection, Core::Validation::NamespaceProducerId);
			ASSERT_THAT(AreEqual(1, Findings.Num()));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(AreEqual(FName("Footsteps"), Findings[0].EventName));
			ASSERT_THAT(AreEqual(FName("Footsteps"), Findings[0].ParameterName));
		}

		TEST_METHOD(AnInheritedEventOrParameterClashesWithALocalOne)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			Parent->GetMutableDefinition().AddEvent("Jump");
			AddFloatParameter(*Parent, "Speed");

			// The parent's later edits put the clash in the child, which reports it on the side it authors.
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddFloatParameter(*Child, "Jump");
			Child->GetMutableDefinition().AddEvent("Speed");

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, Core::Validation::NamespaceProducerId);
			ASSERT_THAT(AreEqual(2, Findings.Num()));
			const Core::Validation::FSubsonicDataValidationContext* ParameterFinding = Findings.FindByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.ParameterName == "Jump"; });
			const Core::Validation::FSubsonicDataValidationContext* EventFinding = Findings.FindByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.EventName == "Speed"; });
			ASSERT_THAT(IsNotNull(ParameterFinding));
			ASSERT_THAT(IsNotNull(EventFinding));
			ASSERT_THAT(IsTrue(ParameterFinding->EventName.IsNone()));
			ASSERT_THAT(IsTrue(EventFinding->ParameterName.IsNone()));

			// The parent has no clash of its own.
			ASSERT_THAT(IsTrue(Validate(*Parent, Core::Validation::NamespaceProducerId).IsEmpty()));
		}

		TEST_METHOD(AClashIgnoresCaseAndCountsNames)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "PLAYER", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("player"));
			Collection->GetMutableDefinition().SyncAudioHandles();

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Collection, Core::Validation::NamespaceProducerId);
			ASSERT_THAT(AreEqual(1, Findings.Num()));

			const Core::CollectionUtilities::FNameInUse Use = Core::CollectionUtilities::FindParameterInUse(Collection->GetDefinition(), "Player");
			ASSERT_THAT(IsTrue(Use.Kind == Core::CollectionUtilities::FNameInUse::EKind::AudioHandle));
			ASSERT_THAT(IsTrue(Use.HandleType == FGeneratorSourceHandle::StaticStruct()));
			ASSERT_THAT(IsTrue(Core::CollectionUtilities::FindNameInUse(Collection->GetDefinition(), "player").Kind == Core::CollectionUtilities::FNameInUse::EKind::Event));
		}

		TEST_METHOD(NamesArePrivateAndTheCookKeepsThemWithTheirTags)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Footsteps"));
			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().SyncAudioHandles()));
			SetTags(*Collection, "Footsteps", { "Loud" });
			AddFloatParameter(*Collection, "Gain");

			// A name is Private, so no script writes it, and a cook keeps it with its tags, where it strips a Private loose
			// parameter (see FSubsonicParameterStore::IsKeptByCook).
			const FSubsonicParameterStore& Parameters = Collection->GetDefinition().GetParameters();
			const FPropertyBagPropertyDesc* Entry = Parameters.FindPropertyDescByName("Footsteps");
			ASSERT_THAT(IsNotNull(Entry));
			CA_ASSUME(Entry);
			ASSERT_THAT(IsTrue(Core::DataStoreNames::IsAudioHandleParameter(*Entry)));
			ASSERT_THAT(IsTrue(Parameters.GetMemberAccess("Footsteps") == ESubsonicMemberAccess::Private));
			ASSERT_THAT(IsTrue(Parameters.IsKeptByCook("Footsteps")));
			ASSERT_THAT(IsFalse(Parameters.IsKeptByCook("Gain")));

			const FSubsonicParameterStore Cooked = Parameters.MakeCookedCopy();
			const FPropertyBagPropertyDesc* CookedEntry = Cooked.FindPropertyDescByName("Footsteps");
			ASSERT_THAT(IsNotNull(CookedEntry));
			CA_ASSUME(CookedEntry);
			const Core::FDataStoreHandle* CookedHandle = Core::DataStoreNames::FindAudioHandle(Cooked, *CookedEntry);
			ASSERT_THAT(IsNotNull(CookedHandle));
			CA_ASSUME(CookedHandle);
			ASSERT_THAT(IsTrue(CookedHandle->Tags == TArray<FName> { "Loud" }));
			ASSERT_THAT(IsFalse(Cooked.HasParameter("Gain")));

			// A sync makes an entry marked Public Private again.
			Collection->GetMutableDefinition().GetMutableParameters().SetMemberAccess("Footsteps", ESubsonicMemberAccess::Public);
			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().SyncAudioHandles()));
			ASSERT_THAT(IsTrue(Parameters.GetMemberAccess("Footsteps") == ESubsonicMemberAccess::Private));
		}

		TEST_METHOD(TheRuntimeFlattenFoldsInheritedNamesIn)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			Parent->GetMutableDefinition().SyncAudioHandles();
			SetTags(*Parent, "Music", { "Loud" });

			USubsonicEventCollection* Child = MakeChild(*Parent);
			ASSERT_THAT(IsFalse(Child->GetDefinition().GetParameters().HasParameter("Music")));

			// The parent as a cook saves it, which keeps its Private name and the name's tags.
			FSubsonicParameterStore& ParentParameters = Parent->GetMutableDefinition().GetMutableParameters();
			ParentParameters = ParentParameters.MakeCookedCopy();

			Child->GetMutableDefinition().FlattenInheritedContentForRuntime();
			const FPropertyBagPropertyDesc* Folded = Child->GetDefinition().GetParameters().FindPropertyDescByName("Music");
			ASSERT_THAT(IsNotNull(Folded));
			ASSERT_THAT(IsTrue(Core::DataStoreNames::GetAudioHandleType(*Folded) == FGeneratorSourceHandle::StaticStruct()));

			TArray<FName> Tags;
			int32 NumVisits = 0;
			Child->GetDefinition().ForEachAudioHandle(*FGeneratorSourceHandle::StaticStruct(), [&Tags, &NumVisits](FName Name, const Core::FDataStoreHandle& Value, bool bIsInherited)
			{
				++NumVisits;
				Tags = Value.Tags;
			});
			ASSERT_THAT(AreEqual(1, NumVisits));
			ASSERT_THAT(IsTrue(Tags == TArray<FName> { "Loud" }));
		}

		TEST_METHOD(ALocalNameShadowsAnInheritedOne)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddAction(*Parent, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			AddAction(*Parent, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Ambience"));
			Parent->GetMutableDefinition().SyncAudioHandles();
			SetTags(*Parent, "Music", { "Parent" });

			// The child declares Music too, for an action of its own, which a sync keeps. Validation reports the second
			// declaration (see AnAudioObjectDeclaredTwiceIsAnError), and the child's own entry is the one found.
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddHandleParameter(*Child, "Music", FGeneratorSourceHandle::StaticStruct());
			SetTags(*Child, "Music", { "Child" });
			AddAction(*Child, "Stop", MakeNamedAction<FSubsonicEventAction_GeneratorSourceStop>("Music"));
			Child->GetMutableDefinition().SyncAudioHandles();
			ASSERT_THAT(IsTrue(Child->GetDefinition().GetParameters().HasParameter("Music")));

			TMap<FName, TPair<TArray<FName>, bool>> Visits;
			Child->GetDefinition().ForEachAudioHandle(*FGeneratorSourceHandle::StaticStruct(), [&Visits](FName Name, const Core::FDataStoreHandle& Value, bool bIsInherited)
			{
				Visits.Add(Name, { Value.Tags, bIsInherited });
			});
			ASSERT_THAT(AreEqual(2, Visits.Num()));
			ASSERT_THAT(IsTrue(Visits.FindChecked("Music").Key == TArray<FName> { "Child" }));
			ASSERT_THAT(IsFalse(Visits.FindChecked("Music").Value));
			ASSERT_THAT(IsTrue(Visits.FindChecked("Ambience").Value));
		}

		TEST_METHOD(AStoresNameTagsAreGatheredOnce)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			AddAction(*Collection, "Stop", MakeNamedAction<FSubsonicEventAction_GeneratorSourceStop>("Ambience"));
			AddFloatParameter(*Collection, "Speed");
			Collection->GetMutableDefinition().SyncAudioHandles();
			SetTags(*Collection, "Music", { "Loud", "Combat" });
			SetTags(*Collection, "Ambience", { "Loud", "Calm" });

			// Only names carry tags, and a tag two names share counts once.
			TArray<FName> Tags = { "Existing" };
			Core::DataStoreNames::AppendAudioHandleTags(Collection->GetDefinition().GetParameters(), Tags);
			Tags.Sort(FNameLexicalLess());
			ASSERT_THAT(IsTrue(Tags == TArray<FName> { "Calm", "Combat", "Existing", "Loud" }));

			const FSubsonicParameterStore& Parameters = Collection->GetDefinition().GetParameters();
			ASSERT_THAT(IsNull(Core::DataStoreNames::FindAudioHandle(Parameters, *Parameters.FindPropertyDescByName("Speed"))));
			ASSERT_THAT(IsNotNull(Core::DataStoreNames::FindAudioHandle(Parameters, *Parameters.FindPropertyDescByName("Music"))));
		}

		TEST_METHOD(AnActionReadsItsNameFromItsBinding)
		{
			using namespace DataStoreNamesTestPrivate;

			FActionStruct Action = MakeNamedAction<FSubsonicEventAction_GeneratorSourceStop>("Footsteps");
			ASSERT_THAT(AreEqual(FName("Footsteps"), Action.Get().GetAudioHandleName(HandlePath)));
			ASSERT_THAT(AreEqual(FName("Footsteps"), Action.Get().GetBoundParameterForProperty(HandlePath)));

			// The member's own value carries nothing; the name is the binding. A name is stored as a bag key.
			Action.GetMutable().SetAudioHandleName(HandlePath, "Foot steps");
			ASSERT_THAT(AreEqual(FString(TEXT("Foot_steps")), Action.Get().GetAudioHandleName(HandlePath).ToString()));

			Action.GetMutable().SetAudioHandleName(HandlePath, NAME_None);
			ASSERT_THAT(IsTrue(Action.Get().GetAudioHandleName(HandlePath).IsNone()));
			ASSERT_THAT(IsTrue(Action.Get().GetBindings().IsEmpty()));
		}

		TEST_METHOD(EachStandardHandleTypeBelongsToExactlyOneDataStore)
		{
			TMap<const UScriptStruct*, int32> NumStoresByType;
			for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
			{
				if (ClassIt->HasAnyClassFlags(CLASS_Abstract | CLASS_Interface) || !ClassIt->ImplementsInterface(Core::USubsonicDataStoreInterface::StaticClass()))
				{
					continue;
				}

				const Core::ISubsonicDataStoreInterface* DataStore = Cast<Core::ISubsonicDataStoreInterface>(ClassIt->GetDefaultObject());
				if (const UScriptStruct* HandleType = DataStore ? DataStore->GetAudioHandleType() : nullptr)
				{
					ASSERT_THAT(IsTrue(Core::DataStoreNames::IsAudioHandleType(HandleType), ClassIt->GetName()));
					++NumStoresByType.FindOrAdd(HandleType);
				}
			}

			for (const UScriptStruct* HandleType : { FGeneratorSourceHandle::StaticStruct(), FActiveSoundHandle::StaticStruct(), FControlBusMixHandle::StaticStruct() })
			{
				ASSERT_THAT(AreEqual(1, NumStoresByType.FindRef(HandleType), HandleType->GetName()));
			}

			for (const TPair<const UScriptStruct*, int32>& Pair : NumStoresByType)
			{
				ASSERT_THAT(AreEqual(1, Pair.Value, Pair.Key->GetName()));
			}
		}

		TEST_METHOD(ValidationFlagsAnUnnamedActionAndANameOfAnotherType)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>(NAME_None));
			AddAction(*Collection, "Stop", MakeNamedAction<FSubsonicEventAction_GeneratorSourceStop>("Speed"));
			AddFloatParameter(*Collection, "Speed");
			Collection->GetMutableDefinition().SyncAudioHandles();

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Collection, Core::Validation::AudioHandleProducerId);
			ASSERT_THAT(AreEqual(2, Findings.Num()));
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				ASSERT_THAT(IsTrue(Finding.Severity == Core::Validation::ESeverity::Error));
				ASSERT_THAT(AreEqual(0, Finding.ActionIndex));
			}
			ASSERT_THAT(IsTrue(Findings.ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.EventName == "Play"; })));
			ASSERT_THAT(IsTrue(Findings.ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.EventName == "Stop"; })));

			// The float keeps its name: a sync never retypes or removes a loose parameter.
			const FPropertyBagPropertyDesc* Speed = Collection->GetDefinition().GetParameters().FindPropertyDescByName("Speed");
			ASSERT_THAT(IsNotNull(Speed));
			ASSERT_THAT(IsFalse(Core::DataStoreNames::IsAudioHandleParameter(*Speed)));
		}

		TEST_METHOD(ASyncClearsTheNameOfAHiddenHandleMember)
		{
			using namespace DataStoreNamesTestPrivate;

			// An Activate Mix that uses a mix asset hides its handle member.
			USubsonicEventCollection* Collection = MakeCollection();
			AddAction(*Collection, "Duck", MakeNamedAction<FSubsonicEventAction_ControlBusMixActivate>("Ducking"));
			const Core::FSubsonicEvent* Event = Collection->GetDefinition().GetEvents().Find("Duck");
			ASSERT_THAT(IsNotNull(Event));
			const FSubsonicEventAction_ControlBusMixActivate* Action = Event->GetActionCollection()[0].GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsFalse(Action->IsInstanced()));

			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().SyncAudioHandles()));
			ASSERT_THAT(IsTrue(Action->GetMixHandleName().IsNone()));
			ASSERT_THAT(IsNull(Collection->GetDefinition().GetParameters().FindPropertyDescByName("Ducking")));
		}

		TEST_METHOD(ANameTwoParentsDeclareWithTwoTypesIsAnErrorInTheirChild)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* SourceParent = MakeCollection();
			AddAction(*SourceParent, "Play", MakeNamedAction<FSubsonicEventAction_GeneratorSourcePlay>("Music"));
			AddFloatParameter(*SourceParent, "Speed");
			SourceParent->GetMutableDefinition().SyncAudioHandles();

			USubsonicEventCollection* FloatParent = MakeCollection();
			AddFloatParameter(*FloatParent, "Music");
			AddFloatParameter(*FloatParent, "Speed");

			USubsonicEventCollection* Child = MakeChild(*SourceParent);
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(FloatParent));

			// Speed has one type in both parents, so only Music is reported, once, on the child.
			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, "InheritanceSignature");
			ASSERT_THAT(AreEqual(1, Findings.Num()));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(AreEqual(FName("Music"), Findings[0].ParameterName));
			ASSERT_THAT(IsTrue(Validate(*SourceParent, "InheritanceSignature").IsEmpty()));
			ASSERT_THAT(IsTrue(Validate(*FloatParent, "InheritanceSignature").IsEmpty()));

			// A grandchild inheriting both lines reports it too. A Public float of its own, the entry a binding reads, suits
			// the float parent, which leaves the handle parent to the override check.
			USubsonicEventCollection* Grandchild = MakeChild(*Child);
			ASSERT_THAT(AreEqual(1, Validate(*Grandchild, "InheritanceSignature").Num()));
			AddFloatParameter(*Grandchild, "Music");
			FSubsonicParameterStore& GrandchildParameters = Grandchild->GetMutableDefinition().GetMutableParameters();
			GrandchildParameters.SetMemberAccess("Music", ESubsonicMemberAccess::Public);
			const TArray<Core::Validation::FSubsonicDataValidationContext> OverrideFindings = Validate(*Grandchild, "InheritanceSignature");
			ASSERT_THAT(AreEqual(1, OverrideFindings.Num()));
			ASSERT_THAT(AreEqual(FName("Music"), OverrideFindings[0].ParameterName));
			ASSERT_THAT(IsTrue(OverrideFindings[0].Message.ToString().Contains(TEXT("with another type"))));

			// A Private float is a constant a binding passes over, so the binding reads the handle, which the float parent's
			// declaration can't take either.
			GrandchildParameters.SetMemberAccess("Music", ESubsonicMemberAccess::Private);
			ASSERT_THAT(AreEqual(2, Validate(*Grandchild, "InheritanceSignature").Num()));
		}

		TEST_METHOD(AnEntryOfItsOwnIsCheckedAgainstEveryParentDeclaringTheName)
		{
			using namespace DataStoreNamesTestPrivate;

			USubsonicEventCollection* SourceParent = MakeCollection();
			AddHandleParameter(*SourceParent, "Music", FGeneratorSourceHandle::StaticStruct());
			USubsonicEventCollection* FloatParent = MakeCollection();
			AddFloatParameter(*FloatParent, "Music");

			// The child's own handle suits the first parent, which the override check compares it with, but not the second.
			// Declaring the first parent's handle again is an error of its own.
			USubsonicEventCollection* Child = MakeChild(*SourceParent);
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(FloatParent));
			AddHandleParameter(*Child, "Music", FGeneratorSourceHandle::StaticStruct());

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, "InheritanceSignature");
			ASSERT_THAT(AreEqual(2, Findings.Num()));
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				ASSERT_THAT(AreEqual(FName("Music"), Finding.ParameterName));
			}
			ASSERT_THAT(IsTrue(Findings.ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.Message.ToString().Contains(TEXT("two types")); })));
			ASSERT_THAT(IsTrue(Findings.ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.Message.ToString().Contains(TEXT("declared once")); })));
		}

		TEST_METHOD(AnInheritedParameterIsCheckedAgainstThePublicDeclarationABindingReads)
		{
			using namespace DataStoreNamesTestPrivate;

			// The first parent's Clip is a Private wave, the second's a Public sound. A binding reads the Public one, which a
			// wave property can't take, though the Private wave could drive a sound property.
			USubsonicEventCollection* WaveParent = MakeCollection();
			AddObjectParameter(*WaveParent, "Clip", USoundWave::StaticClass());
			USubsonicEventCollection* SoundParent = MakeCollection();
			AddObjectParameter(*SoundParent, "Clip", USoundBase::StaticClass());
			SoundParent->GetMutableDefinition().GetMutableParameters().SetMemberAccess("Clip", ESubsonicMemberAccess::Public);

			USubsonicEventCollection* Child = MakeChild(*WaveParent);
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(SoundParent));
			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, "InheritanceSignature");
			ASSERT_THAT(AreEqual(1, Findings.Num()));
			ASSERT_THAT(AreEqual(FName("Clip"), Findings[0].ParameterName));
			ASSERT_THAT(IsTrue(Findings[0].Message.ToString().Contains(TEXT("two types"))));

			// With the wave Public too, a binding reads the wave, which the sound's declaration can take.
			WaveParent->GetMutableDefinition().GetMutableParameters().SetMemberAccess("Clip", ESubsonicMemberAccess::Public);
			ASSERT_THAT(AreEqual(0, Validate(*Child, "InheritanceSignature").Num()));
		}

		TEST_METHOD(AnAudioObjectDeclaredTwiceIsAnError)
		{
			using namespace DataStoreNamesTestPrivate;

			// A child declaring its parent's handle again.
			USubsonicEventCollection* Parent = MakeCollection();
			AddHandleParameter(*Parent, "Music", FGeneratorSourceHandle::StaticStruct());
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddHandleParameter(*Child, "Music", FGeneratorSourceHandle::StaticStruct());

			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, "InheritanceSignature");
			ASSERT_THAT(AreEqual(1, Findings.Num()));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(AreEqual(FName("Music"), Findings[0].ParameterName));
			ASSERT_THAT(IsTrue(Validate(*Parent, "InheritanceSignature").IsEmpty()));

			// Two parents each declaring it, in a child that declares nothing.
			USubsonicEventCollection* OtherParent = MakeCollection();
			AddHandleParameter(*OtherParent, "Music", FGeneratorSourceHandle::StaticStruct());
			USubsonicEventCollection* ChildOfBoth = MakeChild(*Parent);
			ChildOfBoth->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(OtherParent));
			ASSERT_THAT(AreEqual(1, Validate(*ChildOfBoth, "InheritanceSignature").Num()));

			// Parents that both inherit one declaration from a shared ancestor hold it once.
			USubsonicEventCollection* Left = MakeChild(*Parent);
			USubsonicEventCollection* Right = MakeChild(*Parent);
			USubsonicEventCollection* DiamondChild = MakeChild(*Left);
			DiamondChild->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Right));
			ASSERT_THAT(IsTrue(Validate(*DiamondChild, "InheritanceSignature").IsEmpty()));

			// Two parents declaring it as a Sound, after one declaring it as a Source.
			USubsonicEventCollection* ComponentParent = MakeCollection();
			AddHandleParameter(*ComponentParent, "Music", FActiveSoundHandle::StaticStruct());
			USubsonicEventCollection* OtherComponentParent = MakeCollection();
			AddHandleParameter(*OtherComponentParent, "Music", FActiveSoundHandle::StaticStruct());
			USubsonicEventCollection* ChildOfThree = MakeChild(*Parent);
			ChildOfThree->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(ComponentParent));
			ChildOfThree->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(OtherComponentParent));
			ASSERT_THAT(IsTrue(Validate(*ChildOfThree, "InheritanceSignature").ContainsByPredicate([](const Core::Validation::FSubsonicDataValidationContext& Finding)
			{
				return Finding.Message.ToString().Contains(TEXT("declared once"));
			})));
		}

		TEST_METHOD(AParentNarrowingAnEntryClashesWithTheWiderEntryAChildResolves)
		{
			using namespace DataStoreNamesTestPrivate;

			// The grandparent's Sound takes any sound, and one of its children narrows it to waves.
			USubsonicEventCollection* Grandparent = MakeCollection();
			AddObjectParameter(*Grandparent, "Sound", USoundBase::StaticClass());
			USubsonicEventCollection* InheritingParent = MakeChild(*Grandparent);
			USubsonicEventCollection* NarrowingParent = MakeChild(*Grandparent);
			AddObjectParameter(*NarrowingParent, "Sound", USoundWave::StaticClass());
			ASSERT_THAT(IsTrue(Validate(*NarrowingParent, "InheritanceSignature").IsEmpty()));

			// A child of both resolves Sound through the first parent to the grandparent's entry, which the narrowing
			// parent's actions can't read.
			USubsonicEventCollection* Child = MakeChild(*InheritingParent);
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(NarrowingParent));
			const TArray<Core::Validation::FSubsonicDataValidationContext> Findings = Validate(*Child, "InheritanceSignature");
			ASSERT_THAT(AreEqual(1, Findings.Num()));
			ASSERT_THAT(AreEqual(FName("Sound"), Findings[0].ParameterName));

			// With the narrowing parent first, its entry wins, and a wave suits the grandparent's actions too.
			USubsonicEventCollection* ReorderedChild = MakeChild(*NarrowingParent);
			ReorderedChild->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(InheritingParent));
			ASSERT_THAT(IsTrue(Validate(*ReorderedChild, "InheritanceSignature").IsEmpty()));
		}
	};
} // namespace UE::Subsonic::Test

#endif // WITH_EDITOR
