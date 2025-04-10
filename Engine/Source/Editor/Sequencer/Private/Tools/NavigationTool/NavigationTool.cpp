// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTool.h"
#include "Algo/Reverse.h"
#include "BlueprintEditorSettings.h"
#include "Components/ActorComponent.h"
#include "Editor/Transactor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Misc/Optional.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/TrackRowModel.h"
#include "MVVM/ViewModels/ObjectBindingModel.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Customization/NavigationToolExtender.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolBuiltInFilter.h"
#include "Tools/NavigationTool/ItemActions/NavigationToolItemAction.h"
#include "Tools/NavigationTool/ItemProxies/NavigationToolItemProxyRegistry.h"
#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolTreeRoot.h"
#include "Tools/NavigationTool/NavigationToolEditorSelection.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Tools/NavigationTool/NavigationToolTab.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationTool"

namespace UE::Sequencer::NavigationTool
{

FNavigationTool::FNavigationTool(const TWeakPtr<ISequencer>& InWeakSequencer)
	: WeakSequencer(InWeakSequencer)
	, ToolTab(MakeShared<FNavigationToolTab>(*this))
	, RootItem(MakeShared<FNavigationToolTreeRoot>(*this))
{
}

void FNavigationTool::Init()
{
	// Register the default view. @TODO: This could/should probably be extendable and setup by the providers?
	constexpr int32 DefaultViewId = 0;
	const TSharedPtr<INavigationToolView> ToolView = RegisterToolView(DefaultViewId);
	check(ToolView.IsValid());

	LoadAllProviderStates();

	if (const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(WeakSequencer.Pin()))
	{
		Sequencer->OnChannelChanged().AddSPLambda(this, [this](const FMovieSceneChannelMetaData*, UMovieSceneSection*)
			{
				OnTreeViewChanged();
			});
		Sequencer->OnMovieSceneBindingsChanged().AddSPLambda(this, [this]()
			{
				OnTreeViewChanged();
			});
		Sequencer->OnMovieSceneBindingsPasted().AddSPLambda(this, [this](const TArray<FMovieSceneBinding>&)
			{
				OnTreeViewChanged();
			});
		Sequencer->OnMovieSceneDataChanged().AddSPLambda(this, [this](const EMovieSceneDataChangeType)
			{
				OnTreeViewChanged();
			});
		Sequencer->OnTreeViewChanged().AddSP(this, &FNavigationTool::OnTreeViewChanged);
		Sequencer->OnEndScrubbingEvent().AddSP(this, &FNavigationTool::OnTreeViewChanged);
		Sequencer->OnCloseEvent().AddSPLambda(this, [this](const TSharedRef<ISequencer> InSequencer)
			{
				if (InSequencer == WeakSequencer.Pin())
				{
					Shutdown();
				}
			});
		Sequencer->GetSelection().Outliner.OnChanged.AddSP(this, &FNavigationTool::OnSequencerOutlinerSelectionChanged);
		Sequencer->GetSelection().TrackArea.OnChanged.AddSP(this, &FNavigationTool::OnSequencerTrackAreaSelectionChanged);
	}

	// Listen to object replacement changes
	FCoreUObjectDelegates::OnObjectsReplaced.AddSP(this, &FNavigationTool::OnObjectsReplaced);
	FEditorDelegates::OnEditorActorReplaced.AddSP(this, &FNavigationTool::OnActorReplaced);

	FNavigationToolExtender::OnProvidersChanged().AddSP(this, &FNavigationTool::OnProvidersChanged);

	// ToolTab uses the most recent tool view as content, so must call after view registration
	ToolTab->Init();

	if (GEditor)
	{
		GEditor->RegisterForUndo(this);
	}
}

void FNavigationTool::Shutdown()
{
	SaveAllProviderStates();

	if (const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(WeakSequencer.Pin()))
	{
		Sequencer->OnChannelChanged().RemoveAll(this);
		Sequencer->OnMovieSceneBindingsChanged().RemoveAll(this);
		Sequencer->OnMovieSceneBindingsPasted().RemoveAll(this);
		Sequencer->OnMovieSceneDataChanged().RemoveAll(this);
		Sequencer->OnTreeViewChanged().RemoveAll(this);
		Sequencer->OnEndScrubbingEvent().RemoveAll(this);
		Sequencer->OnCloseEvent().RemoveAll(this);
		Sequencer->GetSelection().Outliner.OnChanged.RemoveAll(this);
		Sequencer->GetSelection().TrackArea.OnChanged.RemoveAll(this);
	}

	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FEditorDelegates::OnEditorActorReplaced.RemoveAll(this);

	FNavigationToolExtender::OnProvidersChanged().RemoveAll(this);

	ToolTab->Shutdown();

	if (GEditor)
	{
		GEditor->UnregisterForUndo(this);
	}
}

void FNavigationTool::ForEachProvider(const TFunction<bool(const TSharedRef<FNavigationToolProvider>& InToolProvider)>& InPredicate)
{
	FNavigationToolExtender::ForEachToolProvider(*this, InPredicate);
}

void FNavigationTool::LoadAllProviderStates(const bool bInRefreshTool)
{
	GlobalFilters.Reset();

	ForEachProvider([this](const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			LoadProviderState(InProvider);
			return true;
		});

	if (bInRefreshTool)
	{
		Refresh();
	}
}

void FNavigationTool::SaveAllProviderStates()
{
	ForEachProvider([this](const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			SaveProviderState(InProvider);
			return true;
		});
}

void FNavigationTool::OnProvidersChanged(const TSharedRef<INavigationTool>& InTool
	, const TSharedRef<FNavigationToolProvider>& InProvider
	, const ENavigationToolProvidersChangeType InChangeType)
{
	if (&InTool.Get() != this)
	{
		return;
	}

	LoadAllProviderStates(false);

	if (InChangeType == ENavigationToolProvidersChangeType::Add)
	{
		const UNavigationToolSettings* const ToolSettings = GetDefault<UNavigationToolSettings>();
		if (ensure(IsValid(ToolSettings)))
		{
			//LoadProviderState(InProvider);

			ForEachToolView([&InProvider](const TSharedPtr<FNavigationToolView>& InToolView)
				{
					//InToolView->LoadViewState(InProvider);

					InToolView->CreateColumns(InProvider);
					InToolView->CreateDefaultColumnViews(InProvider);
				});

			// We apply default views *after* all columns have been created for all providers
			if (ToolSettings->ShouldApplyDefaultColumnView())
			{
				ForEachToolView([&InProvider](const TSharedPtr<FNavigationToolView>& InToolView)
					{
						InToolView->ApplyCustomColumnView(InProvider->GetDefaultColumnView());
					});
			}
		}
	}
	else if (InChangeType == ENavigationToolProvidersChangeType::Remove)
	{
		// Remove extended column views
		UNavigationToolSettings* const ToolSettings = GetMutableDefault<UNavigationToolSettings>();
		if (ensure(IsValid(ToolSettings)))
		{
			TSet<FNavigationToolColumnView>& CustomColumnViews = ToolSettings->GetCustomColumnViews();

			for (const FName ColumnViewName : InProvider->GetExtendedColumnViewNames())
			{
				CustomColumnViews.Remove(ColumnViewName);
			}

			ToolSettings->SaveConfig();
		}
	}

	Refresh();
}

USequencerSettings* FNavigationTool::GetSequencerSettings() const
{
	if (const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin())
	{
		return Sequencer->GetSequencerSettings();
	}
	return nullptr;
}

bool FNavigationTool::CanProcessSequenceSpawn(UMovieSceneSequence* const InSequence) const
{
	return true;
}

TSharedPtr<FUICommandList> FNavigationTool::GetBaseCommandList() const
{
	return WeakBaseCommandList.Pin();
}

TArray<FName> FNavigationTool::GetRegisteredItemProxyTypeNames() const
{
	TArray<FName> OutItemProxyTypeNames;
	{
		// Get Tool-registered Item Types first
		TSet<FName> NameSet;
		ItemProxyRegistry.GetRegisteredItemProxyTypeNames(NameSet);

		// Get the Module-registered Item Types second
		TSet<FName> ModuleNameSet;
		FNavigationToolExtender::GetItemProxyRegistry().GetRegisteredItemProxyTypeNames(ModuleNameSet);
		NameSet.Append(ModuleNameSet);

		OutItemProxyTypeNames = NameSet.Array();
	}

	OutItemProxyTypeNames.Sort(FNameLexicalLess());

	return OutItemProxyTypeNames;
}

void FNavigationTool::GetItemProxiesForItem(const FNavigationToolItemPtr& InItem, TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies)
{
	// No Item Proxy support for Root
	if (!InItem.IsValid() || InItem == RootItem)
	{
		return;
	}

	InItem->GetItemProxies(OutItemProxies);

	ForEachProvider([this, &InItem, &OutItemProxies]
		(const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			InProvider->OnExtendItemProxiesForItem(*this, InItem, OutItemProxies);
			return true;
		});

	// Clean up any invalid Item Proxy
	OutItemProxies.RemoveAll([](const TSharedPtr<FNavigationToolItemProxy>& InItemProxy) { return !InItemProxy.IsValid(); });

	// Sort Proxies by their Priority
	OutItemProxies.Sort([](const TSharedPtr<FNavigationToolItemProxy>& InItemProxyA, const TSharedPtr<FNavigationToolItemProxy>& InItemProxyB)
		{
			return InItemProxyA->GetPriority() > InItemProxyB->GetPriority();
		});
}

INavigationToolItemProxyFactory* FNavigationTool::GetItemProxyFactory(const FName InItemProxyTypeName) const
{
	// First look for the Registry in Navigation Tool
	if (INavigationToolItemProxyFactory* const Factory = ItemProxyRegistry.GetItemProxyFactory(InItemProxyTypeName))
	{
		return Factory;
	}

	// Fallback to finding the Factory in the Module if the Navigation Tool did not find it
	return FNavigationToolExtender::GetItemProxyRegistry().GetItemProxyFactory(InItemProxyTypeName);
}

bool FNavigationTool::IsToolLocked() const
{
	bool bOutShouldLock = false;

	FNavigationTool& SharedThisRef = const_cast<FNavigationTool&>(*this);

	FNavigationToolExtender::ForEachToolProvider(SharedThisRef, [&bOutShouldLock]
		(const TSharedRef<FNavigationToolProvider>& InToolProvider)
		{
			if (InToolProvider->ShouldLockTool())
			{
				bOutShouldLock = true;
				return false; // No need to continue processing tool providers
			}
			return true;
		});

	return bOutShouldLock;
}

void FNavigationTool::HandleUndoRedoTransaction(const FTransaction* const InTransaction, const bool bInIsUndo)
{
	RequestRefresh();
}

TSharedPtr<ISequencer> FNavigationTool::GetSequencer() const
{
	return WeakSequencer.Pin();
}

void FNavigationTool::SetBaseCommandList(const TSharedPtr<FUICommandList>& InBaseCommandList)
{
	WeakBaseCommandList = InBaseCommandList;
}

void FNavigationTool::SaveProviderState(const TSharedRef<FNavigationToolProvider>& InProvider)
{
	SaveSerializedTree(/*bInResetTree*/true);

	/*ForEachToolView([&InProvider](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			InToolView->SaveViewState(InProvider);
		});*/

	if (FNavigationToolSaveState* const SaveState = InProvider->GetSaveState(*this))
	{
		// Remove any saved item colors that can no longer be found
		TArray<FString> ItemIds;
		SaveState->ItemColorMap.GetKeys(ItemIds);
		for (const FString& ItemId : ItemIds)
		{
			if (!FindItem(ItemId).IsValid())
			{
				SaveState->ItemColorMap.Remove(ItemId);
			}
		}
	}

	InProvider->UpdateItemIdContexts(*this);
}

void FNavigationTool::LoadProviderState(const TSharedRef<FNavigationToolProvider>& InProvider)
{
	const UNavigationToolSettings* const ToolSettings = GetDefault<UNavigationToolSettings>();
	if (!ensure(IsValid(ToolSettings)))
	{
		return;
	}

	InProvider->UpdateItemIdContexts(*this);
	
	if (FNavigationToolSaveState* const SaveState = InProvider->GetSaveState(*this))
	{
		LoadSerializedTree(RootItem, &SaveState->SerializedTree);
	}

	ForEachToolView([&InProvider](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			InToolView->LoadViewState(InProvider);
		});

	// Extend built in filters, make sure to not add any duplicates
	TArray<FNavigationToolBuiltInFilterParams> NewGlobalFilterParams;
	InProvider->OnExtendBuiltInFilters(NewGlobalFilterParams);

	auto DoesGlobalFilterExist = [this](const FName InFilterId)
	{
		for (const TSharedPtr<FNavigationToolBuiltInFilter>& GlobalFilter : GlobalFilters)
		{
			if (GlobalFilter->GetName().Equals(InFilterId.ToString()))
			{
				return true;
			}
		}
		return false;
	};

	for (const FNavigationToolBuiltInFilterParams& NewFilterParams : NewGlobalFilterParams)
	{
		if (!DoesGlobalFilterExist(NewFilterParams.GetFilterId()))
		{
			const TSharedPtr<FNavigationToolBuiltInFilter> NewFilter = MakeShared<FNavigationToolBuiltInFilter>(NewFilterParams);

			const TSet<FName>& EnabledBuiltInFilters = ToolSettings->GetEnabledBuiltInFilters();
			if (!NewFilterParams.IsEnabledByDefault()
				&& !EnabledBuiltInFilters.Contains(NewFilterParams.GetFilterId()))
			{
				NewFilter->SetActive(false);
			}

			GlobalFilters.Add(NewFilter);
		}
	}
}

void FNavigationTool::LoadSerializedTree(const FNavigationToolItemPtr& InParentItem
	, FNavigationToolSerializedTree* const InSerializedTree)
{
	TArray<FNavigationToolItemPtr>& Children = InParentItem->GetChildrenMutable();
	
	TArray<FNavigationToolItemPtr> Sortable;
	TArray<FNavigationToolItemPtr> Unsortable;
	SplitSortableAndUnsortableItems(Children, Sortable, Unsortable);

	// If Scene Tree is valid, Item Sorting should be empty as this function only takes a valid Scene Tree if
	// loaded version supports Scene Trees (i.e. when Item Sorting stops being loaded in)
	if (InSerializedTree)
	{
		Sortable.Sort([InSerializedTree](const FNavigationToolItemPtr& InA, const FNavigationToolItemPtr& InB)
			{
				const FNavigationToolSerializedTreeNode* const NodeA = InSerializedTree->FindTreeNode(MakeSerializedItemFromToolItem(InA));
				const FNavigationToolSerializedTreeNode* const NodeB = InSerializedTree->FindTreeNode(MakeSerializedItemFromToolItem(InB));
				return FNavigationToolSerializedTree::CompareTreeItemOrder(NodeA, NodeB);
			});
	}

	Children = MoveTemp(Unsortable);
	Children.Append(MoveTemp(Sortable));

	for (FNavigationToolItemPtr& Child : Children)
	{
		LoadSerializedTree(Child, InSerializedTree);
	}
}

void FNavigationTool::SaveSerializedTree(const bool bInResetTree)
{
	ForEachProvider([this, bInResetTree](const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			FNavigationToolSaveState* const SaveState = InProvider->GetSaveState(*this);
			if (!SaveState)
			{
				return true;
			}

			if (bInResetTree)
			{
				SaveState->SerializedTree.Reset();
			}

			SaveSerializedTreeRecursive(RootItem, SaveState->SerializedTree);
			return true;
		});
}

void FNavigationTool::SaveSerializedTreeRecursive(const FNavigationToolItemPtr& InParentItem
	, FNavigationToolSerializedTree& InSerializedTree)
{
	const TArray<FNavigationToolItemPtr>& Children = InParentItem->GetChildren();

	const FNavigationToolSerializedItem ParentSceneItem = MakeSerializedItemFromToolItem(InParentItem);

	for (int32 Index = 0; Index < Children.Num(); ++Index)
	{
		if (const FNavigationToolItemPtr& ChildItem = Children[Index])
		{
			if (ChildItem->ShouldSort())
			{
				const FNavigationToolSerializedItem SceneItem = MakeSerializedItemFromToolItem(ChildItem);
				if (SceneItem.IsValid())
				{
					InSerializedTree.GetOrAddTreeNode(SceneItem, ParentSceneItem);
				}
			}
			SaveSerializedTreeRecursive(ChildItem, InSerializedTree);
		}
	}
}

TSharedPtr<INavigationToolView> FNavigationTool::RegisterToolView(const int32 InToolViewId)
{
	const TSharedPtr<FNavigationToolView> ToolView = FNavigationToolView::CreateInstance(InToolViewId
		, SharedThis(this)
		, GetBaseCommandList());
	ToolViews.Add(InToolViewId, ToolView);

	ForEachProvider([this, &ToolView](const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			ToolView->LoadViewState(InProvider);

			ToolView->CreateColumns(InProvider);
			ToolView->CreateDefaultColumnViews(InProvider);

			return true;
		});

	return ToolView;
}

TSharedPtr<INavigationToolView> FNavigationTool::GetToolView(const int32 InToolViewId) const
{
	if (const TSharedPtr<FNavigationToolView>* const FoundToolView = ToolViews.Find(InToolViewId))
	{
		return *FoundToolView;
	}
	return nullptr;
}

bool FNavigationTool::IsObjectAllowedInTool(const UObject* const InObject) const
{
	const AActor* const Actor = Cast<AActor>(InObject);
	if (IsValid(Actor))
	{
		// Do not show Actors that aren't editable or not meant to be listed in Navigation Tool
		if (!Actor->IsEditable())
		{
			return false;
		}

		return true;
	}

	const UActorComponent* const ActorComponent = Cast<UActorComponent>(InObject);
	if (IsValid(ActorComponent))
	{
		const bool bHideConstructionScriptComponents = GetDefault<UBlueprintEditorSettings>()->bHideConstructionScriptComponentsInDetailsView;
		return !ActorComponent->IsVisualizationComponent()
			&& (ActorComponent->CreationMethod != EComponentCreationMethod::UserConstructionScript || !bHideConstructionScriptComponents)
			&& (ActorComponent->CreationMethod != EComponentCreationMethod::Native ||
				FComponentEditorUtils::GetPropertyForEditableNativeComponent(ActorComponent));
	}

	return false;
}

void FNavigationTool::RegisterItem(const FNavigationToolItemPtr& InItem)
{
	if (!InItem.IsValid())
	{
		return;
	}

	const FNavigationToolItemId ItemId = InItem->GetItemId();
	const FNavigationToolItemPtr ExistingItem = FindItem(ItemId);

	// if there's no existing item or the existing item does not match its new replacement,
	// then call OnItemRegistered and Refresh Navigation Tool
	if (!ExistingItem.IsValid() || ExistingItem != InItem)
	{
		InItem->OnItemRegistered();

		AddItem(InItem);

		RequestRefresh();
	}
}

void FNavigationTool::UnregisterItem(const FNavigationToolItemId& InItemId)
{
	const FNavigationToolItemPtr FoundItem = FindItem(InItemId);
	if (!FoundItem.IsValid())
	{
		return;
	}

	FoundItem->OnItemUnregistered();

	RemoveItem(InItemId);

	RequestRefresh();
}

void FNavigationTool::RequestRefresh()
{
	bRefreshRequested = true;
}

void FNavigationTool::Refresh()
{
	TGuardValue RefreshGuard(bRefreshing, true);
	bRefreshRequested = false;

	// Flush Pending Actions
	{
		// Make a Transaction if there's a Pending Action Requesting it
		TUniquePtr<FScopedTransaction> Transaction;

		if (!GIsTransacting)
		{
			const bool bShouldTransact = PendingActions.ContainsByPredicate(
				[](const TSharedPtr<INavigationToolAction>& InAction)
				{
					return InAction.IsValid() && InAction->ShouldTransact();
				});

			if (bShouldTransact)
			{
				Transaction = MakeUnique<FScopedTransaction>(LOCTEXT("NavigationToolItemAction", "Navigation Tool Item Action"));
			}
		}

		// Execute Pending Actions
		for (const TSharedPtr<INavigationToolAction>& Action : PendingActions)
		{
			if (Action.IsValid())
			{
				Action->Execute(*this);
			}
		}

		PendingActions.Empty();
	}

	// Save the Current Item ordering before Refreshing Children
	// Do not reset tree just yet as there might be actors that still need to be discovered on the next pass
	// This is done to save the items added from the Queued Actions and be considered when adding new items from Discovery
	SaveSerializedTree(/*bInResetTree*/false);

	// Refresh each item's children. This also Updates each Child's parent var
	ForEachItem([](const FNavigationToolItemPtr& InItem)
		{
			InItem->RefreshChildren();
		});

	RootItem->RefreshChildren();

	ForEachToolView([](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			InToolView->Refresh();
		});

	// Save so that the Tree is updated to the latest Navigation Tool State
	SaveSerializedTree(/*bInResetTree*/false);
}

TSharedRef<FNavigationToolItem> FNavigationTool::GetTreeRoot() const
{
	return RootItem;
}

FNavigationToolItemPtr FNavigationTool::FindItem(const FNavigationToolItemId& InItemId) const
{
	if (bIteratingItemMap)
	{
		if (const FNavigationToolItemPtr* const FoundItem = ItemsPendingAdd.Find(InItemId))
		{
			return *FoundItem;
		}
	}

	if (const FNavigationToolItemPtr* const FoundItem = ItemMap.Find(InItemId))
	{
		return *FoundItem;
	}

	return nullptr;
}

TArray<FNavigationToolItemPtr> FNavigationTool::TryFindItems(const FViewModelPtr& InViewModel) const
{
	if (const TViewModelPtr<FTrackModel> TrackModel = InViewModel.ImplicitCast())
	{
		return FindItemsFromMovieSceneObject(TrackModel->GetTrack());
	}

	if (const TViewModelPtr<FTrackRowModel> TrackRowModel = InViewModel.ImplicitCast())
	{
		return FindItemsFromMovieSceneObject(TrackRowModel->GetTrack());
	}

	if (const TViewModelPtr<FObjectBindingModel> ObjectBindingModel = InViewModel.ImplicitCast())
	{
		return FindItemsFromObjectGuid(ObjectBindingModel->GetObjectGuid());
	}

	if (const TViewModelPtr<FSectionModel> SectionModel = InViewModel.ImplicitCast())
	{
		UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(SectionModel->GetSection());
		if (IsValid(SubSection))
		{
			return FindItemsFromMovieSceneObject(SubSection->GetSequence());
		}
	}

	return {};
}

void FNavigationTool::SetIgnoreNotify(const ENavigationToolIgnoreNotifyFlags InFlag, const bool bInIgnore)
{
	if (bInIgnore)
	{
		EnumAddFlags(IgnoreNotifyFlags, InFlag);
	}
	else
	{
		EnumRemoveFlags(IgnoreNotifyFlags, InFlag);
	}
}

void FNavigationTool::PostUndo(const bool bInSuccess)
{
	if (bInSuccess)
	{
		const int32 QueueIndex = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
		const FTransaction* Transaction = GEditor->Trans->GetTransaction(QueueIndex);
		HandleUndoRedoTransaction(Transaction, true);
	}
}

void FNavigationTool::PostRedo(const bool bInSuccess)
{
	if (bInSuccess)
	{
		const int32 QueueIndex = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
		const FTransaction* Transaction = GEditor->Trans->GetTransaction(QueueIndex);
		HandleUndoRedoTransaction(Transaction, false);
	}
}

TStatId FNavigationTool::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FNavigationTool, STATGROUP_Tickables);
}

void FNavigationTool::Tick(const float InDeltaTime)
{
	if (NeedsRefresh())
	{
		Refresh();
	}

	if (bToolDirty)
	{
		bToolDirty = false;
	}

	// Select Objects Pending Selection
	if (ObjectsLastSelected.IsValid())
	{
		TArray<FNavigationToolItemPtr> ItemsToSelect;

		if (ObjectsLastSelected->Num() > 0)
		{
			ItemsToSelect.Reserve(ObjectsLastSelected->Num());
			for (TWeakObjectPtr<UObject> Object : *ObjectsLastSelected)
			{
				if (Object.IsValid())
				{
					ItemsToSelect = FindItemsFromMovieSceneObject(Object.Get());
				}
			}
		}

		// Only Scroll Into View, don't signal selection since we just come from the selection notify itself
		SelectItems(ItemsToSelect, ENavigationToolItemSelectionFlags::ScrollIntoView);
		ObjectsLastSelected.Reset();
	}

	ForEachToolView([InDeltaTime](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			InToolView->Tick(InDeltaTime);
		});
}

void FNavigationTool::DeleteItems(TArray<FNavigationToolItemPtr> InItems)
{
	SortItems(InItems);

	for (TArray<FNavigationToolItemPtr>::TIterator It(InItems); It; ++It)
	{
		FNavigationToolItemPtr Item = *It;

		if (!Item.IsValid() || !Item->CanDelete())
		{
			It.RemoveCurrent();
		}
	}

	if (InItems.IsEmpty())
	{
		return;
	}

	FScopedTransaction DeleteTransaction(LOCTEXT("NavigationToolItemDeleteAction", "Navigation Tool Delete Item(s)"), !GIsTransacting);

	bool bRequestRefresh = false;
	for (FNavigationToolItemPtr& Item : InItems)
	{
		if (Item && Item->Delete())
		{
			bRequestRefresh = true;
		}
	}

	if (bRequestRefresh)
	{
		RequestRefresh();
	}
}

void FNavigationTool::UnregisterToolView(const int32 InToolViewId)
{
	ToolViews.Remove(InToolViewId);
}

void FNavigationTool::UpdateRecentToolViews(const int32 InToolViewId)
{
	RecentToolViews.Remove(InToolViewId);
	RecentToolViews.Add(InToolViewId);
}

TSharedPtr<INavigationToolView> FNavigationTool::GetMostRecentToolView() const
{
	for (int32 Index = RecentToolViews.Num() - 1; Index >= 0; --Index)
	{
		if (const TSharedPtr<INavigationToolView> ToolView = GetToolView(RecentToolViews[Index]))
		{
			return StaticCastSharedPtr<FNavigationToolView>(ToolView);
		}
	}
	return nullptr;
}

void FNavigationTool::ForEachToolView(const TFunction<void(const TSharedPtr<FNavigationToolView>& InToolView)>& InPredicate) const
{
	FNavigationTool* const MutableThis = const_cast<FNavigationTool*>(this);
	for (TMap<int32, TSharedPtr<FNavigationToolView>>::TIterator Iter(MutableThis->ToolViews); Iter; ++Iter)
	{
		const TSharedPtr<FNavigationToolView>& ToolView = Iter.Value();
		if (ToolView.IsValid())
		{
			InPredicate(ToolView);
		}
		else
		{
			Iter.RemoveCurrent();
		}
	}
}

void FNavigationTool::EnqueueItemActions(TArray<TSharedPtr<INavigationToolAction>>&& InItemActions) noexcept
{
	PendingActions.Append(MoveTemp(InItemActions));
}

int32 FNavigationTool::GetPendingItemActionCount() const
{
	return PendingActions.Num();
}

bool FNavigationTool::NeedsRefresh() const
{
	if (bRefreshing)
	{
		return false;
	}

	if (bRefreshRequested || PendingActions.Num() > 0)
	{
		return true;
	}

	return false;
}

TOptional<FColor> FNavigationTool::FindItemColor(const FNavigationToolItemPtr& InItem, bool bRecurseParent) const
{
	if (!InItem.IsValid())
	{
		return TOptional<FColor>();
	}

	const TSharedPtr<INavigationToolProvider> Provider = InItem->GetProvider();
	if (!Provider.IsValid())
	{
		return TOptional<FColor>();
	}

	FNavigationToolSaveState* const SaveState = Provider->GetSaveState(*this);
	if (!SaveState)
	{
		return TOptional<FColor>();
	}

	if (const FColor* const FoundColor = SaveState->ItemColorMap.Find(InItem->GetItemId().GetStringId()))
	{
		return *FoundColor;
	}

	//If no Item Coloring Mapping was found for the Specific Item, then try find the Item Color of the Parent
	if (bRecurseParent)
	{
		return FindItemColor(InItem->GetParent(), bRecurseParent);
	}

	return TOptional<FColor>();
}

void FNavigationTool::SetItemColor(const FNavigationToolItemPtr& InItem, const FColor& InColor)
{
	if (!InItem.IsValid())
	{
		return;
	}

	const TSharedPtr<INavigationToolProvider> Provider = InItem->GetProvider();
	if (!Provider.IsValid())
	{
		return;
	}

	FNavigationToolSaveState* const SaveState = Provider->GetSaveState(*this);
	if (!SaveState)
	{
		return;
	}

	bool bShouldChangeItemColor = true;

	const TOptional<FColor> InheritedColor = FindItemColor(InItem, true);
	const bool bHasInheritedColor = InheritedColor.IsSet();

	if (bHasInheritedColor)
	{
		//Make sure the Inherited Color is different than the Color we're trying to Set.
		bShouldChangeItemColor = InheritedColor != InColor;
	}

	if (bShouldChangeItemColor)
	{
		const TOptional<FColor> ParentInheritedColor = FindItemColor(InItem->GetParent(), true);

		//First check if the Color to Set matches the one inherited from the Parent
		if (ParentInheritedColor.IsSet() && ParentInheritedColor == InColor)
		{
			//If it matches, remove this Item from the map as we will inherit from parent
			SaveState->ItemColorMap.Remove(InItem->GetItemId().GetStringId());
		}
		else
		{
			SaveState->ItemColorMap.Add(InItem->GetItemId().GetStringId(), InColor);
		}

		//Recurse Children to Remove their Mapping if same color with parent
		TArray<FNavigationToolItemPtr> RemainingChildren = InItem->GetChildren();
		while (RemainingChildren.Num() > 0)
		{
			const FNavigationToolItemPtr Child = RemainingChildren.Pop();
			if (Child.IsValid())
			{
				const TOptional<FColor> ChildColor = FindItemColor(Child, false);
				if (ChildColor.IsSet() && ChildColor == InColor)
				{
					RemoveItemColor(Child);

					//Only check Grand Children if Child had same Color.
					//Allow the situation where Parent is ColorA, Child is ColorB and GrandChild is ColorA.
					RemainingChildren.Append(Child->GetChildren());
				}
			}
		}
		SetToolModified();
	}
}

void FNavigationTool::RemoveItemColor(const FNavigationToolItemPtr& InItem)
{
	if (!InItem.IsValid())
	{
		return;
	}

	const TSharedPtr<INavigationToolProvider> Provider = InItem->GetProvider();
	if (!Provider.IsValid())
	{
		return;
	}

	FNavigationToolSaveState* const SaveState = Provider->GetSaveState(*this);
	if (!SaveState)
	{
		return;
	}

	const bool bRemoved = SaveState->ItemColorMap.Remove(InItem->GetItemId().GetStringId()) > 0;
	if (bRemoved)
	{
		SetToolModified();
	}
}

void FNavigationTool::NotifyItemIdChanged(const FNavigationToolItemId& OldId, const FNavigationToolItemPtr& InItem)
{
	const FNavigationToolItemId NewId = InItem->GetItemId();
	if (OldId == NewId)
	{
		return;
	}

	const FNavigationToolItemPtr FoundItem = FindItem(OldId);
	if (FoundItem.IsValid() && FoundItem == InItem)
	{
		AddItem(InItem);
		RemoveItem(OldId);
		SetToolModified();
	}
}

void FNavigationTool::NotifyToolItemRenamed(const FNavigationToolItemPtr& InItem)
{
	ForEachProvider([&InItem](const TSharedRef<FNavigationToolProvider>& InProvider)
		{
			InProvider->NotifyToolItemRenamed(InItem);
			return true;
		});
}

void FNavigationTool::NotifyToolItemDeleted(const FNavigationToolItemPtr& InItem)
{
	ForEachProvider([&InItem](const TSharedRef<INavigationToolProvider>& InProvider)
		{
			InProvider->NotifyToolItemDeleted(InItem);
			return true;
		});
}

TArray<FNavigationToolItemPtr> FNavigationTool::GetSelectedItems(const bool bInNormalizeToTopLevelSelections) const
{
	if (const TSharedPtr<INavigationToolView>& ToolView = GetMostRecentToolView())
	{
		TArray<FNavigationToolItemPtr> SelectedItems = ToolView->GetSelectedItems();

		if (bInNormalizeToTopLevelSelections)
		{
			NormalizeToTopLevelSelections(SelectedItems);
			return SelectedItems;
		}

		return SelectedItems;
	}

	return TArray<FNavigationToolItemPtr>();
}

void FNavigationTool::SelectItems(const TArray<FNavigationToolItemPtr>& InItems, const ENavigationToolItemSelectionFlags InFlags) const
{
	ForEachToolView([InItems, InFlags](const TSharedPtr<INavigationToolView>& InToolView)
		{
			InToolView->SelectItems(InItems, InFlags);
		});
}

void FNavigationTool::ClearItemSelection(const bool bInSignalSelectionChange) const
{
	ForEachToolView([bInSignalSelectionChange](const TSharedPtr<INavigationToolView>& InToolView)
		{
			InToolView->ClearItemSelection(bInSignalSelectionChange);
		});
}

FNavigationToolItemPtr FNavigationTool::FindLowestCommonAncestor(const TArray<FNavigationToolItemPtr>& Items)
{
	TSet<FNavigationToolItemPtr> IntersectedAncestors;

	for (const FNavigationToolItemPtr& Item : Items)
	{
		FNavigationToolItemPtr Parent = Item->GetParent();
		TSet<FNavigationToolItemPtr> ItemAncestors;

		//Add all Item's Ancestors
		while (Parent.IsValid())
		{
			ItemAncestors.Add(Parent);
			Parent = Parent->GetParent();
		}

		//cant check for intersection if empty so just init
		if (IntersectedAncestors.Num() == 0)
		{
			IntersectedAncestors = ItemAncestors;
		}
		else
		{
			IntersectedAncestors = IntersectedAncestors.Intersect(ItemAncestors);

			//We are sure the intersection is the Root if only one item is remaining. Stop iterating
			if (IntersectedAncestors.Num() == 1)
			{
				break;
			}
		}
	}

	FNavigationToolItemPtr LowestCommonAncestor;
	for (const FNavigationToolItemPtr& Item : IntersectedAncestors)
	{
		//Find Item with most tree height (i.e. lowest down the tree, closer to the selected nodes)
		if (!LowestCommonAncestor.IsValid() || Item->GetItemTreeHeight() > LowestCommonAncestor->GetItemTreeHeight())
		{
			LowestCommonAncestor = Item;
		}
	}
	return LowestCommonAncestor;
}

FNavigationToolSerializedItem FNavigationTool::MakeSerializedItemFromToolItem(const FNavigationToolItemPtr& InItem)
{
	if (!InItem.IsValid())
	{
		return FNavigationToolSerializedItem();
	}

	return FNavigationToolSerializedItem(InItem->GetItemId().GetStringId());
}

void FNavigationTool::SortItems(TArray<FNavigationToolItemPtr>& OutToolItems, const bool bInReverseOrder)
{
	OutToolItems.Sort([bInReverseOrder](const FNavigationToolItemPtr& ItemA, const FNavigationToolItemPtr& ItemB)
	{
		return UE::Sequencer::NavigationTool::CompareToolItemOrder(ItemA, ItemB) != bInReverseOrder;
	});
}

void FNavigationTool::NormalizeToTopLevelSelections(TArray<FNavigationToolItemPtr>& InOutItems)
{
	if (InOutItems.IsEmpty())
	{
		return;
	}

	//Set for Quick Lookup
	const TSet<FNavigationToolItemPtr> SelectedItemSet(InOutItems);

	//Normalize Selection: Remove all Items that have Parents that are in the Selection. Swapping since we're sorting afterwards
	InOutItems.RemoveAllSwap([&SelectedItemSet](const FNavigationToolItemPtr& Item)
	{
		FNavigationToolItemPtr Parent = Item->GetParent();
		while (Parent.IsValid())
		{
			if (SelectedItemSet.Contains(Parent))
			{
				return true;
			}
			Parent = Parent->GetParent();
		}
		return false;
	});
}

void FNavigationTool::SyncSequencerSelection(const TArray<FNavigationToolItemPtr>& InSelectedItems) const
{
	const TSharedPtr<ISequencer> Sequencer = GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	FNavigationToolScopedSelection ScopedSelection(*Sequencer, ENavigationToolScopedSelectionPurpose::Sync);
	for (const FNavigationToolItemPtr& Item : InSelectedItems)
	{
		Item->Select(ScopedSelection);
	}
}

void FNavigationTool::OnObjectSelectionChanged(const FNavigationToolEditorSelection& InEditorSelection)
{
	bool bIsSyncingItemSelection = false;

	// find if any outliner view is syncing item selection
	// if we are, ignore object selection or it will cause another round of selections next tick
	ForEachToolView([&bIsSyncingItemSelection](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			bIsSyncingItemSelection |= InToolView->IsSyncingItemSelection();
		});

	if (bIsSyncingItemSelection)
	{
		return;
	}
	
	if (!ObjectsLastSelected.IsValid())
	{
		ObjectsLastSelected = MakeShared<TArray<TWeakObjectPtr<UObject>>>();
	}

	TArray<UObject*> SelectedObjects = InEditorSelection.GetSelectedObjects<UObject, ENavigationToolSelectionSource::All>();
	ObjectsLastSelected->Reserve(ObjectsLastSelected->Num() + SelectedObjects.Num());

	for (UObject* const Object : SelectedObjects)
	{
		ObjectsLastSelected->AddUnique(Object);
	}
}

const FNavigationToolItemProxyRegistry& FNavigationTool::GetItemProxyRegistry() const
{
	return ItemProxyRegistry;
}

FNavigationToolItemProxyRegistry& FNavigationTool::GetItemProxyRegistry()
{
	return ItemProxyRegistry;
}

void FNavigationTool::OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	ForEachItem([&InReplacementMap](const FNavigationToolItemPtr& InItem)
		{
			// Recursive not needed since we're calling it on all Items in Map Anyway
			InItem->OnObjectsReplaced(InReplacementMap, /*bRecursive*/false);
		});

	if (ObjectsLastSelected.IsValid())
	{
		for (TWeakObjectPtr<UObject>& Object : *ObjectsLastSelected)
		{
			if (Object.IsValid() && InReplacementMap.Contains(Object.Get()))
			{
				Object = InReplacementMap[Object.Get()];
			}
		}
	}

	for (const TSharedPtr<INavigationToolAction>& Action : PendingActions)
	{
		//Recursive needed since we only have direct reference to the underlying item in the Action, not its children
		if (Action.IsValid())
		{
			Action->OnObjectsReplaced(InReplacementMap, true);
		}
	}

	ForEachToolView([](const TSharedPtr<FNavigationToolView>& InToolView)
		{
			InToolView->NotifyObjectsReplaced();
		});

	RequestRefresh();
}

void FNavigationTool::OnActorReplaced(AActor* const InOldActor, AActor* const InNewActor)
{
	TMap<UObject*, UObject*> ReplacementMap;
	ReplacementMap.Add(InOldActor, InNewActor);
	OnObjectsReplaced(ReplacementMap);
}

void FNavigationTool::SetToolModified()
{
	if (!bToolDirty)
	{
		bToolDirty = true;
	}
}

bool FNavigationTool::IsToolTabVisible() const
{
	return ToolTab->IsToolTabVisible();
}

void FNavigationTool::ShowHideToolTab(const bool bInVisible)
{
	ToolTab->ShowHideToolTab(bInVisible);

	if (!bInVisible)
	{
		SaveAllProviderStates();
	}
}

void FNavigationTool::ToggleToolTabVisible()
{
	ToolTab->ToggleToolTabVisible();

	if (!ToolTab->IsToolTabVisible())
	{
		SaveAllProviderStates();
	}
}

void FNavigationTool::AddItem(const FNavigationToolItemPtr& InItem)
{
	const FNavigationToolItemId ItemId = InItem->GetItemId();

	ItemsPendingRemove.Remove(ItemId);

	if (bIteratingItemMap)
	{
		ItemsPendingAdd.Add(ItemId, InItem);
	}
	else
	{
		ItemMap.Add(ItemId, InItem);
	}
}

void FNavigationTool::RemoveItem(const FNavigationToolItemId& InItemId)
{
	ItemsPendingAdd.Remove(InItemId);

	if (bIteratingItemMap)
	{
		ItemsPendingRemove.Add(InItemId);
	}
	else
	{
		ItemMap.Remove(InItemId);
	}
}

void FNavigationTool::ForEachItem(TFunctionRef<void(const FNavigationToolItemPtr&)> InFunc)
{
	// iteration scope, allowing for nested for-each
	{
		TGuardValue<bool> Guard(bIteratingItemMap, true);
		for (const TPair<FNavigationToolItemId, FNavigationToolItemPtr>& Pair : ItemMap)
		{
			InFunc(Pair.Value);
		}
	}

	if (!bIteratingItemMap && (!ItemsPendingAdd.IsEmpty() || !ItemsPendingRemove.IsEmpty()))
	{
		for (const TPair<FNavigationToolItemId, FNavigationToolItemPtr>& ItemToAdd : ItemsPendingAdd)
		{
			ItemMap.Add(ItemToAdd);
		}
		ItemsPendingAdd.Empty();

		for (const FNavigationToolItemId& ItemIdToRemove : ItemsPendingRemove)
		{
			ItemMap.Remove(ItemIdToRemove);
		}
		ItemsPendingRemove.Empty();
	}
}

void FNavigationTool::OnTreeViewChanged()
{
	if (const TSharedPtr<INavigationToolView> RecentToolView = GetMostRecentToolView())
	{
		RecentToolView->RequestRefresh();
	}

	RequestRefresh();
}

void FNavigationTool::OnSequencerOutlinerSelectionChanged()
{
	UNavigationToolSettings* const ToolSettings = GetMutableDefault<UNavigationToolSettings>();
	if (!ToolSettings->ShouldSyncSelectionToNavigationTool())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(WeakSequencer.Pin());
	if (!Sequencer.IsValid())
	{
		return;
	}

	FSequencerSelection& SequencerSelection = Sequencer->GetSelection();

	// Unbind to avoid circular loop
	SequencerSelection.Outliner.OnChanged.RemoveAll(this);

	// Temporarily stop syncing selection to sequencer to avoid circular loop
	// Calling SaveConfig() here will cause a massive slowdown and throw a log about "DeleteFile"
	// in some cases. Not able to reproduce this locally.
	const bool bPreviouslySyncingSelectionToSequencer = ToolSettings->ShouldSyncSelectionToSequencer();
	ToolSettings->SetSyncSelectionToSequencer(/*bInSync=*/false, /*bInSaveConfig=*/false);

	TArray<FNavigationToolItemPtr> ItemsToSelect;

	for (const FViewModelPtr OutlinerItem : SequencerSelection.Outliner)
	{
		ItemsToSelect.Append(TryFindItems(OutlinerItem));
	}

	SelectItems(ItemsToSelect);

	// Bind from avoiding circular loop
	SequencerSelection.Outliner.OnChanged.AddSP(this, &FNavigationTool::OnSequencerOutlinerSelectionChanged);

	ToolSettings->SetSyncSelectionToSequencer(bPreviouslySyncingSelectionToSequencer, /*bInSaveConfig=*/false);
}

void FNavigationTool::OnSequencerTrackAreaSelectionChanged()
{
	UNavigationToolSettings* const ToolSettings = GetMutableDefault<UNavigationToolSettings>();
	if (!ToolSettings->ShouldSyncSelectionToNavigationTool())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(WeakSequencer.Pin());
	if (!Sequencer.IsValid())
	{
		return;
	}

	FSequencerSelection& SequencerSelection = Sequencer->GetSelection();

	// Unbind to avoid circular loop
	SequencerSelection.TrackArea.OnChanged.RemoveAll(this);

	// Calling SaveConfig() here will cause a massive slowdown and throw a log about "DeleteFile"
	// in some cases. Not able to reproduce this locally.
	const bool bPreviouslySyncingSelectionToSequencer = ToolSettings->ShouldSyncSelectionToSequencer();
	ToolSettings->SetSyncSelectionToSequencer(/*bInSync=*/false, /*bInSaveConfig=*/false);

	TArray<FNavigationToolItemPtr> ItemsToSelect;

	for (const FViewModelPtr TrackAreaItem : SequencerSelection.TrackArea)
	{
		ItemsToSelect.Append(TryFindItems(TrackAreaItem));
	}

	SelectItems(ItemsToSelect);

	// Bind from avoiding circular loop
	SequencerSelection.TrackArea.OnChanged.AddSP(this, &FNavigationTool::OnSequencerTrackAreaSelectionChanged);

	ToolSettings->SetSyncSelectionToSequencer(bPreviouslySyncingSelectionToSequencer, /*bInSaveConfig=*/false);
}

TArray<FNavigationToolItemPtr> FNavigationTool::FindItemsFromMovieSceneObject(UObject* const InObject) const
{
	TArray<FNavigationToolItemPtr> OutItems;
	if (IsValid(InObject))
	{
		for (const FNavigationToolItemPtr& Item : RootItem->GetDescendants())
		{
			if (Item->GetItemObject() == InObject)
			{
				OutItems.Add(Item);
			}
		}
	}
	return OutItems;
}

TArray<FNavigationToolItemPtr> FNavigationTool::FindItemsFromObjectGuid(const FGuid& InObjectGuid) const
{
	TArray<FNavigationToolItemPtr> OutItems;
	if (InObjectGuid.IsValid())
	{
		for (const FNavigationToolItemPtr& Item : RootItem->GetDescendants())
		{
			if (const FNavigationToolBinding* const BindingItem = Item->CastTo<FNavigationToolBinding>())
			{
				if (BindingItem->GetBinding().GetObjectGuid() == InObjectGuid)
				{
					OutItems.Add(Item);
				}
			}
		}
	}
	return OutItems;
}

}

#undef LOCTEXT_NAMESPACE
