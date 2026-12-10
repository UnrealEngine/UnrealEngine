// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonTabListWidgetBase.h"

#include "Algo/AnyOf.h"
#include "CommonAnimatedSwitcher.h"
#include "CommonUIPrivate.h"
#include "Groups/CommonButtonGroupBase.h"
#include "Input/CommonUIInputTypes.h"
#include "CommonUITypes.h"
#include "InputAction.h"
#if WITH_EDITOR
#include "Slate/SObjectWidget.h"
#include "UObject/ObjectKey.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CommonTabListWidgetBase)

#if WITH_EDITOR
namespace UE::CommonUI::Private
{
	/** Registered tabs and active tab of a tab list that a live rebuild destructed, until the tab list rebuilt in its host constructs. */
	struct FLiveRebuildKeptTabs
	{
		TWeakPtr<SObjectWidget> Host;
		/** The destructed tab list, whose content widgets the rebuilt tab list finds again by name in its own tree. */
		TObjectKey<UCommonTabListWidgetBase> TabList;
		TArray<TPair<FName, FCommonRegisteredTabInfo>> Tabs;
		FName ActiveTabID;
		/** True if the destructed tab list listened for next and previous tab input, which its owner may have turned on. */
		bool bListeningForInput = false;
	};

	static TArray<FLiveRebuildKeptTabs> LiveRebuildKeptTabs;
}
#endif

UCommonTabListWidgetBase::UCommonTabListWidgetBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bAutoListenForInput(false)
	, bDeferRebuildingTabList(false)
	, TabButtonGroup(nullptr)
	, bIsListeningForInput(false)
	, RegisteredTabsByID()
	, TabButtonWidgetPool(*this)
	, ActiveTabID(NAME_None)
	, bIsRebuildingList(false)
	, bPendingRebuild(false)
{
}
 
void UCommonTabListWidgetBase::SetLinkedSwitcher(UCommonAnimatedSwitcher* CommonSwitcher)
{
	if (LinkedSwitcher.Get() != CommonSwitcher)
	{
		HandlePreLinkedSwitcherChanged();
		LinkedSwitcher = CommonSwitcher;
		HandlePostLinkedSwitcherChanged();
	}
}

UCommonAnimatedSwitcher* UCommonTabListWidgetBase::GetLinkedSwitcher() const
{
	return LinkedSwitcher.Get();
}

bool UCommonTabListWidgetBase::RegisterTab(FName TabNameID, TSubclassOf<UCommonButtonBase> ButtonWidgetType, UWidget* ContentWidget, const int32 TabIndex /*= INDEX_NONE*/)
{
	bool bAreParametersValid = true;

	// Early out on redundant tab registration.
	if (RegisteredTabsByID.Contains(TabNameID))
	{
		bAreParametersValid = false;
		UE_LOGF(LogCommonUI, Warning, "RegisteredTabsByID already contains a tab called [%ls]", *TabNameID.ToString());
	}

	// Early out on invalid tab button type.
	if (ButtonWidgetType == nullptr)
	{
		bAreParametersValid = false;
		UE_LOGF(LogCommonUI, Warning, "RegisteredTabsByID missing ButtonWidgetType [%ls]", *TabNameID.ToString());
	}
	
	// NOTE: Adding the button to the group may change it's selection, which raises an event we listen to,
	// which can only properly be handled if we already know that this button is associated with a registered tab.
	if (TabButtonGroup == nullptr)
	{
		bAreParametersValid = false;
		UE_LOGF(LogCommonUI, Warning, "RegisteredTabsByID missing TabButtonGroup [%ls]", *TabNameID.ToString());
	}

	// A content widget can only belong to one tab.
	if (!ensureMsgf(!IsContentWidgetRegistered(ContentWidget, TabNameID), TEXT("Content widget [%s] is already registered to another tab. Aborting registration of tab [%s]."), *GetNameSafe(ContentWidget), *TabNameID.ToString()))
	{
		bAreParametersValid = false;
	}

	if (!bAreParametersValid)
	{
		return false;
	}

	// There is no PlayerController in Designer
	UCommonButtonBase* const NewTabButton = TabButtonWidgetPool.GetOrCreateInstance<UCommonButtonBase>(ButtonWidgetType);
	if (!ensureMsgf(NewTabButton, TEXT("Failed to create tab button. Aborting tab registration.")))
	{
		return false;
	}

	const int32 NumRegisteredTabs = RegisteredTabsByID.Num();
	const int32 NewTabIndex = (TabIndex == INDEX_NONE) ? NumRegisteredTabs : FMath::Clamp(TabIndex, 0, NumRegisteredTabs);

	// If the new tab is being inserted before the end of the list, we need to rebuild the tab list.
	const bool bRequiresRebuild = !IsRebuildingList() && (NewTabIndex < NumRegisteredTabs);

	if (bRequiresRebuild)
	{
		for (TPair<FName, FCommonRegisteredTabInfo>& Pair : RegisteredTabsByID)
		{
			if (NewTabIndex <= Pair.Value.TabIndex)
			{
				// Increment this tab's index as we are inserting the new tab before it.
				Pair.Value.TabIndex++;
			}
		}
	}

	// Tab book-keeping.
	FCommonRegisteredTabInfo NewTabInfo;
	NewTabInfo.TabIndex = NewTabIndex;
	NewTabInfo.TabButtonClass = ButtonWidgetType;
	NewTabInfo.TabButton = NewTabButton;
	NewTabInfo.ContentInstance = ContentWidget;
	RegisteredTabsByID.Add(TabNameID, NewTabInfo);

	// Enforce the "contract" that tab buttons require - single-selectability, but not toggleability.
	NewTabButton->SetIsSelectable(true);
	NewTabButton->SetIsToggleable(false);

	TabButtonGroup->AddWidget(NewTabButton);
	HandleTabCreation(TabNameID, NewTabInfo.TabButton);
	
	OnTabButtonCreation.Broadcast(TabNameID, NewTabInfo.TabButton);
	ContainedWidgetAddedEvent.Broadcast(*NewTabInfo.TabButton);

	if (bRequiresRebuild)
	{
		if (bDeferRebuildingTabList)
		{
			if (!bPendingRebuild)
			{
				bPendingRebuild = true;

				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UCommonTabListWidgetBase::DeferredRebuildTabList));
			}
		}
		else
		{
			RebuildTabList();
		}
	}

	return true;
}

bool UCommonTabListWidgetBase::RemoveTab(FName TabNameID)
{
	const FCommonRegisteredTabInfo* TabInfo = RegisteredTabsByID.Find(TabNameID);

	if (!TabInfo)
	{
		return false;
	}

	if (TabInfo->TabIndex >= 0)
	{
		for (TPair<FName, FCommonRegisteredTabInfo>& RegisteredTabByID : RegisteredTabsByID)
		{
			if (RegisteredTabByID.Value.TabIndex > TabInfo->TabIndex)
			{
				// Decrement this tab's index as we have removed a tab before it.
				RegisteredTabByID.Value.TabIndex--;
			}
		}
	}

	RemoveTab_Internal(TabNameID, *TabInfo);

	return true;
}

void UCommonTabListWidgetBase::RemoveAllTabs()
{
	TArray<FName> RegisteredTabIDs;
	RegisteredTabsByID.GetKeys(RegisteredTabIDs);
	for (const FName& RegisteredTabID : RegisteredTabIDs)
	{
		// Go through the regular remove tab flow, so that we properly free up pooled widgets
		RemoveTab(RegisteredTabID);
	}
}

int32 UCommonTabListWidgetBase::GetTabCount() const
{
	return RegisteredTabsByID.Num();
}

void UCommonTabListWidgetBase::SetListeningForInput(bool bShouldListen)
{
	if (bShouldListen && !TabButtonGroup)
	{
		// If there's no tab button group, it means we haven't been initialized and we shouldn't listen to anything
		return;
	}

	if (GetUISubsystem() == nullptr)
	{
		// Shutting down
		return;
	}

	if (bShouldListen != bIsListeningForInput)
	{
		bIsListeningForInput = bShouldListen;
		UpdateBindings();
	}
}

void UCommonTabListWidgetBase::UpdateBindings()
{
	// New input system binding flow
	if (bIsListeningForInput)
	{
		bool bIsEnhancedInputSupportEnabled = CommonUI::IsEnhancedInputSupportEnabled();
		if (bIsEnhancedInputSupportEnabled && NextTabEnhancedInputAction)
		{
			NextTabActionHandle = RegisterUIActionBinding(FBindUIActionArgs(NextTabEnhancedInputAction, false, FSimpleDelegate::CreateUObject(this, &UCommonTabListWidgetBase::HandleNextTabAction)));
		}
		else
		{
			NextTabActionHandle = RegisterUIActionBinding(FBindUIActionArgs(NextTabInputActionData, false, FSimpleDelegate::CreateUObject(this, &UCommonTabListWidgetBase::HandleNextTabAction)));
		}

		if (bIsEnhancedInputSupportEnabled && PreviousTabEnhancedInputAction)
		{
			PrevTabActionHandle = RegisterUIActionBinding(FBindUIActionArgs(PreviousTabEnhancedInputAction, false, FSimpleDelegate::CreateUObject(this, &UCommonTabListWidgetBase::HandlePreviousTabAction)));
		}
		else
		{
			PrevTabActionHandle = RegisterUIActionBinding(FBindUIActionArgs(PreviousTabInputActionData, false, FSimpleDelegate::CreateUObject(this, &UCommonTabListWidgetBase::HandlePreviousTabAction)));
		}
	}
	else
	{
		NextTabActionHandle.Unregister();
		PrevTabActionHandle.Unregister();
	}
}

bool UCommonTabListWidgetBase::IsRebuildingList() const
{
	return bIsRebuildingList;
}

bool UCommonTabListWidgetBase::SelectTabByID(FName TabNameID, bool bSuppressClickFeedback)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Key == TabNameID && ensure(TabPair.Value.TabButton))
		{
			TabPair.Value.TabButton->SetIsSelected(true, !bSuppressClickFeedback);
			return true;
		}
	}

	return false;
}

FName UCommonTabListWidgetBase::GetSelectedTabId() const
{
	FName FoundId = NAME_None;

	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Value.TabButton != nullptr && TabPair.Value.TabButton->GetSelected())
		{
			FoundId = TabPair.Key;
			break;
		}
	}

	return FoundId;
}

FName UCommonTabListWidgetBase::GetTabIdAtIndex(int32 Index) const
{
	FName FoundId = NAME_None;

	if (ensure(Index < RegisteredTabsByID.Num()))
	{
		for (auto& TabPair : RegisteredTabsByID)
		{
			if (TabPair.Value.TabIndex == Index)
			{
				FoundId = TabPair.Key;
				break;
			}
		}
	}

	return FoundId;
}

void UCommonTabListWidgetBase::SetTabVisibility(FName TabNameID, ESlateVisibility NewVisibility)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Key == TabNameID && ensure(TabPair.Value.TabButton))
		{
			TabPair.Value.TabButton->SetVisibility(NewVisibility);
			
			if (NewVisibility == ESlateVisibility::Collapsed || NewVisibility == ESlateVisibility::Hidden)
			{
				TabPair.Value.TabButton->SetIsInteractionEnabled(false);
			}
			else
			{
				TabPair.Value.TabButton->SetIsInteractionEnabled(true);
			}
			
			break;
		}
	}
}

void UCommonTabListWidgetBase::SetTabEnabled(FName TabNameID, bool bEnable)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Key == TabNameID && ensure(TabPair.Value.TabButton))
		{
			if (bEnable)
			{
				TabPair.Value.TabButton->SetIsEnabled(true);
			}
			else
			{
				TabPair.Value.TabButton->SetIsEnabled(false);
			}

			break;
		}
	}
}

void UCommonTabListWidgetBase::SetTabInteractionEnabled(FName TabNameID, bool bEnable)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Key == TabNameID && ensure(TabPair.Value.TabButton))
		{
			if (bEnable)
			{
				TabPair.Value.TabButton->SetIsInteractionEnabled(true);
			}
			else
			{
				TabPair.Value.TabButton->SetIsInteractionEnabled(false);
			}

			break;
		}
	}
}

void UCommonTabListWidgetBase::DisableTabWithReason(FName TabNameID, const FText& Reason)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		if (TabPair.Key == TabNameID && ensure(TabPair.Value.TabButton))
		{
			TabPair.Value.TabButton->DisableButtonWithReason(Reason);
			break;
		}
	}
}

UCommonButtonBase* UCommonTabListWidgetBase::GetTabButtonBaseByID(FName TabNameID) const
{
	if (const FCommonRegisteredTabInfo* TabInfo = RegisteredTabsByID.Find(TabNameID))
	{
		return TabInfo->TabButton;
	}

	return nullptr;
}

bool UCommonTabListWidgetBase::HasTabContentWidget(const FName TabNameId) const
{
	const FCommonRegisteredTabInfo* FoundTabInfo = RegisteredTabsByID.Find(TabNameId);
	return FoundTabInfo && FoundTabInfo->ContentInstance != nullptr;
}

bool UCommonTabListWidgetBase::RegisterTabContentWidget(const FName TabNameId, UWidget* ContentWidget)
{
	if (!ensure(ContentWidget))
	{
		return false;
	}

	FCommonRegisteredTabInfo* FoundTabInfo = RegisteredTabsByID.Find(TabNameId);
	if (!ensure(FoundTabInfo))
	{
		return false;
	}

	// A content widget can only belong to one tab.
	if (!ensureMsgf(!IsContentWidgetRegistered(ContentWidget, TabNameId), TEXT("Content widget [%s] is already registered to another tab. Aborting content registration for tab [%s]."), *GetNameSafe(ContentWidget), *TabNameId.ToString()))
	{
		return false;
	}

	UWidget* OldContentWidget = FoundTabInfo->ContentInstance;
	FoundTabInfo->ContentInstance = ContentWidget;

	if (UCommonAnimatedSwitcher* Switcher = LinkedSwitcher.Get())
	{
		// Remove Old Widget if it exists
		if (OldContentWidget != nullptr)
		{
			Switcher->RemoveChild(OldContentWidget);
		}

		// Add the new widget
		Switcher->AddChild(ContentWidget);

		// If this tab is selected we need to set it as the active widget
		if (TabNameId == GetSelectedTabId())
		{
			Switcher->SetActiveWidget(ContentWidget);
		}
	}

	return true;
}

bool UCommonTabListWidgetBase::UnregisterTabContentWidget(const FName TabNameId)
{
	FCommonRegisteredTabInfo* FoundTabInfo = RegisteredTabsByID.Find(TabNameId);
	if (!FoundTabInfo || !FoundTabInfo->ContentInstance)
	{
		return false;
	}

	UWidget* OldContentWidget = FoundTabInfo->ContentInstance;
	FoundTabInfo->ContentInstance = nullptr;

	if (UCommonAnimatedSwitcher* Switcher = LinkedSwitcher.Get())
	{
		Switcher->RemoveChild(OldContentWidget);
	}

	return true;
}

bool UCommonTabListWidgetBase::IsContentWidgetRegistered(const UWidget* ContentWidget, const FName IgnoredTabNameID) const
{
	if (!ContentWidget)
	{
		return false;
	}

	return Algo::AnyOf(RegisteredTabsByID, [ContentWidget, IgnoredTabNameID](const TPair<FName, FCommonRegisteredTabInfo>& TabPair)
	{
		return TabPair.Key != IgnoredTabNameID && TabPair.Value.ContentInstance == ContentWidget;
	});
}

void UCommonTabListWidgetBase::SetSelectionRequired(bool bSelectionRequired)
{
	if (TabButtonGroup)
	{
		TabButtonGroup->SetSelectionRequired(bSelectionRequired);
	}
}

bool UCommonTabListWidgetBase::Initialize()
{
#if WITH_EDITOR
	// A compile reinstanced this tab list during a live rebuild: the replaced list's destruct removed its tabs, and the copies name no button
	if (UUserWidget::IsLiveRebuildInProgress(this))
	{
		RegisteredTabsByID.Reset();
		TabButtonWidgetPool.ResetPool();
		if (TabButtonGroup && TabButtonGroup->GetOuter() != this)
		{
			TabButtonGroup = nullptr;
		}
	}
#endif

	// Created before Super::Initialize so the group exists in NativeOnInitialized/OnInitialized, and also in the
	// Designer or without a player context, where NativeOnInitialized is skipped.
	if (TabButtonGroup == nullptr && !HasAnyFlags(RF_ClassDefaultObject))
	{
		TabButtonGroup = NewObject<UCommonButtonGroupBase>(this, TEXT("TabButtonGroup"), RF_Transient);
		TabButtonGroup->SetSelectionRequired(true);
		TabButtonGroup->OnSelectedButtonBaseChanged.AddDynamic(this, &UCommonTabListWidgetBase::HandleTabButtonSelected);
	}

	return Super::Initialize();
}

void UCommonTabListWidgetBase::NativeConstruct()
{
	Super::NativeConstruct();

#if WITH_EDITOR
	// After a live rebuild, the tabs that Construct did not register again come back as they were, in the new tree
	using UE::CommonUI::Private::FLiveRebuildKeptTabs;
	const TSharedPtr<SObjectWidget> Host = MyGCWidget.Pin();
	const int32 KeptIndex = Host && UUserWidget::IsLiveRebuildInProgress(this)
		? UE::CommonUI::Private::LiveRebuildKeptTabs.IndexOfByPredicate([&Host](const FLiveRebuildKeptTabs& Kept)
		{
			return Kept.Host.HasSameObject(Host.Get());
		})
		: INDEX_NONE;
	if (KeptIndex != INDEX_NONE)
	{
		FLiveRebuildKeptTabs KeptTabs = MoveTemp(UE::CommonUI::Private::LiveRebuildKeptTabs[KeptIndex]);
		UE::CommonUI::Private::LiveRebuildKeptTabs.RemoveAtSwap(KeptIndex);

		// Each registration inserts at its index among the tabs registered before it, so the tabs register in index order
		KeptTabs.Tabs.Sort([](const TPair<FName, FCommonRegisteredTabInfo>& A, const TPair<FName, FCommonRegisteredTabInfo>& B)
		{
			return A.Value.TabIndex < B.Value.TabIndex;
		});

		const UUserWidget* DestructedTabList = KeptTabs.TabList.ResolveObjectPtrEvenIfGarbage();
		SetSelectionRequired(false);
		for (const TPair<FName, FCommonRegisteredTabInfo>& KeptTab : KeptTabs.Tabs)
		{
			UWidget* ContentWidget = KeptTab.Value.ContentInstance;
			const UUserWidget* ContentOwner = ContentWidget ? ContentWidget->GetTypedOuter<UUserWidget>() : nullptr;
			if (ContentOwner && (ContentOwner == this || ContentOwner == DestructedTabList) && WidgetTree && !ContentWidget->IsIn(WidgetTree))
			{
				ContentWidget = WidgetTree->FindWidget(ContentWidget->GetFName());
			}
			if (!RegisteredTabsByID.Contains(KeptTab.Key))
			{
				RegisterTab(KeptTab.Key, KeptTab.Value.TabButtonClass, ContentWidget, KeptTab.Value.TabIndex);
			}
		}
		constexpr bool bSuppressClickFeedback = true;
		SelectTabByID(KeptTabs.ActiveTabID, bSuppressClickFeedback);
		SetSelectionRequired(true);

		if (KeptTabs.bListeningForInput)
		{
			SetListeningForInput(true);
		}
	}
#endif

	if (bAutoListenForInput)
	{
		SetListeningForInput(true);
	}
}

void UCommonTabListWidgetBase::NativeDestruct()
{
	Super::NativeDestruct();

#if WITH_EDITOR
	// A live rebuild constructs a tab list again in this host: this object with a new tree, or the object a compile replaces it with
	const bool bKeepTabsForLiveRebuild = UUserWidget::IsLiveRebuildInProgress(this) && MyGCWidget.IsValid();
	if (bKeepTabsForLiveRebuild)
	{
		UE::CommonUI::Private::LiveRebuildKeptTabs.RemoveAll([](const UE::CommonUI::Private::FLiveRebuildKeptTabs& Kept)
		{
			return !Kept.Host.IsValid();
		});
		UE::CommonUI::Private::LiveRebuildKeptTabs.Add({ MyGCWidget, this, RegisteredTabsByID.Array(), ActiveTabID, bIsListeningForInput });
	}

	// Kept tabs register again on construct, so subclasses keep their per-tab data through this teardown as through a tab list rebuild
	TGuardValue<bool> RebuildingListForLiveRebuild(bIsRebuildingList, bIsRebuildingList || bKeepTabsForLiveRebuild);
#endif

	SetListeningForInput(false);

	ActiveTabID = NAME_None;

	// Suppress selection when tearing down tabs
	SetSelectionRequired(false);
	RemoveAllTabs();
	SetSelectionRequired(true);

	if (TabButtonGroup)
	{
		TabButtonGroup->RemoveAll();
	}
}

void UCommonTabListWidgetBase::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	TabButtonWidgetPool.ResetPool();
}

void UCommonTabListWidgetBase::HandlePreLinkedSwitcherChanged()
{
	HandlePreLinkedSwitcherChanged_BP();
}

void UCommonTabListWidgetBase::HandlePostLinkedSwitcherChanged()
{
	HandlePostLinkedSwitcherChanged_BP();
}

void UCommonTabListWidgetBase::HandleTabCreation_Implementation(FName TabNameID, UCommonButtonBase* TabButton)
{
}

void UCommonTabListWidgetBase::HandleTabRemoval_Implementation(FName TabNameID, UCommonButtonBase* TabButton)
{
}

const TMap<FName, FCommonRegisteredTabInfo>& UCommonTabListWidgetBase::GetRegisteredTabsByID() const
{
	return RegisteredTabsByID;
}

void UCommonTabListWidgetBase::ForEachContainedWidget(TFunctionRef<void(UWidget&)> InCallable) const
{
	for (const TPair<FName, FCommonRegisteredTabInfo>& TabPair : RegisteredTabsByID)
	{
		if (UCommonButtonBase* TabButton = TabPair.Value.TabButton)
		{
			InCallable(*TabButton);
		}
	}
}

void UCommonTabListWidgetBase::HandleTabButtonSelected(UCommonButtonBase* SelectedTabButton, int32 ButtonIndex)
{
	for (auto& TabPair : RegisteredTabsByID)
	{
		FCommonRegisteredTabInfo& TabInfo = TabPair.Value;
			
		if (TabInfo.TabButton == SelectedTabButton)
		{
			ActiveTabID = TabPair.Key;

			if (TabInfo.ContentInstance && LinkedSwitcher.IsValid())
			{
				// There's already an instance of the widget to display, so go for it
				LinkedSwitcher->SetActiveWidget(TabInfo.ContentInstance);
			}

			OnTabSelected.Broadcast(TabPair.Key);

			// Each tab button is unique. Stop iterating, as listeners may register/remove tabs and invalidate the iteration.
			break;
		}
	}
}

void UCommonTabListWidgetBase::HandleNextTabInputAction(bool& bPassThrough)
{
	HandleNextTabAction();
}

void UCommonTabListWidgetBase::HandleNextTabAction()
{
	if (ensure(TabButtonGroup))
	{
		TabButtonGroup->SelectNextButton(bShouldWrapNavigation);
	}
}

void UCommonTabListWidgetBase::HandlePreviousTabInputAction(bool& bPassThrough)
{
	HandlePreviousTabAction();
}

void UCommonTabListWidgetBase::HandlePreviousTabAction()
{
	if (ensure(TabButtonGroup))
	{
		TabButtonGroup->SelectPreviousButton(bShouldWrapNavigation);
	}
}

bool UCommonTabListWidgetBase::DeferredRebuildTabList(float DeltaTime)
{
	bPendingRebuild = false;
	RebuildTabList();
	return false;
}

void UCommonTabListWidgetBase::RebuildTabList()
{
	// Mark that we're currently rebuilding the tab list
	bIsRebuildingList = true;

	// Cache the registered tabs, as we are about to clear them with RemoveAllTabs()
	TMap<FName, FCommonRegisteredTabInfo> CachedRegisteredTabsByID = RegisteredTabsByID;

	// Keep track of the current ActiveTabID so we can restore it after the list is rebuilt.
	const FName CachedActiveTabID = ActiveTabID;

	// Disable selection required temporarily so we can deselect everything, rebuild the list, then select the tab we want.
	SetSelectionRequired(false);
	TabButtonGroup->DeselectAll();

	// Clear all tabs, releasing their widgets back to the widget pool
	RemoveAllTabs();

	// Re-Register tabs using CachedRegisteredTabsByID
	for (const TPair<FName, FCommonRegisteredTabInfo>& Pair : CachedRegisteredTabsByID)
	{
		const FName& TabID = Pair.Key;
		const FCommonRegisteredTabInfo& TabInfo = Pair.Value;
		RegisterTab(
			TabID, 
			TabInfo.TabButtonClass, 
			TabInfo.ContentInstance, 
			TabInfo.TabIndex
		);
	}

	// Done rebuilding our tab list
	bIsRebuildingList = false;

	// re-select the previously active tab
	constexpr bool bSuppressClickFeedback = true;
	SelectTabByID(CachedActiveTabID, bSuppressClickFeedback);

	// Turn back on selection requirement
	SetSelectionRequired(true);
	
	// Broadcast our rebuilt delegate
	OnTabListRebuilt.Broadcast();
}

void UCommonTabListWidgetBase::RemoveTab_Internal(const FName TabNameID, const FCommonRegisteredTabInfo& TabInfo)
{
	UCommonButtonBase* const TabButton = TabInfo.TabButton;

	if (TabButton)
	{
		TabButtonGroup->RemoveWidget(TabButton);
		TabButton->RemoveFromParent();
		TabButtonWidgetPool.Release(TabButton);
	}

	RegisteredTabsByID.Remove(TabNameID);

	// Callbacks
	HandleTabRemoval(TabNameID, TabButton);
	OnTabButtonRemoval.Broadcast(TabNameID, TabButton);

	if (TabButton)
	{
		ContainedWidgetRemovedEvent.Broadcast(*TabButton);
	}
}
