// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateIM.h"

#include "Containers/SImTab.h"
#include "Containers/SImTabGroup.h"
#include "Misc/SlateIMLogging.h"
#include "Misc/SlateIMManager.h"
#include "Misc/SlateIMWidgetScope.h"

namespace SlateIM
{	
	void BeginTabGroup(const FName& TabGroupId)
	{
		TSharedPtr<SImTabGroup> ContainerWidget;

		// Note widget scope must fall out of scope before we push container or else we are pushing this new container into itself instead of into its parent
		{
			FWidgetScope<SImTabGroup> Scope;
			ContainerWidget = Scope.GetWidget();

			if (!ContainerWidget || ContainerWidget->GetTabGroupId() != TabGroupId)
			{
				ContainerWidget = SNew(SImTabGroup)
					.TabGroupId(TabGroupId);
				Scope.UpdateWidget(ContainerWidget);
			}

			ContainerWidget->BeginTabGroupUpdates();
		}

		FSlateIMManager::Get().PushContainer(FContainerNode(ContainerWidget));
	}
	
	void EndTabGroup()
	{
		if (TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>())
		{
			TabGroup->FinalizeTabGroup();
		}
		FSlateIMManager::Get().PopContainer<SImTabGroup>();
	}

	void BeginTabStack(const FTabStackParams& Params)
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (ensureMsgf(TabGroup, TEXT("Cannot begin a Tab Stack - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			TabGroup->BeginTabStack(Params.MinTabWidth);
		}
	}

	void EndTabStack()
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (ensureMsgf(TabGroup, TEXT("Cannot end a Tab Stack - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			TabGroup->EndTabLayoutNode();
		}
	}

	void BeginTabSplitter(EOrientation Orientation)
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (ensureMsgf(TabGroup, TEXT("Cannot begin a Tab Splitter - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			TabGroup->BeginTabSplitter(Orientation);
		}
	}

	void EndTabSplitter()
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (ensureMsgf(TabGroup, TEXT("Cannot end a Tab Splitter - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			TabGroup->EndTabLayoutNode();
		}
	}

	void TabSplitterSizeCoefficient(float SizeCoefficient)
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (ensureMsgf(TabGroup, TEXT("Cannot set the Tab Splitter Size Coefficient - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			TabGroup->SetSizeCoefficient(SizeCoefficient);
		}
	}

	bool BeginTab(const FName& TabId, const FSlateIcon& TabIcon, const FText& TabTitle)
	{
		return BeginTab(TabId, {.TabIcon = TabIcon, .TabTitle = TabTitle});
	}

	bool BeginTab(const FName& TabId, const FTabParams& Params)
	{
		return BeginTab(TabId, Params, nullptr);
	}

	bool BeginTab(const FName& TabId, const FTabParams& Params, bool* bOutOpen)
	{
		TSharedPtr<SImTabGroup> TabGroup = FSlateIMManager::Get().GetCurrentContainer<SImTabGroup>();
		if (!ensureMsgf(TabGroup, TEXT("Cannot begin a Tab - the current container is not a Tab Group. Are your Begin and End function calls mismatched?")))
		{
			return false;
		}

		if (!TabGroup->BeginTabDraw(TabId))
		{
			if (!TabGroup->HasReportedDuplicateTabId())
			{
				TabGroup->SetReportedDuplicateTabId();
				ensureAlwaysMsgf(false, TEXT("Duplicate Tab Id '%s' in Tab Group '%s'. Tab Ids must be unique within a Tab Group; the content of the duplicate is not shown."), *TabId.ToString(), *TabGroup->GetTabGroupId().ToString());
			}

			// The duplicate's content goes into a hidden tab so that the caller's EndTab and content calls stay balanced
			FSlateIMManager::Get().PushContainer(FContainerNode(TabGroup->GetDuplicateTabSink()));
			if (bOutOpen)
			{
				*bOutOpen = true;
			}
			return false;
		}

		TSharedPtr<SImTab> ContainerWidget;

		// Note widget scope must fall out of scope before we push container or else we are pushing this new container into itself instead of into its parent
		{
			FWidgetScope<SImTab> Scope;
			// Reuse the tab created for this id when the tabs before it changed: it keeps its content and its place in the user's layout
			ContainerWidget = TabGroup->FindTab(TabId);

			if (!ContainerWidget)
			{
				ContainerWidget = SNew(SImTab)
					.CanEverClose(Params.bCanClose);
				ContainerWidget->TabId = TabId;
				ContainerWidget->SetOnTabDrawerOpened(FSimpleDelegate::CreateSP(ContainerWidget.Get(), &SImTab::OnDrawerOpened));
				ContainerWidget->SetOnTabDrawerClosed(FSimpleDelegate::CreateSP(ContainerWidget.Get(), &SImTab::OnDrawerClosed));

				// Params.TabIcon and Params.TabTitle are not updated after construction, this could be supported in the future but is not currently part of the Tab Manager API
				ContainerWidget->TabIcon = Params.TabIcon;
				ContainerWidget->TabTitle = Params.TabTitle;
				ContainerWidget->OwnerTabGroup = TabGroup;

				// Default tabs get no binding: only a closable tab can be closed by the user
				if (Params.bCanClose)
				{
					ContainerWidget->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(TabGroup.ToSharedRef(), &SImTabGroup::HandleTabClosed));
				}
			}

			if (Scope.GetWidget() != ContainerWidget)
			{
				Scope.UpdateWidget(ContainerWidget);

				// The tab and its content were hashed at another position: drop the stored hashes from the tab on so it, its widgets and the rest of the root update this frame
				FRootNode& Root = FSlateIMManager::Get().GetMutableCurrentRoot();
				Root.WidgetTreeDataHash.SetNum(FMath::Min(Root.WidgetTreeDataHash.Num(), Root.CurrentWidgetIndex), EAllowShrinking::No);
			}

			if (!FSlateIMManager::Get().GetMutableCurrentRoot().Tabs.Contains(TabId))
			{
				FSlateIMManager::Get().GetMutableCurrentRoot().Tabs.Add(TabId, ContainerWidget);
			}
		}

		FSlateIMManager::Get().PushContainer(FContainerNode(ContainerWidget));

		if (bOutOpen)
		{
			*bOutOpen = !TabGroup->IsTabClosedByUser(TabId);
		}

		return TabGroup->IsTabForegrounded(TabId);
	}

	void EndTab()
	{
		FSlateIMManager::Get().PopContainer<SImTab>();
	}
	
	void ActivateTab(const FName& TabId)
	{
		if (ensureMsgf(FSlateIMManager::Get().HasCurrentRoot(), TEXT("ActivateTab called without a current root. Have you started a root?!")))
		{
			FSlateIMManager::Get().GetMutableCurrentRoot().TabsToActivate.Add(TabId);
		}
	}
}
