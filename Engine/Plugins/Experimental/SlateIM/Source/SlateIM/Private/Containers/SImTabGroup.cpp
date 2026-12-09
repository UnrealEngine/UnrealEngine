// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "SImTabGroup.h"

#include "Framework/Docking/TabManager.h"
#include "Misc/SlateIMManager.h"
#include "Roots/SlateIMWindowRoot.h"
#include "SImTab.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Text/STextBlock.h"

class FSlateImTabStack : public FTabManager::FStack
{
public:
	bool DoesContainTab(const FName& TabId) const
	{
		return Tabs.ContainsByPredicate([TabId](const FTabManager::FTab& Tab)
		{
			return Tab.TabId.TabType == TabId;
		});
	}

	void SetForegroundTabIfUnset(const FName& TabId)
	{
		if (ForegroundTabId.TabType.IsNone())
		{
			SetForegroundTab(TabId);
		}
	}
	
	bool IsTabForegrounded(const FName& TabId) const
	{
		return ForegroundTabId.TabType == TabId;
	}

	void RemoveTab(const FName& TabId)
	{
		Tabs.RemoveAll([TabId](const FTabManager::FTab& Tab)
		{
			return Tab.TabId.TabType == TabId;
		});

		if (ForegroundTabId.TabType == TabId)
		{
			ForegroundTabId = Tabs.IsEmpty() ? FTabId(NAME_None) : Tabs[0].TabId;
		}
	}
};

namespace UE::SlateIM::Private
{
	/** Calls Visitor on the stacks of a layout created by SImTabGroup, until it returns true */
	bool VisitTabStacks(const TSharedRef<FTabManager::FLayoutNode>& Node, TFunctionRef<bool(FSlateImTabStack&)> Visitor)
	{
		if (const TSharedPtr<FTabManager::FStack> Stack = Node->AsStack())
		{
			return Visitor(*StaticCastSharedPtr<FSlateImTabStack>(Stack));
		}

		if (const TSharedPtr<FTabManager::FSplitter> Splitter = Node->AsSplitter())
		{
			for (const TSharedRef<FTabManager::FLayoutNode>& ChildNode : Splitter->GetChildNodes())
			{
				if (VisitTabStacks(ChildNode, Visitor))
				{
					return true;
				}
			}
		}

		return false;
	}
}

class FSlateImTabSplitter : public FTabManager::FSplitter
{
public:
	TSharedPtr<FTabManager::FStack> GetChildAsStack(int32 ChildIndex) const
	{
		if (ChildNodes.IsValidIndex(ChildIndex))
		{
			return ChildNodes[ChildIndex]->AsStack();
		}

		return nullptr;
	}

	TSharedPtr<FTabManager::FSplitter> GetChildAsSplitter(int32 ChildIndex) const
	{
		if (ChildNodes.IsValidIndex(ChildIndex))
		{
			return ChildNodes[ChildIndex]->AsSplitter();
		}

		return nullptr;
	}
	
	bool IsTabForegrounded(const FName& TabId) const
	{
		for (const TSharedRef<FTabManager::FLayoutNode>& ChildNode : ChildNodes)
		{
			if (const TSharedPtr<FSlateImTabSplitter>& ChildSplitter = StaticCastSharedPtr<FSlateImTabSplitter>(ChildNode->AsSplitter()))
			{
				if (ChildSplitter->IsTabForegrounded(TabId))
				{
					return true;
				}
			}
			else if (const TSharedPtr<FSlateImTabStack>& ChildStack = StaticCastSharedPtr<FSlateImTabStack>(ChildNode->AsStack()))
			{
				if (ChildStack->IsTabForegrounded(TabId))
				{
					return true;
				}
			}
		}

		return false;
	}

	bool SplitAt(int32 Index, TSharedRef<FLayoutNode> InNode)
	{
		if (!ChildNodes.IsValidIndex(Index) || ChildNodes[Index] != InNode)
		{
			ChildNodes.Insert(InNode, FMath::Min(Index, ChildNodes.Num()));
			return true;
		}

		return false;
	}

	void RemoveChildAt(int32 Index)
	{
		if (ChildNodes.IsValidIndex(Index))
		{
			ChildNodes.RemoveAt(Index);
		}
	}

	bool RemoveUnusedChildren(int32 StartingIndex)
	{
		if (ChildNodes.Num() > StartingIndex)
		{
			ChildNodes.SetNumUninitialized(StartingIndex, EAllowShrinking::No);
			return true;
		}

		return false;
	}
};

class FSlateImTabLayout : public FTabManager::FLayout
{
public:
	bool IsTabForegrounded(const FName& TabId) const
	{
		for (const TSharedRef<FTabManager::FArea>& Area : Areas)
		{
			if (StaticCastSharedPtr<FSlateImTabSplitter>(Area->AsSplitter())->IsTabForegrounded(TabId))
			{
				return true;
			}
		}

		return false;
	}
};

SLATE_IMPLEMENT_WIDGET(SImTabGroup)

void SImTabGroup::PrivateRegisterAttributes(FSlateAttributeInitializer&)
{
}

void SImTabGroup::Construct(const FArguments& InArgs)
{
	TabGroupId = InArgs._TabGroupId;
	
	if (TSharedPtr<SDockTab> ParentTab = SlateIM::FSlateIMManager::Get().FindMostRecentContainer<SImTab>())
	{
		TabManager = FGlobalTabmanager::Get()->NewTabManager(ParentTab.ToSharedRef());
	}
	else if (SlateIM::FSlateIMManager::Get().HasCurrentRoot()
		&& SlateIM::FSlateIMManager::Get().GetCurrentRoot().RootWidget.IsValid())
	{
		TabManager = FGlobalTabmanager::Get()->NewTabManager(SlateIM::FSlateIMManager::Get().GetCurrentRoot().RootWidget->GetRootTab());
	}
	else
	{
		ensureAlwaysMsgf(false, TEXT("Missing root widget when creating a tab. Are you missing a Begin Root?"));
		return;
	}

	const TSharedRef<FTabManager::FArea> PrimaryArea = TabManager->NewPrimaryArea();
	WorkingLayoutNodeStack.Emplace(FImTabLayoutNode{ PrimaryArea });
	TabLayout = FTabManager::NewLayout(TabGroupId)->AddArea(PrimaryArea);
}

SImTabGroup::~SImTabGroup()
{
	// Force-close the tabs to handle any that may have been pulled into their own windows
	for (const TPair<FName, FImTab>& Tab : TabsById)
	{
		if (Tab.Value.TabWidget.IsValid())
		{
			Tab.Value.TabWidget->ForceCloseTab();
		}
	}

	if (DuplicateTabSink.IsValid())
	{
		DuplicateTabSink->ForceCloseTab();
	}
}

void SImTabGroup::BeginTabGroupUpdates()
{
	checkf(WorkingLayoutNodeStack.Num() == 1, TEXT("The Tab Group's WorkingLayoutNodeStack should have exactly 1 entry. Are your Begin and End function calls mismatched?"));
	WorkingLayoutNodeStack.SetNumUninitialized(1, EAllowShrinking::No);
	WorkingLayoutNodeStack[0].CurrentChildIndex = 0;

	for (TPair<FName, FImTab>& Tab : TabsById)
	{
		Tab.Value.bDrawnThisFrame = false;
		Tab.Value.bAddedThisFrame = false;
	}
}

void SImTabGroup::FinalizeTabGroup()
{
	check(TabManager.IsValid());

	// Tabs not drawn this frame are removed: closed and released. A tab the user closed is still drawn, so it stays.
	TArray<FName, TInlineAllocator<8>> RemovedTabIds;
	bool bHasAddedTabs = false;
	for (const TPair<FName, FImTab>& Pair : TabsById)
	{
		if (!Pair.Value.bDrawnThisFrame)
		{
			RemovedTabIds.Add(Pair.Key);
		}
		else if (Pair.Value.bAddedThisFrame)
		{
			bHasAddedTabs = true;
		}
	}

	for (const FName& RemovedTabId : RemovedTabIds)
	{
		RemoveTab(RemovedTabId);
	}

	// Once the layout was restored, the user may have moved tabs: insert the new ones in the live layout instead of restoring the
	// declared layout, unless it is restored anyway
	if (bHasAddedTabs && bHasRestoredLayout && bIsLayoutUpToDate)
	{
		// In draw order. Tabs can hold stale entries past the last drawn index until RemoveUnusedChildren.
		for (const TSharedPtr<SImTab>& TabWidget : Tabs)
		{
			FImTab* Tab = TabWidget.IsValid() ? TabsById.Find(TabWidget->TabId) : nullptr;
			if (Tab == nullptr || !Tab->bAddedThisFrame || Tab->TabWidget != TabWidget)
			{
				continue;
			}

			Tab->bAddedThisFrame = false;
			if (!InsertTabInLiveLayout(TabWidget->TabId))
			{
				bIsLayoutUpToDate = false;
				break;
			}
		}
	}

	if (!bIsLayoutUpToDate)
	{
		check(TabLayout.IsValid());
		bIsLayoutUpToDate = true;
		
		TSharedPtr<SWindow> TabWindow;
		const TSharedPtr<ISlateIMRoot>& RootWidget = SlateIM::FSlateIMManager::Get().GetCurrentRoot().RootWidget;
		if (RootWidget.IsValid() && RootWidget->IsA<FSlateIMWindowRoot>())
		{
			TabWindow = StaticCastSharedPtr<FSlateIMWindowRoot>(RootWidget)->GetWindow();
		}

		// TODO - Save layout to restore from (part of overall SlateIM save/restore user's UI state)
		ChildSlot
		[
			TabManager->RestoreFrom(TabLayout.ToSharedRef(), TabWindow).ToSharedRef()
		];
		bHasRestoredLayout = true;
	}
}

void SImTabGroup::RemoveTab(const FName& TabId)
{
	// Remove the entry before the close so that HandleTabClosed ignores this programmatic close
	FImTab RemovedTab;
	check(TabManager.IsValid());
	if (TabsById.RemoveAndCopyValue(TabId, RemovedTab) && RemovedTab.TabWidget.IsValid()
		&& (RemovedTab.TabWidget->GetParent().IsValid() || TabManager->FindExistingLiveTab(FTabId(TabId)).IsValid()))
	{
		// also closes its window if it was the last tab of a window the user pulled it into
		RemovedTab.TabWidget->ForceCloseTab();
	}

	TabManager->UnregisterTabSpawner(TabId);

	// a later restore of the declared layout must not show it
	for (const TSharedRef<FTabManager::FArea>& Area : TabLayout->GetAreas())
	{
		UE::SlateIM::Private::VisitTabStacks(Area, [TabId](FSlateImTabStack& Stack)
		{
			Stack.RemoveTab(TabId);
			return false;
		});
	}
}

bool SImTabGroup::IsTabLive(const FName& TabId) const
{
	const FImTab* Tab = TabsById.Find(TabId);
	return Tab != nullptr && !Tab->bClosedByUser && Tab->TabWidget.IsValid() && Tab->TabWidget->GetParent().IsValid();
}

bool SImTabGroup::InsertTabInLiveLayout(const FName& TabId)
{
	const FImTab* Tab = TabsById.Find(TabId);
	const TSharedPtr<SImTab> TabWidget = Tab != nullptr ? Tab->TabWidget : nullptr;
	if (!TabWidget.IsValid())
	{
		return false;
	}

	if (TabWidget->GetParent().IsValid())
	{
		return true;
	}

	// Next to a live tab of its declared stack, wherever the user moved that tab
	FName PlaceholderId = NAME_None;
	for (const TSharedRef<FTabManager::FArea>& Area : TabLayout->GetAreas())
	{
		const bool bFoundStack = UE::SlateIM::Private::VisitTabStacks(Area, [this, TabId, &PlaceholderId](FSlateImTabStack& Stack)
		{
			if (!Stack.DoesContainTab(TabId))
			{
				return false;
			}

			for (const FTabManager::FTab& StackTab : Stack.GetTabs())
			{
				if (StackTab.TabId.TabType != TabId && IsTabLive(StackTab.TabId.TabType))
				{
					PlaceholderId = StackTab.TabId.TabType;
					break;
				}
			}
			return true;
		});

		if (bFoundStack)
		{
			break;
		}
	}

	// Else next to any live tab of the group
	if (PlaceholderId.IsNone())
	{
		for (const TSharedPtr<SImTab>& OtherTab : Tabs)
		{
			if (OtherTab.IsValid() && OtherTab->TabId != TabId && IsTabLive(OtherTab->TabId))
			{
				PlaceholderId = OtherTab->TabId;
				break;
			}
		}
	}

	if (PlaceholderId.IsNone())
	{
		return false;
	}

	// the tab manager only sets these on the tabs it spawns: same label as FTabManager::GetTabLabelBasedOnSpawner
	TabWidget->SetLabel(TabWidget->TabTitle.IsEmpty() ? FText::FromName(TabId) : TabWidget->TabTitle);
	if (TabWidget->TabIcon.IsSet())
	{
		TabWidget->SetTabIcon(TabWidget->TabIcon.GetIcon());
	}

	TabManager->InsertNewDocumentTab(PlaceholderId, TabId, FTabManager::FLiveTabSearch(), TabWidget.ToSharedRef());
	return true;
}

int32 SImTabGroup::GetNumChildren()
{
	return Tabs.Num();
}

FSlateIMChild SImTabGroup::GetChild(int32 Index)
{
	return (Tabs.IsValidIndex(Index) && Tabs[Index].IsValid()) ? FSlateIMChild(Tabs[Index].ToSharedRef()) : FSlateIMChild();
}

void SImTabGroup::UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData)
{
	TSharedPtr<SImTab> TabWidget = Child.GetWidget<SImTab>();
	if (!ensureMsgf(TabWidget.IsValid(), TEXT("Attempting to add a non-tab widget to a Tab Group, only Tabs can be added to Tab Groups")))
	{
		return;
	}
	
	if (!ensureMsgf(!WorkingLayoutNodeStack.IsEmpty(), TEXT("The Tab Group's WorkingLayoutNodeStack should not be empty. Are your Begin and End function calls mismatched?")))
	{
		return;
	}
	
	const TSharedPtr<FSlateImTabStack> Stack = StaticCastSharedPtr<FSlateImTabStack>(WorkingLayoutNodeStack.Last().Node->AsStack());
	if (!ensureMsgf(Stack.IsValid(), TEXT("Cannot add a tab without a Tab Stack. Are your Begin and End function calls mismatched?")))
	{
		return;
	}

	if (!Tabs.IsValidIndex(Index))
	{
		Tabs.SetNum(Index + 1);
	}
	Tabs[Index] = TabWidget;

	const FName TabId = TabWidget->TabId;
	FImTab& Tab = TabsById.FindOrAdd(TabId);
	Tab.TabWidget = TabWidget;

	if (const TSharedPtr<FSlateImTabStack> OldStack = StaticCastSharedPtr<FSlateImTabStack>(Tab.Stack.Pin()); OldStack.IsValid() && OldStack != Stack)
	{
		OldStack->RemoveTab(TabId);
		bIsLayoutUpToDate = false;
	}
	Tab.Stack = Stack;

	// Adding a tab to the declared layout doesn't require to restore it: FinalizeTabGroup inserts the new tabs in the live layout
	if (!Tab.bClosedByUser && !Stack->DoesContainTab(TabId))
	{
		Stack->AddTab(TabId, ETabState::OpenedTab);
		Stack->SetForegroundTabIfUnset(TabId);
	}

	check(TabManager.IsValid());
	if (!TabManager->HasTabSpawner(TabWidget->TabId))
	{
		FTabSpawnerEntry& Spawner = TabManager->RegisterTabSpawner(TabWidget->TabId, FOnSpawnTab::CreateSP(this, &SImTabGroup::SpawnTab));
		Spawner.SetReuseTabMethod(FOnFindTabToReuse::CreateSP(this, &SImTabGroup::ReuseTab));
		Spawner.SetDisplayName(TabWidget->TabTitle);
		Spawner.SetIcon(TabWidget->TabIcon);
	}
}

void SImTabGroup::RemoveUnusedChildren(int32 LastUsedChildIndex)
{
	// FinalizeTabGroup already removed and released the tabs not drawn this frame; a tab can also have moved to another index
	Tabs.SetNum(LastUsedChildIndex + 1);
}

FName SImTabGroup::GetTabGroupId() const
{
	return TabLayout.IsValid() ? TabLayout->GetLayoutName() : NAME_None;
}

bool SImTabGroup::IsTabForegrounded(const FName& TabId) const
{
	const FImTab* Tab = TabsById.Find(TabId);
	if (Tab == nullptr || Tab->bClosedByUser)
	{
		return false;
	}

	// If the Tab Manager is going to be restoring from layout this frame, query the layout directly
	if (!bIsLayoutUpToDate)
	{
		check(TabLayout.IsValid());
		return StaticCastSharedPtr<FSlateImTabLayout>(TabLayout)->IsTabForegrounded(TabId);
	}
	else if (Tab->TabWidget.IsValid())
	{
		if (Tab->TabWidget->IsForeground())
		{
			return true;
		}

		return (Tab->TabWidget->IsInSidebar() && Tab->TabWidget->IsDrawerOpen());
	}

	return false;
}

void SImTabGroup::SetSizeCoefficient(float SizeCoefficient)
{
	CurrentSizeCoefficient = SizeCoefficient;
}

void SImTabGroup::BeginTabSplitter(EOrientation Orientation)
{
	TSharedRef<FTabManager::FSplitter> TabSplitter = [this, Orientation]()
	{
		checkf(!WorkingLayoutNodeStack.IsEmpty(), TEXT("The Tab Group's WorkingLayoutNodeStack should not be empty. Are your Begin and End function calls mismatched?"));
		FImTabLayoutNode& ParentNode = WorkingLayoutNodeStack.Last();
		TSharedPtr<FSlateImTabSplitter> ParentSplitter = StaticCastSharedPtr<FSlateImTabSplitter>(ParentNode.Node->AsSplitter());
		checkf(ParentSplitter.IsValid(), TEXT("Tab Splitters can only be added to the Tab Group or other Tab Splitters. Are your Begin and End function calls mismatched?"));
		
		if (TSharedPtr<FTabManager::FSplitter> ExistingSplitter = ParentSplitter->GetChildAsSplitter(ParentNode.CurrentChildIndex))
		{
			if (ExistingSplitter->GetOrientation() != Orientation)
			{
				bIsLayoutUpToDate = false;
				ExistingSplitter->SetOrientation(Orientation);
			}
			return ExistingSplitter.ToSharedRef();
		}

		ParentSplitter->RemoveChildAt(ParentNode.CurrentChildIndex);
		bIsLayoutUpToDate = false;
		TSharedRef<FTabManager::FSplitter> TabSplitter = FTabManager::NewSplitter()
			->SetSizeCoefficient(CurrentSizeCoefficient)
			->SetOrientation(Orientation);
		return TabSplitter;
	}();

	// Reset the size coefficient after using it
	CurrentSizeCoefficient = 1.f;
	WorkingLayoutNodeStack.Emplace(FImTabLayoutNode{ TabSplitter });
}

void SImTabGroup::BeginTabStack(float InMinTabWidth)
{
	// FStack stores negative values as 0, compare against what it stores
	const float MinTabWidth = FMath::Max(InMinTabWidth, 0.f);
	TSharedRef<FTabManager::FStack> TabStack = [this, MinTabWidth]()
	{
		checkf(!WorkingLayoutNodeStack.IsEmpty(), TEXT("The Tab Group's WorkingLayoutNodeStack should not be empty. Are your Begin and End function calls mismatched?"));
		FImTabLayoutNode& ParentNode = WorkingLayoutNodeStack.Last();
		TSharedPtr<FSlateImTabSplitter> ParentSplitter = StaticCastSharedPtr<FSlateImTabSplitter>(ParentNode.Node->AsSplitter());
		checkf(ParentSplitter.IsValid(), TEXT("Tab Stacks can only be added to the Tab Group or other Tab Splitters. Are your Begin and End function calls mismatched?"));

		if (TSharedPtr<FTabManager::FStack> ExistingStack = ParentSplitter->GetChildAsStack(ParentNode.CurrentChildIndex))
		{
			// the tab well reads this at construction, so a change needs the layout rebuilt
			if (ExistingStack->GetMinTabWidth() != MinTabWidth)
			{
				ExistingStack->SetMinTabWidth(MinTabWidth);
				bIsLayoutUpToDate = false;
			}
			return ExistingStack.ToSharedRef();
		}

		ParentSplitter->RemoveChildAt(ParentNode.CurrentChildIndex);
		bIsLayoutUpToDate = false;
		TSharedRef<FTabManager::FStack> TabStack = FTabManager::NewStack()
			->SetSizeCoefficient(CurrentSizeCoefficient)
			->SetHideTabWell(false)
			->SetMinTabWidth(MinTabWidth);
		return TabStack;
	}();
	
	// Reset the size coefficient after using it
	CurrentSizeCoefficient = 1.f;
	WorkingLayoutNodeStack.Emplace(FImTabLayoutNode{ TabStack });
}

void SImTabGroup::EndTabLayoutNode()
{
	if (ensureMsgf(!WorkingLayoutNodeStack.IsEmpty(), TEXT("The Tab Group's WorkingLayoutNodeStack should not be empty. Are your Begin and End function calls mismatched?")))
	{
		const FImTabLayoutNode& Node = WorkingLayoutNodeStack.Pop(EAllowShrinking::No);
		if (ensureMsgf(!WorkingLayoutNodeStack.IsEmpty(), TEXT("The Tab Group's LayoutNodeStack should not be empty. Are your Begin and End function calls mismatched?")))
		{
			// Remove unused children in the Node
			if (const TSharedPtr<FSlateImTabSplitter> NodeSplitter = StaticCastSharedPtr<FSlateImTabSplitter>(Node.Node->AsSplitter()))
			{
				if (NodeSplitter->RemoveUnusedChildren(Node.CurrentChildIndex))
				{
					bIsLayoutUpToDate = false;
				}
			}
			
			FImTabLayoutNode& ParentNode = WorkingLayoutNodeStack.Last();
			if (const TSharedPtr<FSlateImTabSplitter> Splitter = StaticCastSharedPtr<FSlateImTabSplitter>(ParentNode.Node->AsSplitter()))
			{
				if (Splitter->SplitAt(ParentNode.CurrentChildIndex, Node.Node))
				{
					bIsLayoutUpToDate = false;
				}
				++ParentNode.CurrentChildIndex;
			}
			else if (ParentNode.Node->AsStack())
			{
				ensureMsgf(false, TEXT("Tab Stacks can only contain tabs. Are your Begin and End function calls mismatched?"));
			}
			else
			{
				ensureMsgf(false, TEXT("Unhandled tab Layout Node type. Are your Begin and End function calls mismatched?"));
			}
		}
	}
}

TSharedRef<SDockTab> SImTabGroup::SpawnTab(const FSpawnTabArgs& Args)
{
	if (TSharedPtr<SDockTab> ExistingTab = ReuseTab(Args.GetTabId()))
	{
		return ExistingTab.ToSharedRef();
	}
	
	return SNew(SDockTab)
	[
		SNew(STextBlock)
		.Text(FText::Format(NSLOCTEXT("SlateIM", "InvalidTabIdFormat", "Attempting to display invalid Tab Id: {0}"), FText::FromString(Args.GetTabId().ToString())))
	];
}

TSharedPtr<SDockTab> SImTabGroup::ReuseTab(const FTabId& TabId) const
{
	const FImTab* Tab = TabsById.Find(TabId.TabType);
	if (Tab != nullptr && Tab->TabWidget.IsValid())
	{
		return Tab->TabWidget.ToSharedRef();
	}

	return nullptr;
}

TSharedPtr<SImTab> SImTabGroup::FindTab(FName TabId) const
{
	const FImTab* Tab = TabsById.Find(TabId);
	return Tab != nullptr ? Tab->TabWidget : nullptr;
}

bool SImTabGroup::BeginTabDraw(FName TabId)
{
	FImTab* Tab = TabsById.Find(TabId);
	if (Tab == nullptr)
	{
		Tab = &TabsById.Add(TabId);
		Tab->bAddedThisFrame = true;
	}

	if (Tab->bDrawnThisFrame)
	{
		return false;
	}

	Tab->bDrawnThisFrame = true;
	return true;
}

bool SImTabGroup::IsTabClosedByUser(FName TabId) const
{
	const FImTab* Tab = TabsById.Find(TabId);
	return Tab != nullptr && Tab->bClosedByUser;
}

bool SImTabGroup::ReopenTab(FName TabId)
{
	FImTab* Tab = TabsById.Find(TabId);
	if (Tab == nullptr || !Tab->bClosedByUser)
	{
		return false;
	}

	Tab->bClosedByUser = false;
	if (const TSharedPtr<FSlateImTabStack> Stack = StaticCastSharedPtr<FSlateImTabStack>(Tab->Stack.Pin()))
	{
		if (!Stack->DoesContainTab(TabId))
		{
			Stack->AddTab(TabId, ETabState::OpenedTab);
		}
		Stack->SetForegroundTab(FTabId(TabId));
	}

	// Next to a live tab of its declared stack or of the group, which keeps the user's layout. Restore the declared layout only if no tab is
	// live or a restore is already pending.
	if (!bHasRestoredLayout || !bIsLayoutUpToDate || !InsertTabInLiveLayout(TabId))
	{
		bIsLayoutUpToDate = false;
	}
	return true;
}

void SImTabGroup::HandleTabClosed(TSharedRef<SDockTab> ClosedTab)
{
	const FName TabId = ClosedTab->GetLayoutIdentifier().TabType;
	FImTab* Tab = TabsById.Find(TabId);
	if (Tab == nullptr || Tab->TabWidget.Get() != &ClosedTab.Get())
	{
		return;
	}

	Tab->bClosedByUser = true;

	// So that a later restore of the declared layout does not show it. No restore now: it would discard the user's layout
	if (const TSharedPtr<FSlateImTabStack> Stack = StaticCastSharedPtr<FSlateImTabStack>(Tab->Stack.Pin()))
	{
		Stack->RemoveTab(TabId);
	}
}

TSharedRef<SImTab> SImTabGroup::GetDuplicateTabSink()
{
	if (!DuplicateTabSink.IsValid())
	{
		DuplicateTabSink = SNew(SImTab);
	}

	return DuplicateTabSink.ToSharedRef();
}

TSharedPtr<FTabManager> SImTabGroup::GetTabManager() const
{
	return TabManager;
}
