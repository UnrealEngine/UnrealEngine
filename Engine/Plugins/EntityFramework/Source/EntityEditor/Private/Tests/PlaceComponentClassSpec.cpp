// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AssetRegistry/AssetData.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "DragAndDrop/Widgets/WidgetDropHandler.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "AssetEditorModeManager.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "LightEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PackageTools.h"
#include "HAL/IConsoleManager.h"
#include "Editor/EditorFeatures.h"
#include "Operations/DragAndDrop/CVars.h"
#include "Subsystems/PlacementSubsystem.h"
#include "Operations/DragAndDrop/ComponentEditUtilities.h"
#include "RectLightEntityComponent.h"
#include "SceneGraphUtil.h"
#include "SpotLightEntityComponent.h"
#include "TedsAssetDataColumns.h"
#include "TedsOperationInput.h"
#include "TransformEntityComponent.h"

/** The PlaceComponentClass drop operation, driven through the editor's drop handler. */
namespace PlaceComponentClassTests
{
	using namespace UE::Editor::DataStorage;

	/** The editor's drop handler with ExecuteDrop (transaction + apply) reachable. */
	class FTestDropHandler : public UE::Editor::FWidgetDropHandler
	{
	public:
		FTestDropHandler() : FWidgetDropHandler(nullptr) {}
		using FWidgetDropHandler::ExecuteDrop;
	};

	/** An editor world with a world context, played; as EntityTestSuite's FEntityTestContext, which EntityEditor can't depend on. */
	struct FTestWorld
	{
		TObjectPtr<UWorld> TestWorld = nullptr;

		FTestWorld()
		{
			TestWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, FName(TEXT("PlaceComponentClassTestWorld")));
			TestWorld->GetPackage()->SetFlags(RF_Transient | RF_Public);
			TestWorld->GetPackage()->AddToRoot();
			GEngine->CreateNewWorldContext(TestWorld->WorldType).SetCurrentWorld(TestWorld);
			TestWorld->InitializeActorsForPlay(FURL());
			TestWorld->BeginPlay();
		}

		~FTestWorld()
		{
			UPackage* Package = TestWorld->GetPackage();
			TestWorld->DestroyWorld(false);
			GEngine->DestroyWorldContext(TestWorld);
			TestWorld->MarkAsGarbage();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			Package->RemoveFromRoot();
			UPackageTools::UnloadPackages({ Package });
		}
		UE_NONCOPYABLE(FTestWorld);
	};

	struct FDropOutcome
	{
		bool bSourceRowFound = false;
		bool bTestPassed = false;
		bool bApplied = false;
		FString Description;
	};

	BEGIN_DEFINE_SPEC(FPlaceComponentClassSpec, "Editor.EntityEditor.DragAndDrop.PlaceComponentClass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FTestWorld> TestContext;
		UWorld* World = nullptr;
		verse::entity* LevelEntity = nullptr;
		ICoreProvider* Storage = nullptr;
		ICompatibilityProvider* Compatibility = nullptr;
		UDropOperationSystem* DropSystem = nullptr;
		TArray<RowHandle> SourceRowsToRemove;
		TArray<TUniquePtr<UE::EntityEditor::ComponentEdit::FScopedClassAssetRow>> ClassRows;
		RowHandle ModeToolsScopeRow = InvalidRowHandle;
		RowHandle DropScopeRow = InvalidRowHandle;
		TSharedPtr<FEditorModeTools> ModeTools;

		RowHandle FindOrAddRow(UObject& Object)
		{
			if (!Storage->IsRowAssigned(Compatibility->FindRowWithCompatibleObject(&Object)))
			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				Compatibility->AddCompatibleObject(&Object);
			}
			const RowHandle Row = Compatibility->FindRowWithCompatibleObject(&Object);
			const FTypedElementUObjectColumn* ObjectColumn = Storage->IsRowAssigned(Row) ? Storage->GetColumn<FTypedElementUObjectColumn>(Row) : nullptr;
			if (ObjectColumn && ObjectColumn->Object.Get() == &Object)
			{
				return Row;
			}

			// The test world's level isn't registered with the compatibility layer; stand in the row the level viewport targets.
			const TableHandle Table = Storage->FindTable(FName(TEXT("Editor_StandardUObjectTable")));
			if (!TestTrue(TEXT("Standard UObject table registered"), Table != InvalidTableHandle))
			{
				return InvalidRowHandle;
			}
			const RowHandle StandIn = Storage->AddRow(Table);
			if (FTypedElementUObjectColumn* Column = Storage->GetColumn<FTypedElementUObjectColumn>(StandIn))
			{
				Column->Object = &Object;
			}
			SourceRowsToRemove.Add(StandIn);
			return StandIn;
		}

		verse::entity* MakeEntity(FName Name, verse::entity* Parent = nullptr)
		{
			FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
			return UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(Name).SetParentEntity(Parent));
		}

		static RowHandle LookupClassAssetRow(ICoreProvider& InStorage, const UClass* Class)
		{
			return InStorage.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(FMapKey(FAssetData(Class).GetSoftObjectPath())));
		}

		/** The asset row the panel's drag gives a class (FScopedClassAssetRow), kept until AfterEach. */
		RowHandle AddClassAssetRow(const UClass* Class)
		{
			ClassRows.Add(MakeUnique<UE::EntityEditor::ComponentEdit::FScopedClassAssetRow>(FAssetData(Class)));
			return LookupClassAssetRow(*Storage, Class);
		}

		/** A scope row with its own mode tools and selection set, pushed while placing as the level editor's is. */
		UTypedElementSelectionSet* AddModeToolsScope()
		{
			ModeTools = MakeShared<FAssetEditorModeManager>(); // Own selection sets, unlike the level editor's global one.
			ModeToolsScopeRow = Storage->AddScopeRow(TEXT("PlaceComponentClassTest"), InvalidRowHandle);
			FEditorModeToolsScope ScopeData;
			ScopeData.ModeTools = ModeTools;
			Storage->SetScopeData<FEditorModeToolsScope>(ModeToolsScopeRow, MoveTemp(ScopeData));
			return ModeTools->GetEditorSelectionSet();
		}

		bool IsSelected(UTypedElementSelectionSet& SelectionSet, verse::entity* Entity)
		{
			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
			return Handle && SelectionSet.IsElementSelected(Handle, FTypedElementIsSelectedOptions());
		}

		/** Tests, and with bApply executes, a drop of Class on Target; a transform makes it a viewport drop */
		FDropOutcome Drop(const UClass* Class, UObject* Target, TOptional<FTransform> Transform, bool bApply)
		{
			FDropOutcome Outcome;
			FRowHandleArray SourceRows;
			SourceRows.Add(AddClassAssetRow(Class));
			Outcome.bSourceRowFound = SourceRows.Num() == 1 && SourceRows.GetRows()[0] != InvalidRowHandle;
			if (!TestTrue(TEXT("Source row"), Outcome.bSourceRowFound))
			{
				return Outcome;
			}

			// The viewport and the outliner push their editing scope; a test without its own scope gets one
			TOptional<Scope::FPushScopeGuard> ScopeGuard;
			if (RowHandle(Scope::GetCurrentScope()) == InvalidRowHandle)
			{
				ScopeGuard.Emplace(DropScopeRow);
			}

			FRowHandleArray InputRows;
			if (!TestTrue(TEXT("Drop input rows created"), DropSystem->CreateInputRows(InputRows, SourceRows.GetRows(), FindOrAddRow(*Target), /*bAddDescription*/ true)))
			{
				return Outcome;
			}
			for (RowHandle InputRow : InputRows.GetRows())
			{
				if (Transform.IsSet())
				{
					Storage->AddColumn(InputRow, Operations::FDropTransformColumn{ .Value = *Transform });
				}
			}

			Outcome.bTestPassed = DropSystem->Test(InputRows.GetRows()) == InputRows.Num();
			Outcome.Description = Operations::Utilities::GetDescription(*Storage, InputRows.GetRows()[0]).ToString();
			if (bApply && Outcome.bTestPassed)
			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				FTestDropHandler Handler;
				Outcome.bApplied = Handler.ExecuteDrop(*Storage, *DropSystem, InputRows.GetRows()) == InputRows.Num();
			}
			DropSystem->RemoveInputRows(InputRows.GetRows());
			return Outcome;
		}

		TArray<verse::entity*> ChildrenOf(const verse::entity* Entity)
		{
			TArray<verse::entity*> Result;
			for (const TNonNullPtr<verse::entity>& Child : Entity->GetEntities())
			{
				Result.Add(Child.Get());
			}
			return Result;
		}

		int32 QueueLength() const
		{
			return GEditor && GEditor->Trans ? GEditor->Trans->GetQueueLength() : 0;
		}

		bool Undo()
		{
			FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
			return GEditor->UndoTransaction();
		}
	END_DEFINE_SPEC(FPlaceComponentClassSpec)

	void FPlaceComponentClassSpec::Define()
	{
		BeforeEach([this]()
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			DropSystem = Storage ? Storage->FindFactory<UDropOperationSystem>() : nullptr;
			TestNotNull(TEXT("TEDS"), Storage);
			TestNotNull(TEXT("TEDS compatibility"), Compatibility);
			TestNotNull(TEXT("Drop operation system"), DropSystem);
			DropScopeRow = Storage ? Storage->AddScopeRow(TEXT("PlaceComponentClassDrop"), InvalidRowHandle) : InvalidRowHandle;
			TestContext = MakeUnique<FTestWorld>();
			World = TestContext->TestWorld;
			LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->GetLevelEntity();
			if (Compatibility)
			{
				FindOrAddRow(*LevelEntity);
			}
		});

		AfterEach([this]()
		{
			// The undo history references objects in the test world, which is destroyed below.
			if (GEditor)
			{
				GEditor->ResetTransaction(FText::FromString(TEXT("PlaceComponentClass spec cleanup")));
			}
			for (RowHandle Row : SourceRowsToRemove)
			{
				if (Storage && Storage->IsRowAvailable(Row))
				{
					Storage->RemoveRow(Row);
				}
			}
			SourceRowsToRemove.Empty();
			ClassRows.Empty();
			if (Storage && ModeToolsScopeRow != InvalidRowHandle)
			{
				Storage->RemoveScopeRow(ModeToolsScopeRow);
			}
			ModeToolsScopeRow = InvalidRowHandle;
			if (Storage && DropScopeRow != InvalidRowHandle)
			{
				Storage->RemoveScopeRow(DropScopeRow);
			}
			DropScopeRow = InvalidRowHandle;
			ModeTools.Reset();
			TestContext.Reset();
			World = nullptr;
			LevelEntity = nullptr;
		});

		// The level editor's drops run the placement restrictions on the dragged asset, through ULevelEditorDragDropHandler.
		Describe("No-actors placement restriction", [this]()
		{
			It("lets a component class through while actor authoring is off, and still stops an actor class", [this]()
			{
				const UPlacementSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr;
				IConsoleVariable* ActorAuthoring = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.Features.ActorAuthoring"));
				if (!TestNotNull(TEXT("Placement subsystem"), Subsystem) || !TestNotNull(TEXT("Actor authoring cvar"), ActorAuthoring))
				{
					return;
				}
				if (!Operations::UseDropOperations())
				{
					AddInfo(TEXT("Needs DragAndDrop.UseOperations: the entity drops only take component classes with it"));
					return;
				}
				// Set and restored at its current priority, so a higher one can't keep it on and the test leaves none behind
				const bool bWasEnabled = ActorAuthoring->GetBool();
				const EConsoleVariableFlags SetBy = EConsoleVariableFlags(ActorAuthoring->GetFlags() & ECVF_SetByMask);
				ActorAuthoring->Set(false, SetBy);
				ON_SCOPE_EXIT { ActorAuthoring->Set(bWasEnabled, SetBy); };
				if (!TestFalse(TEXT("Actor authoring is off"), UE::Editor::Features::IsActorAuthoringEnabled()))
				{
					return;
				}

				FText Reason;
				TestTrue(TEXT("A component class places an entity"),
					Subsystem->PassesPlacementRestrictions(FAssetData(verse::spot_light_component::StaticClass()), nullptr, &Reason));
				TestFalse(TEXT("An actor class still places an actor"),
					Subsystem->PassesPlacementRestrictions(FAssetData(AActor::StaticClass()), nullptr, &Reason));
			});
		});

		// The source row comes from FScopedClassAssetRow, as in the drag of a class out of a content source view.
		Describe("Drop operation", [this]()
		{
			It("places a component dropped in empty space (the viewport targets the level) as a new entity with a transform under the level entity", [this]()
			{
				if (!DropSystem) { return; }
				const TArray<verse::entity*> Before = ChildrenOf(LevelEntity);
				const FTransform DropTransform(FVector(100.0, 200.0, 300.0));
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), World->PersistentLevel, DropTransform, /*bApply*/ true);
				if (!TestTrue(FString::Printf(TEXT("Drop accepted ('%s')"), *Outcome.Description), Outcome.bTestPassed && Outcome.bApplied)) { return; }

				TArray<verse::entity*> Added = ChildrenOf(LevelEntity).FilterByPredicate([&Before](verse::entity* Child) { return !Before.Contains(Child); });
				if (!TestEqual(TEXT("One new entity under the level entity"), Added.Num(), 1)) { return; }
				verse::entity* NewEntity = Added[0];
				TestNotNull(TEXT("Has the spot light"), NewEntity->GetComponentByType<verse::spot_light_component>());
				const FString NewName = NewEntity->GetName();
				TestTrue(FString::Printf(TEXT("Named after the component without '_component' ('%s')"), *NewName), NewName.StartsWith(TEXT("spot_light")) && !NewName.Contains(TEXT("_component")));
				const verse::transform_component* Transform = NewEntity->GetComponentByType<verse::transform_component>();
				if (TestNotNull(TEXT("Has a transform"), Transform))
				{
					TestTrue(TEXT("At the drop location"), Transform->GetGlobalFTransform().GetLocation().Equals(DropTransform.GetLocation(), 0.01));
				}
				TestTrue(TEXT("Level entity got no light"), LevelEntity->GetComponentByType<verse::light_component>() == nullptr);
			});

			It("adds the component to an entity it is dropped on", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				const FDropOutcome Preview = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ false);
				TestTrue(TEXT("Drop accepted"), Preview.bTestPassed);
				TestTrue(FString::Printf(TEXT("Hint says it adds ('%s')"), *Preview.Description), Preview.Description.StartsWith(TEXT("Add")));

				const int32 NumChildren = ChildrenOf(Target).Num();
				const int32 NumLevelChildren = ChildrenOf(LevelEntity).Num();
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestNotNull(TEXT("Target has the spot light"), Target->GetComponentByType<verse::spot_light_component>());
				TestEqual(TEXT("No child entity created"), ChildrenOf(Target).Num(), NumChildren);
				TestEqual(TEXT("No sibling entity created"), ChildrenOf(LevelEntity).Num(), NumLevelChildren);
			});

			It("replaces the component in the same slot, and says so", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				{
					FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
					UE::SceneGraphAPI::CreateComponent(Target, verse::rect_light_component::StaticClass());
				}
				if (!TestNotNull(TEXT("Rect light set up"), Target->GetComponentByType<verse::rect_light_component>())) { return; }

				const FDropOutcome Preview = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ false);
				TestTrue(TEXT("Drop accepted"), Preview.bTestPassed);
				TestTrue(FString::Printf(TEXT("Hint says it replaces ('%s')"), *Preview.Description), Preview.Description.StartsWith(TEXT("Replaces")));

				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestNull(TEXT("Rect light gone"), Target->GetComponentByType<verse::rect_light_component>());
				TestNotNull(TEXT("Spot light in its slot"), Target->GetComponentByType<verse::spot_light_component>());
				int32 NumLights = 0;
				for (const TNonNullPtr<verse::component>& Component : Target->GetComponents())
				{
					NumLights += Component->IsA<verse::light_component>() ? 1 : 0;
				}
				TestEqual(TEXT("One light component"), NumLights, 1);
			});

			It("refuses a component the entity already has, with a reason", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				{
					FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
					UE::SceneGraphAPI::CreateComponent(Target, verse::spot_light_component::StaticClass());
				}
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ false);
				TestFalse(TEXT("Drop refused"), Outcome.bTestPassed);
				TestTrue(FString::Printf(TEXT("Reason given ('%s')"), *Outcome.Description), Outcome.Description.Contains(TEXT("already has")));
			});

			It("refuses abstract component classes", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				const FDropOutcome Outcome = Drop(verse::light_component::StaticClass(), Target, {}, /*bApply*/ false);
				TestFalse(TEXT("Abstract light_component refused"), Outcome.bTestPassed);
				TestFalse(FString::Printf(TEXT("No placement hint ('%s')"), *Outcome.Description),
					Outcome.Description.StartsWith(TEXT("Add")) || Outcome.Description.StartsWith(TEXT("Replaces")) || Outcome.Description.StartsWith(TEXT("Place")));
			});

			It("adds one transaction per drop, and undo removes the added component", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				GEditor->ResetTransaction(FText::FromString(TEXT("PlaceComponentClass spec setup")));
				const int32 QueueBefore = QueueLength();
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestEqual(TEXT("One transaction"), QueueLength(), QueueBefore + 1);
				TestTrue(TEXT("Undo"), Undo());
				TestNull(TEXT("Spot light gone after undo"), Target->GetComponentByType<verse::spot_light_component>());
			});

			It("restores the replaced component on undo", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				{
					FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
					UE::SceneGraphAPI::CreateComponent(Target, verse::rect_light_component::StaticClass());
				}
				GEditor->ResetTransaction(FText::FromString(TEXT("PlaceComponentClass spec setup")));
				const int32 QueueBefore = QueueLength();
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestEqual(TEXT("One transaction for destroy + create"), QueueLength(), QueueBefore + 1);
				TestTrue(TEXT("Undo"), Undo());
				TestNotNull(TEXT("Rect light back"), Target->GetComponentByType<verse::rect_light_component>());
				TestNull(TEXT("Spot light gone"), Target->GetComponentByType<verse::spot_light_component>());
			});

			It("removes the created entity on undo", [this]()
			{
				if (!DropSystem) { return; }
				GEditor->ResetTransaction(FText::FromString(TEXT("PlaceComponentClass spec setup")));
				const TArray<verse::entity*> Before = ChildrenOf(LevelEntity);
				const int32 QueueBefore = QueueLength();
				const FDropOutcome Outcome = Drop(verse::spot_light_component::StaticClass(), World->PersistentLevel, FTransform::Identity, /*bApply*/ true);
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestEqual(TEXT("One transaction"), QueueLength(), QueueBefore + 1);
				TestTrue(TEXT("Undo"), Undo());
				TestEqual(TEXT("Level entity children back to before"), ChildrenOf(LevelEntity), Before);
			});
		});

		Describe("Scoped class asset row (D19)", [this]()
		{
			It("maps a row with the class's asset data and class while it lives, and unmaps it after", [this]()
			{
				if (!Storage) { return; }
				const UClass* Class = verse::spot_light_component::StaticClass();
				const FAssetData ClassData(Class);
				TestEqual(TEXT("No row before"), LookupClassAssetRow(*Storage, Class), InvalidRowHandle);
				{
					const UE::EntityEditor::ComponentEdit::FScopedClassAssetRow ClassRow(ClassData);
					const RowHandle Row = LookupClassAssetRow(*Storage, Class);
					if (TestNotEqual(TEXT("Row while alive"), Row, InvalidRowHandle))
					{
						const FAssetDataColumn_Experimental* AssetColumn = Storage->GetColumn<FAssetDataColumn_Experimental>(Row);
						const FAssetClassColumn* ClassColumn = Storage->GetColumn<FAssetClassColumn>(Row);
						TestTrue(TEXT("Row holds the class's asset data"), AssetColumn && AssetColumn->AssetData == ClassData);
						TestTrue(TEXT("Row holds the asset class"), ClassColumn && ClassColumn->ClassPath == ClassData.AssetClassPath);
					}
				}
				TestEqual(TEXT("Row unmapped after"), LookupClassAssetRow(*Storage, Class), InvalidRowHandle);
			});

			It("leaves a row it didn't add mapped", [this]()
			{
				if (!Storage) { return; }
				const UClass* Class = verse::spot_light_component::StaticClass();
				const FMapKey Key(FAssetData(Class).GetSoftObjectPath());
				const TableHandle Table = Storage->FindTable(FName(TEXT("Editor_AssetRegistryAssetDataTable_Public")));
				if (!TestTrue(TEXT("TEDS public asset table registered"), Table != InvalidTableHandle)) { return; }
				const RowHandle Existing = Storage->AddRow(Table);
				SourceRowsToRemove.Add(Existing);
				Storage->MapRow(UE::Editor::AssetData::MappingDomain, FMapKey(Key), Existing);
				ON_SCOPE_EXIT { Storage->RemoveRowMapping(UE::Editor::AssetData::MappingDomain, FMapKeyView(Key)); };
				{
					const UE::EntityEditor::ComponentEdit::FScopedClassAssetRow ClassRow{ FAssetData(Class) };
					TestEqual(TEXT("Uses the existing row"), LookupClassAssetRow(*Storage, Class), Existing);
				}
				TestEqual(TEXT("Existing row still mapped"), LookupClassAssetRow(*Storage, Class), Existing);
				TestTrue(TEXT("Existing row still there"), Storage->IsRowAvailable(Existing));
			});
		});

		Describe("Selection refresh (D21)", [this]()
		{
			It("selects the entity again after a dropped component is added to it, so Details rebuilds", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				UTypedElementSelectionSet* SelectionSet = AddModeToolsScope();
				if (!TestNotNull(TEXT("Selection set"), SelectionSet)) { return; }
				SelectionSet->SelectElement(UE::EntityTypedElementSupport::AcquireTypedElementHandle(Target, true), FTypedElementSelectionOptions().SetAllowHidden(true));
				if (!TestTrue(TEXT("Target selected"), IsSelected(*SelectionSet, Target))) { return; }
				SelectionSet->NotifyPendingChanges(); // Change notifications are batched until the end of the frame.

				int32 NumChanges = 0;
				const FDelegateHandle Handle = SelectionSet->OnChanged().AddLambda([&NumChanges](const UTypedElementSelectionSet*) { ++NumChanges; });
				ON_SCOPE_EXIT { SelectionSet->OnChanged().Remove(Handle); };
				FDropOutcome Outcome;
				{
					Scope::FPushScopeGuard ScopeGuard(ModeToolsScopeRow);
					Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				}
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				SelectionSet->NotifyPendingChanges();
				TestTrue(FString::Printf(TEXT("Selection changed (%d notifications)"), NumChanges), NumChanges > 0);
				TestTrue(TEXT("Target still selected"), IsSelected(*SelectionSet, Target));
			});

			It("RefreshEntitySelection selects a selected entity again in the given scope's selection set", [this]()
			{
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				UTypedElementSelectionSet* SelectionSet = AddModeToolsScope();
				if (!TestNotNull(TEXT("Selection set"), SelectionSet)) { return; }
				SelectionSet->SelectElement(UE::EntityTypedElementSupport::AcquireTypedElementHandle(Target, true), FTypedElementSelectionOptions().SetAllowHidden(true));
				if (!TestTrue(TEXT("Target selected"), IsSelected(*SelectionSet, Target))) { return; }
				SelectionSet->NotifyPendingChanges(); // Change notifications are batched until the end of the frame.

				int32 NumChanges = 0;
				const FDelegateHandle Handle = SelectionSet->OnChanged().AddLambda([&NumChanges](const UTypedElementSelectionSet*) { ++NumChanges; });
				ON_SCOPE_EXIT { SelectionSet->OnChanged().Remove(Handle); };
				UE::EntityEditor::ComponentEdit::RefreshEntitySelection(Target, FTedsRowHandle{ ModeToolsScopeRow });
				SelectionSet->NotifyPendingChanges();
				TestTrue(FString::Printf(TEXT("Selection changed (%d notifications)"), NumChanges), NumChanges > 0);
				TestTrue(TEXT("Target still selected"), IsSelected(*SelectionSet, Target));
			});

			It("leaves an unselected entity unselected", [this]()
			{
				if (!DropSystem) { return; }
				verse::entity* Target = MakeEntity("Target", LevelEntity);
				UTypedElementSelectionSet* SelectionSet = AddModeToolsScope();
				if (!TestNotNull(TEXT("Selection set"), SelectionSet)) { return; }
				FDropOutcome Outcome;
				{
					Scope::FPushScopeGuard ScopeGuard(ModeToolsScopeRow);
					Outcome = Drop(verse::spot_light_component::StaticClass(), Target, {}, /*bApply*/ true);
				}
				if (!TestTrue(TEXT("Applied"), Outcome.bApplied)) { return; }
				TestFalse(TEXT("Target not selected"), IsSelected(*SelectionSet, Target));
				TestEqual(TEXT("Nothing selected"), SelectionSet->GetNumSelectedElements(), 0);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
