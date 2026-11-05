// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CQTest.h"
#include "Editor.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "SoundModulationParameter.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditor.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicNameTypes.h"
#include "SubsonicPropertyBindingExtension.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Editor::Test
{
	namespace ControlBusMixCardTestPrivate
	{
		using namespace ControlBusMixCardModel;

		const FName TestEventName = "TestEvent";

		// A package of its own, so dirtying it is observable; the transient package never dirties.
		UPackage* MakeTestPackage(const TCHAR* Root)
		{
			return CreatePackage(*FString::Printf(TEXT("%s/SubsonicControlBusMixTest_%s"), Root, *FGuid::NewGuid().ToString()));
		}

		template <typename ParameterType = USoundModulationParameter>
		USoundControlBus* MakeBus(bool bWithParameter = true)
		{
			USoundControlBus* Bus = NewObject<USoundControlBus>(GetTransientPackage());
			if (bWithParameter)
			{
				Bus->Parameter = NewObject<ParameterType>(GetTransientPackage());
			}
			return Bus;
		}

		// Transactional, as an asset is; Modify records nothing without it.
		USoundControlBusMix* MakeMix(UObject* Outer, double Duration, TArray<USoundControlBus*> Buses = { })
		{
			USoundControlBusMix* Mix = NewObject<USoundControlBusMix>(Outer, NAME_None, RF_Transactional);
			Mix->Duration = Duration;
			for (USoundControlBus* Bus : Buses)
			{
				Mix->MixStages.Add(FSoundControlBusMixStage(Bus, 1.0f));
			}
			return Mix;
		}

		// NumStages stages, each on a new bus with no parameter.
		USoundControlBusMix* MakeMixWithStages(UObject* Outer, double Duration, int32 NumStages)
		{
			TArray<USoundControlBus*> Buses;
			for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
			{
				Buses.Add(MakeBus(false));
			}
			return MakeMix(Outer, Duration, MoveTemp(Buses));
		}

		USubsonicEventCollection* MakeCollection(UObject* Outer = GetTransientPackage())
		{
			return NewObject<USubsonicEventCollection>(Outer, NAME_None, RF_Transactional);
		}

		// Adds an event holding one ActionType, constructed through reflection because the action's virtuals are not
		// exported, and returns its handle.
		template <typename ActionType>
		Core::FActionHandle AddMixAction(USubsonicEventCollection& Collection, FName EventName, TFunctionRef<void(ActionType&)> Configure)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			Definition.AddEvent(EventName);

			const Core::FEventHandle EventHandle = { .Collection = Collection.GetHandle(), .EventName = EventName };
			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
			{
				TInstancedStruct<Core::FSubsonicEventActionBase> Action;
				Action.InitializeAsScriptStruct(ActionType::StaticStruct());
				Configure(*Action.GetMutablePtr<ActionType>());
				ActionDefinition->SetAction(MoveTemp(Action));
			}

			return { .Event = EventHandle, .Index = 0 };
		}

		template <typename ActionType = FSubsonicEventAction_ControlBusMixActivate>
		USubsonicEventCollection* MakeCollectionWithMixAction(UObject* Outer, USoundControlBusMix* Mix, Core::FActionHandle& OutActionHandle)
		{
			USubsonicEventCollection* Collection = MakeCollection(Outer);
			OutActionHandle = AddMixAction<ActionType>(*Collection, TestEventName, [Mix](ActionType& Action)
			{
				Action.MixSource.template GetMutablePtr<FControlBusMixSource_Asset>()->Mix = Mix;
			});
			return Collection;
		}

		template <typename ActionType>
		void MakeInstanced(ActionType& Action, FName Name, USoundControlBusMix* Mix)
		{
			Action.MixSource.InitializeAsScriptStruct(FControlBusMixSource_Instanced::StaticStruct());
			Action.MixSource.template GetMutablePtr<FControlBusMixSource_Instanced>()->Mix = Mix;
			Action.Name = Name;
		}

		FActionEventViewContext MakeContext(USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle, int32& OutMutationCount, EActionEventViewMutation* OutLastMutation = nullptr)
		{
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = &Collection;
			Context.OnMutated = FOnActionEventViewMutated::CreateLambda([&OutMutationCount, OutLastMutation](const Core::FActionHandle&, EActionEventViewMutation Mutation)
			{
				++OutMutationCount;
				if (OutLastMutation)
				{
					*OutLastMutation = Mutation;
				}
			});
			return Context;
		}

		const FSubsonicEventAction_ControlBusMixBase* FindMixAction(const FActionEventViewContext& Context)
		{
			if (const FSubsonicEventAction_ControlBusMixActivate* Activate = Context.FindAction<FSubsonicEventAction_ControlBusMixActivate>())
			{
				return Activate;
			}
			return Context.FindAction<FSubsonicEventAction_ControlBusMixDeactivate>();
		}

		bool RoundTrips(USoundControlBus* Bus, float UnitValue, float Tolerance)
		{
			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0, { Bus });
			SetStageField(*Mix, 0, EStageField::Target, UnitValue);
			return FMath::IsNearlyEqual(ReadStageField(*Mix, 0, EStageField::Target), UnitValue, Tolerance);
		}
	} // namespace ControlBusMixCardTestPrivate

	TEST_CLASS_WITH_FLAGS(ControlBusMixCardModelTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(VolumeFaderStopsAtUnityButValuesCanBoost)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBus* BoostBus = MakeBus<USoundModulationParameterVolume>();
			BoostBus->Parameter->Settings.bClampToNormalizedRange = false;
			const FFaderSpec BoostSpec = GetFaderSpec(BoostBus);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(BoostSpec.UnitMax, 20.0f, 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(BoostSpec.SliderMax, 0.0f)));
			ASSERT_THAT(AreEqual(BoostSpec.Units.ToString(), FString(TEXT("dB"))));
			ASSERT_THAT(IsTrue(RoundTrips(BoostBus, 6.0f, 0.01f)));

			const FFaderSpec FrequencySpec = GetFaderSpec(MakeBus<USoundModulationParameterLPFFrequency>());
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(FrequencySpec.SliderMax, FrequencySpec.UnitMax)));
			ASSERT_THAT(AreEqual(FrequencySpec.Units.ToString(), FString(TEXT("Hz"))));
		}

		TEST_METHOD(StageValueRoundTripsInEachParameterUnit)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBus* VolumeBus = MakeBus<USoundModulationParameterVolume>();
			USoundControlBus* FrequencyBus = MakeBus<USoundModulationParameterLPFFrequency>();
			USoundControlBus* BipolarBus = MakeBus<USoundModulationParameterBipolar>();
			USoundControlBus* NormalizedBus = MakeBus(false);

			ASSERT_THAT(IsTrue(GetFaderSpec(VolumeBus).Scale == EFaderScale::Volume));
			ASSERT_THAT(IsTrue(GetFaderSpec(FrequencyBus).Scale == EFaderScale::Frequency));
			ASSERT_THAT(IsTrue(GetFaderSpec(BipolarBus).Scale == EFaderScale::Linear));
			ASSERT_THAT(IsTrue(GetFaderSpec(NormalizedBus).Scale == EFaderScale::Linear));

			ASSERT_THAT(IsTrue(RoundTrips(VolumeBus, -12.0f, 0.01f)));
			ASSERT_THAT(IsTrue(RoundTrips(FrequencyBus, 2400.0f, 1.0f)));
			ASSERT_THAT(IsTrue(RoundTrips(BipolarBus, -0.25f, 0.001f)));
			ASSERT_THAT(IsTrue(RoundTrips(NormalizedBus, 0.5f, 0.001f)));
		}

		TEST_METHOD(StageEditIsOneTransactionOnTheMixOnly)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Mix = MakeMix(MakeTestPackage(TEXT("/Temp")), -1.0, { MakeBus<USoundModulationParameterVolume>() });
			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithMixAction(MakeTestPackage(TEXT("/Temp")), Mix, ActionHandle);
			Mix->GetPackage()->SetDirtyFlag(false);
			Collection->GetPackage()->SetDirtyFlag(false);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			ASSERT_THAT(IsTrue(SetStageField(*Mix, 0, EStageField::Target, -6.0f)));
			ASSERT_THAT(IsTrue(SetStageField(*Mix, 0, EStageField::AttackTime, 0.5f)));

			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(Mix->GetPackage()->IsDirty()));
			ASSERT_THAT(IsFalse(Collection->GetPackage()->IsDirty()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ReadStageField(*Mix, 0, EStageField::AttackTime), 0.1f)));
		}

		TEST_METHOD(FaderGestureIsOneTransaction)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0, { MakeBus<USoundModulationParameterVolume>() });
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FStageFieldGesture Gesture(*Mix, 0, EStageField::Target);
				Gesture.Update(-3.0f);
				Gesture.Update(-6.0f);
				Gesture.Update(-9.0f);
				ASSERT_THAT(IsTrue(Gesture.Commit(-9.0f)));
			}

			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(ReadStageField(*Mix, 0, EStageField::Target), -9.0f, 0.01f)));
		}

		TEST_METHOD(GestureThatNeverMovesWritesNothing)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0, { MakeBus<USoundModulationParameterVolume>() });
			const float Current = ReadStageField(*Mix, 0, EStageField::Target);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FStageFieldGesture Gesture(*Mix, 0, EStageField::Target);
				Gesture.Update(Current);
				ASSERT_THAT(IsFalse(Gesture.Commit(Current)));
			}
			ASSERT_THAT(IsFalse(SetStageField(*Mix, 0, EStageField::Target, Current)));

			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(AddAndRemoveStageAreOneTransactionEach)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBus* Bus = MakeBus<USoundModulationParameterVolume>();
			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();

			ASSERT_THAT(IsTrue(AddStage(*Mix, *Bus)));
			ASSERT_THAT(AreEqual(1, Mix->MixStages.Num()));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			ASSERT_THAT(IsFalse(AddStage(*Mix, *Bus)));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			ASSERT_THAT(IsTrue(RemoveStage(*Mix, 0)));
			ASSERT_THAT(IsTrue(Mix->MixStages.IsEmpty()));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));

			ASSERT_THAT(IsFalse(RemoveStage(*Mix, 0)));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(InheritedRowsAndEngineMixesAreReadOnly)
		{
			using namespace ControlBusMixCardTestPrivate;

			USoundControlBusMix* TransientMix = MakeMix(GetTransientPackage(), -1.0);
			USoundControlBusMix* EngineMix = MakeMix(MakeTestPackage(TEXT("/Engine")), -1.0);

			ASSERT_THAT(IsTrue(IsMixerViewEditable(TransientMix, false)));
			ASSERT_THAT(IsFalse(IsMixerViewEditable(TransientMix, true)));
			ASSERT_THAT(IsFalse(IsMixerViewEditable(nullptr, false)));

			ASSERT_THAT(IsTrue(IsEngineContent(*EngineMix)));
			ASSERT_THAT(IsFalse(IsMixWritable(*EngineMix)));
			ASSERT_THAT(IsFalse(IsMixerViewEditable(EngineMix, false)));

			// Each read-only case says why, and an editable mixer view says nothing.
			ASSERT_THAT(IsTrue(GetReadOnlyReason(TransientMix, false).IsEmpty()));
			ASSERT_THAT(IsFalse(GetReadOnlyReason(TransientMix, true).IsEmpty()));
			ASSERT_THAT(IsFalse(GetReadOnlyReason(EngineMix, false).IsEmpty()));
		}

		TEST_METHOD(UnwritableMixRefusesEveryWrite)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBus* Bus = MakeBus<USoundModulationParameterVolume>();
			USoundControlBusMix* EngineMix = MakeMix(MakeTestPackage(TEXT("/Engine")), -1.0, { Bus });
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();

			ASSERT_THAT(IsFalse(SetStageField(*EngineMix, 0, EStageField::Target, -6.0f)));
			ASSERT_THAT(IsFalse(AddStage(*EngineMix, *MakeBus())));
			ASSERT_THAT(IsFalse(RemoveStage(*EngineMix, 0)));
			{
				FStageFieldGesture Gesture(*EngineMix, 0, EStageField::AttackTime);
				Gesture.Update(1.0f);
				ASSERT_THAT(IsFalse(Gesture.Commit(1.0f)));
			}

			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(AreEqual(1, EngineMix->MixStages.Num()));
		}

		TEST_METHOD(MixSettingsAreOneTransactionEach)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();

			ASSERT_THAT(IsTrue(SetMixDuration(*Mix, 4.0)));
			ASSERT_THAT(IsTrue(Mix->Duration == 4.0));
			ASSERT_THAT(IsFalse(SetMixDuration(*Mix, 4.0)));
			ASSERT_THAT(IsTrue(SetMixRetrigger(*Mix, true)));
			ASSERT_THAT(IsTrue(Mix->bRetriggerOnActivation));
			ASSERT_THAT(IsFalse(SetMixRetrigger(*Mix, true)));

			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(StageBusChangeRefusesABusAnotherStageHas)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBus* FirstBus = MakeBus<USoundModulationParameterVolume>();
			USoundControlBus* SecondBus = MakeBus<USoundModulationParameterVolume>();
			USoundControlBus* NewBus = MakeBus<USoundModulationParameterLPFFrequency>();
			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0, { FirstBus, SecondBus });
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();

			ASSERT_THAT(IsFalse(SetStageBus(*Mix, 0, *SecondBus)));
			ASSERT_THAT(IsTrue(SetStageBus(*Mix, 0, *NewBus)));
			ASSERT_THAT(IsTrue(Mix->MixStages[0].Bus == NewBus));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			USoundControlBusMix* EngineMix = MakeMix(MakeTestPackage(TEXT("/Engine")), -1.0, { FirstBus });
			ASSERT_THAT(IsFalse(SetStageBus(*EngineMix, 0, *NewBus)));
			ASSERT_THAT(IsFalse(SetMixDuration(*EngineMix, 4.0)));
			ASSERT_THAT(IsFalse(SetMixRetrigger(*EngineMix, true)));
		}

		TEST_METHOD(BusPickerHidesBusesTheMixHas)
		{
			using namespace ControlBusMixCardTestPrivate;

			USoundControlBus* StagedBus = MakeBus();
			USoundControlBus* OtherBus = MakeBus();
			USoundControlBusMix* Mix = MakeMix(GetTransientPackage(), -1.0, { StagedBus });

			ASSERT_THAT(IsTrue(HasStageFor(*Mix, FAssetData(StagedBus))));
			ASSERT_THAT(IsFalse(HasStageFor(*Mix, FAssetData(OtherBus))));
		}

		TEST_METHOD(DeactivateViewIsHeaderOnly)
		{
			using namespace ControlBusMixCardTestPrivate;

			const TSharedRef<ISubsonicActionEventViewCustomization> ActivateView = FControlBusMixActionEventViewCustomization::MakeActivateInstance();
			const TSharedRef<ISubsonicActionEventViewCustomization> DeactivateView = FControlBusMixActionEventViewCustomization::MakeDeactivateInstance();
			const FActionEventViewContext Context;

			// Activate Mix always has a body: the mixer view, or a slot to pick a mix.
			ASSERT_THAT(IsTrue(ActivateView->HasBody(Context)));
			ASSERT_THAT(IsFalse(DeactivateView->HasBody(Context)));

			// Both headers show the mix themselves, and Activate Mix's its lifetime too.
			ASSERT_THAT(IsFalse(ActivateView->ShowsDisplayInfo(Context)));
			ASSERT_THAT(IsFalse(DeactivateView->ShowsDisplayInfo(Context)));
		}

		TEST_METHOD(DeactivateMixChangeIsOneStructuralEdit)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* NewMix = MakeMix(GetTransientPackage(), -1.0);
			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithMixAction<FSubsonicEventAction_ControlBusMixDeactivate>(GetTransientPackage(), nullptr, ActionHandle);
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			const FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, &LastMutation);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetMix(Context, NewMix);

			ASSERT_THAT(AreEqual(1, MutationCount));
			ASSERT_THAT(IsTrue(LastMutation == EActionEventViewMutation::Structural));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_ControlBusMixDeactivate* Action = Context.FindAction<FSubsonicEventAction_ControlBusMixDeactivate>();
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->GetMix() == NewMix));
		}

		TEST_METHOD(SummaryAndLifetimeTextFollowTheCulture)
		{
			using namespace ControlBusMixCardTestPrivate;

			FInternationalization& Internationalization = FInternationalization::Get();
			FInternationalization::FCultureStateSnapshot OriginalCultureState;
			Internationalization.BackupCultureState(OriginalCultureState);
			ON_SCOPE_EXIT
			{
				Internationalization.RestoreCultureState(OriginalCultureState);
			};

			USoundControlBusMix* UntimedMix = MakeMix(GetTransientPackage(), -1.0, { MakeBus() });
			USoundControlBusMix* TimedMix = MakeMix(GetTransientPackage(), 2.5, { MakeBus(), MakeBus() });

			ASSERT_THAT(IsTrue(Internationalization.SetCurrentCulture(TEXT("en"))));
			ASSERT_THAT(AreEqual(ControlBusMixAction::GetLifetimeText(*UntimedMix).ToString(), FString(TEXT("until deactivated"))));
			ASSERT_THAT(AreEqual(GetCollapsedSummary(*UntimedMix).ToString(), FString(TEXT("1 stage"))));
			ASSERT_THAT(AreEqual(GetCollapsedSummary(*TimedMix).ToString(), FString(TEXT("2 stages"))));
			ASSERT_THAT(AreEqual(GetLifetimeLabel(*UntimedMix).ToString(), FString(TEXT("Lasts until deactivated"))));
			ASSERT_THAT(AreEqual(GetLifetimeLabel(*TimedMix).ToString(), FString(TEXT("Lasts 2.5 s"))));

			ASSERT_THAT(IsTrue(Internationalization.SetCurrentCulture(TEXT("de"))));
			ASSERT_THAT(AreEqual(GetLifetimeLabel(*TimedMix).ToString(), FString(TEXT("Lasts 2,5 s"))));
		}

		TEST_METHOD(MixChangeIsOneStructuralEdit)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* OriginalMix = MakeMix(GetTransientPackage(), -1.0);
			USoundControlBusMix* NewMix = MakeMix(GetTransientPackage(), 4.0);
			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithMixAction(GetTransientPackage(), OriginalMix, ActionHandle);
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			const FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, &LastMutation);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetMix(Context, NewMix);

			ASSERT_THAT(AreEqual(1, MutationCount));
			ASSERT_THAT(IsTrue(LastMutation == EActionEventViewMutation::Structural));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_ControlBusMixActivate* Action = Context.FindAction<FSubsonicEventAction_ControlBusMixActivate>();
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->GetMix() == NewMix));

			FControlBusMixActionEventViewCustomization::SetMix(Context, NewMix);
			ASSERT_THAT(AreEqual(1, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(MixChangeOnAnInheritedRowWritesNothing)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* OriginalMix = MakeMix(GetTransientPackage(), -1.0);
			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithMixAction(GetTransientPackage(), OriginalMix, ActionHandle);
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, &LastMutation);
			Context.bIsReadOnly = true;

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetMix(Context, MakeMix(GetTransientPackage(), 4.0));

			ASSERT_THAT(AreEqual(0, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_ControlBusMixActivate* Action = Context.FindAction<FSubsonicEventAction_ControlBusMixActivate>();
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->GetMix() == OriginalMix));
		}
	};

	TEST_CLASS_WITH_FLAGS(ControlBusMixInstancedCardTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(SwitchingToInstancedCopiesTheAssetIntoANewMix)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Asset = MakeMixWithStages(GetTransientPackage(), 4.0, 2);
			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Asset](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				Action.MixSource.GetMutablePtr<FControlBusMixSource_Asset>()->Mix = Asset;
			});
			int32 MutationCount = 0;
			FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);
			int32 NameRequestCount = 0;
			Context.OnRequestName = FSimpleDelegate::CreateLambda([&NameRequestCount]()
			{
				++NameRequestCount;
			});

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetInstanced(Context, true);

			ASSERT_THAT(AreEqual(1, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->IsInstanced()));
			const USoundControlBusMix* InstancedMix = Action->GetMix();
			ASSERT_THAT(IsNotNull(InstancedMix));
			ASSERT_THAT(IsTrue(InstancedMix != Asset));
			ASSERT_THAT(IsTrue(InstancedMix->GetOuter() == Collection));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 4.0));
			ASSERT_THAT(AreEqual(InstancedMix->MixStages.Num(), 2));
			// An unnamed action is asked for a name, as other name types are.
			ASSERT_THAT(IsTrue(Action->Name.IsNone()));
			ASSERT_THAT(AreEqual(NameRequestCount, 1));
			ASSERT_THAT(IsTrue(ControlBusMixCardModel::GetOtherReferencers(*InstancedMix, NAME_None).IsEmpty()));
		}

		TEST_METHOD(SwitchingToInstancedMakesACarriedNameUnique)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Existing", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "New", [](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				Action.Name = "Duck";
			});
			int32 MutationCount = 0;
			FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);
			int32 NameRequestCount = 0;
			Context.OnRequestName = FSimpleDelegate::CreateLambda([&NameRequestCount]()
			{
				++NameRequestCount;
			});

			FControlBusMixActionEventViewCustomization::SetInstanced(Context, true);

			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(AreEqual(Action->Name.ToString(), FString(TEXT("Duck_1"))));
			ASSERT_THAT(AreEqual(NameRequestCount, 0));
			ASSERT_THAT(IsTrue(Action->GetMix()->MixStages.IsEmpty()));
		}

		TEST_METHOD(SwitchingBackToAssetStartsEmpty)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			int32 MutationCount = 0;
			const FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);

			FControlBusMixActionEventViewCustomization::SetInstanced(Context, false);

			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsFalse(Action->IsInstanced()));
			ASSERT_THAT(IsNull(Action->GetMix()));
		}

		TEST_METHOD(PickingAnAssetSwitchesAnInstancedMixToAssetInOneEdit)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Asset = MakeMixWithStages(GetTransientPackage(), 4.0, 1);
			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			int32 MutationCount = 0;
			const FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetMix(Context, Asset);

			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsFalse(Action->IsInstanced()));
			ASSERT_THAT(IsTrue(Action->GetMix() == Asset));
		}

		TEST_METHOD(InstancedDeactivatePicksAnExistingName)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, "Unduck", [](FSubsonicEventAction_ControlBusMixDeactivate&) { });
			int32 MutationCount = 0;
			const FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);

			FControlBusMixActionEventViewCustomization::SetInstanced(Context, true);

			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->IsInstanced()));
			ASSERT_THAT(IsNull(Action->GetMix()));
			ASSERT_THAT(AreEqual(Action->Name, FName("Duck")));
		}

		TEST_METHOD(InstancedDeactivateWithSeveralNamesToPickIsLeftUnnamed)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Ambience", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Ambience", MakeMixWithStages(Collection, -1.0, 1));
			});
			AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, "Unduck", [](FSubsonicEventAction_ControlBusMixDeactivate&) { });
			int32 MutationCount = 0;
			const FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);

			FControlBusMixActionEventViewCustomization::SetInstanced(Context, true);

			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			ASSERT_THAT(IsNotNull(Action));
			ASSERT_THAT(IsTrue(Action->IsInstanced()));
			ASSERT_THAT(IsTrue(Action->Name.IsNone()));
		}

		TEST_METHOD(InstancedMixNamesJoinTheNamePoolOnlyWhileInstanced)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle ActivateHandle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 1));
			});
			const Core::FActionHandle DeactivateHandle = AddMixAction<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, "Unduck", [](FSubsonicEventAction_ControlBusMixDeactivate& Action)
			{
				MakeInstanced(Action, "Duck", nullptr);
			});
			const Core::FActionHandle AssetHandle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Asset", [](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				Action.Name = "Duck";
			});
			int32 MutationCount = 0;
			const FActionEventViewContext ActivateContext = MakeContext(*Collection, ActivateHandle, MutationCount);
			const FActionEventViewContext DeactivateContext = MakeContext(*Collection, DeactivateHandle, MutationCount);
			const FActionEventViewContext AssetContext = MakeContext(*Collection, AssetHandle, MutationCount);

			const UScriptStruct* ActivateStruct = FSubsonicEventAction_ControlBusMixActivate::StaticStruct();
			ASSERT_THAT(AreEqual(1, NameTypes::FindUsedNameSlots(*ActivateStruct, *FindMixAction(ActivateContext)).Num()));
			ASSERT_THAT(IsTrue(NameTypes::FindUsedNameSlots(*ActivateStruct, *FindMixAction(AssetContext)).IsEmpty()));

			const FName NameType = NameTypes::FindNameSlots(*ActivateStruct)[0].NameType;
			const TArray<FName> Names = NameTypes::CollectNames(Collection->GetDefinition(), NameType);
			ASSERT_THAT(AreEqual(1, Names.Num()));
			ASSERT_THAT(AreEqual(Names[0], FName("Duck")));

			// The rename reaches the instanced Deactivate Mix, not the asset action's unused name.
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			ASSERT_THAT(AreEqual(2, NameTypes::RenameName(*Collection, NameType, "Duck", "Swell")));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(AreEqual(FindMixAction(ActivateContext)->Name, FName("Swell")));
			ASSERT_THAT(AreEqual(FindMixAction(DeactivateContext)->Name, FName("Swell")));
			ASSERT_THAT(AreEqual(FindMixAction(AssetContext)->Name, FName("Duck")));
		}

		TEST_METHOD(DuplicatingAnInstancedActivateGivesTheCopyItsOwnMixAndName)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			USoundControlBusMix* OriginalMix = MakeMixWithStages(Collection, 2.0, 1);
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [OriginalMix](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", OriginalMix);
			});

			// Inserted ahead of the original, as a paste above it would be.
			TransactEventCollection(INVTEXT("Duplicate"), *Collection, [&Handle, Collection](Core::FSubsonicEventCollectionDefinition& Definition)
			{
				const Core::FSubsonicEventActionDefinition Source = *Definition.FindMutableAction(Handle);
				Core::FSubsonicEventActionDefinition* Copy = Definition.AddAction(Handle.Event, 0);
				*Copy = Source;
				CallOnPostDuplicate(*Collection, { Copy });
			});

			const Core::FSubsonicEvent* Event = Collection->GetDefinition().FindEvent("Duck");
			ASSERT_THAT(IsNotNull(Event));
			const TArray<Core::FSubsonicEventActionDefinition>& Actions = Event->GetActionCollection();
			ASSERT_THAT(AreEqual(Actions.Num(), 2));
			const FSubsonicEventAction_ControlBusMixActivate* Copy = Actions[0].GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
			const FSubsonicEventAction_ControlBusMixActivate* Original = Actions[1].GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
			ASSERT_THAT(IsNotNull(Copy));
			ASSERT_THAT(IsNotNull(Original));
			ASSERT_THAT(IsTrue(Original->GetMix() == OriginalMix));
			ASSERT_THAT(AreEqual(Original->Name, FName("Duck")));
			ASSERT_THAT(IsTrue(Copy->GetMix() != OriginalMix));
			ASSERT_THAT(IsNotNull(Copy->GetMix()));
			ASSERT_THAT(IsTrue(Copy->GetMix()->GetOuter() == Collection));
			ASSERT_THAT(IsTrue(Copy->GetMix()->Duration == 2.0));
			ASSERT_THAT(AreEqual(Copy->Name.ToString(), FString(TEXT("Duck_1"))));
		}

		TEST_METHOD(SavingAsAnAssetCopiesTheMixWithoutLinkingIt)
		{
			using namespace ControlBusMixCardTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			USoundControlBusMix* InstancedMix = MakeMixWithStages(Collection, 3.0, 2);
			const FString PackageName = FString::Printf(TEXT("/Temp/SubsonicSaveMixTest_%s/CBM_Saved"), *FGuid::NewGuid().ToString());

			USoundControlBusMix* Saved = ControlBusMixCardModel::CreateMixAsset(*InstancedMix, PackageName);
			ON_SCOPE_EXIT
			{
				if (Saved)
				{
					FAssetRegistryModule::AssetDeleted(Saved);
					Saved->ClearFlags(RF_Public | RF_Standalone);
				}
			};

			ASSERT_THAT(IsNotNull(Saved));
			ASSERT_THAT(IsTrue(Saved != InstancedMix));
			ASSERT_THAT(IsTrue(Saved->IsAsset()));
			ASSERT_THAT(AreEqual(Saved->GetPackage()->GetName(), PackageName));
			ASSERT_THAT(IsTrue(Saved->Duration == 3.0));
			ASSERT_THAT(AreEqual(Saved->MixStages.Num(), 2));

			// The instanced mix doesn't follow the asset, and a second save to the same name is refused.
			Saved->Duration = 9.0;
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 3.0));
			ASSERT_THAT(IsNull(ControlBusMixCardModel::CreateMixAsset(*InstancedMix, PackageName)));
		}

		TEST_METHOD(CopyFromAssetDoesNotFollowLaterAssetEdits)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USoundControlBusMix* Asset = MakeMixWithStages(GetTransientPackage(), 3.0, 2);
			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [Collection](FSubsonicEventAction_ControlBusMixActivate& Action)
			{
				MakeInstanced(Action, "Duck", MakeMixWithStages(Collection, -1.0, 0));
			});
			int32 MutationCount = 0;
			const FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::CopyInstancedMixFromAsset(Context, *Asset);

			const USoundControlBusMix* InstancedMix = FindMixAction(Context)->GetMix();
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 3.0));
			ASSERT_THAT(AreEqual(InstancedMix->MixStages.Num(), 2));

			Asset->Duration = 9.0;
			Asset->MixStages.Reset();
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 3.0));
			ASSERT_THAT(AreEqual(InstancedMix->MixStages.Num(), 2));
		}

		TEST_METHOD(InheritedRowsTakeNoInstancedEdits)
		{
			using namespace ControlBusMixCardTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			USubsonicEventCollection* Collection = MakeCollection();
			const Core::FActionHandle Handle = AddMixAction<FSubsonicEventAction_ControlBusMixActivate>(*Collection, "Duck", [](FSubsonicEventAction_ControlBusMixActivate&) { });
			int32 MutationCount = 0;
			FActionEventViewContext Context = MakeContext(*Collection, Handle, MutationCount);
			Context.bIsReadOnly = true;

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			FControlBusMixActionEventViewCustomization::SetInstanced(Context, true);

			ASSERT_THAT(AreEqual(0, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
			ASSERT_THAT(IsFalse(FindMixAction(Context)->IsInstanced()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
