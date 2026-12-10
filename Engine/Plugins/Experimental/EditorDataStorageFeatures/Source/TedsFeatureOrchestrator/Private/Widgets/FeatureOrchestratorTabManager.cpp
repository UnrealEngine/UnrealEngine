// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FeatureOrchestratorTabManager.h"

#include "Framework/Application/SlateApplication.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

TSharedRef<FFeatureOrchestratorTabManager> FFeatureOrchestratorTabManager::Create(const TSharedPtr<SDockTab>& InOwnerTab)
{
	const TSharedRef<FFeatureOrchestratorTabManager> Manager = MakeShareable(new FFeatureOrchestratorTabManager(InOwnerTab));

	// Bound once shared, so the delegates can hold it weakly.
	Manager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateSP(Manager, &FFeatureOrchestratorTabManager::HandlePersistLayout));
	if (InOwnerTab.IsValid())
	{
		Manager->TabForegroundedHandle = FGlobalTabmanager::Get()->OnTabForegrounded_Subscribe(
			FOnActiveTabChanged::FDelegate::CreateSP(Manager, &FFeatureOrchestratorTabManager::HandleTabForegrounded));
	}
	return Manager;
}

FFeatureOrchestratorTabManager::FFeatureOrchestratorTabManager(const TSharedPtr<SDockTab>& InOwnerTab)
	// No nomad tabs: the orchestrator's tabs are all its features'.
	: FTabManager(InOwnerTab, MakeShared<FTabManager::FTabSpawner>())
{
}

FFeatureOrchestratorTabManager::~FFeatureOrchestratorTabManager()
{
	if (TabForegroundedHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->OnTabForegrounded_Unsubscribe(TabForegroundedHandle);
	}
}

void FFeatureOrchestratorTabManager::MakeProgrammaticChange(TFunctionRef<void()> Change)
{
	// A save still pending was asked for by the user changing the layout, as a programmatic change clears its own. It is
	// reported now, before the change below clears it with the rest.
	ReportPendingUserChange();

	++ProgrammaticDepth;
	Change();
	--ProgrammaticDepth;

	if (ProgrammaticDepth == 0)
	{
		ClearPendingLayoutSave();
	}
}

void FFeatureOrchestratorTabManager::ReportPendingUserChange()
{
	if (ProgrammaticDepth == 0 && PendingLayoutSaveHandle.IsValid())
	{
		SavePersistentLayout();
	}
}

TSharedRef<SWidget> FFeatureOrchestratorTabManager::Rebuild(const TSharedRef<FTabManager::FLayout>& Layout)
{
	TSharedPtr<SWidget> PrimaryArea;

	// Closing and respawning the tabs asks for a save, which would report the rebuild as the user changing the layout.
	MakeProgrammaticChange([this, &Layout, &PrimaryArea]()
	{
		CloseAllAreas();

		// Floated tabs are parented to the owner tab's window, as they would be to any document tab's.
		const TSharedPtr<SDockTab> OwnerTab = OwnerTabPtr.Pin();
		const TSharedPtr<SWindow> ParentWindow = OwnerTab.IsValid() ? OwnerTab->GetParentWindow() : TSharedPtr<SWindow>();
		PrimaryArea = RestoreFrom(Layout, ParentWindow);
	});

	// The windows of floated tabs are made anew, shown, whether or not this is the manager whose windows are out.
	RefreshFloatingWindows();

	return PrimaryArea.IsValid() ? PrimaryArea.ToSharedRef() : SNullWidget::NullWidget;
}

void FFeatureOrchestratorTabManager::Shutdown()
{
	// A tab the user floated lives in its own window, which must not outlive what fills it.
	MakeProgrammaticChange([this]()
	{
		CloseAllAreas();
	});
	UnregisterAllTabSpawners();
}

void FFeatureOrchestratorTabManager::HandlePersistLayout(const TSharedRef<FTabManager::FLayout>& Layout)
{
	if (IsUserChange())
	{
		UserLayoutChanged.Broadcast();
	}
}

void FFeatureOrchestratorTabManager::SetActive(bool bInActive)
{
	bActive = bInActive;
	RefreshFloatingWindows();
}

bool FFeatureOrchestratorTabManager::ShouldShowFloatingWindows() const
{
	const TSharedPtr<SDockTab> OwnerTab = OwnerTabPtr.Pin();
	return bActive && (!OwnerTab.IsValid() || OwnerTab->IsForeground());
}

void FFeatureOrchestratorTabManager::RefreshFloatingWindows()
{
	const bool bShown = ShouldShowFloatingWindows();
	if (bShown == bFloatingWindowsShown && bShown)
	{
		// Shown windows stay shown. Hidden ones are hidden again, as a restore may have made them anew.
		return;
	}
	bFloatingWindowsShown = bShown;

	for (const TSharedRef<SWindow>& Window : GetFloatingWindows())
	{
		if (bShown)
		{
			Window->ShowWindow();
		}
		else
		{
			Window->HideWindow();
		}
	}
}

TArray<TSharedRef<SWindow>> FFeatureOrchestratorTabManager::GetFloatingWindows() const
{
	const TSharedPtr<SDockTab> OwnerTab = OwnerTabPtr.Pin();
	const TSharedPtr<SWindow> OwnerWindow = OwnerTab.IsValid() ? OwnerTab->GetParentWindow() : nullptr;

	TArray<TSharedRef<SWindow>> Windows;
	for (const TWeakPtr<SDockTab>& WeakTab : LiveTabs)
	{
		const TSharedPtr<SDockTab> Tab = WeakTab.Pin();
		const TSharedPtr<SWindow> Window = Tab.IsValid() ? Tab->GetParentWindow() : nullptr;
		if (Window.IsValid() && Window != OwnerWindow)
		{
			Windows.AddUnique(Window.ToSharedRef());
		}
	}
	return Windows;
}

void FFeatureOrchestratorTabManager::DrawAttention(const TSharedRef<SDockTab>& TabToHighlight)
{
	// FGlobalTabmanager brings forward the major tab of the managers it made, which this isn't one of.
	if (const TSharedPtr<SDockTab> OwnerTab = OwnerTabPtr.Pin(); OwnerTab.IsValid() && !OwnerTab->IsForeground())
	{
		FGlobalTabmanager::Get()->DrawAttention(OwnerTab.ToSharedRef());
	}

	FTabManager::DrawAttention(TabToHighlight);
}

void FFeatureOrchestratorTabManager::OnTabOpening(const TSharedRef<SDockTab>& TabBeingOpened)
{
	LiveTabs.RemoveAll([](const TWeakPtr<SDockTab>& Tab) { return !Tab.IsValid(); });
	LiveTabs.AddUnique(TabBeingOpened);

	FTabManager::OnTabOpening(TabBeingOpened);
}

void FFeatureOrchestratorTabManager::OnTabClosing(const TSharedRef<SDockTab>& TabBeingClosed)
{
	LiveTabs.RemoveAll([&TabBeingClosed](const TWeakPtr<SDockTab>& Tab) { return !Tab.IsValid() || Tab.Pin() == TabBeingClosed; });

	FTabManager::OnTabClosing(TabBeingClosed);
}

void FFeatureOrchestratorTabManager::OnTabRelocated(const TSharedRef<SDockTab>& RelocatedTab, const TSharedPtr<SWindow>& NewOwnerWindow)
{
	FTabManager::OnTabRelocated(RelocatedTab, NewOwnerWindow);

	// A tab dragged into a window of its own is in front, as the user just put it there.
	bFloatingWindowsShown = ShouldShowFloatingWindows();
}

void FFeatureOrchestratorTabManager::HandleTabForegrounded(TSharedPtr<SDockTab> NewForegroundTab, TSharedPtr<SDockTab> BackgroundedTab)
{
	const TSharedPtr<SDockTab> OwnerTab = OwnerTabPtr.Pin();
	if (OwnerTab.IsValid() && (NewForegroundTab == OwnerTab || BackgroundedTab == OwnerTab))
	{
		RefreshFloatingWindows();
	}
}

}
