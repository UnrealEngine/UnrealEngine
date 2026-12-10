// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicValidation.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Subsonic::Test
{
#if WITH_EDITOR
	namespace ControlBusMixActionsTestPrivate
	{
		using FActionStruct = TInstancedStruct<Core::FSubsonicEventActionBase>;
		using FFindings = TArray<Core::Validation::FSubsonicDataValidationContext>;

		// Keys rather than messages, so the checks survive rewording. A formatted message carries its pattern's key.
		FString GetMessageKey(const FText& Message)
		{
			TArray<FHistoricTextFormatData> FormatData;
			FTextInspector::GetHistoricFormatData(Message, FormatData);
			const FText KeyedText = FormatData.IsEmpty() ? Message : FormatData.Last().SourceFmt.GetSourceText();
			return FTextInspector::GetKey(KeyedText).Get(FString());
		}

		TArray<FString> GetKeys(const FFindings& Findings)
		{
			TArray<FString> Keys;
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				Keys.Add(GetMessageKey(Finding.Message));
			}
			return Keys;
		}

		FFindings GetFindings(const FActionStruct& Action)
		{
			const Core::FSubsonicEventCollectionDefinition Definition;
			Core::FSubsonicEvent OwningEvent;
			FFindings Findings;
			Action.Get().IsDataValid(Definition, OwningEvent, 0, Findings);
			return Findings;
		}

		TArray<FString> ValidateAction(const FActionStruct& Action)
		{
			return GetKeys(GetFindings(Action));
		}

		bool HasOneFindingOf(const FActionStruct& Action, Core::Validation::ESeverity Severity)
		{
			const FFindings Findings = GetFindings(Action);
			return Findings.Num() == 1 && Findings[0].Severity == Severity;
		}

		USoundControlBus* MakeBus()
		{
			return NewObject<USoundControlBus>(GetTransientPackage());
		}

		// One stage per bus; a null bus makes a stage with no Bus.
		USoundControlBusMix* MakeMix(UObject* Outer, double Duration, TArray<USoundControlBus*> Buses)
		{
			USoundControlBusMix* Mix = NewObject<USoundControlBusMix>(Outer, NAME_None, RF_Transactional);
			Mix->Duration = Duration;
			for (USoundControlBus* Bus : Buses)
			{
				Mix->MixStages.Add(FSoundControlBusMixStage(Bus, 0.5f));
			}
			return Mix;
		}

		template <typename ActionType>
		FActionStruct MakeInstancedAction(FName Name, USoundControlBusMix* Mix)
		{
			FActionStruct Action = FActionStruct::Make<ActionType>();
			ActionType& TypedAction = Action.GetMutable<ActionType>();
			TypedAction.MixSource.template InitializeAs<FControlBusMixSource_Instanced>();
			TypedAction.MixSource.template GetMutable<FControlBusMixSource_Instanced>().Mix = Mix;
			TypedAction.SetMixHandleName(Name);
			return Action;
		}

		template <typename ActionType>
		FActionStruct MakeAssetAction(FName Name, USoundControlBusMix* Mix)
		{
			FActionStruct Action = FActionStruct::Make<ActionType>();
			ActionType& TypedAction = Action.GetMutable<ActionType>();
			TypedAction.MixSource.template GetMutable<FControlBusMixSource_Asset>().Mix = Mix;
			TypedAction.SetMixHandleName(Name);
			return Action;
		}

		// Adds Action as a new event's only action.
		void AddEventWithAction(USubsonicEventCollection& Collection, FName EventName, FActionStruct Action)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			Definition.AddEvent(EventName);
			const Core::FEventHandle EventHandle = { .Collection = Collection.GetHandle(), .EventName = EventName };
			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
			{
				ActionDefinition->SetAction(MoveTemp(Action));
			}
		}

		// The first action of the event, when it is an ActionType.
		template <typename ActionType>
		const ActionType* GetFirstAction(const USubsonicEventCollection& Collection, FName EventName)
		{
			const Core::FSubsonicEvent* Event = Collection.GetDefinition().FindEvent(EventName);
			if (!Event || Event->GetActionCollection().IsEmpty())
			{
				return nullptr;
			}

			return Event->GetActionCollection()[0].GetAction().GetPtr<ActionType>();
		}

		Core::FSubsonicEventActionDefinition* GetMutableFirstActionDefinition(USubsonicEventCollection& Collection, FName EventName)
		{
			Core::FSubsonicEvent* Event = Collection.GetMutableDefinition().GetMutableEvents().Find(EventName);
			if (!Event || Event->GetMutableActionCollection().IsEmpty())
			{
				return nullptr;
			}

			return &Event->GetMutableActionCollection()[0];
		}

		template <typename ActionType>
		ActionType* GetMutableFirstAction(USubsonicEventCollection& Collection, FName EventName)
		{
			Core::FSubsonicEventActionDefinition* ActionDefinition = GetMutableFirstActionDefinition(Collection, EventName);
			if (!ActionDefinition || !ActionDefinition->GetAction().GetPtr<ActionType>())
			{
				return nullptr;
			}

			return static_cast<ActionType*>(ActionDefinition->GetMutableActionBase());
		}

		// What the editor does after copying the first action of each event into the collection.
		void CallOnPostDuplicateOnFirstActions(USubsonicEventCollection& Collection, TConstArrayView<FName> EventNames)
		{
			TArray<Core::FSubsonicEventActionDefinition*> CopiedActions;
			for (const FName EventName : EventNames)
			{
				Core::FSubsonicEventActionDefinition* CopiedAction = GetMutableFirstActionDefinition(Collection, EventName);
				if (CopiedAction)
				{
					CopiedActions.Add(CopiedAction);
				}
			}

			for (Core::FSubsonicEventActionDefinition* CopiedAction : CopiedActions)
			{
				Core::FSubsonicEventActionBase* Action = CopiedAction->GetMutableActionBase();
				if (Action)
				{
					Action->OnPostDuplicate(CopiedActions, &Collection);
				}
			}
		}

		USoundControlBusMix* GetInstancedMix(const USubsonicEventCollection& Collection, FName EventName)
		{
			const FSubsonicEventAction_ControlBusMixActivate* Activate = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(Collection, EventName);
			return Activate ? Activate->GetMix() : nullptr;
		}

		// The validation pass's instanced mix name findings for the collection.
		FFindings ValidateNames(const USubsonicEventCollection& Collection)
		{
			FFindings Findings;
			Core::Validation::ValidateDefinition(Collection.GetDefinition(), { }, Findings);
			Findings.RemoveAll([](const Core::Validation::FSubsonicDataValidationContext& Finding)
			{
				return Finding.ProducerId != ControlBusMixAction::InstancedMixNamesProducerId;
			});
			return Findings;
		}
	} // namespace ControlBusMixActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicControlBusMixActionsTest, "Audio.Subsonic.Engine.ControlBusMixActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(NullMixIsAnErrorOnBothActions)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const FActionStruct Activate = MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, nullptr);
			const FActionStruct Deactivate = MakeAssetAction<FSubsonicEventAction_ControlBusMixDeactivate>(NAME_None, nullptr);

			ASSERT_THAT(AreEqual(ValidateAction(Activate), TArray<FString>{ TEXT("ControlBusMix_NoMix") }));
			ASSERT_THAT(AreEqual(ValidateAction(Deactivate), TArray<FString>{ TEXT("ControlBusMix_NoMix") }));
			ASSERT_THAT(IsTrue(HasOneFindingOf(Activate, Core::Validation::ESeverity::Error)));
			ASSERT_THAT(IsTrue(HasOneFindingOf(Deactivate, Core::Validation::ESeverity::Error)));
		}

		// Activated and immediately deactivated: with a release, a one-shot duck.
		TEST_METHOD(ZeroDurationIsValid)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const FActionStruct Action = MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(GetTransientPackage(), 0.0, { MakeBus() }));
			ASSERT_THAT(IsTrue(ValidateAction(Action).IsEmpty()));
		}

		TEST_METHOD(StageWithNullBusIsAWarning)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const FActionStruct Action = MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(GetTransientPackage(), -1.0, { nullptr }));
			ASSERT_THAT(AreEqual(ValidateAction(Action), TArray<FString>{ TEXT("ControlBusMix_NullBus") }));
			ASSERT_THAT(IsTrue(HasOneFindingOf(Action, Core::Validation::ESeverity::Warning)));
		}

		TEST_METHOD(DeactivateChecksOnlyThatAMixIsSet)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const FActionStruct Action = MakeAssetAction<FSubsonicEventAction_ControlBusMixDeactivate>(NAME_None, MakeMix(GetTransientPackage(), 0.0, { nullptr }));
			ASSERT_THAT(IsTrue(ValidateAction(Action).IsEmpty()));
		}

		TEST_METHOD(TimedAndUntimedMixesAreValid)
		{
			using namespace ControlBusMixActionsTestPrivate;

			ASSERT_THAT(IsTrue(ValidateAction(MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(GetTransientPackage(), 4.0, { MakeBus() }))).IsEmpty()));
			ASSERT_THAT(IsTrue(ValidateAction(MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(GetTransientPackage(), -1.0, { MakeBus() }))).IsEmpty()));
		}

		TEST_METHOD(DisplayInfoShowsTheLifetime)
		{
			using namespace ControlBusMixActionsTestPrivate;

			USoundControlBusMix* TimedMix = MakeMix(GetTransientPackage(), 4.0, { MakeBus() });
			USoundControlBusMix* UntimedMix = MakeMix(GetTransientPackage(), -1.0, { MakeBus() });
			const FString TimedName = TimedMix->GetName();
			const FString UntimedName = UntimedMix->GetName();

			const FActionStruct Timed = MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, TimedMix);
			const FActionStruct Untimed = MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, UntimedMix);
			const FActionStruct Deactivate = MakeAssetAction<FSubsonicEventAction_ControlBusMixDeactivate>(NAME_None, UntimedMix);

			ASSERT_THAT(AreEqual(Timed.Get().GetDisplayInfo().ToString(), FString::Printf(TEXT("%s (4 s)"), *TimedName)));
			ASSERT_THAT(AreEqual(Untimed.Get().GetDisplayInfo().ToString(), FString::Printf(TEXT("%s (until deactivated)"), *UntimedName)));
			ASSERT_THAT(AreEqual(Deactivate.Get().GetDisplayInfo().ToString(), UntimedName));
		}
	};

	TEST_CLASS_WITH_FLAGS(SubsonicInstancedControlBusMixTest, "Audio.Subsonic.Engine.InstancedControlBusMix",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(InstancedActionsNeedAName)
		{
			using namespace ControlBusMixActionsTestPrivate;

			USoundControlBus* Bus = MakeBus();
			const FActionStruct Activate = MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(GetTransientPackage(), -1.0, { Bus }));
			const FActionStruct Deactivate = MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>(NAME_None, nullptr);

			// The pass's name check reports an unset name, so the actions add nothing of their own.
			ASSERT_THAT(IsTrue(ValidateAction(Activate).IsEmpty()));
			ASSERT_THAT(IsTrue(ValidateAction(Deactivate).IsEmpty()));

			TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			AddEventWithAction(*Collection, "Duck", Activate);
			AddEventWithAction(*Collection, "Unduck", Deactivate);
			AddEventWithAction(*Collection, "Asset", MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(Collection.Get(), -1.0, { Bus })));

			// An asset source shows no name, so only the two instanced actions need one.
			FFindings Findings;
			Core::Validation::ValidateDefinition(Collection->GetDefinition(), { }, Findings);
			Findings.RemoveAll([](const Core::Validation::FSubsonicDataValidationContext& Finding)
			{
				return Finding.ProducerId != Core::Validation::AudioHandleProducerId;
			});
			const auto HasFindingFor = [&Findings](FName EventName)
			{
				return Findings.ContainsByPredicate([EventName](const Core::Validation::FSubsonicDataValidationContext& Finding) { return Finding.EventName == EventName; });
			};
			ASSERT_THAT(AreEqual(2, Findings.Num()));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(IsTrue(Findings[1].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(IsTrue(HasFindingFor("Duck")));
			ASSERT_THAT(IsTrue(HasFindingFor("Unduck")));
		}

		TEST_METHOD(InstancedDeactivateNeedsNoMix)
		{
			using namespace ControlBusMixActionsTestPrivate;

			// Alone in its collection, the only finding is that no Activate Mix defines the name.
			const FActionStruct Deactivate = MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Duck", nullptr);
			ASSERT_THAT(AreEqual(ValidateAction(Deactivate), TArray<FString>{ TEXT("ControlBusMix_UnknownInstancedMixName") }));
		}

		TEST_METHOD(EmptyOrDuplicateStagesAreWarnings)
		{
			using namespace ControlBusMixActionsTestPrivate;

			USoundControlBus* Bus = MakeBus();
			const FActionStruct Empty = MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(GetTransientPackage(), -1.0, { }));
			const FActionStruct Duplicate = MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(GetTransientPackage(), -1.0, { Bus, Bus }));

			ASSERT_THAT(AreEqual(ValidateAction(Empty), TArray<FString>{ TEXT("ControlBusMix_NoStages") }));
			ASSERT_THAT(AreEqual(ValidateAction(Duplicate), TArray<FString>{ TEXT("ControlBusMix_DuplicateBus") }));
		}

		TEST_METHOD(DisplayInfoNamesTheInstancedMix)
		{
			using namespace ControlBusMixActionsTestPrivate;

			USoundControlBus* Bus = MakeBus();
			const FActionStruct Timed = MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(GetTransientPackage(), 4.0, { Bus }));
			const FActionStruct Untimed = MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(GetTransientPackage(), -1.0, { Bus }));
			const FActionStruct Deactivate = MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Duck", nullptr);

			ASSERT_THAT(AreEqual(Timed.Get().GetDisplayInfo().ToString(), FString(TEXT("Duck (instanced, 4 s)"))));
			ASSERT_THAT(AreEqual(Untimed.Get().GetDisplayInfo().ToString(), FString(TEXT("Duck (instanced, until deactivated)"))));
			ASSERT_THAT(AreEqual(Deactivate.Get().GetDisplayInfo().ToString(), FString(TEXT("Duck (instanced)"))));
		}

		TEST_METHOD(OneInstancedActivatePerName)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			AddEventWithAction(*Collection, "A", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(Collection.Get(), -1.0, { })));
			AddEventWithAction(*Collection, "B", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(Collection.Get(), -1.0, { })));
			AddEventWithAction(*Collection, "C", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Swell", MakeMix(Collection.Get(), -1.0, { })));

			const FFindings Findings = ValidateNames(*Collection);
			ASSERT_THAT(AreEqual(GetKeys(Findings), TArray<FString>{ TEXT("ControlBusMix_DuplicateInstancedMixName"), TEXT("ControlBusMix_DuplicateInstancedMixName") }));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Error));
			ASSERT_THAT(AreEqual(Findings[0].ActionIndex, 0));
			const TSet<FName> FlaggedEvents = { Findings[0].EventName, Findings[1].EventName };
			ASSERT_THAT(IsTrue(FlaggedEvents.Contains("A") && FlaggedEvents.Contains("B")));
		}

		TEST_METHOD(DeactivateOfAnUnknownNameIsAWarning)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			AddEventWithAction(*Collection, "Duck", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", MakeMix(Collection.Get(), -1.0, { })));
			AddEventWithAction(*Collection, "Unduck", MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Duck", nullptr));
			ASSERT_THAT(IsTrue(ValidateNames(*Collection).IsEmpty()));

			AddEventWithAction(*Collection, "Typo", MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Dukc", nullptr));
			const FFindings Findings = ValidateNames(*Collection);
			ASSERT_THAT(AreEqual(GetKeys(Findings), TArray<FString>{ TEXT("ControlBusMix_UnknownInstancedMixName") }));
			ASSERT_THAT(IsTrue(Findings[0].Severity == Core::Validation::ESeverity::Warning));
			ASSERT_THAT(AreEqual(Findings[0].EventName, FName("Typo")));
		}

		TEST_METHOD(ValidationPassRunsTheInstancedMixNameCheck)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			AddEventWithAction(*Collection, "Typo", MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Dukc", nullptr));

			FFindings Findings;
			Core::Validation::ValidateDefinition(Collection->GetDefinition(), { }, Findings);
			ASSERT_THAT(IsTrue(GetKeys(Findings).Contains(TEXT("ControlBusMix_UnknownInstancedMixName"))));
		}

		TEST_METHOD(OnPostDuplicateGivesEachCopyItsOwnMix)
		{
			using namespace ControlBusMixActionsTestPrivate;

			USoundControlBus* Bus = MakeBus();
			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			const TStrongObjectPtr<USubsonicEventCollection> OtherCollection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			USoundControlBusMix* OriginalMix = MakeMix(Collection.Get(), 4.0, { Bus });
			OriginalMix->bBypass = true;
			USoundControlBusMix* ForeignMix = MakeMix(OtherCollection.Get(), 2.0, { Bus });

			AddEventWithAction(*Collection, "Original", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", OriginalMix));
			AddEventWithAction(*Collection, "Copy", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", OriginalMix));
			AddEventWithAction(*Collection, "Pasted", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Swell", ForeignMix));
			AddEventWithAction(*Collection, "Unresolved", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Rise", nullptr));

			CallOnPostDuplicateOnFirstActions(*Collection, { "Copy", "Pasted", "Unresolved" });

			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Original") == OriginalMix));
			TSet<const USoundControlBusMix*> Mixes;
			const FName EventNames[] = { "Original", "Copy", "Pasted", "Unresolved" };
			for (const FName EventName : EventNames)
			{
				const USoundControlBusMix* Mix = GetInstancedMix(*Collection, EventName);
				ASSERT_THAT(IsNotNull(Mix));
				ASSERT_THAT(IsTrue(Mix->GetOuter() == Collection.Get()));
				Mixes.Add(Mix);
			}
			ASSERT_THAT(AreEqual(Mixes.Num(), 4));

			// A copy keeps the values it was copied from.
			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Copy")->Duration == 4.0));
			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Copy")->bBypass));
			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Copy")->HasAnyFlags(RF_Transactional)));
			ASSERT_THAT(IsFalse(GetInstancedMix(*Collection, "Copy")->HasAnyFlags(RF_Public | RF_Standalone)));
			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Pasted")->Duration == 2.0));
			ASSERT_THAT(IsTrue(GetInstancedMix(*Collection, "Unresolved")->MixStages.IsEmpty()));

			// Only the copy's name was taken.
			const FSubsonicEventAction_ControlBusMixActivate* Original = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Original");
			const FSubsonicEventAction_ControlBusMixActivate* Copy = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Copy");
			const FSubsonicEventAction_ControlBusMixActivate* Pasted = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Pasted");
			ASSERT_THAT(IsNotNull(Original));
			ASSERT_THAT(IsNotNull(Copy));
			ASSERT_THAT(IsNotNull(Pasted));
			ASSERT_THAT(AreEqual(Original->GetMixHandleName(), FName("Duck")));
			ASSERT_THAT(AreEqual(Copy->GetMixHandleName().ToString(), FString(TEXT("Duck_1"))));
			ASSERT_THAT(AreEqual(Pasted->GetMixHandleName(), FName("Swell")));
			ASSERT_THAT(IsTrue(ValidateNames(*Collection).IsEmpty()));
		}

		TEST_METHOD(ACopyWithNoNameGetsTheDefaultName)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			AddEventWithAction(*Collection, "Copy", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, MakeMix(Collection.Get(), -1.0, { })));

			CallOnPostDuplicateOnFirstActions(*Collection, { "Copy" });

			const FSubsonicEventAction_ControlBusMixActivate* Copy = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Copy");
			ASSERT_THAT(IsNotNull(Copy));
			ASSERT_THAT(AreEqual(Copy->GetMixHandleName(), ControlBusMixAction::DefaultInstancedMixName));
		}

		TEST_METHOD(DeactivatesCopiedWithAnActivateFollowItsNewName)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			USoundControlBusMix* OriginalMix = MakeMix(Collection.Get(), -1.0, { });
			AddEventWithAction(*Collection, "Duck", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", OriginalMix));
			AddEventWithAction(*Collection, "Unduck", MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Duck", nullptr));

			// Both events pasted together.
			AddEventWithAction(*Collection, "Duck_Pasted", MakeInstancedAction<FSubsonicEventAction_ControlBusMixActivate>("Duck", OriginalMix));
			AddEventWithAction(*Collection, "Unduck_Pasted", MakeInstancedAction<FSubsonicEventAction_ControlBusMixDeactivate>("Duck", nullptr));
			CallOnPostDuplicateOnFirstActions(*Collection, { "Duck_Pasted", "Unduck_Pasted" });

			const FSubsonicEventAction_ControlBusMixDeactivate* OriginalDeactivate = GetFirstAction<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, "Unduck");
			const FSubsonicEventAction_ControlBusMixDeactivate* PastedDeactivate = GetFirstAction<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, "Unduck_Pasted");
			const FSubsonicEventAction_ControlBusMixActivate* PastedActivate = GetFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck_Pasted");
			ASSERT_THAT(IsNotNull(OriginalDeactivate));
			ASSERT_THAT(IsNotNull(PastedDeactivate));
			ASSERT_THAT(IsNotNull(PastedActivate));
			ASSERT_THAT(AreEqual(PastedActivate->GetMixHandleName().ToString(), FString(TEXT("Duck_1"))));
			ASSERT_THAT(AreEqual(PastedDeactivate->GetMixHandleName().ToString(), FString(TEXT("Duck_1"))));
			ASSERT_THAT(AreEqual(OriginalDeactivate->GetMixHandleName(), FName("Duck")));
		}

		TEST_METHOD(SwitchingToInstancedGivesAMix)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			USoundControlBusMix* Asset = MakeMix(GetTransientPackage(), 4.0, { MakeBus() });
			AddEventWithAction(*Collection, "Stinger", MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, Asset));

			// The hook the editor runs after the Inspector switches the source.
			FSubsonicEventAction_ControlBusMixActivate* Switched = GetMutableFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Stinger");
			ASSERT_THAT(IsNotNull(Switched));
			Switched->MixSource.InitializeAs<FControlBusMixSource_Instanced>();
			const Core::FActionHandle Handle = { .Event = { .Collection = Collection->GetHandle(), .EventName = "Stinger" }, .Index = 0 };
			ASSERT_THAT(IsFalse(Switched->OnPostEditChange(Handle, false, nullptr)));
			ASSERT_THAT(IsNull(Switched->GetMix()));
			ASSERT_THAT(IsTrue(Switched->OnPostEditChange(Handle, false, Collection.Get())));

			const USoundControlBusMix* InstancedMix = Switched->GetMix();
			ASSERT_THAT(IsNotNull(InstancedMix));
			ASSERT_THAT(IsTrue(InstancedMix->GetOuter() == Collection.Get()));
			ASSERT_THAT(IsTrue(InstancedMix->MixStages.IsEmpty()));

			// The switch leaves the action for the user to name.
			ASSERT_THAT(IsTrue(Switched->GetMixHandleName().IsNone()));

			// Later edits leave the mix alone.
			ASSERT_THAT(IsFalse(Switched->OnPostEditChange(Handle, false, Collection.Get())));
			ASSERT_THAT(IsTrue(Switched->GetMix() == InstancedMix));
		}

		TEST_METHOD(EnsureInstancedMixCopiesTheAsset)
		{
			using namespace ControlBusMixActionsTestPrivate;

			const TStrongObjectPtr<USubsonicEventCollection> Collection(NewObject<USubsonicEventCollection>(GetTransientPackage()));
			USoundControlBusMix* Asset = MakeMix(GetTransientPackage(), 4.0, { MakeBus() });
			AddEventWithAction(*Collection, "Stinger", MakeAssetAction<FSubsonicEventAction_ControlBusMixActivate>(NAME_None, Asset));

			FSubsonicEventAction_ControlBusMixActivate* Switched = GetMutableFirstAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Stinger");
			ASSERT_THAT(IsNotNull(Switched));
			Switched->MixSource.InitializeAs<FControlBusMixSource_Instanced>();
			Switched->EnsureInstancedMix(*Collection, Asset);

			const USoundControlBusMix* InstancedMix = Switched->GetMix();
			ASSERT_THAT(IsNotNull(InstancedMix));
			ASSERT_THAT(IsTrue(InstancedMix != Asset));
			ASSERT_THAT(IsTrue(InstancedMix->GetOuter() == Collection.Get()));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 4.0));
			ASSERT_THAT(AreEqual(InstancedMix->MixStages.Num(), 1));

			// An unnamed switch is left for the user to name.
			ASSERT_THAT(IsTrue(Switched->GetMixHandleName().IsNone()));
		}
	};
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Test
