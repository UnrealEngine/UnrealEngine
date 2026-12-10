// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Docking/TabManager.h"
#include "TedsFeatureOrchestrator.h"
#include "TedsFeatureOrchestratorColumns.h"
#include "TedsFeatureOrchestratorPurposes.h"
#include "TedsFeatureOrchestratorSpaceModel.h"
#include "Widgets/SWidget.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::Tests
{
	/** How often the orchestrator called each of a mock factory's activation functions. */
	struct FMockFactoryCalls
	{
		int32 MakeAvailable = 0;
		int32 RemoveAvailability = 0;
		int32 ShowContextually = 0;
		int32 HideContextually = 0;
	};

	/**
	 * A factory that records what the orchestrator asks of it. It is available for a target whose label is the one it
	 * requires, or for every target when it requires none. Given a space ID, it registers a space with no tabs while its
	 * feature is available.
	 */
	class FMockFeatureFactory final : public IFeatureFactory
	{
	public:
		explicit FMockFeatureFactory(FString InRequiredLabel = FString(), FName InSpaceId = NAME_None)
			: RequiredLabel(MoveTemp(InRequiredLabel))
			, SpaceId(InSpaceId)
		{
		}

		virtual FText GetDisplayName() const override
		{
			return FText::FromString(TEXT("Mock Feature"));
		}

		virtual bool IsAvailable(const IFeatureContext& Context) const override
		{
			if (RequiredLabel.IsEmpty())
			{
				return true;
			}

			const FTypedElementLabelColumn* Label = Context.GetStorage()
				? Context.GetStorage()->GetColumn<FTypedElementLabelColumn>(Context.GetTargetRow())
				: nullptr;
			return Label && Label->Label == RequiredLabel;
		}

		virtual void MakeAvailable(IFeatureContext& Context) const override
		{
			++Calls.MakeAvailable;

			if (!SpaceId.IsNone())
			{
				FFeatureSpaceDefinition Space;
				Space.SpaceId = SpaceId;
				Space.DisplayName = FText::FromName(SpaceId);
				Space.Layout = FTabManager::NewLayout("MockFeatureSpace")->AddArea(FTabManager::NewPrimaryArea());
				Context.RegisterFeatureSpace(MoveTemp(Space));
			}
		}

		virtual void RemoveAvailability(IFeatureContext& Context) const override
		{
			++Calls.RemoveAvailability;

			if (!SpaceId.IsNone())
			{
				Context.UnregisterFeatureSpace(SpaceId);
			}
		}

		virtual void ShowContextually(IFeatureContext& Context) const override
		{
			++Calls.ShowContextually;
		}

		virtual void HideContextually(IFeatureContext& Context) const override
		{
			++Calls.HideContextually;
		}

		/** Mutable, as the factory interface is const. */
		mutable FMockFactoryCalls Calls;

	private:
		FString RequiredLabel;
		FName SpaceId;
	};

	/** A store that keeps nothing, for telling whether an orchestrator has one. */
	class FMockOrchestratorSpaceStore final : public IFeatureSpaceStore
	{
	public:
		virtual FString WriteSpace(const FFeatureSpaceDefinition& Space) override { return FString(); }
		virtual FString RemoveSpace(FName SpaceId, EFeatureSpaceLocation Location) override { return FString(); }
	};

	BEGIN_DEFINE_SPEC(FFeatureOrchestratorSpec,
		"Editor.DataStorage.FeatureOrchestrator.Orchestrator",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		/** Rows with a label column stand in for whatever an orchestrator edits. */
		const FName TargetTableName = TEXT("TestTable_FeatureOrchestratorTargets");

		/** The label of a target every mock factory accepts. */
		const FString SupportedLabel = TEXT("Supported");

		/** The label of a target only the factory without a required label accepts. */
		const FString OtherLabel = TEXT("Other");

		ICoreProvider* DataStorage = nullptr;
		IUiProvider* DataStorageUi = nullptr;
		TableHandle TargetTable = InvalidTableHandle;
		RelationTypeHandle UsingFeatureRelation = InvalidRelationTypeHandle;

		/** Available for every target. */
		TSharedPtr<FMockFeatureFactory> AnyTargetFactory;
		RowHandle AnyTargetFactoryRow = InvalidRowHandle;

		/** Available only for targets labelled SupportedLabel. */
		TSharedPtr<FMockFeatureFactory> SupportedTargetFactory;
		RowHandle SupportedTargetFactoryRow = InvalidRowHandle;

		TArray<RowHandle> TargetRows;

		/** Registers a space while its feature is available. Only registered by the tests that need it. */
		const FName MockSpaceId = TEXT("FeatureOrchestratorSpec.Space");
		TSharedPtr<FMockFeatureFactory> SpaceFactory;

		/**
		 * A scope the orchestrators are opened under when set, standing in for a host. Through FFeatureOrchestratorHostScope,
		 * the orchestrator shown sets ShownSpaceModel to its space model.
		 */
		RowHandle HostScopeRow = InvalidRowHandle;
		UE::Signals::TWritableSignal<TSharedPtr<FFeatureSpaceModel>>::FPtr ShownSpaceModel;

		/** The store the host scope sets the orchestrators up with. */
		TSharedPtr<FMockOrchestratorSpaceStore> HostSpaceStore;

		/** Registers SpaceFactory and opens the orchestrators from now on under a host scope that follows the space model shown. */
		void UseHostWithSpaceModel()
		{
			SpaceFactory = MakeShared<FMockFeatureFactory>(FString(), MockSpaceId);
			TestTrue(TEXT("The space factory is registered"), DataStorage->IsRowAvailable(RegisterFeatureFactory(SpaceFactory)));

			ShownSpaceModel = MakeShared<UE::Signals::TWritableSignal<TSharedPtr<FFeatureSpaceModel>>>();
			HostSpaceStore = MakeShared<FMockOrchestratorSpaceStore>();
			HostScopeRow = DataStorage->AddScopeRow(TEXT("Feature Orchestrator Spec Host"), Scope::GetCurrentScope());
			DataStorage->SetScopeData<FFeatureOrchestratorHostScope>(HostScopeRow, FFeatureOrchestratorHostScope
			{
				.bShowSpacePicker = false,
				.ShownSpaceModel = ShownSpaceModel,
				.SpaceStore = HostSpaceStore,
			});
		}

		/** The space model the host is shown, or null. */
		TSharedPtr<FFeatureSpaceModel> GetShownSpaceModel() const
		{
			return ShownSpaceModel.IsValid() ? ShownSpaceModel->Get() : nullptr;
		}

		/** Whether the space model lists a space with the ID. */
		static bool ListsSpace(const FFeatureSpaceModel& Model, FName SpaceId)
		{
			return Model.GetListedSpaces()->Get().ContainsByPredicate([SpaceId](const FFeatureSpaceSummary& Summary)
			{
				return Summary.Ref.SpaceId == SpaceId;
			});
		}

		/** An orchestrator a test opened. Releasing the widget closes it. */
		struct FOpenOrchestrator
		{
			TSharedPtr<SWidget> Widget;
			RowHandle WidgetRow = InvalidRowHandle;
		};
		TArray<FOpenOrchestrator> Orchestrators;

		RowHandle AddTarget(const FString& Label)
		{
			const RowHandle Row = DataStorage->AddRow(TargetTable, [this, &Label](RowHandle Row)
			{
				DataStorage->AddColumn(Row, FTypedElementLabelColumn{ .Label = Label });
			});
			TargetRows.Add(Row);
			return Row;
		}

		/** Opens an orchestrator for the target the way hosts do, through its purpose. @returns its index in Orchestrators. */
		int32 OpenOrchestrator(RowHandle TargetRow)
		{
			FOpenOrchestrator& Orchestrator = Orchestrators.AddDefaulted_GetRef();
			RowHandle WidgetRow = InvalidRowHandle;
			const Scope::FPushScopeGuard HostScope(HostScopeRow, Scope::EPushScope::OnlyIfValid);
			Orchestrator.Widget = DataStorageUi->ConstructWidget(
				DataStorageUi->FindPurpose(FPurposes::OrchestratorPaneID),
				IUiProvider::EMatchApproach::LongestMatch,
				TargetRow,
				FMetaDataView(),
				[&WidgetRow](const FTypedElementWidgetConstructor& Constructor,
					RowHandle Row,
					TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns)
				{
					WidgetRow = Row;
				});
			Orchestrator.WidgetRow = WidgetRow;

			TestTrue(TEXT("The orchestrator widget is constructed"), Orchestrator.Widget.IsValid());
			TestTrue(TEXT("The orchestrator has a widget row"), DataStorage->IsRowAvailable(WidgetRow));
			return Orchestrators.Num() - 1;
		}

		/** Closes an orchestrator by releasing the last reference to its widget. */
		void CloseOrchestrator(int32 Index)
		{
			Orchestrators[Index].Widget.Reset();
		}

		/** The instance column of the factory's feature in the orchestrator, or nullptr if it has none. */
		const FFeatureInstanceColumn* FindInstance(int32 OrchestratorIndex, RowHandle FactoryRow) const
		{
			const RowHandle RelationRow = DataStorage->FindRelation(UsingFeatureRelation, Orchestrators[OrchestratorIndex].WidgetRow, FactoryRow);
			return DataStorage->IsRowAvailable(RelationRow) ? DataStorage->GetColumn<FFeatureInstanceColumn>(RelationRow) : nullptr;
		}

	END_DEFINE_SPEC(FFeatureOrchestratorSpec)

	void FFeatureOrchestratorSpec::Define()
	{
		BeforeEach([this]
		{
			DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			DataStorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
			if (!TestNotNull(TEXT("Editor data storage"), DataStorage) || !TestNotNull(TEXT("Editor data storage UI"), DataStorageUi))
			{
				return;
			}

			TargetTable = DataStorage->FindTable(TargetTableName);
			if (TargetTable == InvalidTableHandle)
			{
				TargetTable = DataStorage->RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TargetTableName);
			}

			UsingFeatureRelation = DataStorage->FindRelationType(UsingFeatureRelationName);
			TestTrue(TEXT("The UsingFeature relation type is registered"), UsingFeatureRelation != InvalidRelationTypeHandle);

			AnyTargetFactory = MakeShared<FMockFeatureFactory>();
			AnyTargetFactoryRow = RegisterFeatureFactory(AnyTargetFactory);
			TestTrue(TEXT("The any-target factory is registered"), DataStorage->IsRowAvailable(AnyTargetFactoryRow));

			SupportedTargetFactory = MakeShared<FMockFeatureFactory>(SupportedLabel);
			SupportedTargetFactoryRow = RegisterFeatureFactory(SupportedTargetFactory);
			TestTrue(TEXT("The supported-target factory is registered"), DataStorage->IsRowAvailable(SupportedTargetFactoryRow));
		});

		AfterEach([this]
		{
			Orchestrators.Reset();

			// Harmless for a factory a test already unregistered.
			UnregisterFeatureFactory(AnyTargetFactory);
			UnregisterFeatureFactory(SupportedTargetFactory);
			AnyTargetFactory.Reset();
			SupportedTargetFactory.Reset();
			AnyTargetFactoryRow = InvalidRowHandle;
			SupportedTargetFactoryRow = InvalidRowHandle;

			if (SpaceFactory.IsValid())
			{
				UnregisterFeatureFactory(SpaceFactory);
				SpaceFactory.Reset();
			}

			if (DataStorage && DataStorage->IsRowAvailable(HostScopeRow))
			{
				DataStorage->RemoveScopeRow(HostScopeRow);
			}
			HostScopeRow = InvalidRowHandle;
			ShownSpaceModel.Reset();
			HostSpaceStore.Reset();

			if (DataStorage)
			{
				for (const RowHandle Row : TargetRows)
				{
					if (DataStorage->IsRowAvailable(Row))
					{
						DataStorage->RemoveRow(Row);
					}
				}
			}
			TargetRows.Reset();

			DataStorage = nullptr;
			DataStorageUi = nullptr;
		});

		Describe("Opening an orchestrator", [this]
		{
			It("Relates the orchestrator to every registered factory", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));

				const FFeatureInstanceColumn* AnyTargetInstance = FindInstance(Orchestrator, AnyTargetFactoryRow);
				const FFeatureInstanceColumn* SupportedTargetInstance = FindInstance(Orchestrator, SupportedTargetFactoryRow);
				if (TestNotNull(TEXT("An instance of the any-target factory"), AnyTargetInstance))
				{
					TestTrue(TEXT("The instance holds the any-target factory"), AnyTargetInstance->Factory == AnyTargetFactory);
				}
				if (TestNotNull(TEXT("An instance of the supported-target factory"), SupportedTargetInstance))
				{
					TestTrue(TEXT("The instance holds the supported-target factory"), SupportedTargetInstance->Factory == SupportedTargetFactory);
				}
			});

			It("Gives each orchestrator instances of its own", [this]
			{
				const RowHandle Target = AddTarget(OtherLabel);
				const int32 First = OpenOrchestrator(Target);
				const int32 Second = OpenOrchestrator(Target);

				const FFeatureInstanceColumn* FirstInstance = FindInstance(First, AnyTargetFactoryRow);
				const FFeatureInstanceColumn* SecondInstance = FindInstance(Second, AnyTargetFactoryRow);
				TestNotNull(TEXT("The first orchestrator's instance"), FirstInstance);
				TestNotNull(TEXT("The second orchestrator's instance"), SecondInstance);
				TestTrue(TEXT("The instances are different"), FirstInstance != SecondInstance);
			});

			It("Makes available only the features whose factories accept the target", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));

				const FFeatureInstanceColumn* AnyTargetInstance = FindInstance(Orchestrator, AnyTargetFactoryRow);
				const FFeatureInstanceColumn* SupportedTargetInstance = FindInstance(Orchestrator, SupportedTargetFactoryRow);
				if (TestNotNull(TEXT("An instance of the any-target factory"), AnyTargetInstance))
				{
					TestTrue(TEXT("The any-target feature is available"), AnyTargetInstance->bCurrentlyAvailable);
				}
				if (TestNotNull(TEXT("An instance of the supported-target factory"), SupportedTargetInstance))
				{
					TestFalse(TEXT("The supported-target feature is not available"), SupportedTargetInstance->bCurrentlyAvailable);
				}

				TestEqual(TEXT("The any-target factory made its feature available"), AnyTargetFactory->Calls.MakeAvailable, 1);
				TestEqual(TEXT("The supported-target factory did not make its feature available"), SupportedTargetFactory->Calls.MakeAvailable, 0);
			});

			It("Makes every feature available for a target all factories accept", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(SupportedLabel));

				const FFeatureInstanceColumn* AnyTargetInstance = FindInstance(Orchestrator, AnyTargetFactoryRow);
				const FFeatureInstanceColumn* SupportedTargetInstance = FindInstance(Orchestrator, SupportedTargetFactoryRow);
				if (TestNotNull(TEXT("An instance of the any-target factory"), AnyTargetInstance))
				{
					TestTrue(TEXT("The any-target feature is available"), AnyTargetInstance->bCurrentlyAvailable);
				}
				if (TestNotNull(TEXT("An instance of the supported-target factory"), SupportedTargetInstance))
				{
					TestTrue(TEXT("The supported-target feature is available"), SupportedTargetInstance->bCurrentlyAvailable);
				}

				TestEqual(TEXT("The any-target factory made its feature available"), AnyTargetFactory->Calls.MakeAvailable, 1);
				TestEqual(TEXT("The supported-target factory made its feature available"), SupportedTargetFactory->Calls.MakeAvailable, 1);
			});
		});

		Describe("Unregistering a factory", [this]
		{
			It("Removes its instances from every open orchestrator", [this]
			{
				const RowHandle Target = AddTarget(SupportedLabel);
				const int32 First = OpenOrchestrator(Target);
				const int32 Second = OpenOrchestrator(Target);

				UnregisterFeatureFactory(SupportedTargetFactory);

				TestNull(TEXT("The first orchestrator has no instance of the unregistered factory"), FindInstance(First, SupportedTargetFactoryRow));
				TestNull(TEXT("The second orchestrator has no instance of the unregistered factory"), FindInstance(Second, SupportedTargetFactoryRow));
				TestNotNull(TEXT("The first orchestrator keeps its other instance"), FindInstance(First, AnyTargetFactoryRow));
				TestNotNull(TEXT("The second orchestrator keeps its other instance"), FindInstance(Second, AnyTargetFactoryRow));
			});

			It("Takes its feature away from every open orchestrator first", [this]
			{
				const RowHandle Target = AddTarget(SupportedLabel);
				OpenOrchestrator(Target);
				OpenOrchestrator(Target);

				UnregisterFeatureFactory(SupportedTargetFactory);

				TestEqual(TEXT("The unregistered factory took its feature away from both orchestrators"), SupportedTargetFactory->Calls.RemoveAvailability, 2);
				TestEqual(TEXT("The other factory kept its features"), AnyTargetFactory->Calls.RemoveAvailability, 0);
			});

			It("Leaves a feature that was never available alone", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));

				UnregisterFeatureFactory(SupportedTargetFactory);

				TestNull(TEXT("The orchestrator has no instance of the unregistered factory"), FindInstance(Orchestrator, SupportedTargetFactoryRow));
				TestEqual(TEXT("The unregistered factory had nothing to take away"), SupportedTargetFactory->Calls.RemoveAvailability, 0);
			});
		});

		Describe("Closing an orchestrator", [this]
		{
			It("Takes every available feature away", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(SupportedLabel));

				CloseOrchestrator(Orchestrator);

				TestEqual(TEXT("The any-target factory took its feature away"), AnyTargetFactory->Calls.RemoveAvailability, 1);
				TestEqual(TEXT("The supported-target factory took its feature away"), SupportedTargetFactory->Calls.RemoveAvailability, 1);
			});

			It("Leaves a feature that was never available alone", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));

				CloseOrchestrator(Orchestrator);

				TestEqual(TEXT("The any-target factory took its feature away"), AnyTargetFactory->Calls.RemoveAvailability, 1);
				TestEqual(TEXT("The supported-target factory had nothing to take away"), SupportedTargetFactory->Calls.RemoveAvailability, 0);
			});

			It("Only takes away the features of the orchestrator closed", [this]
			{
				const RowHandle Target = AddTarget(SupportedLabel);
				const int32 Closed = OpenOrchestrator(Target);
				const int32 Open = OpenOrchestrator(Target);

				CloseOrchestrator(Closed);

				TestEqual(TEXT("The any-target factory took one feature away"), AnyTargetFactory->Calls.RemoveAvailability, 1);
				const FFeatureInstanceColumn* OpenInstance = FindInstance(Open, AnyTargetFactoryRow);
				if (TestNotNull(TEXT("The open orchestrator keeps its instance"), OpenInstance))
				{
					TestTrue(TEXT("The open orchestrator's feature is still available"), OpenInstance->bCurrentlyAvailable);
				}
			});

			It("Removes its instances", [this]
			{
				const int32 Orchestrator = OpenOrchestrator(AddTarget(SupportedLabel));

				CloseOrchestrator(Orchestrator);

				TestNull(TEXT("No instance of the any-target factory remains"), FindInstance(Orchestrator, AnyTargetFactoryRow));
				TestNull(TEXT("No instance of the supported-target factory remains"), FindInstance(Orchestrator, SupportedTargetFactoryRow));
			});
		});

		Describe("The host's space model", [this]
		{
			It("Is the model of the orchestrator opened, with the spaces its features registered", [this]
			{
				UseHostWithSpaceModel();
				OpenOrchestrator(AddTarget(OtherLabel));

				const TSharedPtr<FFeatureSpaceModel> Model = GetShownSpaceModel();
				if (TestTrue(TEXT("The host is shown the orchestrator's space model"), Model.IsValid()))
				{
					TestTrue(TEXT("The model lists the mock space"), ListsSpace(*Model, MockSpaceId));
					TestTrue(TEXT("The orchestrator started in the mock space"), Model->GetActiveSpace()->Get().SpaceId == MockSpaceId);
					TestTrue(TEXT("The mock space is available"), Model->GetActiveSummary()->Get().bAvailable);
				}
			});

			It("Follows a space withdrawn after the orchestrator opened", [this]
			{
				UseHostWithSpaceModel();
				OpenOrchestrator(AddTarget(OtherLabel));
				const TSharedPtr<FFeatureSpaceModel> Model = GetShownSpaceModel();
				if (!TestTrue(TEXT("The host is shown the orchestrator's space model"), Model.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("The model lists the mock space at first"), ListsSpace(*Model, MockSpaceId));

				UnregisterFeatureFactory(SpaceFactory);

				TestFalse(TEXT("The model no longer lists the mock space"), ListsSpace(*Model, MockSpaceId));
				TestFalse(TEXT("The model has no active space"), Model->GetActiveSpace()->Get().IsSet());
			});

			It("Follows a space registered after the orchestrator opened", [this]
			{
				UseHostWithSpaceModel();
				const FName LateSpaceId = TEXT("FeatureOrchestratorSpec.LateSpace");

				// Unavailable for an Other target, so the orchestrator never registers its space by itself.
				const TSharedRef<FMockFeatureFactory> LateFactory = MakeShared<FMockFeatureFactory>(SupportedLabel, LateSpaceId);
				RegisterFeatureFactory(LateFactory);
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));

				const TSharedPtr<FFeatureSpaceModel> Model = GetShownSpaceModel();
				if (TestTrue(TEXT("The host is shown the orchestrator's space model"), Model.IsValid()))
				{
					TestFalse(TEXT("The late space isn't listed while its factory is unavailable"), ListsSpace(*Model, LateSpaceId));

					// Registered straight on the context, as a feature would in response to something changing.
					const FFeatureContextColumn* ContextColumn = DataStorage->GetColumn<FFeatureContextColumn>(Orchestrators[Orchestrator].WidgetRow);
					const TSharedPtr<IFeatureContext> Context = ContextColumn ? ContextColumn->FeatureContext.Pin() : nullptr;
					if (TestTrue(TEXT("The orchestrator's context is on its widget row"), Context.IsValid()))
					{
						LateFactory->MakeAvailable(*Context);
					}

					TestTrue(TEXT("The late space is listed"), ListsSpace(*Model, LateSpaceId));
				}

				UnregisterFeatureFactory(LateFactory);
			});

			It("Has the store its host set the orchestrator up with", [this]
			{
				UseHostWithSpaceModel();
				OpenOrchestrator(AddTarget(OtherLabel));

				const TSharedPtr<FFeatureSpaceModel> Model = GetShownSpaceModel();
				if (TestTrue(TEXT("The host is shown the orchestrator's space model"), Model.IsValid()))
				{
					TestTrue(TEXT("The model has the host's store"), Model->GetStore()->Get() == HostSpaceStore);
					TestTrue(TEXT("The active space can be saved as a new one"), Model->GetActiveSummary()->Get().Capabilities.bCanSaveAs);
				}
			});

			It("Is cleared when the orchestrator shown closes", [this]
			{
				UseHostWithSpaceModel();
				const int32 Orchestrator = OpenOrchestrator(AddTarget(OtherLabel));
				TestTrue(TEXT("The host is shown the orchestrator's space model"), GetShownSpaceModel().IsValid());

				CloseOrchestrator(Orchestrator);

				TestFalse(TEXT("The host is shown no space model"), GetShownSpaceModel().IsValid());
			});
		});
	}
}

#endif // WITH_AUTOMATION_TESTS
