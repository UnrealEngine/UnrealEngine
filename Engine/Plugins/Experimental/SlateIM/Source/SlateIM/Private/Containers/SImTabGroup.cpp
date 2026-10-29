// Copyright Epic Games, Inc. All Rights Reserved.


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
	for (const FImTab& Tab : Tabs)
	{
		if (Tab.TabWidget.IsValid())
		{
			Tab.TabWidget->ForceCloseTab();
		}
	}
}

void SImTabGroup::BeginTabGroupUpdates()
{
	checkf(WorkingLayoutNodeStack.Num() == 1, TEXT("The Tab Group's WorkingLayoutNodeStack should have exactly 1 entry. Are your Begin and End function calls mismatched?"));
	WorkingLayoutNodeStack.SetNumUninitialized(1, EAllowShrinking::No);
	WorkingLayoutNodeStack[0].CurrentChildIndex = 0;
}

void SImTabGroup::FinalizeTabGroup()
{
	// Find the tabs added and removed since the last update (a change of order doesn't matter)
	bool bTabsChanged = Tabs.Num() != PreviousTabIds.Num();
	for (int32 Index = 0; !bTabsChanged && Index < Tabs.Num(); ++Index)
	{
		bTabsChanged = Tabs[Index].TabId != PreviousTabIds[Index];
	}

	if (bTabsChanged)
	{
		TArray<FName> CurrentTabIds;
		CurrentTabIds.Reserve(Tabs.Num());
		for (const FImTab& Tab : Tabs)
		{
			CurrentTabIds.Add(Tab.TabId);
		}

		for (const FName& TabId : PreviousTabIds)
		{
			if (!CurrentTabIds.Contains(TabId))
			{
				RemoveTab(TabId);
			}
		}

		// Once the layout was restored, the user may have moved tabs: insert the new ones in the live layout instead of restoring the
		// declared layout, unless it is restored anyway
		if (bHasRestoredLayout && bIsLayoutUpToDate)
		{
			for (const FName& TabId : CurrentTabIds)
			{
				if (!PreviousTabIds.Contains(TabId) && !InsertTabInLiveLayout(TabId))
				{
					bIsLayoutUpToDate = false;
					break;
				}
			}
		}

		PreviousTabIds = MoveTemp(CurrentTabIds);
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
	TSharedPtr<SImTab> TabWidget;
	if (TabsById.RemoveAndCopyValue(TabId, TabWidget) && TabWidget.IsValid() && TabWidget->GetParent().IsValid())
	{
		// also closes its window if it was the last tab of a window the user pulled it into
		TabWidget->ForceCloseTab();
	}

	check(TabManager.IsValid());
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
	const TSharedPtr<SImTab> TabWidget = TabsById.FindRef(TabId);
	return TabWidget.IsValid() && TabWidget->GetParent().IsValid();
}

bool SImTabGroup::InsertTabInLiveLayout(const FName& TabId)
{
	const TSharedPtr<SImTab> TabWidget = TabsById.FindRef(TabId);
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

			for (const FTabManager::FTab& Tab : Stack.GetTabs())
			{
				if (Tab.TabId.TabType != TabId && IsTabLive(Tab.TabId.TabType))
				{
					PlaceholderId = Tab.TabId.TabType;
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
		for (const FImTab& Tab : Tabs)
		{
			if (Tab.TabId != TabId && IsTabLive(Tab.TabId))
			{
				PlaceholderId = Tab.TabId;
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

TSharedPtr<SImTab> SImTabGroup::FindTab(const FName& TabId) const
{
	return TabsById.FindRef(TabId);
}

int32 SImTabGroup::GetNumChildren()
{
	return Tabs.Num();
}

FSlateIMChild SImTabGroup::GetChild(int32 Index)
{
	return (Tabs.IsValidIndex(Index) && Tabs[Index].TabWidget.IsValid()) ? FSlateIMChild(Tabs[Index].TabWidget.ToSharedRef()) : FSlateIMChild();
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

	// Adding a tab to the declared layout doesn't require to restore it: FinalizeTabGroup inserts the new tabs in the live layout
	if (!Stack->DoesContainTab(TabWidget->TabId))
	{
		Stack->AddTab(TabWidget->TabId, ETabState::OpenedTab);
		Stack->SetForegroundTabIfUnset(TabWidget->TabId);
	}

	if (!Tabs.IsValidIndex(Index))
	{
		Tabs.SetNum(Index + 1);
	}

	Tabs[Index].TabId = TabWidget->TabId;
	Tabs[Index].TabWidget = TabWidget;
	TabsById.Add(TabWidget->TabId, TabWidget);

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
	// The removed tabs are closed and released by FinalizeTabGroup, a tab can also have moved to another index
	Tabs.SetNum(LastUsedChildIndex + 1);
}

FName SImTabGroup::GetTabGroupId() const
{
	return TabLayout.IsValid() ? TabLayout->GetLayoutName() : NAME_None;
}

bool SImTabGroup::IsTabForegrounded(const FName& TabId) const
{
	// If the Tab Manager is going to be restoring from layout this frame, query the layout directly
	if (!bIsLayoutUpToDate)
	{
		check(TabLayout.IsValid());
		return StaticCastSharedPtr<FSlateImTabLayout>(TabLayout)->IsTabForegrounded(TabId);
	}
	else
	{
		for (const FImTab& Tab : Tabs)
		{
			if (Tab.TabWidget.IsValid() && Tab.TabId == TabId)
			{
				if (Tab.TabWidget->IsForeground())
				{
					return true;
				}
				
				return (Tab.TabWidget->IsInSidebar() && Tab.TabWidget->IsDrawerOpen());
			}
		}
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
	return TabsById.FindRef(TabId.TabType);
}
