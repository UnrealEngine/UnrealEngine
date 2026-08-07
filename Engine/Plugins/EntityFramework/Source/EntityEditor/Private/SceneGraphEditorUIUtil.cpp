// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphEditorUIUtil.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Columns/EntityIdentificationColumns.h" // FLevelEntityTag
#include "Context/TedsPickerContextUtil.h" // SObjectReferenceContextView
#include "DataStorage/Features.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor.h" // GEditor
#include "Elements/Columns/TypedElementCompatibilityColumns.h" // FTypedElementWorldColumn
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Entity.h"
#include "EntityEditorModule.h"
#include "EntityTypedElementSupport.h"
#include "EntityTypeRegistry.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "IVerseAccessSpecifierProvider.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SVerseClassCombo.h"
#include "Styling/SlateIconFinder.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TransformEntityComponent.h"
#include "Algo/AnyOf.h"
#include "ScopedTransaction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SEverythingPicker.h"
#include "EntityNameHelpers.h"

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
	void FilterTopLevelEntities(TArrayView<const verse::entity*> Input, TArray<const verse::entity*>& Output)
	{
		if (Input.Num() <= 1)
		{
			Output = Input;
			return;
		}

		UE::SceneGraphEditorUIUtil::SplitByHasOwnerInList(Input, Input, /*HasOwnerInSet*/ nullptr, &Output, /*bIncludeSelfAsOwner*/ false);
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

void UE::SceneGraphEditorUIUtil::FillAddEntityMenu(UToolMenu* InMenu, verse::entity* OwningEntity,
	const TFunction<void(verse::entity* CreatedEntity)>& OnEntityCreated,
	UE::Editor::DataStorage::RowHandle EditingScopeRow)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphEditorUIUtil::FillAddEntityMenu);

	if(!OwningEntity)
	{
		return; // We need a parent entity
	}
	
	// Get the verse class list
	TArray<FVerseClassComboEntryPtr>* VerseClassList = nullptr;
	
	FEntityTypeRegistry& PrefabClassRegistry = FEntityTypeRegistry::Get();
	PrefabClassRegistry.SubscribeToVerseClassList(VerseClassList);

	using namespace UE::Editor::DataStorage;
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	RowHandle ScopeVerseRow = InvalidRowHandle;
	// Verse access path of the current editing scope, shown in the disabled tooltip
	FString ScopeVersePath;

	// Store the construct-access for each entry to be displayed later when building the menu
	struct FAddEntityEntry
	{
		FVerseClassComboEntryPtr ComboEntry;
		bool bCanConstruct = true;
	};

	TArray<FAddEntityEntry> FilteredVerseClassList;

	{
		TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = UE::SceneGraphEditorUtil::MakeEntityAssetReferenceFilter(TNotNull<const verse::entity*>(OwningEntity));

		FEntityEditorModule& EntityEditorModule = FModuleManager::GetModuleChecked<FEntityEditorModule>("EntityEditor");
		const bool bShouldFilterEpicInternalClasses = EntityEditorModule.ShouldFilterEpicInternalClasses();

		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

		if (Storage != nullptr && Compatibility != nullptr && EditingScopeRow != InvalidRowHandle)
		{
			// Query the scope based on the selected entity. This returns elevated scopes based on the entities relationship to the scope's root row
			const RowHandle OwningEntityRow = Compatibility->FindRowWithCompatibleObject(OwningEntity);
			ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, EditingScopeRow, OwningEntityRow);
			ScopeVersePath = UE::SceneGraphEditorUtil::ResolveEditingScopeVersePath(*Storage, EditingScopeRow, OwningEntityRow);
		}

		FilteredVerseClassList.Reserve(VerseClassList->Num());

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

			// Read access hides the type; construct access only disables it
			bool bCanConstruct = true;
			if (Storage != nullptr && ScopeVerseRow != InvalidRowHandle && VerseClass != nullptr)
			{
				if (!UE::SceneGraphEditorUtil::CanReadComponentClassFromScope(*Storage, ScopeVerseRow, VerseClass))
				{
					continue;
				}
				bCanConstruct = UE::SceneGraphEditorUtil::CanConstructClassFromScope(*Storage, ScopeVerseRow, VerseClass, EAccessResult::Full);
			}

			if (VerseClassComboEntry->IsIncludedInFilter() && AssetReferenceFilter.IsValid())
			{
				if (VerseClass != nullptr)
				{
					if (!AssetReferenceFilter->PassesFilter(FAssetData(VerseClass)))
					{
						continue;
					}
				}
				else
				{
					FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(VerseClassComboEntry->GetVerseClassPath());
					if (!AssetData.IsValid() || !AssetReferenceFilter->PassesFilter(AssetData))
					{
						continue;
					}
				}
			}

			FilteredVerseClassList.Add(FAddEntityEntry{VerseClassComboEntry, bCanConstruct});
		}
	}

	// Gather all the heading we need after we've removed entries from the list.
	TSet<FString> HeadingsNeeded;
	for (const FAddEntityEntry& FilteredEntry : FilteredVerseClassList)
	{
		if (FilteredEntry.ComboEntry->IsClass())
		{
			HeadingsNeeded.Add(FilteredEntry.ComboEntry->GetHeadingText());
		}
	}

	// Create the unnamed section first so headingless entries sort to the top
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
			
			// Find the section to add this to by looking up the heading text
			FToolMenuSection* CurrentSection = InMenu->FindSection(FName(Entry->GetHeadingText()));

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
						? FText::Format(LOCTEXT("Add_EntityTooltipNoConstructAccess", "An instance of {0} can't be constructed within the current Verse access path '{1}'."), DisplayName, FText::FromString(ScopeVersePath))
						: FText::Format(LOCTEXT("Add_EntityTooltip", "Create a new instance of {0}."), DisplayName),
				Icon,
				bHasCircularDependencies || !FilteredEntry.bCanConstruct
					? FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; }))
					: FUIAction(FExecuteAction::CreateLambda([Entry, OwningEntity, OnEntityCreated]()
					{
						GEditor->BeginTransaction(LOCTEXT("AddEntityTransactionName", "Add Entity"));
						const TSubclassOf<verse::entity>& EntityType = Entry->LoadVerseClass();
						const TSubclassOf<verse::entity> EntityClass = EntityType.Get() ? EntityType.Get() : verse::entity::StaticClass();
						FString EntityClassName = EntityClass->GetName();
						EntityClassName.RemoveFromEnd(TEXT("_C"));
						FName DuplicateIncrementedName = UE::EntityNameHelpers::MakeIncrementedEntityName(OwningEntity, EntityClassName);
						TNotNull<verse::entity*> NewEntity = UE::SceneGraphAPI::CreateEntity(OwningEntity, EntityType, DuplicateIncrementedName);
						UE::SceneGraphUtil::AddChildEntityComponents(NewEntity);
						if (OnEntityCreated)
						{
							OnEntityCreated(NewEntity);
						}
						GEditor->EndTransaction();
					})),
				EUserInterfaceActionType::Button,
				*FString::Printf(TEXT("EntityContextMenu_AddEntity:%s"), *Entry->GetFullClassName().ToString())
			);
		}
	}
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

void UE::SceneGraphEditorUIUtil::NotifyOfFailedExport(const TArrayView<const verse::entity*> InFailedEntities, const FText& InOperationName)
{
	using namespace SceneGraphEditorUIUtilLocals;

	if (InFailedEntities.IsEmpty())
	{
		return;
	}

	// Remove any child entities from the list because we only want to report the names of top level entities in the failure notification
	// Note: this wouldn't be needed everywhere, since we frequently normalize the selection to only include top level entities anyway,
	//  but we go ahead and do it unconditionally.
	TArray<const verse::entity*> FilteredFailedEntities;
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
	TArrayView<const TNotNull<verse::entity*>> SelectedEntities)
{
	if (SelectedEntities.IsEmpty())
	{
		return;
	}

	// Get copy of input for lambdas below. Seems unlikely that things would be GC'd while submenu is open, 
	//  but we'll be safe and use weak pointers
	TSharedRef<TArray<TWeakObjectPtr<verse::entity>>> WeakSelectedEntities = MakeShared<TArray<TWeakObjectPtr<verse::entity>>>();
	WeakSelectedEntities->Append(SelectedEntities);

	UWorld* TargetWorld = SelectedEntities[0]->GetWorld();

	InSection.AddSubMenu(
		"AttachToEntityMenu",
		LOCTEXT("AttachToEntityMenu_Title", "Attach To"),
		LOCTEXT("AttachToEntityMenu_Tooltip", "Attach the selected entities to another entity as children."),
		// The menu will use SEverythingPicker to show options
		FNewToolMenuDelegate::CreateLambda([WeakSelectedEntities, TargetWorld](UToolMenu* SubMenu)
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
					SNew(SObjectReferenceContextView)
					.QueryStack(FilterNode)
					.HierarchyHandle(Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
					.SearchingEnabled(true)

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

void UE::SceneGraphEditorUIUtil::SplitByHasOwnerInList(
	const TArrayView<const verse::entity*>& InputToSplit,
	const TArrayView<const verse::entity*>& ListToCheck,
	TArray<const verse::entity*>* OutHasOwnerInSet,
	TArray<const verse::entity*>* OutNoOwnerInSet,
	bool bIncludeSelfAsOwner)
{
	if (!OutHasOwnerInSet && !OutNoOwnerInSet)
	{
		// nothing to do
		return;
	}
	if (OutHasOwnerInSet)
	{
		OutHasOwnerInSet->Reset();
	}
	if (OutNoOwnerInSet)
	{
		OutNoOwnerInSet->Reset();
	}

	if (ListToCheck.IsEmpty())
	{
		if (OutNoOwnerInSet)
		{
			*OutNoOwnerInSet = InputToSplit;
		}
		return;
	}
	// If we're given the same list for both, we expect that we're looking for top-level elements,
	//  so we shouldn't be counting ourselves.
	if (InputToSplit.GetData() == ListToCheck.GetData() && InputToSplit.Num() == ListToCheck.Num()
		&& !ensure(!bIncludeSelfAsOwner))
	{
		// If we are counting ourselves with the same input for some reason, then everything is included
		if (OutHasOwnerInSet)
		{
			*OutHasOwnerInSet = InputToSplit;
		}
		return;
	}

	TSet<const verse::entity*> KnownIncluded;
	TSet<const verse::entity*> KnownExcluded;
	KnownIncluded.Append(ListToCheck);

	for (const verse::entity* Entity : InputToSplit)
	{
		if (!Entity)
		{
			continue;
		}

		bool bIncluded = false;
		TArray<const verse::entity*> TraversedEntities;
		// Shouldn't theoretically need this, and could use a set to detect loops if we were actually worried. But paranoid.
		int32 SanityCheckCount = 0, SanityCheckLimit = 5000;

		for (const verse::entity* CurrentEntity = bIncludeSelfAsOwner ? Entity : Entity->GetParentNative();
			CurrentEntity && ensure(SanityCheckCount++ <= SanityCheckLimit);
			CurrentEntity = CurrentEntity->GetParentNative())
		{
			if (KnownIncluded.Contains(CurrentEntity))
			{
				bIncluded = true;
				break;
			}
			else if (KnownExcluded.Contains(CurrentEntity))
			{
				break;
			}
			TraversedEntities.Add(CurrentEntity);
		}

		if (bIncluded)
		{
			KnownIncluded.Append(TraversedEntities);
			if (OutHasOwnerInSet)
			{
				OutHasOwnerInSet->Add(Entity);
			}
		}
		else
		{
			KnownExcluded.Append(TraversedEntities);
			if (OutNoOwnerInSet)
			{
				OutNoOwnerInSet->Add(Entity);
			}
		}
	}
}

void UE::SceneGraphEditorUIUtil::DeselectIncludingChildren(
	UTypedElementSelectionSet& SelectionSet,
	const TArrayView<const verse::entity*>& EntitiesIn,
	const FTypedElementSelectionOptions& SelectionOptions)
{
	if (EntitiesIn.IsEmpty())
	{
		return;
	}

	TArray<const verse::entity*> SelectedEntities;
	SelectionSet.ForEachSelectedObject<verse::entity>([&SelectedEntities](verse::entity* Entity)
	{
		SelectedEntities.Add(Entity);
		return true;
	});

	// These will be the entities in SelectedEntities that are either in EntitiesIn themselves,
	//  or have an ancestor there.
	TArray<const verse::entity*> EntitiesToDeselect;

	SplitByHasOwnerInList(SelectedEntities, EntitiesIn, &EntitiesToDeselect, /*OutNoOwnerInSet*/ nullptr, /*bIncludeSelfAsOwner*/ true);

	TArray<FTypedElementHandle> HandlesToDeselect;
	HandlesToDeselect.Reserve(EntitiesToDeselect.Num());
	for (const verse::entity* Entity : EntitiesToDeselect)
	{
		if (FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/ false))
		{
			HandlesToDeselect.Add(Handle);
		}
	}

	SelectionSet.DeselectElements(HandlesToDeselect, SelectionOptions);
}

#undef LOCTEXT_NAMESPACE
