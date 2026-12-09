// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateIMInGameNomadTab.h"

#include "SlateIM.h"
#include "SlateIMInGameDockTab.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlateIMInGameNomadTab)

void ASlateIMInGameNomadTab::Init(const FName& InTabName, const FStringView& InTabTitle, const FSlateIcon& InTabIcon)
{
	TabName = InTabName;
	TabTitle = FText::FromStringView(InTabTitle);
	TabIcon = InTabIcon;
}

void ASlateIMInGameNomadTab::OnWidgetStarted()
{
	if (FSlateIMInGameDockTab* const DockTab = FSlateIMInGameDockTab::FindForWidget(*this))
	{
		bHostedByDockTab = true;
		DockTab->RegisterLiveWidget(*this);
		return;
	}

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab)
			.Clipping(EWidgetClipping::ClipToBounds)
			.TabRole(ETabRole::NomadTab)
			.Label(TabTitle)
			.OnTabActivated_Lambda([this](TSharedRef<SDockTab>, ETabActivationCause) 
				{ OnTabActivated(); })
			.OnTabClosed_Lambda([this](TSharedRef<SDockTab>) 
				{ OnTabDeactivated(); });
	}))
	.SetIcon(TabIcon);
}

void ASlateIMInGameNomadTab::OnWidgetStopped()
{
	if (bHostedByDockTab)
	{
		bHostedByDockTab = false;
		if (FSlateIMInGameDockTab* const DockTab = FSlateIMInGameDockTab::FindForWidget(*this))
		{
			DockTab->UnregisterLiveWidget(*this);
		}
		return;
	}

	if (TSharedPtr<SDockTab> RootTabPin = RootTab.Pin())
	{
		RootTabPin->SetOnTabActivated(SDockTab::FOnTabActivatedCallback());
		RootTabPin->SetOnTabClosed(SDockTab::FOnTabClosedCallback());
		RootTabPin->RequestCloseTab();
		RootTab.Reset();
		TabContent.Reset();
	}

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
}

void ASlateIMInGameNomadTab::DrawWidget(const float DeltaTime)
{
	if (bHostedByDockTab || !SlateIM::CanUpdateSlateIM())
	{
		return;
	}

	TSharedPtr<SDockTab> RootTabPin = RootTab.Pin();
	if (!RootTabPin.IsValid())
	{
		// This is the first time we call DrawWidget() since being enabled - invoke the tab
		RootTab = RootTabPin = FGlobalTabmanager::Get()->TryInvokeTab(TabName);
		check(RootTabPin.IsValid())
	}

	TSharedPtr<SWidget> NewExposedWidget;
	if (SlateIM::BeginExposedRoot(TabName, NewExposedWidget))
	{
		DrawContent(DeltaTime);
	}
	SlateIM::EndRoot();

	if (NewExposedWidget.IsValid())
	{
		if (NewExposedWidget != TabContent)
		{
			RootTabPin->SetContent(NewExposedWidget.ToSharedRef());
			TabContent = NewExposedWidget;
		}
	}
	else
	{
		RootTabPin->RequestCloseTab();
		OnTabDeactivated();
	}
}

void ASlateIMInGameNomadTab::OnTabActivated()
{
}

void ASlateIMInGameNomadTab::OnTabDeactivated()
{
	TabContent.Reset();
	RequestDestroy();
}

void ASlateIMInGameNomadTab::RequestDestroy()
{
	if (!bDestroyRequested)
	{
		bDestroyRequested = true;
		// A widget spawned locally (not replicated) has authority on a client, where the RPC would go to a server that never saw it.
		if (HasAuthority())
		{
			Destroy();
		}
		else
		{
			Server_Destroy();
		}
	}
}
