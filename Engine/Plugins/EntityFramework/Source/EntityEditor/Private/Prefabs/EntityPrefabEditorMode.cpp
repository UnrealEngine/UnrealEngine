// Copyright Epic Games, Inc. All Rights Reserved.

#include "Prefabs/EntityPrefabEditorMode.h"

#include "Algo/Contains.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Entity.h"
#include "Editor/Transactor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "EntityPrefab.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "FileHelpers.h"
#include "ISceneOutliner.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "LevelEntity.h"
#include "MeshEntityComponent.h"
#include "Misc/MessageDialog.h"
#include "Prefabs/EntityPrefabEditorModeToolkit.h"
#include "SceneGraphEditorSettings.h"
#include "SceneGraphUtil.h"
#include "TransformEntityComponent.h"
#include "UnrealEdGlobals.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/UnrealEdEngine.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "UObject/PackageReload.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabEditorMode)

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabEditorMode, Log, All);
#define LOCTEXT_NAMESPACE "EntityPrefabEditorMode"

const FEditorModeID UEntityPrefabEditorMode::EM_EntityPrefabEditorModeId("EditMode.EntityPrefab");

namespace UE::EntityConfig
{
static bool bEnablePrefabEditMode = false;
static FAutoConsoleVariableRef CVarEnablePrefabEditMode(
	TEXT("Entity.EnablePrefabEditMode"),
	bEnablePrefabEditMode,
	TEXT("Enables the in-place editor mode for entity prefabs."),
	ECVF_ReadOnly);
	
static bool bEnablePrefabEditModePierceNested = true;
static FAutoConsoleVariableRef CVarEnablePrefabEditModePierceNested(
	TEXT("Entity.EnablePrefabEditMode.PierceNested"),
	bEnablePrefabEditModePierceNested,
	TEXT("Makes the in-place editor mode edit the source asset of nested prefabs instead of the parent asset."),
	ECVF_ReadOnly);
}

namespace EntityPrefabEditorModeLocals
{
	// Go through this entity and its subtree and set the "isolate rendering" flag on any
	//  mesh components to bOn.
	void SetIsolateFlagForSubtree(verse::entity* Entity, bool bOn)
	{
		if (!IsValid(Entity))
		{
			return;
		}

		// Note: currently, we only support this for mesh_component. If we someday need to support it for other
		//  components that don't inherit from mesh_component, this will need adjusting. One option might be to
		//  add a function for setting this flag to IPrimitiveComponent interface. Though the component does
		//  not implement it itself, it registers itself as a provider of this interface, and we can look through
		//  all components and process the ones that provide the interface using TComponentInterfaceProvider<IPrimitiveComponent>
		UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<verse::mesh_component>(Entity,
			[bOn](TNotNull<verse::mesh_component*> Component)
		{
			Component->SetLevelInstanceEditingState(bOn);
			return true;
		});
	}

	verse::entity* GetFirstSelectedEntity(const UTypedElementSelectionSet* SelectionSet)
	{
		if (!SelectionSet)
		{
			return nullptr;
		}

		verse::entity* SelectedEntity = nullptr;
		SelectionSet->ForEachSelectedObject<verse::entity>([&SelectedEntity](verse::entity* Entity)
		{
			SelectedEntity = Entity;
			// Continue if not found... But shouldn't be getting a null here.
			return !ensure(SelectedEntity); 
		});

		// If that failed, try proxy actors
		if (!SelectedEntity && UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			SelectionSet->ForEachSelectedObject<AEntityProxyActor>([&SelectedEntity](AEntityProxyActor* Proxy)
			{
				SelectedEntity = Proxy ? ToRawPtr(Proxy->GetEntity()) : nullptr;
				return !SelectedEntity; // continue if not found
			});
		}

		return SelectedEntity;
	}
}

/** Creates a transient entity. The location is set so that the archetype as a child would be at the same location as the instance. */
static TNotNull<verse::entity*> CreateTempParent(TNotNull<verse::entity*> Instance, TNotNull<verse::entity*> Archetype, UObject* Outer)
{	
	static const     FName        TempParentName  = FName("InlineEdit");
	static constexpr EObjectFlags TempParentFlags = RF_Transactional | RF_Transient;
	
	verse::entity* TempParent = NewObject<verse::entity>(Outer, TempParentName, TempParentFlags);
	checkf(TempParent != nullptr, TEXT("Expected temp parent entity to be created successfully."));

	// Place it so that the archetype's global transform is equal to the Instance's one.
	if (verse::transform_component* ComponentInstance = Instance->GetComponentByType<verse::transform_component>())
	{
		// Some prefab roots may not have a transform component so we might create one here. This is needed to position the archetype correctly.
		verse::transform_component* ComponentArchetype = UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(Archetype);
		checkf(ComponentArchetype != nullptr, TEXT("Expected component to be created successfully."));

		verse::transform_component* ComponentTemp = UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(TempParent);
		checkf(ComponentTemp != nullptr, TEXT("Expected component to be created successfully."));

		FTransform InstanceTransform = ComponentInstance->GetLocalFTransform();
		FTransform ArchetypeTransform = ComponentArchetype->GetLocalFTransform();
		FTransform TempParentTransform = ArchetypeTransform.GetRelativeTransformReverse(InstanceTransform);
		
		ComponentTemp->SetLocalFTransform(TempParentTransform);
	}
	
	return TempParent;
}

/** Finds the underlying CDO Archetype. If "PierceNested" is enabled, it searches as deep as possible in the archetype chain. */
static verse::entity* FindCDOArchetype(TNotNull<verse::entity*> Entity)
{
	while (verse::entity* Archetype = Cast<verse::entity>(Entity->GetArchetype()))
	{
		if (Archetype->HasAnyFlags(RF_ClassDefaultObject))
		{
			return Archetype;
		}

		if (!UE::EntityConfig::bEnablePrefabEditModePierceNested)
		{
			break;
		}
		
		Entity = Archetype;
	}
	return nullptr;
}

/** Hides/unhides the given entity and all its descendants. */
static void HideEntityTree(TNotNull<verse::entity*> Entity, bool bHide)
{
	using namespace UE::Editor::DataStorage;
	
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	checkf(Storage != nullptr, TEXT("Expected storage to be non-null."));
	
	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	checkf(Compatibility != nullptr, TEXT("Expected storage to be non-null."));
	
	TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetLevelEntityActorChecked(Entity);
	FForEachEntityHelper::ForEachEntityAndDescendants(Entity, [bHide, LevelEntityActor, Compatibility, Storage](TNotNull<verse::entity*> Other)
		{
			const RowHandle Row = Compatibility->FindRowWithCompatibleObject(Other);
			checkf(Row != InvalidRowHandle, TEXT("Expected entity to be registered to TEDS."));

			if (bHide)
			{
				Storage->AddColumn(Row, FHideRowFromUITag::StaticStruct());
			}
			else
			{
				Storage->RemoveColumn(Row, FHideRowFromUITag::StaticStruct());
			}
			
			// @todo: add proper post-processing for the in-place editor mode.
			Storage->AddColumn(Row, FVisibleInEditorColumn{.bIsVisibleInEditor = !bHide});
			Storage->AddColumn<FVisibilityChangedTag>(Row);
			
			return true;
		});

	// Currently, we have to force a full refresh because of an issue in the outliner that happens when saving changes. See UE-193877.
	const FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	if (TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetLevelEditorInstance().Pin())
	{
		for (const TWeakPtr<ISceneOutliner>& SceneOutlinerPtr : LevelEditor->GetAllSceneOutliners())
		{
			if (TSharedPtr<ISceneOutliner> SceneOutliner = SceneOutlinerPtr.Pin())
			{
				SceneOutliner->FullRefresh();
			}
		}
	}
}

/** Prompts the user to close all asset editors for the given prefab asset. */
static bool PromptToCloseEntityPrefabEditors(TNotNull<UEntityPrefab*> Prefab)
{
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	checkf(AssetEditorSubsystem != nullptr, TEXT("Expected Asset Editor Subsystem to exist."));

	bool bEditorOpen = AssetEditorSubsystem->FindEditorForAsset(Prefab, false) != nullptr;
	if (bEditorOpen)
	{
		EAppReturnType::Type Answer = FEntityPrefabEditorModeToolkit::PromptCloseEditors();
		if (Answer != EAppReturnType::Yes)
		{
			return false;
		}

		AssetEditorSubsystem->CloseAllEditorsForAsset(Prefab);
		checkf(AssetEditorSubsystem->FindEditorForAsset(Prefab, false) == nullptr,
			TEXT("Expected all Editors to be closed for Prefab '%s'."), *Prefab->GetName());
	}
	return true;
}

/** Compile and save all prefabs in the given list. */
static void SaveChanges(const TArray<TNotNull<UEntityPrefab*>>& Prefabs)
{
	if (Prefabs.IsEmpty())
	{
		return;
	}
	
	if (UTransactor* Transactor = GEditor->Trans)
	{
		const FText Reason = LOCTEXT("ClearTransactionHistoryReason", "Saving an entity prefab (experimental).");
		Transactor->Reset(Reason);
	}

	TArray<UPackage*> Packages;
	Packages.Reserve(Prefabs.Num());
	Algo::Transform(Prefabs, Packages, [](TNotNull<UEntityPrefab*> Prefab) { return Prefab->GetPackage(); });
	
	TArray<UPackage*> FailedPackages;
	FEditorFileUtils::EPromptReturnCode Result = FEditorFileUtils::PromptForCheckoutAndSave(Packages, false, false, &FailedPackages);
	if (Result == FEditorFileUtils::EPromptReturnCode::PR_Failure)
	{
		FString PackageStr;
		for (UPackage* Package : FailedPackages)
		{
			PackageStr += Package->GetName() + " ";
		}
		
		UE_LOGF(LogEntityPrefabEditorMode, Error, "Saving entity prefab packages failed: %ls", *PackageStr);
	}
}

/** Reload all prefabs in the given list. */
static void DiscardChanges(const TArray<TNotNull<UEntityPrefab*>>& Prefabs)
{
	if (Prefabs.IsEmpty())
	{
		return;
	}
	
	if (UTransactor* Transactor = GEditor->Trans)
	{
		const FText Reason = LOCTEXT("ClearTransactionHistoryReason", "Saving an entity prefab (experimental).");
		Transactor->Reset(Reason);
	}

	TArray<UPackage*> Packages;
	Packages.Reserve(Prefabs.Num());
	Algo::Transform(Prefabs, Packages, [](TNotNull<UEntityPrefab*> Prefab) { return Prefab->GetPackage(); });

	FText ErrorMessage;
	if (!UPackageTools::ReloadPackages(Packages, ErrorMessage, EReloadPackagesInteractionMode::AssumePositive))
	{
		UE_LOGF(LogEntityPrefabEditorMode, Error, "Reloading entity prefab packages failed: %ls", *ErrorMessage.ToString());
	}
}

/** Prompts the user to save or discard changes for the given prefab list. */
static void PromptToSaveChanges(const TArray<TNotNull<UEntityPrefab*>>& Prefabs)
{
	if (Prefabs.IsEmpty())
	{
		return;
	}
	
	const bool bSave = FMessageDialog::Open(EAppMsgType::YesNo,
		LOCTEXT("PromptSaveText", "Would you like to save your changes made by the entity prefab in-place editor?"),
		LOCTEXT("PromptSaveTitle", "Save Entity Prefab Changes?")
	) == EAppReturnType::Yes;
	
	if (bSave)
	{
		SaveChanges(Prefabs);
	}
	else
	{
		DiscardChanges(Prefabs);
	}
}

bool UEntityPrefabEditorMode::IsEnabled()
{
	return UE::EntityConfig::bEnablePrefabEditMode;
}

bool UEntityPrefabEditorMode::TryStartEditMode(FEditorModeTools& EditorModeTools, TNotNull<verse::entity*> Entity)
{
	TOptional<FSearchResult> Result = FindPrefabForEditMode(EditorModeTools, Entity);
	if (!Result)
	{
		return false;
	}

	// Prompt to close other editors before starting the mode already.
	if (!PromptToCloseEntityPrefabEditors(Result->Prefab))
	{
		return false;
	}
	
	EditorModeTools.ActivateMode(EM_EntityPrefabEditorModeId);
	UEntityPrefabEditorMode* Mode = Cast<UEntityPrefabEditorMode>(EditorModeTools.GetActiveScriptableMode(EM_EntityPrefabEditorModeId));

	if (!Mode || !Mode->StepInto(Entity))
	{
		// Stepping in failed (e.g. the user canceled the checkout prompt), so back out of the mode instead of leaving it active with no entry.
		EditorModeTools.DeactivateMode(EM_EntityPrefabEditorModeId);
		return false;
	}

	return true;
}

TOptional<UEntityPrefabEditorMode::FSearchResult> UEntityPrefabEditorMode::FindPrefabForEditMode(const FEditorModeTools& EditorModeTools, TNotNull<verse::entity*> Entity)
{
	const UEntityPrefabEditorMode* Mode = Cast<const UEntityPrefabEditorMode>(EditorModeTools.GetActiveScriptableMode(EM_EntityPrefabEditorModeId));
	return Mode ? Mode->FindEditablePrefab(Entity) : FindPotentiallyEditablePrefab(Entity);
}

TOptional<UEntityPrefabEditorMode::FSearchResult> UEntityPrefabEditorMode::FindPotentiallyEditablePrefab(TNotNull<verse::entity*> Entity)
{
	verse::entity* Instance = Entity;
	do
	{
		if (Instance->HasAnyFlags(RF_ClassDefaultObject))
		{
			break;
		}
		
		if (verse::entity* Archetype = FindCDOArchetype(Instance))
		{
			if (UClass* ArchetypeClass = Archetype->GetClass())
			{
				if (UEntityPrefab* Prefab = Cast<UEntityPrefab>(ArchetypeClass->ClassGeneratedBy))
				{
					return FSearchResult{ Instance, Archetype, Prefab };
				}
			}
		}

		Instance = Instance->GetParentNative();
	} while (Instance);
	return {};
}

bool UEntityPrefabEditorMode::IsValidEditInPlaceDropTarget(TNotNull<const verse::entity*> Entity, FText* OutOptionalError)
{
	const FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	if (!LevelEditorModule)
	{
		return true;
	}

	TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule->GetLevelEditorInstance().Pin();
	if (!LevelEditor)
	{
		return true;
	}

	const UEntityPrefabEditorMode* Mode = Cast<UEntityPrefabEditorMode>(LevelEditor->GetEditorModeManager().GetActiveScriptableMode(EM_EntityPrefabEditorModeId));
	const verse::entity* CurrentArchetype = Mode ? Mode->GetCurrentArchetype() : nullptr;
	if (!CurrentArchetype)
	{
		// Not editing in place, so there is no prefab to constrain the target to.
		return true;
	}

	if (Entity == CurrentArchetype || FForEachEntityHelper::IsAncestor(Entity, CurrentArchetype))
	{
		return true;
	}

	if (OutOptionalError)
	{
		*OutOptionalError = LOCTEXT("DropTargetOutsideEditedPrefab", "Entities can only be parented to entities of the prefab being edited.");
	}
	return false;
}

UEntityPrefabEditorMode::UEntityPrefabEditorMode()
	: UEdMode()
{
	Info = FEditorModeInfo(EM_EntityPrefabEditorModeId,
		LOCTEXT("EntityPrefabEditorModeName", "EntityPrefabEditorMode"),
		FSlateIcon(),
		false);
}

UEntityPrefabEditorMode::~UEntityPrefabEditorMode()
{
}

void UEntityPrefabEditorMode::Enter()
{
	UEdMode::Enter();

	UE::Editor::PIE::OnPreBegin.AddUObject(this, &UEntityPrefabEditorMode::OnPreBeginPIE);
	UE::Editor::Assets::OnAssetsPreDelete.AddUObject(this, &UEntityPrefabEditorMode::OnAssetsPreDelete);
	FCoreUObjectDelegates::OnPackageReloaded.AddUObject(this, &UEntityPrefabEditorMode::OnPackageReload);
	FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UEntityPrefabEditorMode::OnObjectsReplaced);
	FCoreUObjectDelegates::OnObjectPreSave.AddUObject(this, &UEntityPrefabEditorMode::OnObjectPreSave);
	GUnrealEd->OnPasteActorsEnd().AddUObject(this, &UEntityPrefabEditorMode::OnPasteActors);
	
	if (USceneGraphEditorSettings* Settings = GetMutableDefault<USceneGraphEditorSettings>())
	{
		bAllowIsolateRendering = Settings->bIsolateSelectionWhenEditingInPlace;

		// Detect changes to the setting through other means.
		Settings->OnSettingChanged().AddWeakLambda(this, [this](UObject* SettingsUncast, struct FPropertyChangedEvent&)
		{
			USceneGraphEditorSettings* Settings = Cast<USceneGraphEditorSettings>(SettingsUncast);
			if (Settings && bAllowIsolateRendering != Settings->bIsolateSelectionWhenEditingInPlace)
			{
				bAllowIsolateRendering = Settings->bIsolateSelectionWhenEditingInPlace;
				UpdateEngineShowFlags();
			}
		});
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	checkf(AssetEditorSubsystem != nullptr, TEXT("Expected asset editor subsystem to be non-null."));
	AssetEditorSubsystem->OnAssetEditorRequestedOpen().AddUObject(this, &UEntityPrefabEditorMode::OnAssetOpen);

	// Unfortunately, ALevelEntity will already have cleaned up the proxies when OnWorldCleanup is called, so we solve the issue be listening to
	// OnMapChanged and OnEditorPreExit instead.
	const static FName LevelEditorModuleName("LevelEditor");		
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>(LevelEditorModuleName);
	LevelEditorModule.OnMapChanged().AddUObject(this, &UEntityPrefabEditorMode::OnMapChanged);
	FEditorDelegates::OnEditorPreExit.AddUObject(this, &UEntityPrefabEditorMode::OnEditorPreExit);

	// Snapshot the level editor anchor row and its parent. While editing, prefab scope rows are stacked between the
	// anchor and its parent so level editor children inherit the current prefab's verse scope. No rows are created
	// until a prefab is actually stepped into.
	{
		using namespace UE::Editor::DataStorage;
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetLevelEditorInstance().Pin())
			{
				LevelEditorAnchorRow = LevelEditor->GetEditingScopeRow();
				if (Storage->IsRowAvailable(LevelEditorAnchorRow))
				{
					SavedAnchorParentRow = Storage->GetParentScope(LevelEditorAnchorRow);
				}
			}
		}
	}

	RegisterEditInPlaceObservers();
}

void UEntityPrefabEditorMode::Exit()
{
	UE::Editor::PIE::OnPreBegin.RemoveAll(this);
	UE::Editor::Assets::OnAssetsPreDelete.RemoveAll(this);
	FCoreUObjectDelegates::OnPackageReloaded.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPreSave.RemoveAll(this);
	GUnrealEd->OnPasteActorsEnd().RemoveAll(this);

	bPendingRenderUpdate = false;

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	checkf(AssetEditorSubsystem != nullptr, TEXT("Expected asset editor subsystem to be non-null."));
	AssetEditorSubsystem->OnAssetEditorRequestedOpen().RemoveAll(this);
	
	const static FName LevelEditorModuleName("LevelEditor");		
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>(LevelEditorModuleName);
	LevelEditorModule.OnMapChanged().RemoveAll(this);
	FEditorDelegates::OnEditorPreExit.RemoveAll(this);
	
	StepOutAll(EHandleChanges::PromptUser);

	if (USceneGraphEditorSettings* Settings = GetMutableDefault<USceneGraphEditorSettings>())
	{
		Settings->OnSettingChanged().RemoveAll(this);
	}

	// Recover any leaked scope rows. If storage is gone (e.g. during shutdown) PopPrefabScope can't unwind them, so drop whatever remains.
	using namespace UE::Editor::DataStorage;
	ensureMsgf(PrefabScopeStack.IsEmpty(), TEXT("Prefab scope rows leaked after StepOutAll (%d remaining)"), PrefabScopeStack.Num());
	while (GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) != nullptr && !PrefabScopeStack.IsEmpty())
	{
		PopPrefabScope();
	}
	PrefabScopeStack.Reset();

	// Reset Edit In Place scopes and entity
	LevelEditorAnchorRow = UE::Editor::DataStorage::InvalidRowHandle;
	SavedAnchorParentRow = UE::Editor::DataStorage::InvalidRowHandle;

	RemoveEditInPlaceTags();
	UnregisterEditInPlaceObservers();

	UEdMode::Exit();
}

void UEntityPrefabEditorMode::UpdateEngineShowFlags()
{
	// Modeled on ULevelInstanceEditorMode::UpdateEngineShowFlags()

	for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
	{
		if (LevelVC && LevelVC->GetWorld())
		{
			// We currently base the flag off of whether we're actually editing a prefab, i.e. off of
			//  Entries. We could instead base it off of whether the mode is active, but that feels
			//  potentially more brittle.
			bool bShouldRenderIsolated = bAllowIsolateRendering 
				&& !Entries.IsEmpty()
				&& Entries[0].Instance
				&& Entries[0].Instance->GetWorld() == LevelVC->GetWorld();
			
			LevelVC->EngineShowFlags.EditingLevelInstance = bShouldRenderIsolated;
			LevelVC->LastEngineShowFlags.EditingLevelInstance = bShouldRenderIsolated;
		}
	}
}

void UEntityPrefabEditorMode::PushPrefabScope()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage == nullptr || !Storage->IsRowAvailable(LevelEditorAnchorRow))
	{
		return;
	}

	// The first prefab hangs directly off the level holder; nested prefabs stack onto the current top.
	const RowHandle Parent = PrefabScopeStack.IsEmpty() ? SavedAnchorParentRow : PrefabScopeStack.Last();
	const RowHandle NewRow = Storage->AddScopeRow(TEXT("Prefab Editor In-Place"), Parent);

	// Push a unique FEscalatedEditingVerseScope path instead of overwriting the default EditingScopeVersePath
	// By default, only the Edit In Place prefab should use the escalated mode scope. All other entities in the context keep the default scope
	FEscalatedEditingVerseScope Scope;
	if (const UEntityPrefab* Prefab = GetCurrentPrefab(); Prefab && Prefab->GeneratedClass)
	{
		Scope.EditingScopeVersePath = Prefab->GeneratedClass->GetVersePath().ToString();
	}
	// Set the archetype of the prefab we are editing as the root editing row for this scope.
	if (verse::entity* Archetype = GetCurrentArchetype())
	{
		if (ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
		{
			const RowHandle RootRow = Compatibility->FindRowWithCompatibleObject(Archetype);
			if (Storage->IsRowAvailable(RootRow))
			{
				Scope.EditingScopeRootRow = RootRow;
			}
		}
	}
	Storage->SetScopeData<FEscalatedEditingVerseScope>(NewRow, MoveTemp(Scope));

	PrefabScopeStack.Add(NewRow);

	// The anchor always rides at the bottom of the stack, so level editor children resolve the deepest prefab.
	Storage->SetParentScope(LevelEditorAnchorRow, NewRow);
}

void UEntityPrefabEditorMode::PopPrefabScope()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage == nullptr || PrefabScopeStack.IsEmpty())
	{
		return;
	}

	const RowHandle RemovedScopeRow = PrefabScopeStack.Pop();
	const RowHandle NewParentScopeRow = PrefabScopeStack.IsEmpty() ? SavedAnchorParentRow : PrefabScopeStack.Last();
	if (Storage->IsRowAvailable(LevelEditorAnchorRow))
	{
		Storage->SetParentScope(LevelEditorAnchorRow, NewParentScopeRow);
	}
	if (Storage->IsRowAvailable(RemovedScopeRow))
	{
		Storage->RemoveScopeRow(RemovedScopeRow);
	}
}

bool UEntityPrefabEditorMode::IsEntityInActivePrefab(const verse::entity* Entity) const
{
	const verse::entity* Current = GetCurrentArchetype();
	if (Current == nullptr || Entity == nullptr)
	{
		return false;
	}
	return Entity == Current || FForEachEntityHelper::IsAncestor(Entity, Current);
}

void UEntityPrefabEditorMode::AddEditInPlaceTagsToActivePrefab()
{
	using namespace UE::Editor::DataStorage;

	verse::entity* Archetype = GetCurrentArchetype();
	if (Archetype == nullptr)
	{
		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (Storage == nullptr || Compatibility == nullptr)
	{
		return;
	}

	auto StampRow = [this, Storage, Compatibility](UObject* Object) -> void
	{
		const RowHandle Row = Compatibility->FindRowWithCompatibleObject(Object);
		if (Storage->IsRowAvailable(Row))
		{
			Storage->AddColumn<FEditInPlaceTag>(Row);
			EditInPlaceTaggedRows.Add(Row);
		}
	};

	// Tag the archetype subtree from the verse side: each entity and its components. Rows added later are caught by the OnAdd observers.
	FForEachEntityHelper::ForEachEntityAndDescendants(Archetype, [&StampRow](TNotNull<verse::entity*> Entity) -> bool
	{
		StampRow(Entity);

		TArray<TNonNullPtr<verse::component>> Components;
		Entity->GetComponents(Components);
		for (TNonNullPtr<verse::component> Component : Components)
		{
			StampRow(Component);
		}
		return true;
	});
}

void UEntityPrefabEditorMode::RemoveEditInPlaceTags()
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		Storage->BatchAddRemoveColumns(EditInPlaceTaggedRows, {}, { FEditInPlaceTag::StaticStruct() });
	}
	EditInPlaceTaggedRows.Reset();
}

void UEntityPrefabEditorMode::RegisterEditInPlaceObservers()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage == nullptr)
	{
		return;
	}

	// Resolve membership from verse ancestry, not the TEDS parent row, which a later sync processor may not have wired when the row is added.
	EntityAddObserverQuery = Storage->RegisterQuery(
		UE::Editor::DataStorage::Queries::Select(TEXT("Tag added entity for edit-in-place"),
			FObserver::OnAdd<FEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (IsEntityInActivePrefab(Cast<verse::entity>(ObjectColumn.Object.Get())))
				{
					Context.AddColumns<FEditInPlaceTag>(Row);
					EditInPlaceTaggedRows.Add(Row);

					bPendingRenderUpdate = true;
				}
			})
		.Compile());

	ComponentAddObserverQuery = Storage->RegisterQuery(
		UE::Editor::DataStorage::Queries::Select(TEXT("Tag added component for edit-in-place"),
			FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				const verse::component* Component = Cast<verse::component>(ObjectColumn.Object.Get());
				if (Component != nullptr && IsEntityInActivePrefab(Component->GetEntity()))
				{
					Context.AddColumns<FEditInPlaceTag>(Row);
					EditInPlaceTaggedRows.Add(Row);

					bPendingRenderUpdate = true;
				}
			})
		.Compile());
}

void UEntityPrefabEditorMode::UnregisterEditInPlaceObservers()
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (EntityAddObserverQuery != InvalidQueryHandle)
		{
			Storage->UnregisterQuery(EntityAddObserverQuery);
		}
		if (ComponentAddObserverQuery != InvalidQueryHandle)
		{
			Storage->UnregisterQuery(ComponentAddObserverQuery);
		}
	}
	EntityAddObserverQuery = InvalidQueryHandle;
	ComponentAddObserverQuery = InvalidQueryHandle;
}

void UEntityPrefabEditorMode::CreateToolkit()
{
	Toolkit = MakeShared<FEntityPrefabEditorModeToolkit>();
}

bool UEntityPrefabEditorMode::IsCompatibleWith(FEditorModeID OtherModeID) const
{
	return OtherModeID != FBuiltinEditorModes::EM_Foliage && OtherModeID != FBuiltinEditorModes::EM_Landscape;
}

bool UEntityPrefabEditorMode::IsEntitySelectionAllowed(verse::entity* Entity) const
{
	if (!Entity)
	{
		return false;
	}

	if (verse::entity* Current = GetCurrentArchetype())
	{
		// If we are editing, only allow selection of descendants of the current Archetype.
		return Entity == Current || FForEachEntityHelper::IsAncestor(Entity, Current);
	}

	// Otherwise only allowed editable prefabs.
	return FindPotentiallyEditablePrefab(Entity).IsSet();
}

bool UEntityPrefabEditorMode::IsSelectionAllowed(const FTypedElementHandle& InHandle, bool bInSelection) const
{
	if (!bInSelection)
	{
		// Always allow deselection.
		return true;
	}

	if (AActor* Actor = GetActorFromHandleSpeculative(InHandle))
	{
		// Only allow selection of Entities.
		AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(Actor);
		if (!Proxy)
		{
			return false;
		}

		return IsEntitySelectionAllowed(Proxy->GetEntity());
	}

	if (!UE::EntityTypedElementSupport::IsEntityHandle(InHandle))
	{
		return false;
	}

	return IsEntitySelectionAllowed(UE::EntityTypedElementSupport::GetEntity(InHandle));
}

bool UEntityPrefabEditorMode::IsSelectionDisallowed(const FTypedElementHandle& InHandle, bool bInSelection) const
{
	return !IsSelectionAllowed(InHandle, bInSelection);
}

bool UEntityPrefabEditorMode::IsEditingDisallowed(AActor* InActor) const
{
	return !IsSelectionAllowed(UEngineElementsLibrary::AcquireEditorActorElementHandle(InActor, /*bAllowCreate*/ true), true);
}

bool UEntityPrefabEditorMode::IsOperationSupportedForCurrentAsset(EAssetOperation InOperation) const
{
	return false; // For now, we disable all operations.
}

verse::entity* UEntityPrefabEditorMode::GetCurrentInstance() const
{
	return !Entries.IsEmpty() ? ToRawPtr(Entries.Last().Instance) : nullptr;
}

verse::entity* UEntityPrefabEditorMode::GetCurrentArchetype() const
{
	return !Entries.IsEmpty()? ToRawPtr(Entries.Last().Archetype) : nullptr;
}

UEntityPrefab* UEntityPrefabEditorMode::GetCurrentPrefab() const
{
	return !Entries.IsEmpty() ? ToRawPtr(Entries.Last().Prefab) : nullptr;
}

TOptional<UEntityPrefabEditorMode::FSearchResult> UEntityPrefabEditorMode::FindEditablePrefab(TNotNull<verse::entity*> Entity) const
{
	verse::entity* CurrentArchetype = GetCurrentArchetype();
	if (CurrentArchetype && !FForEachEntityHelper::IsAncestor(Entity, CurrentArchetype))
	{
		return {};
	}

	return FindPotentiallyEditablePrefab(Entity);
}

bool UEntityPrefabEditorMode::StepInto(TNotNull<verse::entity*> Entity)
{
	TOptional<FSearchResult> Result = FindEditablePrefab(Entity);
	return Result && StepIntoInternal(
			const_cast<verse::entity*>(static_cast<const verse::entity*>(Result->Instance)),
			const_cast<verse::entity*>(static_cast<const verse::entity*>(Result->Archetype)),
			const_cast<UEntityPrefab*>(static_cast<const UEntityPrefab*>(Result->Prefab))
		);
}

void UEntityPrefabEditorMode::StepOut()
{
	using namespace EntityPrefabEditorModeLocals;

	if (Entries.IsEmpty())
	{
		return;
	}

	// Before we step out, reset the isolate rendering flag on the current level.
	SetIsolateFlagForSubtree(Entries.Last().TempParent, false);

	const TNotNull<verse::entity*> Instance = Entries.Last().Instance;
	const TNotNull<verse::entity*> Archetype = Entries.Last().Archetype;
	const TNotNull<verse::entity*> TempParent = Entries.Last().TempParent;
	Entries.Pop();

	checkf(TempParent->GetParentNative() == Instance->GetParentNative(), TEXT("Expected instance entity and temp parent entity to have same parent."));
	checkf(Archetype->GetParentNative() == TempParent, TEXT("Expected archetype entity to be child of temp parent entity."));
	checkf(FindCDOArchetype(Instance) == Archetype, TEXT("Detected instance - archetype mismatch."));

	SelectEntity(nullptr);

	if (Entries.IsEmpty())
	{
		// Remove listener from world
		checkf(OnActorDestroyedHandle.IsValid(), TEXT("Expected delegate handle to be valid."));
		Archetype->GetWorldChecked()->RemoveOnActorDestroyedHandler(OnActorDestroyedHandle);
		OnActorDestroyedHandle.Reset();
	}
	
	// Remove Archetype & TempParent
	TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetLevelEntityActorChecked(Instance);
	LevelEntityActor->DestroyEntity(Archetype, LevelEntityActor->GetEntityProxyFromEntity(Archetype));
	LevelEntityActor->DestroyEntity(TempParent, LevelEntityActor->GetEntityProxyFromEntity(TempParent));
	
	// Revert the escalated scope and Edit In Place tags before HideEntityTree, since its outliner refresh re-runs the
	// access filter and must see the scope we're stepping back out to.
	PopPrefabScope();
	RemoveEditInPlaceTags();
	AddEditInPlaceTagsToActivePrefab();

	HideEntityTree(Instance, false);
	SelectEntity(Instance);

	// Update the isolate rendering flag for the new level
	if (!Entries.IsEmpty())
	{
		SetIsolateFlagForSubtree(Entries.Last().TempParent, true);
	}

	UpdateEngineShowFlags();
}

void UEntityPrefabEditorMode::StepOutAll(EHandleChanges HandleChanges)
{
	// There is an issue with selection being lost when reloading objects (e.g. on "Cancel").
	// Thus, we manually restore the selection after processing all changes.
	FTopLevelAssetPath LastInstancePath;
	if (!Entries.IsEmpty())
	{
		LastInstancePath = Entries[0].Instance.GetPathName();
	}
	
	for (int32 i = 0, n = Entries.Num(); i < n; ++i)
	{
		StepOut();
	}
	checkf(Entries.IsEmpty(), TEXT("Expected entries to be cleared."));
	
	ProcessChanges(HandleChanges);
	checkf(OpenPrefabs.IsEmpty(), TEXT("Expected opened prefabs to be cleared."));

	if (LastInstancePath.IsValid())
	{
		if (verse::entity* EntityToSelect = FindObject<verse::entity>(LastInstancePath))
		{
			SelectEntity(EntityToSelect);
		}
	}
}

void UEntityPrefabEditorMode::Deactivate(EHandleChanges HandleChanges)
{
	// The mode manager may deactivate next tick, so we already step out here.
	StepOutAll(HandleChanges);
	
	if (FEditorModeTools* ModeManager = GetModeManager())
	{
		ModeManager->DeactivateMode(EM_EntityPrefabEditorModeId);
	}
}

bool UEntityPrefabEditorMode::StepIntoSelection()
{
	FEditorModeTools* ModeManager = GetModeManager();
	verse::entity* Entity = ModeManager ? EntityPrefabEditorModeLocals::GetFirstSelectedEntity(ModeManager->GetEditorSelectionSet()) : nullptr;
	return Entity && StepInto(Entity);
}

bool UEntityPrefabEditorMode::CanStepIntoSelection() const
{
	FEditorModeTools* ModeManager = GetModeManager();
	verse::entity* Entity = ModeManager ? EntityPrefabEditorModeLocals::GetFirstSelectedEntity(ModeManager->GetEditorSelectionSet()) : nullptr;
	return Entity && FindEditablePrefab(Entity);
}

void UEntityPrefabEditorMode::SelectEntity(verse::entity* Entity)
{
	// Check validity, since it might be unavailable during editor shutdown.
	if (FEditorModeTools* ModeManager = GetModeManager())
	{
		if (UTypedElementSelectionSet* SelectionSet = ModeManager->GetEditorSelectionSet())
		{
			if (Entity)
			{
				FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
				checkf(Handle.IsSet(), TEXT("Expected valid typed element handle to be acquired for entity."));
				SelectionSet->SelectElement(Handle, FTypedElementSelectionOptions());
			}
			else
			{
				SelectionSet->ClearSelection(FTypedElementSelectionOptions());
			}
		}
	}
}

bool UEntityPrefabEditorMode::CheckOutPrefab(TNotNull<UEntityPrefab*> Prefab)
{
	UPackage* Package = Prefab->GetPackage();
	if (!Package)
	{
		return false;
	}

	if (!FEditorFileUtils::PromptToCheckoutPackages(false, { Package }))
	{
		return false;
	}

	OpenPrefabs.AddUnique(Prefab);
	return true;
}

bool UEntityPrefabEditorMode::StepIntoInternal(TNotNull<verse::entity*> Instance, TNotNull<verse::entity*> Archetype, TNotNull<UEntityPrefab*> Prefab)
{
	using namespace EntityPrefabEditorModeLocals;

	if (!PromptToCloseEntityPrefabEditors(Prefab))
	{
		return false;
	}

	if (!CheckOutPrefab(Prefab))
	{
		return false;
	}

	SelectEntity(nullptr);
	
	verse::entity* InstanceParent = Instance->GetParentNative();
	checkf(InstanceParent != nullptr, TEXT("Expected instance entity to have a valid parent."));
	
	// Create a temporary entity to which we attach the archetype. By having a transient entity in-between the level and the archetype, saving the
	// level will ignore this tree and not save the archetype. Also, the archetype location can be adjusted without modifying the archetype itself.
	TNotNull<verse::entity*> TempParent = CreateTempParent(Instance, Archetype, InstanceParent);
	
	bool bResult = UE::SceneGraphAPI::AddEntity(InstanceParent, TempParent);
	checkf(bResult, TEXT("Expected temp parent entity to be added successfully."));
	bResult = UE::SceneGraphAPI::AddEntity(TempParent, Archetype);
	checkf(bResult, TEXT("Expected archetype entity to be added successfully."));

	// Reset the isolate render flag for the current level
	if (!Entries.IsEmpty())
	{
		SetIsolateFlagForSubtree(Entries.Last().TempParent, false);
	}

	Entries.Add({ Instance, Archetype, TempParent, Prefab });

	// Set the isolate render flag for the new level
	SetIsolateFlagForSubtree(TempParent, true);

	if (Entries.Num() == 1)
	{
		// Add as listener to the world in case actors are destroyed by outside sources.
		checkf(!OnActorDestroyedHandle.IsValid(), TEXT("Expected delegate handle to be unset."));
		OnActorDestroyedHandle = Archetype->GetWorldChecked()->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateUObject(this, &UEntityPrefabEditorMode::OnActorDestroyed));
	}
	
	// Update the escalated scope and remove the Edit In Place Tags before HideEntityTree, since its outliner refresh re-runs the
	// access filter and must see the prefab scope we're stepping into.
	PushPrefabScope();
	RemoveEditInPlaceTags();
	AddEditInPlaceTagsToActivePrefab();

	HideEntityTree(Instance, true);
	SelectEntity(Archetype);

	UpdateEngineShowFlags();
	
	return true;
}

void UEntityPrefabEditorMode::ProcessChanges(EHandleChanges HandleChanges)
{
	checkf(Entries.IsEmpty(), TEXT("Expected entries to be cleared."));
	
	TArray<TNotNull<UEntityPrefab*>> DirtyPrefabs;
	DirtyPrefabs.Reserve(OpenPrefabs.Num());
	
	// Prefabs are sorted with the latest one at the bottom. Reverse the order so we save its package first.
	for (auto It = OpenPrefabs.rbegin(), End = OpenPrefabs.rend(); It != End; ++It)
	{
		UEntityPrefab* Prefab = *It;
		checkf(Prefab != nullptr, TEXT("Expected prefab to be non-null."));
		
		const UPackage* Package = Prefab->GetPackage();
		checkf(Package != nullptr, TEXT("Expected package to be non-null."));

		if (Package->IsDirty())
		{
			DirtyPrefabs.Add(Prefab);
		}
	}

	// We're saving or discarding all changes, so reset our "opened" prefabs.
	OpenPrefabs.Empty();	
	if (DirtyPrefabs.IsEmpty())
	{
		return;
	}
	
	switch (HandleChanges)
	{
	case EHandleChanges::Save:
		SaveChanges(DirtyPrefabs);
		break;
	case EHandleChanges::Discard:
		DiscardChanges(DirtyPrefabs);
		break;
	case EHandleChanges::PromptUser:
		PromptToSaveChanges(DirtyPrefabs);
		break;
	case EHandleChanges::Ignore:
		break;
	default:
		checkf(false, TEXT("Expected valid input."));
		break;		
	}
}

void UEntityPrefabEditorMode::OnPreBeginPIE(bool bSimulate)
{
	// We are entering PIE, so stop editing and remove all CDO archetypes!
	Deactivate(EHandleChanges::PromptUser);
}

void UEntityPrefabEditorMode::OnAssetsPreDelete(const TArray<UObject*>& Objects)
{
	for (UObject* Object : Objects)
	{
		if (OpenPrefabs.Contains(Object))
		{
			// One of our assets is being deleted, so step out of everything.
			Deactivate(EHandleChanges::PromptUser);
			return;
		}
	}
}

void UEntityPrefabEditorMode::OnPackageReload(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
{
	if (Phase == EPackageReloadPhase::PrePackageLoad &&
		Algo::ContainsBy(OpenPrefabs, Event->GetOldPackage(), [](const TObjectPtr<UEntityPrefab>& Prefab)
			{
				return Prefab->GetPackage();
			}))
	{
		// One of our packages is being reloaded, so step out of everything.
		Deactivate(EHandleChanges::PromptUser);
	}
}

void UEntityPrefabEditorMode::OnObjectsReplaced(const TMap<UObject*, UObject*>& Map)
{
	for (const TPair<UObject*, UObject*>& Pair : Map)
	{
		if (IsEditingObject(Pair.Key))
		{
			// One of our objects has been modified, so we cancel everything.
			Deactivate(EHandleChanges::Ignore);
			
			UE_LOGF(LogEntityPrefabEditorMode, Display, "In-place prefab editor has been closed automatically due to one of the objects being updated.");
			return;
		}
	}
}

void UEntityPrefabEditorMode::OnObjectPreSave(UObject* Object, FObjectPreSaveContext Context)
{
	if (IsEditingObject(Object))
	{
		// An external save is being executed, so we cancel everything.
		Deactivate(EHandleChanges::Ignore);
		
		UE_LOGF(LogEntityPrefabEditorMode, Display, "In-place prefab editor has been closed automatically due to one of the prefabs being saved.");
	}
}

bool UEntityPrefabEditorMode::IsEditingObject(TNotNull<const UObject*> Object) const
{
	auto IsEditingInternal = [Object](const UObject* Other)
		{
			return Object == Other || Object->IsInOuter(Other);
		};
	
	for (const FEntry& Entry : Entries)
	{
		if (IsEditingInternal(Entry.Instance) ||
			IsEditingInternal(Entry.Archetype) ||
			IsEditingInternal(Entry.TempParent))
		{
			return true;
		}
	}

	for (const TObjectPtr<UEntityPrefab>& Prefab : OpenPrefabs)
	{
		if (IsEditingInternal(Prefab))
		{
			return true;
		}
	}

	return false;
}

void UEntityPrefabEditorMode::OnAssetOpen(UObject* Asset)
{
	if (OpenPrefabs.Contains(Asset))
	{
		// One of our assets is being opened, so step out of everything.
		Deactivate(EHandleChanges::PromptUser);
	}
}

void UEntityPrefabEditorMode::OnActorDestroyed(AActor* InActor)
{
	checkf(InActor != nullptr, TEXT("Expected input to be valid."));
	if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(InActor))
	{
		if (verse::entity* Entity = Proxy->GetEntity())
		{
			if (Algo::ContainsBy(Entries, Entity, [](const FEntry& Entry) { return Entry.Archetype; }))
			{
				// One of our actors is being destroyed, so step out of everything.
				Deactivate(EHandleChanges::PromptUser);
			}
		}		
	}
}

void UEntityPrefabEditorMode::OnMapChanged(UWorld* World, EMapChangeType ChangeType)
{
	if (ChangeType != EMapChangeType::SaveMap)
	{
		Deactivate(EHandleChanges::PromptUser);
	}
}

void UEntityPrefabEditorMode::OnEditorPreExit()
{
	Deactivate(EHandleChanges::Ignore); // When exiting, version control will already ask to save assets, so we can safely ignore our changes here.
}

void UEntityPrefabEditorMode::OnPasteActors(const TArray<AActor*>& Actors)
{
	// When entities are pasted while the in-place mode is active, we want to reparent them to the current prefab that we are editing.
	if (Entries.IsEmpty())
	{
		return;
	}

	verse::entity* CurrentPrefabEntity = Entries.Last().Archetype;
	if (!CurrentPrefabEntity)
	{
		return;
	}
	
	verse::entity* RootEntity = CurrentPrefabEntity->GetRootEntity();
	if (!RootEntity)
	{
		return;
	}

	for (AActor* Actor : Actors)
	{
		if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(Actor))
		{
			verse::entity* Entity = Proxy->GetEntity();
			if (Entity && Entity->GetParentNative() == RootEntity) // Only add the roots.
			{
				UE::SceneGraphAPI::AddEntity(CurrentPrefabEntity, Entity);
			}
		}
	}
}

void UEntityPrefabEditorMode::ModeTick(float DeltaTime)
{
	using namespace EntityPrefabEditorModeLocals;

	Super::ModeTick(DeltaTime);

	if (bPendingRenderUpdate)
	{
		bPendingRenderUpdate = false;
		if (!Entries.IsEmpty())
		{
			SetIsolateFlagForSubtree(Entries.Last().TempParent, true);
		}
	}
}

#undef LOCTEXT_NAMESPACE
