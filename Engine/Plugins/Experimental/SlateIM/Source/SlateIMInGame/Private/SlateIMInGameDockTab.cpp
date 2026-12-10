// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateIMInGameDockTab.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CoreMisc.h"
#include "SlateIM.h"
#include "SlateIMInGameNomadTab.h"
#include "Widgets/Docking/SDockTab.h"

namespace SlateIMInGameDockTab
{
	const TCHAR* const AutoStartKey = TEXT("bAutoStart");
}

TArray<FSlateIMInGameDockTab*> FSlateIMInGameDockTab::Instances;
ISlateIMInGameDockTabHost* FSlateIMInGameDockTab::Host = nullptr;

TUniquePtr<FSlateIMInGameDockTab> FSlateIMInGameDockTab::Create(const TSubclassOf<ASlateIMInGameNomadTab>& InWidgetClass, const FSlateIMInGameDockTabArgs& InArgs)
{
	if (IsRunningDedicatedServer() || IsRunningCommandlet() || !FSlateApplication::IsInitialized())
	{
		return nullptr;
	}

	if (!ensureMsgf(InWidgetClass, TEXT("FSlateIMInGameDockTab needs an ASlateIMInGameNomadTab class.")))
	{
		return nullptr;
	}

	// Widgets pass their tab name, title and icon to Init() in their constructor, so the class default object has them.
	const ASlateIMInGameNomadTab* const WidgetCDO = InWidgetClass->GetDefaultObject<ASlateIMInGameNomadTab>();
	FSlateIMInGameDockTabArgs ResolvedArgs = InArgs;
	if (ResolvedArgs.TabId.IsNone())
	{
		ResolvedArgs.TabId = WidgetCDO->GetTabName();
	}
	if (ResolvedArgs.DisplayName.IsEmpty())
	{
		ResolvedArgs.DisplayName = WidgetCDO->GetTabTitle();
	}
	if (!ResolvedArgs.Icon.IsSet())
	{
		ResolvedArgs.Icon = WidgetCDO->GetTabIcon();
	}

	if (!ensureMsgf(!ResolvedArgs.TabId.IsNone(), TEXT("FSlateIMInGameDockTab for %s needs a tab id."), *InWidgetClass->GetName()))
	{
		return nullptr;
	}

	return TUniquePtr<FSlateIMInGameDockTab>(new FSlateIMInGameDockTab(InWidgetClass, ResolvedArgs));
}

FSlateIMInGameDockTab* FSlateIMInGameDockTab::FindForWidget(const ASlateIMInGameNomadTab& Widget)
{
	for (FSlateIMInGameDockTab* const Instance : Instances)
	{
		if (Widget.IsA(Instance->WidgetClass))
		{
			return Instance;
		}
	}

	return nullptr;
}

void FSlateIMInGameDockTab::SetHost(ISlateIMInGameDockTabHost* InHost)
{
	if (InHost == Host)
	{
		return;
	}

	for (FSlateIMInGameDockTab* const Instance : Instances)
	{
		if (Host)
		{
			Host->UnregisterDockTab(*Instance);
		}
		else
		{
			Instance->UnregisterNomadTabSpawner();
		}
	}

	Host = InHost;

	for (FSlateIMInGameDockTab* const Instance : Instances)
	{
		if (Host)
		{
			Host->RegisterDockTab(*Instance);
		}
		else
		{
			Instance->RegisterNomadTabSpawner();
		}
	}
}

FSlateIMInGameDockTab::FSlateIMInGameDockTab(const TSubclassOf<ASlateIMInGameNomadTab>& InWidgetClass, const FSlateIMInGameDockTabArgs& InArgs)
	: WidgetClass(InWidgetClass)
	, Args(InArgs)
{
	Instances.Add(this);

	LoadSettings();

#if WITH_EDITOR
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddRaw(this, &FSlateIMInGameDockTab::HandleGameModePostLogin);
#endif // WITH_EDITOR

	if (Host)
	{
		Host->RegisterDockTab(*this);
	}
	else
	{
		RegisterNomadTabSpawner();
	}

	TickHandle = FSlateApplication::Get().OnPreTick().AddRaw(this, &FSlateIMInGameDockTab::Tick);
}

FSlateIMInGameDockTab::~FSlateIMInGameDockTab()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPreTick().Remove(TickHandle);

		// Close the tab (module unloaded mid-session): left open, a new instance would focus it instead of spawning its own.
		// Not at engine exit, where the layout has already been saved with the tab open.
		if (const TSharedPtr<SDockTab> RootTabPin = RootTab.Pin())
		{
			RootTabPin->SetOnTabClosed(SDockTab::FOnTabClosedCallback());
			if (!IsEngineExitRequested())
			{
				RootTabPin->RequestCloseTab();
			}
		}
	}

	// Hosted widgets would otherwise keep running with nothing drawing them.
	if (!IsEngineExitRequested())
	{
		StopAllLiveWidgets();
	}

	if (Host)
	{
		Host->UnregisterDockTab(*this);
	}
	else
	{
		UnregisterNomadTabSpawner();
	}

#if WITH_EDITOR
	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);
#endif // WITH_EDITOR

	Instances.Remove(this);
}

TSharedRef<SDockTab> FSlateIMInGameDockTab::SpawnTab(const ETabRole Role)
{
	const TSharedRef<SDockTab> NewTab = SNew(SDockTab)
		.Clipping(EWidgetClipping::ClipToBounds)
		.TabRole(Role)
		.Label(Args.DisplayName)
		.OnTabClosed_Lambda([this](TSharedRef<SDockTab>)
		{
			HandleTabClosed();
		});

	// Tabs opened from the menu or restored from the saved layout are created here, not through OpenTab().
	RootTab = NewTab;
	// The previous tab may have died without OnTabClosed (layout reset), and the exposed root keeps returning the same widget.
	TabContent.Reset();
	bTabJustOpened = true;
	return NewTab;
}

void FSlateIMInGameDockTab::SetSpawnerTabManager(const TSharedPtr<FTabManager>& InTabManager)
{
	SpawnerTabManager = InTabManager;
}

void FSlateIMInGameDockTab::RegisterNomadTabSpawner()
{
	if (bNomadSpawnerRegistered)
	{
		return;
	}

	const TSharedRef<FGlobalTabmanager> GlobalTabManager = FGlobalTabmanager::Get();
	GlobalTabManager->RegisterNomadTabSpawner(Args.TabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SpawnTab(ETabRole::NomadTab);
	}))
		.SetDisplayName(Args.DisplayName)
		.SetTooltipText(Args.Tooltip)
		.SetIcon(Args.Icon);

	SpawnerTabManager = GlobalTabManager;
	bNomadSpawnerRegistered = true;
}

void FSlateIMInGameDockTab::UnregisterNomadTabSpawner()
{
	if (!bNomadSpawnerRegistered)
	{
		return;
	}

	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Args.TabId);
	}

	SpawnerTabManager.Reset();
	bNomadSpawnerRegistered = false;
}

#if WITH_EDITOR
void FSlateIMInGameDockTab::HandleGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	const UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
	if (!World || !World->IsPlayInEditor() || !NewPlayer)
	{
		return;
	}

	// Only start for a tab that is already open. A tab opened later is handled in Tick. A widget that doesn't replicate
	// would never reach a remote client, so only the server's own player gets one.
	if (bAutoStart && IsTabOpen() && (IsWidgetReplicated() || NewPlayer->IsLocalController()))
	{
		ASlateIMInGameWidgetBase::EnableInGameWidget(NewPlayer, true, WidgetClass.Get());
	}
}
#endif // WITH_EDITOR

bool FSlateIMInGameDockTab::IsTabOpen() const
{
	return RootTab.IsValid();
}

void FSlateIMInGameDockTab::RegisterLiveWidget(ASlateIMInGameNomadTab& Widget)
{
	LiveWidgets.AddUnique(&Widget);

	if (!IsTabOpen())
	{
		bOpenRequested = true;
	}
}

void FSlateIMInGameDockTab::UnregisterLiveWidget(ASlateIMInGameNomadTab& Widget)
{
	LiveWidgets.Remove(&Widget);
}

void FSlateIMInGameDockTab::OpenTab()
{
	// Same tab manager the menu entry uses, so a programmatic open restores the same remembered slot as opening from the menu.
	if (const TSharedPtr<FTabManager> TabManager = SpawnerTabManager.Pin())
	{
		TabManager->TryInvokeTab(Args.TabId);
	}
}

void FSlateIMInGameDockTab::HandleTabClosed()
{
	RootTab.Reset();
	TabContent.Reset();
	bOpenRequested = false;
	bTabJustOpened = false;

	// The widgets draw into this tab, so without it they have nothing to show. Destroy them so they stop replicating.
	StopAllLiveWidgets();
}

void FSlateIMInGameDockTab::StopAllLiveWidgets()
{
	const TArray<TWeakObjectPtr<ASlateIMInGameNomadTab>> WidgetsToDestroy = MoveTemp(LiveWidgets);
	LiveWidgets.Reset();
	for (const TWeakObjectPtr<ASlateIMInGameNomadTab>& Widget : WidgetsToDestroy)
	{
		if (ASlateIMInGameNomadTab* const LiveWidget = Widget.Get())
		{
			LiveWidget->RequestDestroy();
		}
	}
}

APlayerController* FSlateIMInGameDockTab::FindLocalPlayerController()
{
	if (!GEngine)
	{
		return nullptr;
	}

	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		const bool bIsPlayWorld = WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game;
		if (bIsPlayWorld && WorldContext.World())
		{
			if (APlayerController* const LocalPlayer = GEngine->GetFirstLocalPlayerController(WorldContext.World()))
			{
				return LocalPlayer;
			}
		}
	}

	return nullptr;
}

void FSlateIMInGameDockTab::ToggleWidget(APlayerController& LocalPlayer)
{
	if (LiveWidgets.IsEmpty())
	{
		StartWidget(LocalPlayer);
	}
	else
	{
		StopAllLiveWidgets();
	}
}

void FSlateIMInGameDockTab::StartWidget(APlayerController& LocalPlayer)
{
	// A replicated widget can only be spawned by the server. Clients ask it through the same exec the SlateIM cheat manager uses.
	if (LocalPlayer.GetNetMode() == NM_Client && IsWidgetReplicated())
	{
		LocalPlayer.ServerExec(FString::Printf(TEXT("EnableInGameWidgetFromClass %s 1"), *WidgetClass->GetPathName()));
	}
	else
	{
		ASlateIMInGameWidgetBase::EnableInGameWidget(&LocalPlayer, true, WidgetClass.Get());
	}
}

bool FSlateIMInGameDockTab::IsWidgetReplicated() const
{
	return GetDefault<ASlateIMInGameNomadTab>(WidgetClass)->GetIsReplicated();
}

FString FSlateIMInGameDockTab::GetConfigSection() const
{
	// Saved under [SlateIM.DockTab.<TabId>]. The prefix keeps it apart from settings the widget saves under its own name.
	return FString::Printf(TEXT("DockTab.%s"), *Args.TabId.ToString());
}

void FSlateIMInGameDockTab::LoadSettings()
{
	SlateIM::LoadSetting(GetConfigSection(), SlateIMInGameDockTab::AutoStartKey, bAutoStart);
}

void FSlateIMInGameDockTab::SaveSettings() const
{
	SlateIM::SaveSetting(GetConfigSection(), SlateIMInGameDockTab::AutoStartKey, bAutoStart);
}

void FSlateIMInGameDockTab::Tick(const float DeltaTime)
{
	if (!SlateIM::CanUpdateSlateIM())
	{
		return;
	}

	LiveWidgets.RemoveAll([](const TWeakObjectPtr<ASlateIMInGameNomadTab>& Widget)
	{
		return !Widget.IsValid();
	});

	if (bOpenRequested)
	{
		bOpenRequested = false;
		if (!IsTabOpen())
		{
			OpenTab();
		}
	}

	const TSharedPtr<SDockTab> RootTabPin = RootTab.Pin();
	if (!RootTabPin.IsValid())
	{
		return;
	}

	APlayerController* const LocalPlayer = FindLocalPlayerController();

	// Auto-start for a tab opened in the middle of a session. PIE starting with the tab open is handled by the PostLogin
	// hook, and there is no player yet when a saved layout restores the tab at launch.
	if (bTabJustOpened)
	{
		bTabJustOpened = false;
		if (bAutoStart && LiveWidgets.IsEmpty() && LocalPlayer)
		{
			StartWidget(*LocalPlayer);
		}
	}

	TSharedPtr<SWidget> NewExposedWidget;
	if (SlateIM::BeginExposedRoot(Args.TabId, NewExposedWidget))
	{
		SlateIM::Fill();
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::VAlign(VAlign_Fill);
		SlateIM::BeginVerticalStack();
		{
			DrawControls(LocalPlayer);

			if (ASlateIMInGameNomadTab* const LiveWidget = LiveWidgets.IsEmpty() ? nullptr : LiveWidgets[0].Get())
			{
				SlateIM::Fill();
				SlateIM::HAlign(HAlign_Fill);
				SlateIM::VAlign(VAlign_Fill);
				SlateIM::BeginVerticalStack();
				{
					LiveWidget->DrawHostedContent(DeltaTime);
				}
				SlateIM::EndVerticalStack();
			}
			else
			{
				DrawPlaceholder(LocalPlayer != nullptr);
			}
		}
		SlateIM::EndVerticalStack();
	}
	SlateIM::EndRoot();

	if (NewExposedWidget.IsValid() && NewExposedWidget != TabContent.Pin())
	{
		RootTabPin->SetContent(NewExposedWidget.ToSharedRef());
		TabContent = NewExposedWidget;
	}
}

void FSlateIMInGameDockTab::DrawControls(APlayerController* const LocalPlayer)
{
	SlateIM::Padding({ 5.f });
	SlateIM::BeginHorizontalStack();
	{
		// Auto-start only applies to PIE, so the option has no effect in a game or -game.
		if (GIsEditor)
		{
			SlateIM::VAlign(VAlign_Center);
			if (SlateIM::CheckBox(TEXT("Start automatically when PIE starts"), bAutoStart))
			{
				SaveSettings();
			}
		}

		const bool bIsRunning = !LiveWidgets.IsEmpty();
		const bool bCanToggle = LocalPlayer != nullptr;
		if (SlateIM::Button(bIsRunning ? TEXT("Stop") : TEXT("Start"), bCanToggle) && LocalPlayer)
		{
			ToggleWidget(*LocalPlayer);
		}
	}
	SlateIM::EndHorizontalStack();
}

void FSlateIMInGameDockTab::DrawPlaceholder(const bool bHasPlayer) const
{
	SlateIM::HAlign(HAlign_Center);
	SlateIM::VAlign(VAlign_Center);
	SlateIM::Padding({ 10.f });
	SlateIM::Text(bHasPlayer ? TEXT("Stopped. Press Start to attach it to your player.") : TEXT("Start PIE to see live data."));
}
