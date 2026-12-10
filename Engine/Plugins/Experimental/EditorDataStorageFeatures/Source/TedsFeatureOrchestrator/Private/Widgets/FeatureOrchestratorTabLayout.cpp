// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FeatureOrchestratorTabLayout.h"

#include "Algo/AnyOf.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/LayoutExtender.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "FeatureOrchestratorTabLayout"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

const FName FTabRegions::Center("FeatureOrchestrator.Region.Center");
const FName FTabRegions::Left("FeatureOrchestrator.Region.Left");
const FName FTabRegions::Right("FeatureOrchestrator.Region.Right");
const FName FTabRegions::Bottom("FeatureOrchestrator.Region.Bottom");

namespace Private
{
	void CollectTabIds(const TSharedRef<FTabManager::FLayoutNode>& Node, TSet<FName>& OutTabIds)
	{
		if (const TSharedPtr<FTabManager::FStack> Stack = Node->AsStack())
		{
			for (const FTabManager::FTab& Tab : Stack->GetTabs())
			{
				OutTabIds.Add(Tab.TabId.TabType);
			}
		}
		else if (const TSharedPtr<FTabManager::FSplitter> Splitter = Node->AsSplitter())
		{
			for (const TSharedRef<FTabManager::FLayoutNode>& Child : Splitter->GetChildNodes())
			{
				CollectTabIds(Child, OutTabIds);
			}
		}
	}
}

FFeatureOrchestratorTabLayout::FFeatureOrchestratorTabLayout(const TSharedPtr<SDockTab>& InOwnerTab)
	: TabManager(FFeatureOrchestratorTabManager::Create(InOwnerTab))
{
	MenuGroup = TabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("PanelsMenuCategory", "Panels"));
	Host = SNew(SBox);
}

FFeatureOrchestratorTabLayout::~FFeatureOrchestratorTabLayout()
{
	TabManager->Shutdown();
}

TSharedRef<SWidget> FFeatureOrchestratorTabLayout::GetWidget() const
{
	return Host.ToSharedRef();
}

void FFeatureOrchestratorTabLayout::ForEachRegisteredTabId(TFunctionRef<void(FName TabId)> Function) const
{
	for (const TPair<FName, FRegisteredTab>& Pair : Tabs)
	{
		Function(Pair.Key);
	}
}

void FFeatureOrchestratorTabLayout::RestoreLayout(const TSharedRef<FTabManager::FLayout>& Layout)
{
	TSet<FName> LayoutTabs;
	for (const TSharedRef<FTabManager::FArea>& Area : Layout->GetAreas())
	{
		Private::CollectTabIds(Area, LayoutTabs);
	}

	// Placements are made against the regions, so a layout that lacks one gets a placeholder for it at the end.
	if (const TSharedPtr<FTabManager::FArea> PrimaryArea = Layout->GetPrimaryArea().Pin())
	{
		for (const FName Region : { FTabRegions::Center, FTabRegions::Left, FTabRegions::Right, FTabRegions::Bottom })
		{
			if (!LayoutTabs.Contains(Region))
			{
				PrimaryArea->Split(FTabManager::NewStack()->AddTab(Region, ETabState::ClosedTab));
				LayoutTabs.Add(Region);
			}
		}
	}

	// The layout decides where every tab it names goes. The rest are placed again, by their registrations.
	PlacedTabs = MoveTemp(LayoutTabs);
	bHasRestored = true;
	Restore(Layout);
}

TSharedRef<FTabManager::FLayout> FFeatureOrchestratorTabLayout::PersistLayout() const
{
	return TabManager->PersistLayout();
}

void FFeatureOrchestratorTabLayout::Flush()
{
	if (!bHasRestored)
	{
		Restore(MakeBaseLayout());
	}
	else
	{
		const bool bNeedsPlacement = Algo::AnyOf(PendingOpens, [this](FName TabId)
		{
			return !PlacedTabs.Contains(TabId);
		});

		if (bNeedsPlacement)
		{
			Restore(TabManager->PersistLayout());
		}
	}

	// Tabs placed by the restore were placed open. The rest have a location already and only need opening.
	// Taken first: spawning a tab creates its content, which may ask for other tabs.
	const TSet<FName> Opens = MoveTemp(PendingOpens);
	PendingOpens.Reset();
	if (Opens.IsEmpty())
	{
		return;
	}

	// Tabs the features opened are not the user changing the layout.
	TabManager->MakeProgrammaticChange([this, &Opens]()
	{
		for (const FName TabId : Opens)
		{
			if (!TabManager->FindExistingLiveTab(FTabId(TabId)))
			{
				TabManager->TryInvokeTab(FTabId(TabId));
			}
		}
	});
}

void FFeatureOrchestratorTabLayout::RegisterTab(FTabRegistration Registration)
{
	const FName TabId = Registration.TabId;
	if (TabId.IsNone())
	{
		return;
	}

	UnregisterTab(TabId);

	TabManager->RegisterTabSpawner(TabId, FOnSpawnTab::CreateSP(this, &FFeatureOrchestratorTabLayout::SpawnTab, TabId))
		.SetDisplayName(Registration.DisplayName)
		.SetTooltipText(Registration.ToolTip)
		.SetIcon(Registration.Icon)
		.SetGroup(MenuGroup.ToSharedRef());

	Tabs.Add(TabId, FRegisteredTab{ .Registration = MoveTemp(Registration) });
	RegisteredTabsChanged.Broadcast();
}

void FFeatureOrchestratorTabLayout::UnregisterTab(FName TabId)
{
	if (!Tabs.Contains(TabId))
	{
		return;
	}

	// A tab closed because it is no longer available is not the user changing the layout.
	TabManager->MakeProgrammaticChange([this, TabId]()
	{
		CloseTab(TabId);
	});
	TabManager->UnregisterTabSpawner(TabId);
	Tabs.Remove(TabId);
	RegisteredTabsChanged.Broadcast();
}

void FFeatureOrchestratorTabLayout::OpenTab(FName TabId)
{
	if (!Tabs.Contains(TabId))
	{
		return;
	}

	if (bHasRestored && PlacedTabs.Contains(TabId))
	{
		TabManager->MakeProgrammaticChange([this, TabId]()
		{
			TabManager->TryInvokeTab(FTabId(TabId));
		});
	}
	else
	{
		PendingOpens.Add(TabId);
	}
}

void FFeatureOrchestratorTabLayout::CloseTab(FName TabId)
{
	PendingOpens.Remove(TabId);

	if (const TSharedPtr<SDockTab> LiveTab = TabManager->FindExistingLiveTab(FTabId(TabId)))
	{
		LiveTab->RequestCloseTab();
	}
}

bool FFeatureOrchestratorTabLayout::IsTabOpen(FName TabId) const
{
	return PendingOpens.Contains(TabId) || TabManager->FindExistingLiveTab(FTabId(TabId)).IsValid();
}

TSharedRef<FTabManager::FLayout> FFeatureOrchestratorTabLayout::MakeBaseLayout()
{
	// The side regions are wrapped in vertical splitters so tabs anchored to them can split above and below.
	return FTabManager::NewLayout("FeatureOrchestratorLayout_v1")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.2f)
				->Split
				(
					FTabManager::NewStack()
					->AddTab(FTabRegions::Left, ETabState::ClosedTab)
				)
			)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.5f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.7f)
					->AddTab(FTabRegions::Center, ETabState::ClosedTab)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.3f)
					->AddTab(FTabRegions::Bottom, ETabState::ClosedTab)
				)
			)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.3f)
				->Split
				(
					FTabManager::NewStack()
					->AddTab(FTabRegions::Right, ETabState::ClosedTab)
				)
			)
		);
}

void FFeatureOrchestratorTabLayout::PlaceNewTabs(const TSharedRef<FTabManager::FLayout>& Layout)
{
	TArray<FName> Unplaced;
	for (const TPair<FName, FRegisteredTab>& Pair : Tabs)
	{
		if (!PlacedTabs.Contains(Pair.Key))
		{
			Unplaced.Add(Pair.Key);
		}
	}

	auto MakeTab = [this](FName TabId)
	{
		return FTabManager::FTab(FTabId(TabId), PendingOpens.Contains(TabId) ? ETabState::OpenedTab : ETabState::ClosedTab);
	};

	// A tab can only be placed against an anchor the layout already holds, and extensions don't see the tabs added by the same
	// pass. So tabs anchored to other new tabs are placed over several passes, each one against what the previous ones added.
	while (!Unplaced.IsEmpty())
	{
		const TSharedRef<FLayoutExtender> Extender = MakeShared<FLayoutExtender>();
		TArray<TPair<FName, TSharedRef<bool>>> SplitPlacements;
		TArray<FName> PlacedThisPass;

		for (const FName TabId : Unplaced)
		{
			const FTabPlacement& Placement = Tabs[TabId].Registration.Placement;
			if (!PlacedTabs.Contains(Placement.RelativeTo))
			{
				continue;
			}

			PlacedThisPass.Add(TabId);
			const FTabId AnchorId(Placement.RelativeTo);

			switch (Placement.Position)
			{
			case ETabPosition::Before:
				Extender->ExtendLayout(AnchorId, ELayoutExtensionPosition::Before, MakeTab(TabId));
				break;

			case ETabPosition::After:
				Extender->ExtendLayout(AnchorId, ELayoutExtensionPosition::After, MakeTab(TabId));
				break;

			case ETabPosition::Left:
			case ETabPosition::Right:
			case ETabPosition::Above:
			case ETabPosition::Below:
			{
				const bool bHorizontal = Placement.Position == ETabPosition::Left || Placement.Position == ETabPosition::Right;
				const bool bInsertBefore = Placement.Position == ETabPosition::Left || Placement.Position == ETabPosition::Above;
				const TSharedRef<bool> bWasPlaced = MakeShared<bool>(false);
				SplitPlacements.Emplace(TabId, bWasPlaced);

				Extender->ExtendSplitter(
					AnchorId,
					bHorizontal ? ESplitterExtensionOrientation::ParentHorizontalSplitter : ESplitterExtensionOrientation::ParentVerticalSplitter,
					[Tab = MakeTab(TabId), bInsertBefore, bWasPlaced](TSharedRef<FTabManager::FSplitter> Splitter, TSharedRef<FTabManager::FLayoutNode> SplitterChild)
					{
						if (*bWasPlaced)
						{
							return;
						}
						*bWasPlaced = true;

						// Split the anchor's space evenly rather than taking the default share, which can dwarf the anchor.
						const TSharedRef<FTabManager::FStack> NewStack = FTabManager::NewStack()
							->SetSizeCoefficient(SplitterChild->GetSizeCoefficient())
							->AddTab(Tab);

						if (bInsertBefore)
						{
							Splitter->InsertBefore(SplitterChild, NewStack);
						}
						else
						{
							Splitter->InsertAfter(SplitterChild, NewStack);
						}
					});
				break;
			}
			}
		}

		if (PlacedThisPass.IsEmpty())
		{
			// The rest are anchored to tabs that were never registered, or to each other.
			for (const FName TabId : Unplaced)
			{
				Extender->ExtendLayout(FTabId(FTabRegions::Center), ELayoutExtensionPosition::After, MakeTab(TabId));
			}
			Layout->ProcessExtensions(*Extender);
			PlacedTabs.Append(Unplaced);
			return;
		}

		Layout->ProcessExtensions(*Extender);

		// A split needs a parent splitter in that orientation. Without one, the tab joins its anchor's stack instead.
		const TSharedRef<FLayoutExtender> FallbackExtender = MakeShared<FLayoutExtender>();
		bool bNeedsFallback = false;
		for (const TPair<FName, TSharedRef<bool>>& SplitPlacement : SplitPlacements)
		{
			if (!*SplitPlacement.Value)
			{
				FallbackExtender->ExtendLayout(FTabId(Tabs[SplitPlacement.Key].Registration.Placement.RelativeTo), ELayoutExtensionPosition::After, MakeTab(SplitPlacement.Key));
				bNeedsFallback = true;
			}
		}
		if (bNeedsFallback)
		{
			Layout->ProcessExtensions(*FallbackExtender);
		}

		PlacedTabs.Append(PlacedThisPass);
		Unplaced.RemoveAll([&PlacedThisPass](FName TabId)
		{
			return PlacedThisPass.Contains(TabId);
		});
	}
}

void FFeatureOrchestratorTabLayout::Restore(const TSharedRef<FTabManager::FLayout>& Layout)
{
	if (!bHasRestored)
	{
		PlacedTabs.Append({ FTabRegions::Center, FTabRegions::Left, FTabRegions::Right, FTabRegions::Bottom });
	}

	PlaceNewTabs(Layout);

	// The tabs about to be replaced give up their content, so their replacements can take it.
	for (TPair<FName, FRegisteredTab>& Pair : Tabs)
	{
		if (const TSharedPtr<SDockTab> LiveTab = TabManager->FindExistingLiveTab(FTabId(Pair.Key)))
		{
			LiveTab->SetContent(SNullWidget::NullWidget);
		}
		Pair.Value.LiveTab.Reset();
	}

	// The host lets go of the old area first, as the rebuild requires. Within the programmatic change, as letting go of it
	// can close tabs too.
	TabManager->MakeProgrammaticChange([this, &Layout]()
	{
		Host->SetContent(SNullWidget::NullWidget);
		Host->SetContent(TabManager->Rebuild(Layout));
	});

	// A rebuild usually runs from the pane's Tick, which Slate calls while it paints, after the window's prepass. Without a
	// prepass of their own, the new widgets would be drawn this frame with no desired sizes, which shows as a flicker.
	// At the scale the window's own prepass uses. Before the host is in a window, the window's prepass is still to come.
	if (FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Host.ToSharedRef()))
		{
			Host->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		}
	}

	bHasRestored = true;

	// The rebuild spawned every tab the layout opens, so content no tab took is content of a tab the layout closed. It goes,
	// as it does when the user or a feature closes the tab. Not that of a tab the next flush opens.
	TArray<TSharedPtr<SWidget>> OrphanedContent;
	for (TPair<FName, FRegisteredTab>& Pair : Tabs)
	{
		if (Pair.Value.Content.IsValid()
			&& !PendingOpens.Contains(Pair.Key)
			&& !TabManager->FindExistingLiveTab(FTabId(Pair.Key)).IsValid())
		{
			OrphanedContent.Add(MoveTemp(Pair.Value.Content));
			Pair.Value.Content.Reset();
		}
	}

	// Released here, as the function returns: once the layout is whole again and outside the programmatic change, as
	// content may ask things of the layout as it is destroyed.
}

TSharedRef<SDockTab> FFeatureOrchestratorTabLayout::SpawnTab(const FSpawnTabArgs& Args, FName TabId)
{
	FRegisteredTab* Registered = Tabs.Find(TabId);
	if (!Registered)
	{
		return SNew(SDockTab).TabRole(ETabRole::PanelTab);
	}

	if (!Registered->Content.IsValid())
	{
		Registered->Content = Registered->Registration.CreateContent
			? Registered->Registration.CreateContent()
			: SNullWidget::NullWidget;
	}

	const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		.Label(Registered->Registration.DisplayName)
		.ToolTipText(Registered->Registration.ToolTip)
		.OnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(this, &FFeatureOrchestratorTabLayout::OnTabClosed, TabId))
		[
			Registered->Content.ToSharedRef()
		];

	DockTab->SetTabIcon(Registered->Registration.Icon.GetIcon());
	Registered->LiveTab = DockTab;

	return DockTab;
}

void FFeatureOrchestratorTabLayout::OnTabClosed(TSharedRef<SDockTab> Tab, FName TabId)
{
	FRegisteredTab* Registered = Tabs.Find(TabId);
	if (Registered && Registered->LiveTab.Pin() == Tab)
	{
		Registered->Content.Reset();
		Registered->LiveTab.Reset();
	}
}

}

#undef LOCTEXT_NAMESPACE
