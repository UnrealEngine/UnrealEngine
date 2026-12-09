// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphEditorUIUtil.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetIdentifier.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "ClassIconFinder.h"
#include "Columns/EntityIdentificationColumns.h" // FLevelEntityTag
#include "Context/TedsPickerContextUtil.h" // SObjectReferenceContextView
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h" // FEditorModeToolsScope
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Editor.h" // GEditor
#include "EditorModeManager.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h" // FTypedElementWorldColumn
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityEditorModule.h"
#include "EntityTypedElementSupport.h"
#include "EntityTypeRegistry.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "IVerseAccessSpecifierProvider.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "LevelEntity.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SVerseClassCombo.h"
#include "Styling/SlateIconFinder.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TransformEntityComponent.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "Algo/AllOf.h"
#include "VersePickerContextUtil.h"
#include "Algo/AnyOf.h"
#include "ScopedTransaction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SEverythingPicker.h"

#define LOCTEXT_NAMESPACE "SceneGraphEditorUIUtil"

static bool bEnableResetPrefabFeature = true;
static FAutoConsoleVariableRef CVarEnableResetPrefabFeature(
	TEXT("Entity.EnableResetPrefabFeature"), bEnableResetPrefabFeature,
	TEXT("Enables the 'Reset Prefab' feature in the entity context menu."),
	ECVF_Default
);

static bool bEnableBreakPrefabFeature = true;
static FAutoConsoleVariableRef CVarEnableBreakPrefabFeature(
	TEXT("Entity.EnableBreakPrefabFeature"), bEnableBreakPrefabFeature,
	TEXT("Enables the 'Break Prefab' feature in the entity context menu."),
	ECVF_Default
);

static bool bEnableReplacePrefabFeature = true;
static FAutoConsoleVariableRef CVarEnableReplacePrefabFeature(
	TEXT("Entity.EnableReplacePrefabFeature"), bEnableReplacePrefabFeature,
	TEXT("Enables the 'Replace With Prefab' feature in the entity context menu."),
	ECVF_Default
);

static bool bEnableRemovedItemRestore = false;
static FAutoConsoleVariableRef CVarEnableRemovedItemRestore(
	TEXT("Entity.EnableRemovedItemRestore"), bEnableRemovedItemRestore,
	TEXT("Enables the control to restore a removed component/entity ghost row."),
	ECVF_Default
);

namespace UE::SceneGraphEditorUIUtilLocals
{
	bool NYIMenuEntry_CanExecuteAction()
	{
		return false; // NYI entries cannot be executed
	}

	FText NYIMenuEntry_Tooltip()
	{
		return LOCTEXT("NYIMenuEntry_Tooltip", "This action has not been implemented yet!");
	}
	
	/** Checks if Entity has an ancestor in Set. */
	static bool HasAncestorInSet(TNotNull<verse::entity*> Entity, const TSet<TNotNull<verse::entity*>>& Set)
	{
		while (verse::entity* Parent = Entity->GetParentNative())
		{
			if (Set.Contains(Parent))
			{
				return true;
			}
			Entity = Parent;
		}
		return false;
	}

	/** Collects all prefab instance roots from Entities. Skips descendants if an ancestor is collected. */
	static void GetPrefabInstanceRoots(TArray<TNotNull<verse::entity*>>& OutRoots, TConstArrayView<TNotNull<verse::entity*>> Entities)
	{
		TSet<TNotNull<verse::entity*>> RootsSet;
		for (TNotNull<verse::entity*> Entity : Entities)
		{
			if (UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity))
			{
				RootsSet.Add(Entity);
			}
		}
	
		OutRoots.Reset(RootsSet.Num());
		for (TNotNull<verse::entity*> Entity : RootsSet)
		{
			if (!HasAncestorInSet(Entity, RootsSet))
			{
				OutRoots.Add(Entity);
			}
		}
	}

	static void ResetPrefabInstances(TConstArrayView<TNotNull<verse::entity*>> Entities)
	{
		TArray<TNotNull<verse::entity*>> Roots;
		GetPrefabInstanceRoots(Roots, Entities);	
		if (Roots.IsEmpty())
		{
			return;
		}
	
		FScopedTransaction ScopedTransaction(LOCTEXT("ResetPrefabInstances", "Reset Prefab Instances"));
		for (TNotNull<verse::entity*> Entity : Roots)
		{
			UE::SceneGraphEditorUtil::ResetEntity(Entity, false);
		}
	}

	// Filters Input into Output, excluding any entities that are owned by entities in Input.
	void FilterTopLevelEntities(TArrayView<const TNotNull<const verse::entity*>> Input, TArray<TNotNull<const verse::entity*>>& Output)
	{
		if (Input.Num() <= 1)
		{
			Output = Input;
			return;
		}

		UE::SceneGraphUtil::SplitByHasOwnerInList(Input, Input, /*HasOwnerInSet*/ nullptr, &Output, /*bIncludeSelfAsOwner*/ false);
	}

	static void BreakPrefabInstances(TConstArrayView<TNotNull<verse::entity*>> Entities)
	{
		TArray<TNotNull<verse::entity*>> Roots;
		GetPrefabInstanceRoots(Roots, Entities);
		if (Roots.IsEmpty())
		{
			return;
		}

		FScopedTransaction ScopedTransaction(LOCTEXT("BreakPrefabInstances", "Break Prefab Instances"));
		for (TNotNull<verse::entity*> Entity : Roots)
		{
			UE::SceneGraphEditorUtil::BreakPrefab(Entity);
		}
	}

	/** Replaces every still valid entity in Entities with a new instance of NewClass, keeping its transform. */
	static void ReplaceEntities(TConstArrayView<TWeakObjectPtr<verse::entity>> Entities, TNotNull<TSubclassOf<verse::entity>> NewClass)
	{
		TArray<TNotNull<verse::entity*>> EntitiesToReplace;
		for (const TWeakObjectPtr<verse::entity>& EntityPtr : Entities)
		{
			if (verse::entity* Entity = EntityPtr.Get())
			{
				EntitiesToReplace.Add(Entity);
			}
		}
		if (EntitiesToReplace.IsEmpty())
		{
			return;
		}

		FScopedTransaction ScopedTransaction(LOCTEXT("ReplaceEntities", "Replace Entities"));
		for (TNotNull<verse::entity*> Entity : EntitiesToReplace)
		{
			UE::SceneGraphEditorUtil::ReplaceEntity(Entity, NewClass);
		}
	}

	/** Customization of the entity class menu shared by the Add Entity and Replace With Prefab submenus. */
	struct FEntityClassMenuParams
	{
		/** Called with the chosen class entry. */
		TFunction<void(const FVerseClassComboEntryPtr& Entry)> OnEntrySelected;

		/** Optional. Entries passing this predicate are listed in their own section at the top of the menu instead of under their heading. */
		TFunction<bool(const FVerseClassComboEntryPtr& Entry)> IsPriorityEntry;
		FText PrioritySectionLabel;

		/** Tooltip of enabled entries. {0} is the class display name. */
		FText EntryTooltipFormat;

		/** Prefix of the tutorial highlight name of each entry, followed by ':' and the class name. */
		FString TutorialHighlightPrefix;
	};
}

static UClass* FindClassOfPrefab(TNotNull<const verse::entity*> Entity)
{
	const verse::entity* Current = Entity;
	do
	{
		if (Current->HasAnyFlags(RF_ClassDefaultObject))
		{
			UClass* Class = Current->GetClass();
			if (Class && UE::SceneGraphUtil::GetPrefabType(Class) != UE::SceneGraphUtil::EPrefabType::NotPrefab)
			{
				return Class;
			}
		}
		Current = Current->GetParentNative();
	} while (Current);
	return nullptr;
}

/** Fills InMenu with an entry per entity type (including prefabs) that can be instantiated under OwningEntity. Shared by the Add Entity and Replace With Prefab submenus. */
static void FillEntityClassMenu(UToolMenu* InMenu, verse::entity* OwningEntity, UE::Editor::DataStorage::RowHandle EditingScopeRow,
	const UE::SceneGraphEditorUIUtilLocals::FEntityClassMenuParams& Params)
{
	using namespace UE::EntityEditor;

	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphEditorUIUtil::FillEntityClassMenu);

	if(!OwningEntity)
	{
		return; // We need a parent entity
	}
	if (!ensureMsgf(Params.OnEntrySelected, TEXT("FillEntityClassMenu requires an OnEntrySelected callback")))
	{
		return;
	}
	
	// Get the verse class list
	TArray<FVerseClassComboEntryPtr>* VerseClassList = nullptr;
	
	FEntityTypeRegistry& PrefabClassRegistry = FEntityTypeRegistry::Get();
	PrefabClassRegistry.SubscribeToVerseClassList(VerseClassList);

	// Store the construct access and its reason for each entry to be displayed later when building the menu
	struct FAddEntityEntry
	{
		FVerseClassComboEntryPtr ComboEntry;
		bool bCanConstruct = true;
		bool bPriority = false;
		// Why the entry is disabled, shown in its tooltip
		FText DisabledReason;
	};

	TArray<FAddEntityEntry> FilteredVerseClassList;

	// The scope is resolved from the selected entity, which gives elevated scopes based on the entity's relationship to the scope's root row.
	// Shared with the menu entries, which check an entry again once it's loaded.
	const FTedsRowHandle CheckedScopeRow = EditingScopeRow != FTedsRowHandle{} ? EditingScopeRow : UE::Editor::DataStorage::Scope::GetCurrentScope();
	const TSharedRef<const FClassAccessValidator> AccessValidator = MakeShared<FClassAccessValidator>(
		FClassAccessValidator::ForEditingScope(CheckedScopeRow, OwningEntity)
			.WithAssetReferenceValidator(FAssetReferenceValidator::ForEntity(OwningEntity)));

	{
		FEntityEditorModule& EntityEditorModule = FModuleManager::GetModuleChecked<FEntityEditorModule>("EntityEditor");
		const bool bShouldFilterEpicInternalClasses = EntityEditorModule.ShouldFilterEpicInternalClasses();

		FilteredVerseClassList.Reserve(VerseClassList->Num());
		TSet<FName> PriorityClassNames;

		for (const FVerseClassComboEntryPtr& VerseClassComboEntry : *VerseClassList)
		{
			if (VerseClassComboEntry->IsHeading())
			{
				FilteredVerseClassList.Add(FAddEntityEntry{VerseClassComboEntry});
				continue;
			}

			// We don't create new verse classes from here for now
			if (VerseClassComboEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::CreateNewVerseClass)
			{
				continue;
			}

			if (bShouldFilterEpicInternalClasses)
			{
				if (const UVerseClass* const VerseClass = Cast<UVerseClass>(VerseClassComboEntry->GetVerseClass()))
				{
					if (VerseClass->IsEpicInternal() && !EntityEditorModule.IsClassExemptFromInternalFilters(VerseClass))
					{
						continue;
					}
				}
			}

			if (!VerseClassComboEntry->IsClass())
			{
				continue;
			}

			const UClass* VerseClass = VerseClassComboEntry->GetVerseClass();

			// Read access and the asset reference rules hide the type, as does a type that can't be checked; construct access only disables it
			const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> ClassAccess = VerseClass != nullptr
				? AccessValidator->GetClassAccess(VerseClass, EClassAccessVerb::Construct)
				: AccessValidator->GetUnloadedClassAccess(VerseClassComboEntry->GetVerseClassPath());
			if (ClassAccess.HasError() || ClassAccess.GetValue().Access == EClassAccess::Hidden)
			{
				continue;
			}
			const bool bCanConstruct = ClassAccess.GetValue().IsAllowed();

			const bool bPriority = Params.IsPriorityEntry && Params.IsPriorityEntry(VerseClassComboEntry);
			if (bPriority)
			{
				// The registry lists a class once per class group, but the priority section shows each class once.
				bool bAlreadyInPrioritySection = false;
				PriorityClassNames.Add(VerseClassComboEntry->GetFullClassName(), &bAlreadyInPrioritySection);
				if (bAlreadyInPrioritySection)
				{
					continue;
				}
			}
			FilteredVerseClassList.Add(FAddEntityEntry{VerseClassComboEntry, bCanConstruct, bPriority, AccessValidator->DescribeDenial(ClassAccess)});
		}
	}

	// If nothing survived filtering, show a disabled entry explaining that instead of leaving the menu empty.
	const bool bHasAnyClassEntries = FilteredVerseClassList.ContainsByPredicate([](const FAddEntityEntry& FilteredEntry)
	{
		return FilteredEntry.ComboEntry->IsClass();
	});

	if (!bHasAnyClassEntries)
	{
		FToolMenuSection& EmptySection = InMenu->AddSection(NAME_None);
		EmptySection.AddMenuEntry(
			NAME_None,
			LOCTEXT("Add_EntityMenuEmpty", "No entity types available"),
			LOCTEXT("Add_EntityMenuEmptyTooltip", "No entity types are available to add. Build Verse to populate this list."),
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
		return;
	}

	// Gather all the heading we need after we've removed entries from the list. Priority entries get their own section instead.
	TSet<FString> HeadingsNeeded;
	bool bHasPriorityEntries = false;
	for (const FAddEntityEntry& FilteredEntry : FilteredVerseClassList)
	{
		if (FilteredEntry.ComboEntry->IsClass())
		{
			if (FilteredEntry.bPriority)
			{
				bHasPriorityEntries = true;
			}
			else
			{
				HeadingsNeeded.Add(FilteredEntry.ComboEntry->GetHeadingText());
			}
		}
	}

	// Create the priority section and the unnamed section first so their entries sort to the top
	static const FName PrioritySectionName("PriorityEntries");
	if (bHasPriorityEntries)
	{
		InMenu->AddSection(PrioritySectionName, Params.PrioritySectionLabel);
	}
	InMenu->AddSection(NAME_None);

	// Go through the class list and create sections for all the headings - done as a second pass to preserve the order of the headings
	for (const FAddEntityEntry& FilteredEntry : FilteredVerseClassList)
	{
		if (FilteredEntry.ComboEntry->IsHeading() && HeadingsNeeded.Contains(FilteredEntry.ComboEntry->GetHeadingText()))
		{
			InMenu->AddSection(FName(FilteredEntry.ComboEntry->GetHeadingText()), FText::FromString(FilteredEntry.ComboEntry->GetHeadingText()));
		}
	}

	// If the owning entity is in a prefab, get the root entity's asset information to prevent it being an option for addition.
	UClass* PrefabClass = FindClassOfPrefab(OwningEntity);
	FAssetIdentifier PrefabAsset = PrefabClass ? FAssetIdentifier(PrefabClass->GetClassPathName().GetPackageName(), PrefabClass->GetFName()) : FAssetIdentifier();

	for (const FAddEntityEntry& FilteredEntry : FilteredVerseClassList)
	{
		const FVerseClassComboEntryPtr& Entry = FilteredEntry.ComboEntry;
		if(Entry->IsClass())
		{
			// Skip if this entry is a prefab that's already in the prefab chain.
			//		Is it the same prefab? This is needed to find newly created prefabs.
			bool bHasCircularDependencies = PrefabClass && PrefabClass->GetFName() == Entry->GetFullClassName();
			//		Is the prefab referenced in another prefab?
			if (!bHasCircularDependencies)
			{
				// If the prefab is loaded in memory, use that version. Prefabs will only be in memory and not full assets yet if
				// they are created recently.
				if (UClass* EntryClass = Entry->GetVerseClass(); EntryClass && PrefabClass)
				{
					bHasCircularDependencies = UE::SceneGraphUtil::PrefabIsReferencedBy(PrefabClass, EntryClass);
				}
				// If the prefab is not in memory, use the asset information to find any references.
				else if (PrefabAsset.IsValid() && Entry->GetAssetIdentifier().IsValid())
				{
					bHasCircularDependencies = UE::SceneGraphUtil::IsReferencedBy(PrefabAsset, Entry->GetAssetIdentifier());
				}
			}
			//		Is the entry derived from the owning entity, like a prefab subclassed from the prefab being edited? Its instance
			//		would inherit the owning entity's children, so adding it is rejected as recursive inheritance.
			if (!bHasCircularDependencies)
			{
				if (UClass* EntryClass = Entry->GetVerseClass(); EntryClass && EntryClass->IsChildOf<verse::entity>())
				{
					bHasCircularDependencies = UE::SceneGraphAPI::CanCreateEntity(OwningEntity, TSubclassOf<verse::entity>(EntryClass)) == UE::SceneGraphAPI::EAddEntityResult::RecursiveInheritance;
				}
			}
			
			// Find the section to add this to by looking up the heading text
			FToolMenuSection* CurrentSection = FilteredEntry.bPriority ? InMenu->FindSection(PrioritySectionName) : InMenu->FindSection(FName(Entry->GetHeadingText()));

			// If this entry doesn't have a heading, add it to the un-headed section at the top
			if(!CurrentSection)
			{
				CurrentSection = &InMenu->FindOrAddSection(NAME_None);
			}
			
			FSlateIcon Icon = FSlateIconFinder::FindIconForClass(Entry->GetIconOverrideBrushName() == NAME_None ? Entry->GetIconClass() : nullptr, Entry->GetIconOverrideBrushName());

			FText DisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(Entry->GetFullClassName(), Entry->GetVerseClass());

			CurrentSection->AddMenuEntry(
				Entry->GetFullClassName(),
				DisplayName,
				bHasCircularDependencies
					? FText::Format(LOCTEXT("Add_EntityTooltipDisabled", "An instance of {0} can't be added as it would create a circular dependency."), DisplayName)
					: !FilteredEntry.bCanConstruct
						? FText::Format(LOCTEXT("Add_EntityTooltipNoConstructAccess", "An instance of {0} can't be added: {1}"), DisplayName, FilteredEntry.DisabledReason)
						: FText::Format(Params.EntryTooltipFormat, DisplayName),
				Icon,
				bHasCircularDependencies || !FilteredEntry.bCanConstruct
					? FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; }))
					: FUIAction(FExecuteAction::CreateLambda([Entry, OnEntrySelected = Params.OnEntrySelected, AccessValidator, DisplayName, bWasUnloaded = Entry->GetVerseClass() == nullptr]()
					{
						// An entry still on disk when the menu was built was only checked by the asset reference rules, so check the loaded class now
						if (bWasUnloaded)
						{
							const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> ConstructAccess =
								AccessValidator->GetClassAccess(Entry->LoadVerseClass(), EClassAccessVerb::Construct);
							if (ConstructAccess.HasError() || !ConstructAccess.GetValue().IsAllowed())
							{
								UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("Add_EntityNoConstructAccess", "An instance of {0} can't be added: {1}"),
									DisplayName, AccessValidator->DescribeDenial(ConstructAccess)));
								return;
							}
						}
						OnEntrySelected(Entry);
					})),
				EUserInterfaceActionType::Button,
				*FString::Printf(TEXT("%s:%s"), *Params.TutorialHighlightPrefix, *Entry->GetFullClassName().ToString())
			);
		}
	}
}

void UE::SceneGraphEditorUIUtil::FillAddEntityMenu(UToolMenu* InMenu, verse::entity* OwningEntity,
	const TFunction<void(verse::entity* CreatedEntity)>& OnEntityCreated,
	FTedsRowHandle EditingScopeRow)
{
	SceneGraphEditorUIUtilLocals::FEntityClassMenuParams Params;
	Params.EntryTooltipFormat = LOCTEXT("Add_EntityTooltip", "Create a new instance of {0}.");
	Params.TutorialHighlightPrefix = TEXT("EntityContextMenu_AddEntity");
	Params.OnEntrySelected = [OwningEntity, OnEntityCreated](const FVerseClassComboEntryPtr& Entry)
	{
		GEditor->BeginTransaction(LOCTEXT("AddEntityTransactionName", "Add Entity"));
		const TSubclassOf<verse::entity>& EntityType = Entry->LoadVerseClass();
		const TSubclassOf<verse::entity> EntityClass = EntityType.Get() ? EntityType.Get() : verse::entity::StaticClass();
		TNotNull<verse::entity*> NewEntity = UE::SceneGraphEditorUtil::CreateChildEntityOfClass(OwningEntity, EntityClass);
		if (OnEntityCreated)
		{
			OnEntityCreated(NewEntity);
		}
		GEditor->EndTransaction();
	};

	FillEntityClassMenu(InMenu, OwningEntity, EditingScopeRow, Params);
}

void UE::SceneGraphEditorUIUtil::AddAddEntitySubMenu(FToolMenuSection& InSection, verse::entity* ParentEntity,
	TFunction<void(verse::entity* ParentEntity, verse::entity* CreatedEntity)> OnEntityCreated)
{
	using namespace UE::Editor::DataStorage;

	// Snapshot the scope now since the submenu is built on hover, after the push has unwound
	const RowHandle EditingScopeRow = Scope::GetCurrentScope();
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const FEditorModeToolsScope* ModeToolsScope = Storage && Storage->IsRowAvailable(EditingScopeRow) ? Storage->GetScopeData<FEditorModeToolsScope>(EditingScopeRow) : nullptr;
	TWeakPtr<FEditorModeTools> WeakModeTools = ModeToolsScope ? ModeToolsScope->ModeTools : nullptr;

	if (!ParentEntity)
	{
		const RowHandle RootRow = Storage && Storage->IsRowAvailable(EditingScopeRow) ? UE::SceneGraphEditorUtil::ResolveEditingScopeRootRow(*Storage, EditingScopeRow) : InvalidRowHandle;
		const FTypedElementUObjectColumn* RootObject = Storage && Storage->IsRowAvailable(RootRow) ? Storage->GetColumn<FTypedElementUObjectColumn>(RootRow) : nullptr;
		ParentEntity = RootObject ? Cast<verse::entity>(RootObject->Object.Get()) : nullptr;

		// A surface showing a different world than the one the session edits, e.g. an outliner showing a PIE world, adds to that world's level
		const FEditorWorldScope* WorldScope = ParentEntity ? Storage->GetScopeData<FEditorWorldScope>(EditingScopeRow) : nullptr;
		if (UWorld* World = WorldScope ? WorldScope->World.Get() : nullptr; World && World != ParentEntity->GetWorld())
		{
			ALevelEntity* LevelEntityActor = World->PersistentLevel ? ALevelEntity::GetLevelEntityActor(World->PersistentLevel) : nullptr;
			ParentEntity = LevelEntityActor ? static_cast<verse::entity*>(LevelEntityActor->GetLevelEntity()) : nullptr;
		}

		if (!ParentEntity)
		{
			return;
		}
	}

	InSection.AddSubMenu(
		"AddEntityMenu",
		LOCTEXT("AddEntityMenu_Title", "Add Entity"),
		LOCTEXT("AddEntityMenu_Tooltip", "Create a new child entity or prefab instance."),
		FNewToolMenuDelegate::CreateLambda([WeakParent = TWeakObjectPtr<verse::entity>(ParentEntity), OnEntityCreated = MoveTemp(OnEntityCreated), EditingScopeRow, WeakModeTools](UToolMenu* InMenu)
		{
			if (verse::entity* Parent = WeakParent.Get())
			{
				Scope::FPushScopeGuard ScopeGuard(EditingScopeRow, Scope::EPushScope::OnlyIfValid);
				FillAddEntityMenu(InMenu, Parent, [Parent, OnEntityCreated, WeakModeTools](verse::entity* CreatedEntity)
				{
					// The selection set carries its surface's TEDS selection name, so this selects in whichever editor owns the scope
					const TSharedPtr<FEditorModeTools> ModeTools = WeakModeTools.Pin();
					if (UTypedElementSelectionSet* SelectionSet = ModeTools ? ModeTools->GetEditorSelectionSet() : nullptr)
					{
						const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(CreatedEntity, /*bAllowCreate=*/ true);
						if (Handle.IsSet())
						{
							SelectionSet->SetSelection(MakeArrayView(&Handle, 1), FTypedElementSelectionOptions());
						}
					}

					if (OnEntityCreated)
					{
						OnEntityCreated(Parent, CreatedEntity);
					}
				});
			}
		}),
		false, // bInOpenSubMenuOnClick
		FSlateIconFinder::FindIconForClass(verse::entity::StaticClass()),
		true, // bShouldCloseWindowAfterMenuSelection
		TEXT("EntityContextMenu_AddEntity"));
}

FToolMenuEntry& UE::SceneGraphEditorUIUtil::AddNYIMenuEntry(FToolMenuSection& InSection, const TSharedPtr<const FUICommandInfo>& InCommand)
{
	// Create a dummy command list to map our actions to, so we can disable the menu entry
	static TSharedPtr<FUICommandList> DummyCommandList = MakeShared<FUICommandList>();
	
	// Add a dummy action for this command to show it cannot be executed
	FUIAction DummyAction;
	DummyAction.CanExecuteAction = FCanExecuteAction::CreateStatic(UE::SceneGraphEditorUIUtilLocals::NYIMenuEntry_CanExecuteAction);
	DummyCommandList->MapAction(InCommand, DummyAction.ExecuteAction, DummyAction.CanExecuteAction, DummyAction.RepeatMode);

	return InSection.AddMenuEntryWithCommandList(InCommand, DummyCommandList, InCommand->GetLabel(), UE::SceneGraphEditorUIUtilLocals::NYIMenuEntry_Tooltip());

}

FToolMenuEntry& UE::SceneGraphEditorUIUtil::AddNYIMenuEntry(FToolMenuSection& InSection, const FName InName,
	const TAttribute<FText>& InLabel, const TAttribute<FText>& InToolTip, const TAttribute<FSlateIcon>& InIcon,
	const FToolUIActionChoice& InAction, const EUserInterfaceActionType UserInterfaceActionType,
	const FName InTutorialHighlightName)
{
	// Add a dummy action for this menu item to show it cannot be executed
	FUIAction DummyAction;
	DummyAction.CanExecuteAction = FCanExecuteAction::CreateStatic(UE::SceneGraphEditorUIUtilLocals::NYIMenuEntry_CanExecuteAction);

	return InSection.AddMenuEntry(InName, InLabel, UE::SceneGraphEditorUIUtilLocals::NYIMenuEntry_Tooltip(), InIcon, DummyAction, UserInterfaceActionType, InTutorialHighlightName);
}

void UE::SceneGraphEditorUIUtil::DisplayEntityErrorNotification(const FText& NotificationTitle, const FText& NotificationSubText)
{
	FNotificationInfo NotificationInfo(NotificationTitle);
	NotificationInfo.SubText = NotificationSubText;
	NotificationInfo.FadeInDuration = 2.0f;
	NotificationInfo.FadeOutDuration = 2.0f;
	NotificationInfo.ExpireDuration = 5.0f;
	NotificationInfo.bUseSuccessFailIcons = false;
	NotificationInfo.Image = FAppStyle::GetBrush("Icons.WarningWithColor");

	// Hyperlink to the scene graph docs for more information
	NotificationInfo.HyperlinkText = LOCTEXT("LearnMoreText", "Learn More");
	constexpr const TCHAR* LearnMoreURL = TEXT("https://dev.epicgames.com/documentation/en-us/uefn/scene-graph-in-unreal-editor-for-fortnite#knownissues");
	NotificationInfo.Hyperlink = FSimpleDelegate::CreateLambda([](){ FPlatformProcess::LaunchURL(LearnMoreURL, nullptr, nullptr); });
	
	TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(NotificationInfo);
	Notification->SetCompletionState(SNotificationItem::CS_Fail);
	Notification->ExpireAndFadeout();
}

void UE::SceneGraphEditorUIUtil::ShowFailureNotification(const FText& InText)
{
	FNotificationInfo Info(InText);
	Info.ExpireDuration = 8.0f;

	// AddNotification returns null when notifications are unavailable (e.g. unattended editor sessions).
	const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
	if (Notification.IsValid())
	{
		Notification->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

void UE::SceneGraphEditorUIUtil::NotifyOfFailedExport(TArrayView<const TNotNull<const verse::entity*>> InFailedEntities, const FText& InOperationName)
{
	using namespace SceneGraphEditorUIUtilLocals;

	if (InFailedEntities.IsEmpty())
	{
		return;
	}

	// Remove any child entities from the list because we only want to report the names of top level entities in the failure notification
	// Note: this wouldn't be needed everywhere, since we frequently normalize the selection to only include top level entities anyway,
	//  but we go ahead and do it unconditionally.
	TArray<TNotNull<const verse::entity*>> FilteredFailedEntities;
	FilterTopLevelEntities(InFailedEntities, FilteredFailedEntities);
	if (!ensure(!FilteredFailedEntities.IsEmpty()))
	{
		return;
	}

	FText NotificationTitle = FText::Format(LOCTEXT("EntityExportFailed",
		"The following child entities could not be {0} due to limitations on Scene Graph workflows:"), InOperationName);

	// The notification description will be the names of the entities, up-to a max of 4
	FString NotificationDescription;
	static constexpr int32 MaxEntitiesShown = 4;

	for (int32 EntityIndex = 0; EntityIndex < FilteredFailedEntities.Num(); ++EntityIndex)
	{
		if (EntityIndex >= MaxEntitiesShown)
		{
			NotificationDescription.Append(FString::Printf(TEXT("+%d more\n"), FilteredFailedEntities.Num() - MaxEntitiesShown));
			break;
		}

		// "\x2022" is a bullet point
		NotificationDescription.Append(FString::Printf(TEXT("\x2022 %s\n"), *FilteredFailedEntities[EntityIndex]->GetName()));
	}

	// Remove trailing newline
	NotificationDescription.LeftChopInline(1);

	UE::SceneGraphEditorUIUtil::DisplayEntityErrorNotification(NotificationTitle, FText::FromString(NotificationDescription));
}

void UE::SceneGraphEditorUIUtil::AddAttachToEntitySubMenu(
	FToolMenuSection& InSection,
	TArrayView<const TNotNull<verse::entity*>> SelectedEntities,
	TWeakPtr<FEditorModeTools> InPickerModeTools)
{
	if (SelectedEntities.IsEmpty())
	{
		return;
	}

	// Get copy of input for lambdas below. Seems unlikely that things would be GC'd while submenu/eyedropper is open, 
	//  but we'll be safe and use weak pointers
	TSharedRef<TArray<TWeakObjectPtr<verse::entity>>> WeakSelectedEntities = MakeShared<TArray<TWeakObjectPtr<verse::entity>>>();
	WeakSelectedEntities->Append(SelectedEntities);

	UWorld* TargetWorld = SelectedEntities[0]->GetWorld();

	InSection.AddSubMenu(
		"AttachToEntityMenu",
		LOCTEXT("AttachToEntityMenu_Title", "Attach To"),
		LOCTEXT("AttachToEntityMenu_Tooltip", "Attach the selected entities to another entity as children."),
		// The menu will use SEverythingPicker to show options
		FNewToolMenuDelegate::CreateLambda([InPickerModeTools, WeakSelectedEntities, TargetWorld](UToolMenu* SubMenu)
		{
			using namespace UE::Editor::DataStorage;
			using namespace UE::Editor::DataStorage::Queries;
			using namespace UE::Editor::DataStorage::Picker;
			using namespace UE::Editor::DataStorage::QueryStack;

			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!ensure(Storage))
			{
				return;
			}

			// Build query stack for the picker. Start with a query for all entities, then filter.
			TSharedRef<FQueryNode> QueryNode = MakeShared<FQueryNode>(*Storage,
				Select()
				.ReadOnly<FTypedElementWorldColumn>()
				.Where()
				.All<FEntityTag>()
				// Currently we don't show the level entity, and not excluding it here will result in everything being nested under it and
				//  then hidden. So we will go ahead and filter it out here (attaching to level entity is just done by using "detach" instead)
				.None<FLevelEntityTag, FSimulationEntityTag>()
				.Compile());

			// Node to convert to a row node to work with upcoming filter node
			TSharedRef<FRowQueryResultsNode> ResultsNode = MakeShared<FRowQueryResultsNode>(*Storage, QueryNode);

			// Build set of entities that should be excluded from the picker: the selected entities themselves
			//  and all their descendants (we're using a unique pointer here just so that we can null it out after
			//  moving the set it into the lambda, since doing an extra indent to scope a local feels ugly here).
			TUniquePtr<TSet<const verse::entity*>> ExcludedEntitiesPtr = MakeUnique<TSet<const verse::entity*>>();
			for (TWeakObjectPtr<verse::entity> WeakSelected : *WeakSelectedEntities)
			{
				verse::entity* Selected = WeakSelected.Get();
				if (!Selected)
				{
					continue;
				}

				FForEachEntityHelper::ForEachEntityAndDescendants(Selected,
					[&ExcludedEntitiesPtr](TNotNull<const verse::entity*> Entity)
				{
					bool bAlreadyInSet = false;
					ExcludedEntitiesPtr->Add(Entity, &bAlreadyInSet);

					// Can skip subtree if it was already traversed
					return !bAlreadyInSet;
				});
			}

			// Add the filter. We filter out any entities in other worlds, any entities in our subtrees, and
			//  run UE::SceneGraphUtil::CanParent
			TSharedPtr<FRowFilterNode> FilterNode = MakeShared<FRowFilterNode>(Storage, ResultsNode.ToSharedPtr(),
				[WeakSelectedEntities, ExcludedEntities = MoveTemp(*ExcludedEntitiesPtr), TargetWorld, Storage]
					(TConstQueryContext<CurrentRowInfo> Context, const FTypedElementWorldColumn& WorldColumn)
				{
					if (WorldColumn.World.Get() != TargetWorld)
					{
						return false;
					}

					RowHandle Row = Context.GetCurrentRow();
					verse::entity* Entity = UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(Storage, Row);
					if (!Entity)
					{
						return false;
					}

					if (ExcludedEntities.Contains(Entity))
					{
						return false;
					}

					for (TWeakObjectPtr<verse::entity> WeakSelected : *WeakSelectedEntities)
					{
						verse::entity* Selected = WeakSelected.Get();
						// Note that this basically filters everything out if a selected Entity ends up GC'd, but
						//  we don't expect this to happen, and it is probably a reasonable thing to do if it does.
						if (!Selected || !UE::SceneGraphUtil::CanParent(Entity, Selected))
						{
							return false;
						}
					}

					return true;
				});
			ExcludedEntitiesPtr.Reset();

			// Build the EverythingPicker
			TSharedRef<SWidget> PickerWidget =
				SNew(SEverythingPicker)
				.WidthOverride(400.f)
				.MaxDesiredHeight(400.f)
				// Don't want to show the tab label, just all the entities we can select
				.ShowTabLabelWhenSingle(false)

				+ SEverythingPicker::Context()
				.Label(LOCTEXT("AttachToTabLabel", "Entities"))
				[
					SNew(SVerseObjectReferenceContextView)
					.ScopeRow(Scope::GetCurrentScope())
					.QueryStack(FilterNode)
					.HierarchyHandle(Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
					.SearchingEnabled(true)
					.ShowViewportPicker(true)
					.PickerModeTools(InPickerModeTools)

					// On click, perform the parenting
					.OnSelectionChanged(FOnSelectionChanged::CreateLambda(
						[Storage, WeakSelectedEntities](const RowHandle Row, ESelectInfo::Type)
					{
						verse::entity* PickedEntity = UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(Storage, Row);
						if (!ensure(PickedEntity))
						{
							return;
						}

						FScopedTransaction Transaction(LOCTEXT("AttachToEntity", "Attach To Entity"));
						for (TWeakObjectPtr<verse::entity> WeakEntity : *WeakSelectedEntities)
						{
							verse::entity* Entity = WeakEntity.Get();
							if (ensureMsgf(Entity, TEXT("Selected entity was garbage collected before attachment"))
								&& Entity->GetParentNative() != PickedEntity)
							{
								// AddEntity appropriately handles detaching from the current parent
								UE::SceneGraphAPI::AddEntity(PickedEntity, Entity);
							}
						}

						FSlateApplication::Get().DismissAllMenus();
					}))
				];

			FToolMenuSection& Section = SubMenu->AddSection(NAME_None);
			Section.AddEntry(FToolMenuEntry::InitWidget("PickParentEntity", PickerWidget, FText::GetEmpty()));
		}),//end tool menu delegate
		FUIAction(
			FExecuteAction(),
			// Only enable if all selected entities can be deparented and are in the same level.
			FCanExecuteAction::CreateLambda([WeakSelectedEntities]
			{
				ULevel* CommonLevel = nullptr;
				for (TWeakObjectPtr<verse::entity> WeakEntity : *WeakSelectedEntities)
				{
					verse::entity* Entity = WeakEntity.Get();
					if (!Entity || !UE::SceneGraphUtil::CanDeparent(Entity))
					{
						return false;
					}
					ULevel* EntityLevel = Entity->GetLevel();
					if (!EntityLevel)
					{
						return false;
					}
					if (!CommonLevel)
					{
						CommonLevel = EntityLevel;
					}
					else if (CommonLevel != EntityLevel)
					{
						return false;
					}
				}
				return CommonLevel != nullptr;
			})),
		EUserInterfaceActionType::Button,
		false,  // bInOpenSubMenuOnClick
		TAttribute<FSlateIcon>(),
		true);  // bShouldCloseWindowAfterMenuSelection
}

void UE::SceneGraphEditorUIUtil::AddEntityOverrideOperationsMenuOptions(FToolMenuSection& Section,
	TConstArrayView<TNotNull<verse::entity*>> InSelection)
{
	TArray<TNotNull<verse::entity*>> Selection(InSelection); // Copy it for the lambdas below.
	
	bool bHasPrefabInstanceRoot = Algo::AnyOf(Selection, [](TNotNull<const verse::entity*> Entity) { return UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity); });
	
	if (bEnableResetPrefabFeature)
	{
		Section.AddMenuEntry(
			"ResetEntityPrefab",
			LOCTEXT("ResetEntityPrefab_Title", "Reset Prefab"),
			LOCTEXT("ResetEntityPrefab_Tooltip", "Resets all components and sub-entities of this entity and its descendants."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Selection]()
				{
					SceneGraphEditorUIUtilLocals::ResetPrefabInstances(Selection);
				}),
				FCanExecuteAction(),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateLambda([bValid = bHasPrefabInstanceRoot] { return bValid; })
			),
			EUserInterfaceActionType::Button
		);
	}

	if (bEnableBreakPrefabFeature)
	{
		Section.AddMenuEntry(
			"BreakEntityPrefab",
			LOCTEXT("BreakEntityPrefab_Title", "Break Prefab"),
			LOCTEXT("BreakEntityPrefab_Tooltip", "Breaks the prefab connection on the selected entities, reclassing them to plain entities while preserving property data."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Selection]()
				{
					SceneGraphEditorUIUtilLocals::BreakPrefabInstances(Selection);
				}),
				FCanExecuteAction(),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateLambda([bValid = bHasPrefabInstanceRoot] { return bValid; })
			),
			EUserInterfaceActionType::Button
		);
	}
}

/** Fills the Replace With Prefab submenu for the given entities, which are expected to have a parent. */
static void FillReplaceEntityMenu(UToolMenu* InMenu, TConstArrayView<TWeakObjectPtr<verse::entity>> WeakEntities, UE::Editor::DataStorage::RowHandle EditingScopeRow)
{
	using namespace UE::SceneGraphEditorUIUtilLocals;

	// The menu is built on hover, so the entities may have gone away since it was requested.
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TSet<const UClass*> SelectedPrefabClasses;
	verse::entity* OwningEntity = nullptr;
	for (const TWeakObjectPtr<verse::entity>& EntityPtr : WeakEntities)
	{
		verse::entity* Entity = EntityPtr.Get();
		if (!Entity || !Entity->GetParentNative())
		{
			continue;
		}

		Entities.Add(EntityPtr);
		if (!OwningEntity)
		{
			OwningEntity = Entity->GetParentNative();
		}
		if (UE::SceneGraphUtil::GetPrefabType(Entity->GetClass()) != UE::SceneGraphUtil::EPrefabType::NotPrefab)
		{
			SelectedPrefabClasses.Add(Entity->GetClass());
		}
	}
	if (!OwningEntity)
	{
		return;
	}

	FEntityClassMenuParams Params;
	Params.EntryTooltipFormat = LOCTEXT("ReplaceEntity_EntryTooltip", "Replace the selected entities with new instances of {0}.");
	Params.TutorialHighlightPrefix = TEXT("EntityContextMenu_ReplaceEntity");

	if (!SelectedPrefabClasses.IsEmpty())
	{
		// Derived prefabs that are not loaded yet are only known to the asset registry.
		TArray<FTopLevelAssetPath> SelectedPrefabClassPaths;
		for (const UClass* PrefabClass : SelectedPrefabClasses)
		{
			SelectedPrefabClassPaths.Add(PrefabClass->GetClassPathName());
		}
		TSet<FTopLevelAssetPath> DerivedClassPaths;
		IAssetRegistry::GetChecked().GetDerivedClassNames(SelectedPrefabClassPaths, TSet<FTopLevelAssetPath>(), DerivedClassPaths);
		// The queried classes are part of the result, but replacing a prefab with itself is not a derived prefab.
		for (const FTopLevelAssetPath& SelectedPrefabClassPath : SelectedPrefabClassPaths)
		{
			DerivedClassPaths.Remove(SelectedPrefabClassPath);
		}

		Params.PrioritySectionLabel = LOCTEXT("ReplaceEntity_DerivedPrefabsSection", "Derived Prefabs");
		Params.IsPriorityEntry = [SelectedPrefabClasses, DerivedClassPaths](const FVerseClassComboEntryPtr& Entry)
		{
			if (const UClass* EntryClass = Entry->GetVerseClass())
			{
				return !SelectedPrefabClasses.Contains(EntryClass)
					&& Algo::AnyOf(SelectedPrefabClasses, [EntryClass](const UClass* PrefabClass) { return EntryClass->IsChildOf(PrefabClass); });
			}

			// Unloaded entries carry the path of their generated class in the asset identifier.
			const FAssetIdentifier& AssetIdentifier = Entry->GetAssetIdentifier();
			return AssetIdentifier.IsValid() && DerivedClassPaths.Contains(FTopLevelAssetPath(AssetIdentifier.PackageName, AssetIdentifier.ObjectName));
		};
	}

	Params.OnEntrySelected = [Entities](const FVerseClassComboEntryPtr& Entry)
	{
		const TSubclassOf<verse::entity>& EntityType = Entry->LoadVerseClass();
		const TSubclassOf<verse::entity> EntityClass = EntityType.Get() ? EntityType.Get() : verse::entity::StaticClass();
		ReplaceEntities(Entities, EntityClass);
	};

	FillEntityClassMenu(InMenu, OwningEntity, EditingScopeRow, Params);
}

void UE::SceneGraphEditorUIUtil::AddReplaceEntitySubMenu(FToolMenuSection& InSection, TConstArrayView<TNotNull<verse::entity*>> SelectedEntities)
{
	if (!bEnableReplacePrefabFeature)
	{
		return;
	}

	// Only entities with a parent can be replaced, and replacing an entity already replaces its descendants.
	// A prefab's root entity (its class default object, as the Prefab Editor shows it) can't be replaced.
	TSet<TNotNull<verse::entity*>> SelectedSet;
	SelectedSet.Append(SelectedEntities);
	TArray<TWeakObjectPtr<verse::entity>> EntitiesToReplace;
	for (TNotNull<verse::entity*> Entity : SelectedEntities)
	{
		if (Entity->GetParentNative() && !Entity->HasAnyFlags(RF_ClassDefaultObject) && !SceneGraphEditorUIUtilLocals::HasAncestorInSet(Entity, SelectedSet))
		{
			EntitiesToReplace.Add(Entity);
		}
	}
	if (EntitiesToReplace.IsEmpty())
	{
		return;
	}

	// The class list is filtered (Verse access, asset references, circular prefabs) against a single parent, so it is
	// only correct when every replaced entity shares that parent.
	const verse::entity* SharedParent = EntitiesToReplace[0]->GetParentNative();
	const bool bSharedParent = Algo::AllOf(EntitiesToReplace, [SharedParent](const TWeakObjectPtr<verse::entity>& Entity)
	{
		return Entity->GetParentNative() == SharedParent;
	});
	if (!bSharedParent)
	{
		InSection.AddMenuEntry(
			"ReplaceEntityMenu",
			LOCTEXT("ReplaceEntityMenu_Title", "Replace With Prefab"),
			LOCTEXT("ReplaceEntityMenu_TooltipDifferentParents", "The selected entities must share the same parent to be replaced together."),
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })),
			EUserInterfaceActionType::Button,
			TEXT("EntityContextMenu_ReplaceEntity"));
		return;
	}

	// Snapshot the ambient scope now since the submenu is built on hover, after the scope push has unwound
	const UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

	InSection.AddSubMenu(
		"ReplaceEntityMenu",
		LOCTEXT("ReplaceEntityMenu_Title", "Replace With Prefab"),
		LOCTEXT("ReplaceEntityMenu_Tooltip", "Replace the selected entities with new instances of an entity type or prefab, keeping their transform."),
		FNewToolMenuDelegate::CreateLambda([EntitiesToReplace, EditingScopeRow](UToolMenu* InMenu)
		{
			FillReplaceEntityMenu(InMenu, EntitiesToReplace, EditingScopeRow);
		}),
		false, // bInOpenSubMenuOnClick
		FSlateIcon(),
		true, // bShouldCloseWindowAfterMenuSelection
		TEXT("EntityContextMenu_ReplaceEntity"));
}

TArray<UE::SceneGraphEditorUIUtil::FLevelPrefabEntry> UE::SceneGraphEditorUIUtil::GatherLevelPrefabs(TFunctionRef<bool(const FAssetData& PrefabAsset)> IsListed)
{
	TArray<FLevelPrefabEntry> Entries;

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TSet<FTopLevelAssetPath> DerivedClassPaths;
	AssetRegistry.GetDerivedClassNames({ verse::level_entity::StaticClass()->GetClassPathName() }, TSet<FTopLevelAssetPath>(), DerivedClassPaths);
	DerivedClassPaths.Remove(verse::level_entity::StaticClass()->GetClassPathName());

	for (const FTopLevelAssetPath& ClassPath : DerivedClassPaths)
	{
		// The asset registry names the generated class, which is the prefab asset's name followed by "_C". Skeleton and
		// reinstanced classes have no asset of their own and drop out here.
		FString AssetName = ClassPath.GetAssetName().ToString();
		AssetName.RemoveFromEnd(TEXT("_C"));
		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(FTopLevelAssetPath(ClassPath.GetPackageName(), FName(*AssetName))));
		if (!AssetData.IsValid() || (AssetData.GetTagValueRef<uint32>(FBlueprintTags::ClassFlags) & (CLASS_Abstract | CLASS_Deprecated)))
		{
			continue;
		}
		if (!IsListed(AssetData))
		{
			continue;
		}

		FLevelPrefabEntry& Entry = Entries.AddDefaulted_GetRef();
		Entry.ClassPath = ClassPath;
		Entry.DisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(FName(*AssetName));
		Entry.Icon = FSlateIconFinder::FindIconForClass(FClassIconFinder::GetIconClassForAssetData(AssetData));
		Entry.AssetPath = AssetData.ToSoftObjectPath();
	}

	Entries.Sort([](const FLevelPrefabEntry& A, const FLevelPrefabEntry& B)
	{
		return A.DisplayName.CompareTo(B.DisplayName) < 0;
	});
	return Entries;
}

namespace UE::ReplaceLevelEntityMenuLocals
{
	using UE::SceneGraphEditorUIUtil::FLevelPrefabEntry;

	/** Lists the level prefabs that LevelEntity's level may reference, so the level entity can be replaced with them. */
	static TArray<FLevelPrefabEntry> GatherLevelPrefabs(TNotNull<const verse::level_entity*> LevelEntity)
	{
		using namespace UE::EntityEditor;

		const FAssetReferenceValidator AssetReferenceValidator = FAssetReferenceValidator::ForEntity(LevelEntity);
		return UE::SceneGraphEditorUIUtil::GatherLevelPrefabs([&AssetReferenceValidator](const FAssetData& PrefabAsset)
		{
			const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> PrefabAccess = AssetReferenceValidator.GetAssetAccess(PrefabAsset);
			return PrefabAccess.HasValue() && PrefabAccess.GetValue().IsAllowed();
		});
	}

	static TSubclassOf<verse::level_entity> LoadLevelPrefabClass(const FLevelPrefabEntry& Entry)
	{
		const UBlueprint* Blueprint = Cast<UBlueprint>(Entry.AssetPath.TryLoad());
		return Blueprint ? TSubclassOf<verse::level_entity>(Blueprint->GeneratedClass.Get()) : nullptr;
	}

	/** Fills the level entity's Replace With Prefab submenu. */
	static void FillReplaceLevelEntityMenu(UToolMenu* InMenu, TWeakObjectPtr<verse::level_entity> WeakLevelEntity)
	{
		verse::level_entity* LevelEntity = WeakLevelEntity.Get();
		if (!LevelEntity)
		{
			return;
		}

		FToolMenuSection& Section = InMenu->AddSection(NAME_None);

		const TArray<FLevelPrefabEntry> Entries = GatherLevelPrefabs(LevelEntity);
		if (Entries.IsEmpty())
		{
			Section.AddMenuEntry(
				NAME_None,
				LOCTEXT("ReplaceLevelEntity_Empty", "No level prefabs available"),
				LOCTEXT("ReplaceLevelEntity_EmptyTooltip", "Create a Level Prefab asset to replace the level entity with."),
				FSlateIcon(),
				FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
			return;
		}

		const FTopLevelAssetPath CurrentClassPath = LevelEntity->GetClass()->GetClassPathName();
		for (const FLevelPrefabEntry& Entry : Entries)
		{
			const bool bIsCurrentClass = Entry.ClassPath == CurrentClassPath;
			// Named by the full class path: a section keeps one entry per name, and prefabs in different folders can share a name.
			Section.AddMenuEntry(
				FName(*Entry.ClassPath.ToString()),
				Entry.DisplayName,
				bIsCurrentClass
					? FText::Format(LOCTEXT("ReplaceLevelEntity_EntryTooltipCurrent", "The level entity is already an instance of {0}."), Entry.DisplayName)
					: FText::Format(LOCTEXT("ReplaceLevelEntity_EntryTooltip", "Replace the level entity with a new instance of {0}, keeping the entities added to the level."), Entry.DisplayName),
				Entry.Icon,
				FUIAction(
					FExecuteAction::CreateLambda([WeakLevelEntity, Entry]()
					{
						verse::level_entity* LevelEntityToReplace = WeakLevelEntity.Get();
						ULevel* Level = LevelEntityToReplace ? LevelEntityToReplace->GetLevel() : nullptr;
						const TSubclassOf<verse::level_entity> NewClass = LoadLevelPrefabClass(Entry);
						if (Level && NewClass)
						{
							UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, NewClass);
						}
					}),
					FCanExecuteAction::CreateLambda([bIsCurrentClass]() { return !bIsCurrentClass; }),
					FIsActionChecked::CreateLambda([bIsCurrentClass]() { return bIsCurrentClass; })),
				EUserInterfaceActionType::RadioButton,
				*FString::Printf(TEXT("EntityContextMenu_ReplaceLevelEntity:%s"), *Entry.ClassPath.ToString()));
		}
	}
}

void UE::SceneGraphEditorUIUtil::AddReplaceLevelEntityMenuEntries(FToolMenuSection& InSection, TNotNull<verse::level_entity*> LevelEntity)
{
	using namespace UE::ReplaceLevelEntityMenuLocals;

	if (!UE::LevelEntityStatics::bAllowLevelEntityPrefabs)
	{
		return;
	}

	ULevel* Level = LevelEntity->GetLevel();
	if (!Level)
	{
		return;
	}

	FText Reason;
	if (!UE::SceneGraphEditorUtil::CanReplaceLevelEntity(Level, &Reason))
	{
		InSection.AddMenuEntry(
			"ReplaceLevelEntityMenu",
			LOCTEXT("ReplaceLevelEntityMenu_Title", "Replace With Prefab"),
			Reason,
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })),
			EUserInterfaceActionType::Button,
			TEXT("EntityContextMenu_ReplaceLevelEntity"));
		return;
	}

	const TWeakObjectPtr<verse::level_entity> WeakLevelEntity(LevelEntity);

	InSection.AddSubMenu(
		"ReplaceLevelEntityMenu",
		LOCTEXT("ReplaceLevelEntityMenu_Title", "Replace With Prefab"),
		LOCTEXT("ReplaceLevelEntityMenu_Tooltip", "Replace the level entity with a new instance of a level prefab, keeping the entities added to the level."),
		FNewToolMenuDelegate::CreateStatic(&FillReplaceLevelEntityMenu, WeakLevelEntity),
		false, // bInOpenSubMenuOnClick
		FSlateIcon(),
		true, // bShouldCloseWindowAfterMenuSelection
		TEXT("EntityContextMenu_ReplaceLevelEntity"));

	if (LevelEntity->GetClass() != verse::level_entity::StaticClass())
	{
		InSection.AddMenuEntry(
			"ResetLevelEntity",
			LOCTEXT("ResetLevelEntity_Title", "Reset to Default Level Entity"),
			LOCTEXT("ResetLevelEntity_Tooltip", "Replace the level entity with a plain one, keeping the entities added to the level."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([WeakLevelEntity]()
			{
				verse::level_entity* LevelEntityToReset = WeakLevelEntity.Get();
				if (ULevel* Level = LevelEntityToReset ? LevelEntityToReset->GetLevel() : nullptr)
				{
					UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				}
			})),
			EUserInterfaceActionType::Button,
			TEXT("EntityContextMenu_ResetLevelEntity"));
	}
}

#undef LOCTEXT_NAMESPACE
