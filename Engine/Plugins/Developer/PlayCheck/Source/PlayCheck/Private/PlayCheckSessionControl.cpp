// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSessionControl.h"
#include "PlayCheckLightingSettle.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckRenderModes.h"
#include "PlayCheckSceneLogCapture.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/Package.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSessionTypes)

namespace UE::PlayCheck::SessionControlPrivate
{
	// SetPlayNumberOfClients clamps to this.
	constexpr int32 MaxSessionClients = 10;

	constexpr int32 MaxWindowExtent = 16384;

	FString DescribeRect(const FPlayCheckWindowRect& Rect)
	{
		return FString::Printf(TEXT("%dx%d at %d,%d"), Rect.Width, Rect.Height, Rect.X, Rect.Y);
	}

	FPlayCheckMonitor MakeMonitor(const FString& Name, const FString& Id, const FPlatformRect& DisplayRect, const FPlatformRect& WorkArea, const bool bPrimary)
	{
		FPlayCheckMonitor Monitor;
		Monitor.Name = Name;
		Monitor.Id = Id;
		Monitor.DisplayPosition = FIntPoint(DisplayRect.Left, DisplayRect.Top);
		Monitor.DisplaySize = FIntPoint(DisplayRect.Right - DisplayRect.Left, DisplayRect.Bottom - DisplayRect.Top);
		Monitor.WorkAreaPosition = FIntPoint(WorkArea.Left, WorkArea.Top);
		Monitor.WorkAreaSize = FIntPoint(WorkArea.Right - WorkArea.Left, WorkArea.Bottom - WorkArea.Top);
		Monitor.DpiScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(
			static_cast<float>(Monitor.WorkAreaPosition.X) + Monitor.WorkAreaSize.X * 0.5f, static_cast<float>(Monitor.WorkAreaPosition.Y) + Monitor.WorkAreaSize.Y * 0.5f);
		Monitor.bPrimary = bPrimary;
		return Monitor;
	}

	// Every monitor of the desktop. A remote or virtual display can leave the system's monitor list empty (no monitor
	// reports its details); the primary display's own metrics then stand for the one monitor there is.
	TArray<FPlayCheckMonitor> GatherMonitors()
	{
		check(FSlateApplication::IsInitialized());
		FDisplayMetrics DisplayMetrics;
		FSlateApplication::Get().GetCachedDisplayMetrics(DisplayMetrics);
		TArray<FPlayCheckMonitor> Monitors;
		for (const FMonitorInfo& MonitorInfo : DisplayMetrics.MonitorInfo)
		{
			Monitors.Add(MakeMonitor(MonitorInfo.FriendlyName.IsEmpty() ? MonitorInfo.Name : MonitorInfo.FriendlyName, MonitorInfo.ID,
				MonitorInfo.DisplayRect, MonitorInfo.WorkArea, MonitorInfo.bIsPrimary));
		}
		if (Monitors.IsEmpty())
		{
			FPlatformRect PrimaryDisplayRect;
			PrimaryDisplayRect.Left = 0;
			PrimaryDisplayRect.Top = 0;
			PrimaryDisplayRect.Right = DisplayMetrics.PrimaryDisplayWidth;
			PrimaryDisplayRect.Bottom = DisplayMetrics.PrimaryDisplayHeight;
			Monitors.Add(MakeMonitor(TEXT("Primary display"), FString(), PrimaryDisplayRect, DisplayMetrics.PrimaryDisplayWorkAreaRect, true));
			static bool bNoMonitorsLogged = false;
			if (!bNoMonitorsLogged)
			{
				bNoMonitorsLogged = true;
				UE_LOGF(LogPlayCheck, Log, "PlayCheck: the system lists no monitors (a remote or virtual display); the primary display's metrics stand for it (%dx%d, work area %d,%d to %d,%d)",
					DisplayMetrics.PrimaryDisplayWidth, DisplayMetrics.PrimaryDisplayHeight, DisplayMetrics.PrimaryDisplayWorkAreaRect.Left,
					DisplayMetrics.PrimaryDisplayWorkAreaRect.Top, DisplayMetrics.PrimaryDisplayWorkAreaRect.Right, DisplayMetrics.PrimaryDisplayWorkAreaRect.Bottom);
			}
		}
		return Monitors;
	}

#if WITH_EDITOR
	EPlayNetMode ToPlayNetMode(const EPlayCheckSessionNetMode NetMode)
	{
		switch (NetMode)
		{
		case EPlayCheckSessionNetMode::PlayAsClient: return PIE_Client;
		case EPlayCheckSessionNetMode::ListenServer: return PIE_ListenServer;
		case EPlayCheckSessionNetMode::Standalone:   return PIE_Standalone;
		}
		checkNoEntry();
		return PIE_Standalone;
	}

	const TCHAR* GetPlayNetModeName(const EPlayNetMode NetMode)
	{
		switch (NetMode)
		{
		case PIE_Client:       return TEXT("Play As Client");
		case PIE_ListenServer: return TEXT("Listen Server");
		case PIE_Standalone:   return TEXT("Standalone");
		default:               return TEXT("an unknown net mode");
		}
	}

	FString DescribeWindowFields(const ULevelEditorPlaySettings& PlaySettings)
	{
		return FString::Printf(TEXT("NewWindowPosition=%d,%d NewWindowSize=%dx%d LastSize=%dx%d MultipleInstancePositions=[%s]"),
			PlaySettings.NewWindowPosition.X, PlaySettings.NewWindowPosition.Y, PlaySettings.NewWindowWidth, PlaySettings.NewWindowHeight,
			PlaySettings.LastSize.X, PlaySettings.LastSize.Y,
			*FString::JoinBy(PlaySettings.MultipleInstancePositions, TEXT(" "), [](const FIntPoint& Position) { return FString::Printf(TEXT("%d,%d"), Position.X, Position.Y); }));
	}

	// Empty when a request with this warmup and timeout can complete; Subject names what would never be ready in the error.
	FString CheckWaitSeconds(const float WarmupSeconds, const float TimeoutSeconds, const TCHAR* const Subject)
	{
		if (!FMath::IsFinite(WarmupSeconds) || WarmupSeconds < 0.0f || !FMath::IsFinite(TimeoutSeconds) || TimeoutSeconds <= 0.0f)
		{
			return FString::Printf(TEXT("WarmupSeconds must be 0 or more and TimeoutSeconds more than 0, got %g and %g"), WarmupSeconds, TimeoutSeconds);
		}
		// The timeout counts from the request and the warmup runs inside it, so such a request could never complete.
		if (WarmupSeconds >= TimeoutSeconds)
		{
			return FString::Printf(TEXT("WarmupSeconds must be less than TimeoutSeconds, got WarmupSeconds %g and TimeoutSeconds %g: the timeout counts from the request and the warmup runs inside it, so %s could never be ready in time"),
				WarmupSeconds, TimeoutSeconds, Subject);
		}
		return FString();
	}

	// A client counts as ready once its PIE context has a world, a game viewport and a local player controller.
	bool IsReadyPIEClient(const FWorldContext& WorldContext)
	{
		const UWorld* const ContextWorld = WorldContext.World();
		return WorldContext.WorldType == EWorldType::PIE && ContextWorld != nullptr && WorldContext.GameViewport != nullptr
			&& WorldContext.OwningGameInstance != nullptr && WorldContext.OwningGameInstance->GetFirstLocalPlayerController(ContextWorld) != nullptr;
	}

	// The PIE context of PIE instance PIEInstance; null when there is none (yet).
	const FWorldContext* FindPIEContext(const int32 PIEInstance)
	{
		check(GEngine);
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			if (WorldContext.WorldType == EWorldType::PIE && WorldContext.PIEInstance == PIEInstance)
			{
				return &WorldContext;
			}
		}
		return nullptr;
	}

	// The server's controller for a client, in the dedicated server's or listen host's PIE world: the one whose player state
	// has the player id the server gave the client, which the client's own player state replicates.
	APlayerController* FindServerController(const APlayerState& ClientPlayerState)
	{
		check(GEngine);
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			const UWorld* const ServerWorld = WorldContext.World();
			if (WorldContext.WorldType != EWorldType::PIE || ServerWorld == nullptr
				|| (ServerWorld->GetNetMode() != NM_DedicatedServer && ServerWorld->GetNetMode() != NM_ListenServer))
			{
				continue;
			}
			for (FConstPlayerControllerIterator Iterator = ServerWorld->GetPlayerControllerIterator(); Iterator; ++Iterator)
			{
				APlayerController* const ServerController = Iterator->Get();
				if (ServerController != nullptr && !ServerController->IsLocalController() && ServerController->PlayerState != nullptr
					&& ServerController->PlayerState->GetPlayerId() == ClientPlayerState.GetPlayerId())
				{
					return ServerController;
				}
			}
		}
		return nullptr;
	}
#endif
}

FPlayCheckSessionControl::FPlayCheckSessionControl()
{
#if WITH_EDITOR
	// Bound before any request can be made, so OnPostStarted is never missed.
	PostStartedHandle = UE::Editor::PIE::OnPostStarted.AddRaw(this, &FPlayCheckSessionControl::OnPostStarted);
	ShutdownHandle = UE::Editor::PIE::OnShutdown.AddRaw(this, &FPlayCheckSessionControl::OnShutdown);
#endif
}

FPlayCheckSessionControl::~FPlayCheckSessionControl()
{
	if (WindowSizeCorrectionTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(WindowSizeCorrectionTickHandle);
	}
#if WITH_EDITOR
	UE::Editor::PIE::OnPostStarted.Remove(PostStartedHandle);
	UE::Editor::PIE::OnShutdown.Remove(ShutdownHandle);
	if (PresetReminimizeTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PresetReminimizeTickHandle);
	}
	if (StartRequest.IsSet())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StartTickHandle);
		CompleteStart(FPlayCheckSessionResult(), TEXT("the PlayCheck module is shutting down"));
	}
	if (StopRequest.IsSet())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StopTickHandle);
		const TFunction<void(const FString&)> OnDone = MoveTemp(StopRequest->OnDone);
		StopRequest.Reset();
		OnDone(TEXT("the PlayCheck module is shutting down"));
	}
	if (AddClientRequest.IsSet())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(AddClientTickHandle);
		CompleteAddClient(FPlayCheckSessionResult(), TEXT("the PlayCheck module is shutting down"));
	}
	if (RemoveClientRequest.IsSet())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(RemoveClientTickHandle);
		CompleteRemoveClient(FPlayCheckSessionResult(), TEXT("the PlayCheck module is shutting down"));
	}
	RestoreWindowFields();
#endif
}

void FPlayCheckSessionControl::StartSession(const FPlayCheckSessionOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone)
{
	check(IsInGameThread());
	using namespace UE::PlayCheck::SessionControlPrivate;
	const auto Refuse = [&OnDone](const FString& Error)
	{
		UE_LOGF(LogPlayCheck, Warning, "StartSession: refused -- %ls", *Error);
		OnDone(FPlayCheckSessionResult(), Error);
	};
#if WITH_EDITOR
	if (GEditor == nullptr)
	{
		Refuse(TEXT("StartSession needs the editor"));
		return;
	}
	ForgetEndedSessionOwner();
	const FString Owner = Options.Owner.TrimStartAndEnd();
	if (StartRequest.IsSet())
	{
		check(SessionOwner.IsSet());
		Refuse(FString::Printf(TEXT("another StartSession, for %s, is still starting its session -- GetSessionStatus shows where it is"), *DescribeSessionOwner()));
		return;
	}
	if (GEditor->IsPlaySessionInProgress())
	{
		if (!SessionOwner.IsSet())
		{
			Refuse(TEXT("a play session StartSession did not start (the editor's Play button, or another tool) is already running or queued -- StopSession ends it first, if it is yours to end"));
		}
		else if (SessionOwner->bNamed && Owner.Equals(SessionOwner->Name, ESearchCase::IgnoreCase))
		{
			Refuse(FString::Printf(TEXT("your play session, %s, is already running -- play in it, or end it first with StopSession and your Owner \"%s\""),
				*DescribeSessionOwner(), *SessionOwner->Name));
		}
		else if (SessionOwner->bNamed)
		{
			Refuse(FString::Printf(TEXT("a play session for %s is already running -- it is not yours to end: wait until GetSessionStatus shows it gone, or StopSession with bForce if its owner has left it"),
				*DescribeSessionOwner()));
		}
		else
		{
			Refuse(FString::Printf(TEXT("an unowned play session, %s, is already running -- StopSession ends it first, if it is yours to end"), *DescribeSessionOwner()));
		}
		return;
	}
	if (Owner.Len() > MaxOwnerChars)
	{
		Refuse(FString::Printf(TEXT("Owner must be at most %d characters, got %d"), MaxOwnerChars, Owner.Len()));
		return;
	}
	if (Options.NumClients < 1 || Options.NumClients > MaxSessionClients)
	{
		Refuse(FString::Printf(TEXT("NumClients must be 1..%d, got %d"), MaxSessionClients, Options.NumClients));
		return;
	}
	const FString WaitError = CheckWaitSeconds(Options.WarmupSeconds, Options.TimeoutSeconds, TEXT("the session"));
	if (!WaitError.IsEmpty())
	{
		Refuse(WaitError);
		return;
	}
	UClass* const GameModeClass = Options.GameMode.Get();
	if (GameModeClass != nullptr && GameModeClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		Refuse(FString::Printf(TEXT("GameMode %s is abstract, deprecated or replaced by a newer version, so no game mode can be spawned from it"), *GameModeClass->GetPathName()));
		return;
	}
	TSet<int32> SetupPlayers;
	for (const FPlayCheckSessionClient& Setup : Options.Clients)
	{
		if (Setup.Player < 0)
		{
			Refuse(FString::Printf(TEXT("a client setup names player %d; player numbers are 0 or more, as PIE window titles show them"), Setup.Player));
			return;
		}
		bool bAlreadyNamed = false;
		SetupPlayers.Add(Setup.Player, &bAlreadyNamed);
		if (bAlreadyNamed)
		{
			Refuse(FString::Printf(TEXT("player %d has more than one client setup; give each player at most one"), Setup.Player));
			return;
		}
		FString RectError;
		if (Setup.Window.IsSet() && !ValidateRect(Setup.Window.GetValue(), *FString::Printf(TEXT("player %d's window"), Setup.Player), RectError))
		{
			Refuse(RectError);
			return;
		}
	}
	FRequestPlaySessionParams Params;
	if (Options.bFirstClientInLevelViewport)
	{
		FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		const TSharedPtr<IAssetViewport> ActiveLevelViewport = LevelEditorModule != nullptr ? LevelEditorModule->GetFirstActiveViewport() : nullptr;
		if (!ActiveLevelViewport.IsValid())
		{
			Refuse(TEXT("bFirstClientInLevelViewport needs an open level editor viewport, and there is none"));
			return;
		}
		Params.DestinationSlateViewport = ActiveLevelViewport;
	}

	FPlayCheckModule::GetRenderModes().SetPendingSetups(Options.Clients);

	// A copy, so the user's own play settings are never changed; RequestPlaySession copies it again. A separate server
	// would add a player to Standalone and Listen Server sessions and shift every client's number.
	ULevelEditorPlaySettings* const PlaySettings = DuplicateObject<ULevelEditorPlaySettings>(GetDefault<ULevelEditorPlaySettings>(), GetTransientPackage());
	PlaySettings->SetPlayNetMode(ToPlayNetMode(Options.NetMode));
	PlaySettings->SetRunUnderOneProcess(true);
	PlaySettings->SetPlayNumberOfClients(Options.NumClients);
	PlaySettings->bLaunchSeparateServer = false;
	Params.EditorPlaySettings = PlaySettings;
	Params.SessionDestination = EPlaySessionDestinationType::InProcess;
	Params.WorldType = EPlaySessionWorldType::PlayInEditor;
	// The engine sets it on every in-process instance's world settings, late joiners included.
	Params.GameModeOverride = Options.GameMode;
	SessionGameMode.Reset(GameModeClass);
	SessionOwner.Emplace();
	SessionOwner->bNamed = !Owner.IsEmpty();
	SessionOwner->Name = SessionOwner->bNamed ? Owner : FString::Printf(TEXT("unowned session %d"), ++UnownedSessionCount);
	SessionOwner->StartedUtc = FDateTime::UtcNow();
	SessionOwner->StartedSeconds = FPlatformTime::Seconds();

	StartRequest.Emplace();
	StartRequest->Options = Options;
	StartRequest->OnDone = MoveTemp(OnDone);
	StartRequest->RequestSeconds = FPlatformTime::Seconds();
	StartRequest->PhaseStartSeconds = StartRequest->RequestSeconds;
	StartRequest->Log = UE::PlayCheckScene::FLogCapture::Get().Subscribe(INDEX_NONE, ELogVerbosity::Warning);
	bPostStartedFired = false;
	StartTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlayCheckSessionControl::TickStart));
	UE_LOGF(LogPlayCheck, Log, "StartSession: requesting %ls with NumClients %d, %ls, %ls, %d client setup(s), warmup %.1f s, timeout %.0f s, for %ls%ls",
		GetPlayNetModeName(ToPlayNetMode(Options.NetMode)), Options.NumClients,
		Options.bFirstClientInLevelViewport ? TEXT("the first client in the level editor viewport") : TEXT("every client in a floating window"),
		GameModeClass != nullptr ? *FString::Printf(TEXT("game mode %s"), *GameModeClass->GetPathName()) : TEXT("the map's own game mode"),
		Options.Clients.Num(), Options.WarmupSeconds, Options.TimeoutSeconds, *SessionOwner->Name,
		SessionOwner->bNamed ? TEXT("") : TEXT(" (no Owner given, so any caller may stop it)"));
	GEditor->RequestPlaySession(Params);
#else
	Refuse(TEXT("StartSession needs the editor"));
#endif
}

void FPlayCheckSessionControl::StopSession(const FString& Owner, const bool bForce, TFunction<void(const FString&)> OnDone)
{
	check(IsInGameThread());
#if WITH_EDITOR
	ForgetEndedSessionOwner();
	const FString Caller = Owner.TrimStartAndEnd();
	const bool bOtherOwner = SessionOwner.IsSet() && SessionOwner->bNamed && !Caller.Equals(SessionOwner->Name, ESearchCase::IgnoreCase);
	FString Error;
	if (GEditor == nullptr)
	{
		Error = TEXT("StopSession needs the editor");
	}
	else if (StopRequest.IsSet())
	{
		Error = TEXT("another StopSession is still waiting for the session to shut down");
	}
	else if (!GEditor->IsPlaySessionInProgress())
	{
		Error = TEXT("no play session is running");
	}
	else if (bOtherOwner && !bForce)
	{
		Error = FString::Printf(TEXT("the play session belongs to %s, and this StopSession %s -- pass Owner \"%s\" if that is you; otherwise wait for it to end (GetSessionStatus), and pass bForce only when its owner has left it or the user asked you to end it"),
			*DescribeSessionOwner(), Caller.IsEmpty() ? TEXT("names no Owner") : *FString::Printf(TEXT("is for \"%s\""), *Caller), *SessionOwner->Name);
	}
	if (!Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "StopSession: refused -- %ls", *Error);
		OnDone(Error);
		return;
	}
	// Refused above without an editor.
	check(GEditor);
	if (bOtherOwner)
	{
		UE_LOGF(LogPlayCheck, Warning, "StopSession: ending the play session of %ls by force, for %ls", *DescribeSessionOwner(),
			Caller.IsEmpty() ? TEXT("a caller naming no Owner") : *FString::Printf(TEXT("\"%s\""), *Caller));
	}
	else
	{
		UE_LOGF(LogPlayCheck, Log, "StopSession: ending the play session%ls", SessionOwner.IsSet() ? *FString::Printf(TEXT(" of %s"), *DescribeSessionOwner()) : TEXT(""));
	}
	// Done at once: no shutdown follows a cancel, and a stop left pending would end whatever session is requested next.
	if (CancelQueuedPlaySession())
	{
		OnDone(FString());
		return;
	}
	StopRequest.Emplace();
	StopRequest->OnDone = MoveTemp(OnDone);
	StopRequest->RequestSeconds = FPlatformTime::Seconds();
	bShutdownFired = false;
	StopTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlayCheckSessionControl::TickStop));
	if (GEditor->PlayWorld != nullptr)
	{
		GEditor->RequestEndPlayMap();
	}
#else
	UE_LOGF(LogPlayCheck, Warning, "StopSession: refused -- StopSession needs the editor");
	OnDone(TEXT("StopSession needs the editor"));
#endif
}

void FPlayCheckSessionControl::AddClient(const FPlayCheckAddClientOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone)
{
	check(IsInGameThread());
	using namespace UE::PlayCheck::SessionControlPrivate;
	const auto Refuse = [&OnDone](const FString& Error)
	{
		UE_LOGF(LogPlayCheck, Warning, "AddClient: refused -- %ls", *Error);
		OnDone(FPlayCheckSessionResult(), Error);
	};
#if WITH_EDITOR
	if (GEditor == nullptr)
	{
		Refuse(TEXT("AddClient needs the editor"));
		return;
	}
	if (AddClientRequest.IsSet())
	{
		Refuse(FString::Printf(TEXT("another AddClient is still waiting for player %d to join"), AddClientRequest->ExpectedPlayer));
		return;
	}
	if (RemoveClientRequest.IsSet())
	{
		Refuse(FString::Printf(TEXT("a RemoveClient is still taking player %d out of the session"), RemoveClientRequest->Options.Player));
		return;
	}
	if (StartRequest.IsSet())
	{
		Refuse(TEXT("a StartSession is still starting its session; add the client once it has completed"));
		return;
	}
	if (StopRequest.IsSet())
	{
		Refuse(TEXT("a StopSession is still ending the session"));
		return;
	}
	const TOptional<FPlayInEditorSessionInfo> SessionInfo = GEditor->GetPlayInEditorSessionInfo();
	if (!SessionInfo.IsSet())
	{
		Refuse(GEditor->IsPlaySessionRequestQueued() ? TEXT("the play session is queued but has not started yet")
			: TEXT("no Play In Editor session is running -- StartSession starts one"));
		return;
	}
	if (SessionInfo->OriginalRequestParams.WorldType == EPlaySessionWorldType::SimulateInEditor)
	{
		Refuse(TEXT("the session is Simulate In Editor, which has no clients to add to"));
		return;
	}
	const ULevelEditorPlaySettings* const SessionSettings = SessionInfo->OriginalRequestParams.EditorPlaySettings;
	check(SessionSettings);
	bool bRunUnderOneProcess = false;
	SessionSettings->GetRunUnderOneProcess(bRunUnderOneProcess);
	if (SessionInfo->OriginalRequestParams.SessionDestination != EPlaySessionDestinationType::InProcess || !bRunUnderOneProcess)
	{
		Refuse(TEXT("the session does not run every instance in the editor's own process (Run Under One Process is off, or it plays outside the editor), so a late joiner would be a separate process PlayCheck can't reach -- StartSession starts a single-process session"));
		return;
	}
	EPlayNetMode SessionNetMode = PIE_Standalone;
	SessionSettings->GetPlayNetMode(SessionNetMode);
	if (SessionNetMode == PIE_Standalone)
	{
		Refuse(TEXT("the session is Standalone: a late joiner would be one more unconnected instance, not a client of anything -- AddClient needs a Play As Client or Listen Server session"));
		return;
	}
	if (SessionInfo->bUsingOnlinePlatform)
	{
		Refuse(TEXT("the session uses online logins: the engine creates a late joiner only after a login of its own, and does nothing when it is short of PIE logins -- turn off Use Online Logins in the editor's play settings"));
		return;
	}
	const FString WaitError = CheckWaitSeconds(Options.WarmupSeconds, Options.TimeoutSeconds, TEXT("the new client"));
	if (!WaitError.IsEmpty())
	{
		Refuse(WaitError);
		return;
	}
	FString RectError;
	if (Options.Window.IsSet() && !ValidateRect(Options.Window.GetValue(), TEXT("the new client's window"), RectError))
	{
		Refuse(RectError);
		return;
	}
	// A capture picks the worlds it films when it starts, and the new window takes focus and hitches every frame it films.
	if (FPlayCheckModule::Get().IsCapturing())
	{
		Refuse(TEXT("a PlayCheck capture is filming: it films only the players it started with, and the new client's window would take focus and hitch its frames -- add the client before the capture starts or after it ends"));
		return;
	}

	// The editor numbers the late joiner's PIE instance with the session's next instance count.
	const int32 ExpectedPlayer = SessionInfo->PIEInstanceCount;
	FPlayCheckSessionClient Setup;
	Setup.Player = ExpectedPlayer;
	Setup.RenderMode = Options.RenderMode;
	Setup.Window = Options.Window;
	FPlayCheckModule::GetRenderModes().AddPendingSetup(Setup);

	AddClientRequest.Emplace();
	AddClientRequest->Options = Options;
	AddClientRequest->OnDone = MoveTemp(OnDone);
	AddClientRequest->ExpectedPlayer = ExpectedPlayer;
	AddClientRequest->RequestSeconds = FPlatformTime::Seconds();
	AddClientTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlayCheckSessionControl::TickAddClient));
	UE_LOGF(LogPlayCheck, Log, "AddClient: requesting a late-joining client of the %ls session as player %d (render mode %ls, %ls), warmup %.1f s, timeout %.0f s",
		GetPlayNetModeName(SessionNetMode), ExpectedPlayer, UE::PlayCheck::GetRenderModeName(Options.RenderMode),
		Options.Window.IsSet() ? *FString::Printf(TEXT("window %s"), *DescribeRect(Options.Window.GetValue())) : TEXT("the engine's window placement"),
		Options.WarmupSeconds, Options.TimeoutSeconds);
	GEditor->RequestLateJoin();
#else
	Refuse(TEXT("AddClient needs the editor"));
#endif
}

void FPlayCheckSessionControl::RemoveClient(const FPlayCheckRemoveClientOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone)
{
	check(IsInGameThread());
	using namespace UE::PlayCheck::SessionControlPrivate;
	const auto Refuse = [&OnDone](const FString& Error)
	{
		UE_LOGF(LogPlayCheck, Warning, "RemoveClient: refused -- %ls", *Error);
		OnDone(FPlayCheckSessionResult(), Error);
	};
#if WITH_EDITOR
	if (GEditor == nullptr)
	{
		Refuse(TEXT("RemoveClient needs the editor"));
		return;
	}
	if (RemoveClientRequest.IsSet())
	{
		Refuse(FString::Printf(TEXT("another RemoveClient is still taking player %d out of the session"), RemoveClientRequest->Options.Player));
		return;
	}
	if (AddClientRequest.IsSet())
	{
		Refuse(FString::Printf(TEXT("an AddClient is still waiting for player %d to join"), AddClientRequest->ExpectedPlayer));
		return;
	}
	if (StartRequest.IsSet())
	{
		Refuse(TEXT("a StartSession is still starting its session; remove the client once it has completed"));
		return;
	}
	if (StopRequest.IsSet())
	{
		Refuse(TEXT("a StopSession is still ending the session"));
		return;
	}
	const TOptional<FPlayInEditorSessionInfo> SessionInfo = GEditor->GetPlayInEditorSessionInfo();
	if (!SessionInfo.IsSet())
	{
		Refuse(GEditor->IsPlaySessionRequestQueued() ? TEXT("the play session is queued but has not started yet")
			: TEXT("no Play In Editor session is running -- StartSession starts one"));
		return;
	}
	if (SessionInfo->OriginalRequestParams.WorldType == EPlaySessionWorldType::SimulateInEditor)
	{
		Refuse(TEXT("the session is Simulate In Editor, which has no clients to remove"));
		return;
	}
	const ULevelEditorPlaySettings* const SessionSettings = SessionInfo->OriginalRequestParams.EditorPlaySettings;
	check(SessionSettings);
	bool bRunUnderOneProcess = false;
	SessionSettings->GetRunUnderOneProcess(bRunUnderOneProcess);
	if (SessionInfo->OriginalRequestParams.SessionDestination != EPlaySessionDestinationType::InProcess || !bRunUnderOneProcess)
	{
		Refuse(TEXT("the session does not run every instance in the editor's own process (Run Under One Process is off, or it plays outside the editor), so PlayCheck can't reach the server or the client, and the editor ends the whole session when a separate process's client loses its connection -- StartSession starts a single-process session"));
		return;
	}
	EPlayNetMode SessionNetMode = PIE_Standalone;
	SessionSettings->GetPlayNetMode(SessionNetMode);
	if (SessionNetMode == PIE_Standalone)
	{
		Refuse(TEXT("the session is Standalone: its instances are not connected to anything to leave -- RemoveClient needs a Play As Client or Listen Server session"));
		return;
	}
	if (!FMath::IsFinite(Options.TimeoutSeconds) || Options.TimeoutSeconds <= 0.0f)
	{
		Refuse(FString::Printf(TEXT("TimeoutSeconds must be more than 0, got %g"), Options.TimeoutSeconds));
		return;
	}
	FPlayCheckPlayer Player;
	FString PlayerError;
	if (!UE::PlayCheck::ResolvePlayer(Options.Player, Player, PlayerError))
	{
		Refuse(PlayerError);
		return;
	}
	switch (Player.Role)
	{
	case EPlayCheckPlayerRole::DedicatedServer:
		Refuse(FString::Printf(TEXT("player %d is the dedicated server, which has no player to take out; StopSession ends the session"), Options.Player));
		return;
	case EPlayCheckPlayerRole::ListenHost:
		Refuse(FString::Printf(TEXT("player %d is the listen host: it is the server, and its leaving would disconnect every client -- StopSession ends the session"), Options.Player));
		return;
	case EPlayCheckPlayerRole::Standalone:
		Refuse(FString::Printf(TEXT("player %d plays on its own (%s), not as a client of the session: it has already left, or its connection failed"), Options.Player, *UE::PlayCheck::DescribePlayer(Player)));
		return;
	case EPlayCheckPlayerRole::Client:
		break;
	}
	const FWorldContext* const ClientContext = FindPIEContext(Options.Player);
	check(ClientContext);
	UWorld* const ClientWorld = Player.World.Get();
	check(ClientWorld);
	if (ClientContext->PendingNetGame != nullptr || !ClientContext->TravelURL.IsEmpty() || ClientContext->SeamlessTravelHandler.IsInTransition())
	{
		Refuse(FString::Printf(TEXT("player %d is travelling to another map; remove it once it has arrived"), Options.Player));
		return;
	}
	const APlayerController* const ClientController = Player.Controller.Get();
	const APlayerState* const ClientPlayerState = ClientController != nullptr ? ClientController->PlayerState.Get() : nullptr;
	APlayerController* const ServerController = ClientPlayerState != nullptr ? FindServerController(*ClientPlayerState) : nullptr;
	if (ServerController == nullptr)
	{
		Refuse(FString::Printf(TEXT("player %d is still joining: %s"), Options.Player, ClientPlayerState == nullptr
			? TEXT("it has no player state from the server yet") : TEXT("the server has no controller for it yet")));
		return;
	}
	UWorld* const ServerWorld = ServerController->GetWorld();
	check(ServerWorld);
	// A server travel replaces the server's controllers without logging anyone out.
	if (!ServerWorld->NextURL.IsEmpty() || GEngine->GetWorldContextFromWorldChecked(ServerWorld).SeamlessTravelHandler.IsInTransition())
	{
		Refuse(FString::Printf(TEXT("the server is travelling to another map; remove player %d once every player has arrived"), Options.Player));
		return;
	}

	RemoveClientRequest.Emplace();
	RemoveClientRequest->Options = Options;
	RemoveClientRequest->OnDone = MoveTemp(OnDone);
	RemoveClientRequest->RequestSeconds = FPlatformTime::Seconds();
	RemoveClientRequest->ServerController = ServerController;
	RemoveClientRequest->SessionWorld = ClientWorld;
	RemoveClientTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlayCheckSessionControl::TickRemoveClient));
	// Cancelled while their world still stands, so they read cancelled with their input released rather than play ended.
	// Their completions run inline, after the request is set, so a listener calling RemoveClient again is refused.
	const int32 CancelledDrives = FPlayCheckModule::GetDriveManager().Release(MakeArrayView(&Options.Player, 1));
	UE_LOGF(LogPlayCheck, Log, "RemoveClient: taking player %d out of the %ls session (the server's controller %ls), timeout %.0f s, %d drive(s) cancelled first",
		Options.Player, GetPlayNetModeName(SessionNetMode), *ServerController->GetName(), Options.TimeoutSeconds, CancelledDrives);
	// Stores the travel to the default map; the client's own tick closes the connection and loads it. No network-failure
	// path runs, so the process-wide disconnect delegate stays quiet and the server's match plays on, unless the default map
	// fails to load: the engine then reports a travel failure, which broadcasts it.
	GEngine->HandleDisconnect(ClientWorld, ClientWorld->GetNetDriver());
#else
	Refuse(TEXT("RemoveClient needs the editor"));
#endif
}

bool FPlayCheckSessionControl::IsAddClientPending(int32& OutExpectedPlayer) const
{
	check(IsInGameThread());
#if WITH_EDITOR
	if (AddClientRequest.IsSet())
	{
		OutExpectedPlayer = AddClientRequest->ExpectedPlayer;
		return true;
	}
#endif
	OutExpectedPlayer = INDEX_NONE;
	return false;
}

bool FPlayCheckSessionControl::DescribeDesktop(FPlayCheckDesktop& OutDesktop, FString& OutError) const
{
	check(IsInGameThread());
	// The monitors come from Slate's display metrics, which a process with no UI never gathers.
	if (!FSlateApplication::IsInitialized())
	{
		OutError = TEXT("DescribeDesktop needs Slate, which this process has not started (it has no UI)");
		UE_LOGF(LogPlayCheck, Warning, "DescribeDesktop: refused -- %ls", *OutError);
		return false;
	}
	FPlayCheckDesktop Desktop;
	Desktop.Monitors = UE::PlayCheck::SessionControlPrivate::GatherMonitors();
	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow.IsValid())
	{
		const FVector2f Position = RootWindow->GetPositionInScreen();
		const FVector2f Size = RootWindow->GetSizeInScreen();
		const FVector2f Centre = Position + Size * 0.5f;
		Desktop.EditorMonitor = Desktop.Monitors.IndexOfByPredicate([&Centre](const FPlayCheckMonitor& Monitor)
		{
			return Centre.X >= Monitor.DisplayPosition.X && Centre.X < Monitor.DisplayPosition.X + Monitor.DisplaySize.X
				&& Centre.Y >= Monitor.DisplayPosition.Y && Centre.Y < Monitor.DisplayPosition.Y + Monitor.DisplaySize.Y;
		});
	}
	UE_LOGF(LogPlayCheck, Log, "DescribeDesktop: %d monitor(s), the editor on monitor %d", Desktop.Monitors.Num(), Desktop.EditorMonitor);
	OutDesktop = MoveTemp(Desktop);
	return true;
}

bool FPlayCheckSessionControl::ArrangeWindows(const TConstArrayView<FPlayCheckWindowPlacement> Placements, FString& OutError)
{
	check(IsInGameThread());
	using namespace UE::PlayCheck::SessionControlPrivate;
#if WITH_EDITOR
	OutError.Reset();
	if (GEditor == nullptr)
	{
		OutError = TEXT("ArrangeWindows needs the editor");
	}
	else if (Placements.IsEmpty())
	{
		OutError = TEXT("no window placements were given");
	}
	struct FResolvedPlacement
	{
		const FPlayCheckWindowPlacement* Placement = nullptr;
		TSharedPtr<SWindow> Window;
		TWeakObjectPtr<UGameViewportClient> ViewportClient;
		FName WorldContextHandle;
	};
	TArray<FResolvedPlacement> Resolved;
	TSet<int32> Seen;
	// Empty when the placement can be applied; the window it acts on is added to Resolved.
	const auto ResolvePlacement = [this, &Resolved, &Seen](const FPlayCheckWindowPlacement& Placement) -> FString
	{
		bool bAlreadyNamed = false;
		Seen.Add(Placement.Player, &bAlreadyNamed);
		if (bAlreadyNamed)
		{
			return FString::Printf(TEXT("player %d has more than one placement; give each window at most one"), Placement.Player);
		}
		if (Placement.bMinimize && Placement.bRestore)
		{
			return FString::Printf(TEXT("player %d's placement asks to minimize and to restore; pick one"), Placement.Player);
		}
		if (!Placement.Rect.IsSet() && !Placement.bMinimize && !Placement.bRestore)
		{
			return FString::Printf(TEXT("player %d's placement changes nothing: give a Rect, bMinimize or bRestore"), Placement.Player);
		}
		FPlayCheckPlayer Player;
		FString Error;
		if (!UE::PlayCheck::ResolvePlayer(Placement.Player, Player, Error))
		{
			return Error;
		}
		if (Player.Role == EPlayCheckPlayerRole::DedicatedServer || !Player.ViewportClient.IsValid())
		{
			return FString::Printf(TEXT("player %d is the dedicated server and has no window"), Placement.Player);
		}
		// Only the client's own floating PIE window: a level viewport's window, docked or floating, belongs to the editor.
		const TSharedPtr<SWindow> Window = FindFloatingWindow(Player);
		if (!Window.IsValid())
		{
			return FString::Printf(TEXT("player %d plays in a level editor viewport: its window belongs to the editor, which PlayCheck never moves, resizes or minimizes"),
				Placement.Player);
		}
		if (Placement.Rect.IsSet() && !ValidateRect(Placement.Rect.GetValue(), *FString::Printf(TEXT("player %d's rect"), Placement.Player), Error))
		{
			return Error;
		}
		Resolved.Add({ &Placement, Window, Player.ViewportClient, Player.WorldContextHandle });
		return FString();
	};
	for (const FPlayCheckWindowPlacement& Placement : Placements)
	{
		if (!OutError.IsEmpty())
		{
			break;
		}
		OutError = ResolvePlacement(Placement);
	}
	if (!OutError.IsEmpty())
	{
		OutError += TEXT(" -- no window was changed");
		UE_LOGF(LogPlayCheck, Warning, "ArrangeWindows: %ls", *OutError);
		return false;
	}
	for (const FResolvedPlacement& Entry : Resolved)
	{
		const FPlayCheckWindowPlacement& Placement = *Entry.Placement;
		SnapshotWindowFieldsOnce(Entry.WorldContextHandle);
		TArray<FString> Changes;
		// Moving a minimized window moves only its icon, not where it restores to: a rect for a minimized window is
		// applied with the window restored, and the window is minimized again unless the placement restores it.
		const bool bPlaceMinimized = Placement.Rect.IsSet() && Entry.Window->IsWindowMinimized();
		if (Placement.bRestore || bPlaceMinimized)
		{
			Entry.Window->Restore();
			if (Placement.bRestore)
			{
				Changes.Add(TEXT("restored"));
			}
		}
		if (Placement.Rect.IsSet())
		{
			UGameViewportClient* const ViewportClient = Entry.ViewportClient.Get();
			check(ViewportClient);
			PlaceWindow(*Entry.Window, *ViewportClient, Placement.Rect.GetValue());
			Changes.Add(DescribeRect(Placement.Rect.GetValue()));
		}
		// Minimized, never closed: closing any PIE window ends the whole session.
		if (Placement.bMinimize || (bPlaceMinimized && !Placement.bRestore))
		{
			Entry.Window->Minimize();
			Changes.Add(Placement.bMinimize ? TEXT("minimized") : TEXT("minimized again (it restores to that rect)"));
		}
		UE_LOGF(LogPlayCheck, Log, "ArrangeWindows: player %d's window %ls", Placement.Player, *FString::Join(Changes, TEXT(", ")));
	}
	return true;
#else
	OutError = TEXT("ArrangeWindows needs the editor");
	UE_LOGF(LogPlayCheck, Warning, "ArrangeWindows: %ls", *OutError);
	return false;
#endif
}

TSharedPtr<SWindow> FPlayCheckSessionControl::FindFloatingWindow(const FWorldContext& WorldContext) const
{
#if WITH_EDITOR
	check(GEditor);
	// PlayLevel.cpp adds a PIE client's entry before its viewport is created, and removes it only once its world is gone.
	const FSlatePlayInEditorInfo* const SlateInfo = GEditor->SlatePlayInEditorMap.Find(WorldContext.ContextHandle);
	checkf(SlateInfo, TEXT("PIE client context %s has no Slate play-in-editor entry"), *WorldContext.ContextHandle.ToString());
	if (SlateInfo->DestinationSlateViewport.IsValid())
	{
		return nullptr;
	}
	return SlateInfo->SlatePlayInEditorWindow.Pin();
#else
	return nullptr;
#endif
}

TSharedPtr<SWindow> FPlayCheckSessionControl::FindFloatingWindow(const FPlayCheckPlayer& Player) const
{
#if WITH_EDITOR
	check(GEditor);
	check(Player.ViewportClient.IsValid());
	return FindFloatingWindow(GEditor->GetWorldContextFromHandleChecked(Player.WorldContextHandle));
#else
	return nullptr;
#endif
}

void FPlayCheckSessionControl::RecordViewportSlot(const FWorldContext& ClientContext)
{
	check(IsInGameThread());
#if WITH_EDITOR
	check(GEditor);
	const TOptional<FPlayInEditorSessionInfo> SessionInfo = GEditor->GetPlayInEditorSessionInfo();
	check(SessionInfo.IsSet());
	// PlayLevel.cpp counts the new viewport just before broadcasting its creation, and saves its window's position under
	// the index it had before that count.
	FViewportSlot& Slot = ViewportSlots.Add(ClientContext.ContextHandle);
	Slot.ViewportIndex = SessionInfo->NumViewportInstancesCreated - 1;
	// The engine saves LastSize and the New Window fields from the window at the primary client index, by the same rule as
	// its file-local IsPrimaryPIEClient. With online logins clients are created as their logins complete, so the client
	// flagged primary at creation can sit in another window.
	const ULevelEditorPlaySettings* const SessionSettings = SessionInfo->OriginalRequestParams.EditorPlaySettings;
	check(SessionSettings);
	const int32 PrimaryIndex = SessionSettings->GetPrimaryPIEClientIndex();
	int32 ClientCount = 0;
	if (Slot.ViewportIndex == PrimaryIndex)
	{
		Slot.bPrimary = true;
	}
	else if (!SessionSettings->GetPlayNumberOfClients(ClientCount))
	{
		Slot.bPrimary = Slot.ViewportIndex == 0;
	}
	else
	{
		Slot.bPrimary = PrimaryIndex >= ClientCount && Slot.ViewportIndex == ClientCount - 1;
	}
	// Where the engine opened a floating window: it stores that position under the slot just before the broadcast. A level
	// viewport's slot holds a saved position at most.
	if (SessionInfo->CachedWindowInfo.IsValidIndex(Slot.ViewportIndex))
	{
		Slot.OpenedPosition = SessionInfo->CachedWindowInfo[Slot.ViewportIndex].Position;
	}
	UE_LOGF(LogPlayCheck, Verbose, "PlayCheck: player %d's window is Play window slot %d%ls", ClientContext.PIEInstance, Slot.ViewportIndex,
		Slot.bPrimary ? TEXT(" (the primary client)") : TEXT(""));
#endif
}

void FPlayCheckSessionControl::ScheduleHeadlessReminimize()
{
	check(IsInGameThread());
#if WITH_EDITOR
	// Restarted by each Headless window minimized at creation, so it runs once the last one has been down for the delay.
	if (PresetReminimizeTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PresetReminimizeTickHandle);
	}
	PresetReminimizeTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](const float /*DeltaSeconds*/)
	{
		PresetReminimizeTickHandle.Reset();
		ReminimizeHeadlessClients(TEXT("Session preset"));
		return false;
	}), PresetReminimizeDelaySeconds);
#endif
}

void FPlayCheckSessionControl::SnapshotWindowFieldsOnce(const FName ClientContextHandle)
{
	check(IsInGameThread());
#if WITH_EDITOR
	const FViewportSlot* const Slot = ViewportSlots.Find(ClientContextHandle);
	checkf(Slot, TEXT("PIE client context %s changes its window but its viewport's creation was not recorded"), *ClientContextHandle.ToString());
	// Only a floating PIE window is ever changed, and the engine records where it opens each one.
	checkf(Slot->OpenedPosition.IsSet(), TEXT("PIE client context %s changes a window the engine did not open"), *ClientContextHandle.ToString());
	if (!WindowFieldSnapshot.IsSet())
	{
		const ULevelEditorPlaySettings* const PlaySettings = GetDefault<ULevelEditorPlaySettings>();
		FWindowFieldSnapshot& Snapshot = WindowFieldSnapshot.Emplace();
		Snapshot.MultipleInstancePositions = PlaySettings->MultipleInstancePositions;
		Snapshot.LastSize = PlaySettings->LastSize;
		Snapshot.NewWindowPosition = PlaySettings->NewWindowPosition;
		Snapshot.NewWindowWidth = PlaySettings->NewWindowWidth;
		Snapshot.NewWindowHeight = PlaySettings->NewWindowHeight;
		UE_LOGF(LogPlayCheck, Log, "PlayCheck changed a window this session: the saved Play window fields of the windows it changes are restored once it shuts down (%ls)",
			*UE::PlayCheck::SessionControlPrivate::DescribeWindowFields(*PlaySettings));
	}
	FWindowFieldSnapshot& Snapshot = WindowFieldSnapshot.GetValue();
	const bool bAlreadyChanged = Snapshot.ChangedSlots.Contains(Slot->ViewportIndex);
	Snapshot.ChangedSlots.Add(Slot->ViewportIndex, Slot->OpenedPosition.GetValue());
	Snapshot.bPrimaryWindowChanged |= Slot->bPrimary;
	if (!bAlreadyChanged)
	{
		UE_LOGF(LogPlayCheck, Log, "PlayCheck: Play window slot %d%ls is put back at shutdown", Slot->ViewportIndex,
			Slot->bPrimary ? TEXT(" (the primary client: also LastSize and the New Window fields)") : TEXT(""));
	}
#endif
}

void FPlayCheckSessionControl::PlaceWindow(SWindow& Window, UGameViewportClient& ViewportClient, const FPlayCheckWindowRect& Rect)
{
	check(IsInGameThread());
	const FVector2f WindowSize = Window.GetWindowSizeFromClientSize(FVector2f(Rect.Width, Rect.Height));
	Window.ReshapeWindow(FVector2f(Rect.X, Rect.Y), WindowSize);
	UE_LOGF(LogPlayCheck, Log, "PlaceWindow: '%ls' client %ls (window %.0fx%.0f)", *Window.GetTitle().ToString(),
		*UE::PlayCheck::SessionControlPrivate::DescribeRect(Rect), WindowSize.X, WindowSize.Y);
	WindowSizeCorrections.RemoveAll([&Window](const FWindowSizeCorrection& Entry) { return Entry.Window.Pin().Get() == &Window; });
	FWindowSizeCorrection& Correction = WindowSizeCorrections.AddDefaulted_GetRef();
	Correction.Window = StaticCastSharedRef<SWindow>(Window.AsShared());
	Correction.ViewportClient = &ViewportClient;
	Correction.Rect = Rect;
	if (!WindowSizeCorrectionTickHandle.IsValid())
	{
		WindowSizeCorrectionTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlayCheckSessionControl::TickWindowSizeCorrections));
	}
}

bool FPlayCheckSessionControl::TickWindowSizeCorrections(const float /*DeltaSeconds*/)
{
	for (int32 EntryIndex = WindowSizeCorrections.Num() - 1; EntryIndex >= 0; --EntryIndex)
	{
		FWindowSizeCorrection& Entry = WindowSizeCorrections[EntryIndex];
		const TSharedPtr<SWindow> Window = Entry.Window.Pin();
		const UGameViewportClient* const ViewportClient = Entry.ViewportClient.Get();
		if (!Window.IsValid() || ViewportClient == nullptr || ViewportClient->Viewport == nullptr)
		{
			WindowSizeCorrections.RemoveAt(EntryIndex);
			continue;
		}
		// A capture holding a Resolution fixes the viewport's size, which then says nothing about the window's; it is
		// measured once the capture puts the size back.
		const FSceneViewport* const SceneViewport = ViewportClient->GetGameViewport();
		if (SceneViewport != nullptr && SceneViewport->HasFixedSize())
		{
			continue;
		}
		// A minimized window is not laid out; it is measured once it is restored.
		const FIntPoint ViewportSize = ViewportClient->Viewport->GetSizeXY();
		if (Window->IsWindowMinimized() || ViewportSize.X <= 0 || ViewportSize.Y <= 0)
		{
			continue;
		}
		const FIntPoint WantedSize(Entry.Rect.Width, Entry.Rect.Height);
		const FIntPoint WantedPosition(Entry.Rect.X, Entry.Rect.Y);
		const FVector2f ScreenPosition = Window->GetPositionInScreen();
		const FIntPoint WindowPosition(FMath::RoundToInt(ScreenPosition.X), FMath::RoundToInt(ScreenPosition.Y));
		if (ViewportSize == WantedSize && WindowPosition == WantedPosition)
		{
			UE_LOGF(LogPlayCheck, Log, "PlaceWindow: '%ls' viewport is %dx%d at %d,%d after %d correction(s)", *Window->GetTitle().ToString(),
				ViewportSize.X, ViewportSize.Y, WindowPosition.X, WindowPosition.Y, Entry.Corrections);
			WindowSizeCorrections.RemoveAt(EntryIndex);
			continue;
		}
		// Slate lays a reshaped window out on its next tick, and the viewport follows on the one after.
		if (++Entry.FramesSinceReshape < 2)
		{
			continue;
		}
		if (Entry.Corrections >= MaxWindowSizeCorrections)
		{
			UE_LOGF(LogPlayCheck, Warning, "PlaceWindow: '%ls' viewport is still %dx%d at %d,%d, not %ls, after %d corrections; left as it is",
				*Window->GetTitle().ToString(), ViewportSize.X, ViewportSize.Y, WindowPosition.X, WindowPosition.Y,
				*UE::PlayCheck::SessionControlPrivate::DescribeRect(Entry.Rect), Entry.Corrections);
			WindowSizeCorrections.RemoveAt(EntryIndex);
			continue;
		}
		const FVector2f WindowSize = Window->GetSizeInScreen();
		const FVector2f CorrectedSize(WindowSize.X + WantedSize.X - ViewportSize.X, WindowSize.Y + WantedSize.Y - ViewportSize.Y);
		Window->ReshapeWindow(FVector2f(Entry.Rect.X, Entry.Rect.Y), CorrectedSize);
		++Entry.Corrections;
		Entry.FramesSinceReshape = 0;
		UE_LOGF(LogPlayCheck, Log, "PlaceWindow: '%ls' viewport measured %dx%d at %d,%d for a %ls rect; window moved to %d,%d and resized to %.0fx%.0f",
			*Window->GetTitle().ToString(), ViewportSize.X, ViewportSize.Y, WindowPosition.X, WindowPosition.Y,
			*UE::PlayCheck::SessionControlPrivate::DescribeRect(Entry.Rect), Entry.Rect.X, Entry.Rect.Y, CorrectedSize.X, CorrectedSize.Y);
	}
	if (WindowSizeCorrections.IsEmpty())
	{
		WindowSizeCorrectionTickHandle.Reset();
		return false;
	}
	return true;
}

bool FPlayCheckSessionControl::ValidateRect(const FPlayCheckWindowRect& Rect, const TCHAR* const What, FString& OutError) const
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	if (Rect.Width < 1 || Rect.Width > MaxWindowExtent || Rect.Height < 1 || Rect.Height > MaxWindowExtent)
	{
		OutError = FString::Printf(TEXT("%s: Width and Height must be 1..%d, got %dx%d"), What, MaxWindowExtent, Rect.Width, Rect.Height);
		return false;
	}
	if (Rect.X > TNumericLimits<int32>::Max() - Rect.Width || Rect.Y > TNumericLimits<int32>::Max() - Rect.Height)
	{
		OutError = FString::Printf(TEXT("%s %s ends past the largest desktop coordinate"), What, *DescribeRect(Rect));
		return false;
	}
	// An off-screen editor has no monitors to place a window on, so any position will do.
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		return true;
	}
	if (!FSlateApplication::IsInitialized())
	{
		OutError = FString::Printf(TEXT("%s can't be placed: this process has not started Slate (it has no UI), so it has no monitors"), What);
		return false;
	}
	const FIntRect WindowRect(Rect.X, Rect.Y, Rect.X + Rect.Width, Rect.Y + Rect.Height);
	for (const FPlayCheckMonitor& Monitor : GatherMonitors())
	{
		if (WindowRect.Intersect(FIntRect(Monitor.WorkAreaPosition, Monitor.WorkAreaPosition + Monitor.WorkAreaSize)))
		{
			return true;
		}
	}
	OutError = FString::Printf(TEXT("%s %s is on no monitor's work area -- DescribeDesktop lists the monitors"), What, *DescribeRect(Rect));
	return false;
}

#if WITH_EDITOR
bool FPlayCheckSessionControl::TickStart(const float /*DeltaSeconds*/)
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	check(StartRequest.IsSet());
	check(GEditor);
	FStartRequest& Request = StartRequest.GetValue();
	DrainStartLog(Request);
	const double NowSeconds = FPlatformTime::Seconds();
	const double ElapsedSeconds = NowSeconds - Request.RequestSeconds;
	if (Request.Phase == EStartPhase::EndingMismatched)
	{
		if (!GEditor->IsPlaySessionInProgress())
		{
			CompleteStart(FPlayCheckSessionResult(), Request.MismatchError + TEXT("; the session was ended"));
			return false;
		}
		if (NowSeconds - Request.PhaseStartSeconds > StopTimeoutSeconds)
		{
			CompleteStart(FPlayCheckSessionResult(), Request.MismatchError + FString::Printf(TEXT("; the session did not end within %.0f s"), StopTimeoutSeconds));
			return false;
		}
		// The end request needs a world; retried until one exists.
		if (GEditor->PlayWorld != nullptr)
		{
			GEditor->RequestEndPlayMap();
		}
		return true;
	}
	if (Request.Phase == EStartPhase::Requested)
	{
		if (bPostStartedFired)
		{
			// A session already gone again (it failed while starting) is reported below.
			const FString SettingsError = GEditor->IsPlayingSessionInEditor() ? CheckStartedSettings(Request.Options) : FString();
			if (!SettingsError.IsEmpty())
			{
				EndMismatchedSession(Request, SettingsError, NowSeconds);
				return true;
			}
			Request.Phase = EStartPhase::WaitingForClients;
			UE_LOGF(LogPlayCheck, Log, "StartSession: the session started after %.1f s; waiting for %d client(s)", ElapsedSeconds, Request.Options.NumClients);
		}
		else if (!GEditor->IsPlaySessionInProgress())
		{
			CompleteStart(FPlayCheckSessionResult(), ExplainEndedStart(Request, TEXT("the play session ended before it started (it was cancelled or failed to start)")));
			return false;
		}
		else if (ElapsedSeconds > Request.Options.TimeoutSeconds)
		{
			CompleteStart(FPlayCheckSessionResult(), FString::Printf(TEXT("the play session had not started after %.0f s; it is left queued -- StopSession ends it"), ElapsedSeconds));
			return false;
		}
		else
		{
			return true;
		}
	}
	if (!GEditor->IsPlayingSessionInEditor())
	{
		CompleteStart(FPlayCheckSessionResult(), ExplainEndedStart(Request, TEXT("the play session ended before every client was ready")));
		return false;
	}
	const int32 ReadyCount = CountReadyClients();
	if (ReadyCount != Request.LastReadyCount)
	{
		Request.LastReadyCount = ReadyCount;
		UE_LOGF(LogPlayCheck, Log, "StartSession: %d of %d client(s) ready (a world, a viewport and a local player controller) after %.1f s",
			ReadyCount, Request.Options.NumClients, ElapsedSeconds);
	}
	if (ReadyCount < Request.Options.NumClients)
	{
		Request.WarmupStartSeconds.Reset();
		// A client's world may be replaced before it is ready again, so the settle runs afresh after the new warmup.
		Request.bSettleRequested = false;
		if (ElapsedSeconds > Request.Options.TimeoutSeconds)
		{
			CompleteStart(FPlayCheckSessionResult(), FString::Printf(
				TEXT("timed out after %.0f s with %d of %d client(s) ready (a world, a viewport and a local player controller); the session is left running -- StopSession ends it"),
				ElapsedSeconds, ReadyCount, Request.Options.NumClients));
			return false;
		}
		return true;
	}
	if (!Request.WarmupStartSeconds.IsSet())
	{
		Request.WarmupStartSeconds = NowSeconds;
	}
	const double WarmupElapsedSeconds = NowSeconds - Request.WarmupStartSeconds.GetValue();
	// Clients ready late leave the warmup running past the deadline, which still counts from the request; so does a
	// readiness or a warmup's end first seen on a tick past it (a hitch, or no warmup at all).
	if (ElapsedSeconds > Request.Options.TimeoutSeconds)
	{
		CompleteStart(FPlayCheckSessionResult(), FString::Printf(
			TEXT("timed out after %.0f s with %d of %d client(s) ready (a world, a viewport and a local player controller), %.1f of the %.1f s warmup passed; the session is left running -- StopSession ends it"),
			ElapsedSeconds, ReadyCount, Request.Options.NumClients, FMath::Min(WarmupElapsedSeconds, static_cast<double>(Request.Options.WarmupSeconds)),
			Request.Options.WarmupSeconds));
		return false;
	}
	if (WarmupElapsedSeconds < Request.Options.WarmupSeconds)
	{
		return true;
	}
	const FString RoleError = CheckRoles(Request.Options.NetMode);
	if (!RoleError.IsEmpty())
	{
		EndMismatchedSession(Request, RoleError, NowSeconds);
		return true;
	}
	// The clients' levels have just streamed in, so Lumen is far from converged (washed-out or dark frames for many
	// seconds). Settle it before handing the session back; every client's world settles together.
	if (!Request.bSettleRequested)
	{
		Request.bSettleRequested = true;
		// The settle counts only the worlds a viewport draws: a Headless client settles when it is switched back.
		TArray<const UWorld*> PlayWorlds;
		for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
		{
			PlayWorlds.AddUnique(LivePlayer.World.Get());
		}
		UE::PlayCheck::LightingSettle::Request(TEXT("session_start"), PlayWorlds);
		return true;
	}
	if (UE::PlayCheck::LightingSettle::IsActive())
	{
		return true;
	}
	ReminimizeHeadlessClients(TEXT("StartSession"));
	FPlayCheckSessionResult Result;
	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		Result.Players.Add(UE::PlayCheck::DescribePlayerInfo(LivePlayer));
	}
	Result.UnappliedClientSetups = FPlayCheckModule::GetRenderModes().GetUnappliedSetupPlayers();
	if (!Result.UnappliedClientSetups.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "StartSession: the setups of players %ls were not fully applied: no client had that number, or the client plays in the level editor's viewport",
			*FString::JoinBy(Result.UnappliedClientSetups, TEXT(", "), [](const int32 Number) { return FString::FromInt(Number); }));
	}
	check(SessionOwner.IsSet());
	Result.Owner = SessionOwner->Name;
	UE_LOGF(LogPlayCheck, Log, "StartSession: %ls session for %ls ready after %.1f s with %d player(s)", GetPlayNetModeName(ToPlayNetMode(Request.Options.NetMode)),
		*SessionOwner->Name, ElapsedSeconds, Result.Players.Num());
	CompleteStart(Result, FString());
	return false;
}

void FPlayCheckSessionControl::EndMismatchedSession(FStartRequest& Request, const FString& Error, const double NowSeconds)
{
	check(GEditor);
	UE_LOGF(LogPlayCheck, Warning, "StartSession: %ls -- ending the session it started", *Error);
	Request.Phase = EStartPhase::EndingMismatched;
	Request.PhaseStartSeconds = NowSeconds;
	Request.MismatchError = Error;
	// The end request needs a world; TickStart retries it until one exists.
	if (GEditor->PlayWorld != nullptr)
	{
		GEditor->RequestEndPlayMap();
	}
}

FString FPlayCheckSessionControl::CheckStartedSettings(const FPlayCheckSessionOptions& Options) const
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	check(GEditor);
	const TOptional<FPlayInEditorSessionInfo> SessionInfo = GEditor->GetPlayInEditorSessionInfo();
	check(SessionInfo.IsSet());
	const ULevelEditorPlaySettings* const StartedSettings = SessionInfo->OriginalRequestParams.EditorPlaySettings;
	check(StartedSettings);
	const EPlayNetMode RequestedNetMode = ToPlayNetMode(Options.NetMode);
	EPlayNetMode StartedNetMode = RequestedNetMode;
	StartedSettings->GetPlayNetMode(StartedNetMode);
	int32 StartedClients = Options.NumClients;
	StartedSettings->GetPlayNumberOfClients(StartedClients);
	if (StartedNetMode == RequestedNetMode && StartedClients == Options.NumClients)
	{
		return FString();
	}
	return FString::Printf(TEXT("requested %s with NumClients %d but the game started %s with %d (it forced that for this session)"),
		GetPlayNetModeName(RequestedNetMode), Options.NumClients, GetPlayNetModeName(StartedNetMode), StartedClients);
}

void FPlayCheckSessionControl::CompleteStart(const FPlayCheckSessionResult& Result, const FString& Error)
{
	check(StartRequest.IsSet());
	const TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone = MoveTemp(StartRequest->OnDone);
	UE::PlayCheckScene::FLogCapture::Get().Unsubscribe(StartRequest->Log);
	StartRequest.Reset();
	StartTickHandle.Reset();
	if (!Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "StartSession: failed -- %ls", *Error);
		if (GEditor == nullptr || !GEditor->IsPlaySessionInProgress())
		{
			FPlayCheckModule::GetRenderModes().ClearPendingSetups(TEXT("StartSession failed and no session is running"));
			SessionGameMode.Reset();
			SessionOwner.Reset();
		}
	}
	OnDone(Result, Error);
}

void FPlayCheckSessionControl::DrainStartLog(FStartRequest& Request)
{
	static const FName PlayLevelCategory(TEXT("LogPlayLevel"));
	int64 DroppedCount = 0;
	for (const UE::PlayCheckScene::FCapturedLogLineRef& Line : Request.Log->Drain(DroppedCount))
	{
		const bool bPlayLine = Line->Category == PlayLevelCategory;
		if (!bPlayLine && Line->Verbosity != ELogVerbosity::Error && Line->Verbosity != ELogVerbosity::Fatal)
		{
			continue;
		}
		// The latest lines are the ones that say why the session ended.
		TArray<FString>& Quoted = bPlayLine ? Request.QuotedPlayLines : Request.QuotedErrorLines;
		if (Quoted.Num() == MaxQuotedLogLines)
		{
			Quoted.RemoveAt(0);
			++Request.UnquotedCount;
		}
		FString Message = Line->Message.Left(MaxQuotedLogChars).Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" "));
		if (Line->bTruncated || Line->Message.Len() > MaxQuotedLogChars)
		{
			Message += TEXT("...");
		}
		Quoted.Add(FString::Printf(TEXT("%s: %s"), *Line->Category.ToString(), *Message));
	}
	Request.DroppedCount += DroppedCount;
}

FString FPlayCheckSessionControl::ExplainEndedStart(FStartRequest& Request, const TCHAR* const Error)
{
	// Unsubscribed first, so a line another thread logged meanwhile is in the drain.
	UE::PlayCheckScene::FLogCapture::Get().Unsubscribe(Request.Log);
	DrainStartLog(Request);
	TArray<FString> Quoted = Request.QuotedPlayLines;
	Quoted.Append(Request.QuotedErrorLines);
	FString Explained = Error;
	if (!Quoted.IsEmpty())
	{
		Explained += FString::Printf(TEXT(" -- the editor logged: %s"), *FString::Join(Quoted, TEXT(" | ")));
	}
	if (Request.UnquotedCount > 0)
	{
		Explained += FString::Printf(TEXT(" (and %d earlier)"), Request.UnquotedCount);
	}
	if (Request.DroppedCount > 0)
	{
		Explained += FString::Printf(TEXT(" (%lld lines were lost from the log capture)"), Request.DroppedCount);
	}
	return Explained;
}

bool FPlayCheckSessionControl::TickAddClient(const float /*DeltaSeconds*/)
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	check(AddClientRequest.IsSet());
	check(GEditor);
	FAddClientRequest& Request = AddClientRequest.GetValue();
	const double NowSeconds = FPlatformTime::Seconds();
	const double ElapsedSeconds = NowSeconds - Request.RequestSeconds;
	if (Request.bSessionShutDown || !GEditor->IsPlayingSessionInEditor())
	{
		CompleteAddClient(FPlayCheckSessionResult(), FString::Printf(TEXT("the play session ended before player %d was ready"), Request.ExpectedPlayer));
		return false;
	}
	const FWorldContext* const ClientContext = FindPIEContext(Request.ExpectedPlayer);
	if (ClientContext != nullptr && !Request.bContextSeen)
	{
		Request.bContextSeen = true;
		UE_LOGF(LogPlayCheck, Log, "AddClient: the editor created player %d's world context after %.1f s; waiting for its world, viewport and local player controller",
			Request.ExpectedPlayer, ElapsedSeconds);
	}
	if (ClientContext == nullptr || !IsReadyPIEClient(*ClientContext))
	{
		if (Request.WarmupStartSeconds.IsSet())
		{
			Request.WarmupStartSeconds.Reset();
			UE_LOGF(LogPlayCheck, Log, "AddClient: player %d is no longer ready after %.1f s (%ls); its warmup restarts once it is",
				Request.ExpectedPlayer, ElapsedSeconds, ClientContext == nullptr ? TEXT("its world context is gone") : TEXT("it lost its world, viewport or local player controller, as a travel does"));
		}
		if (ElapsedSeconds > Request.Options.TimeoutSeconds)
		{
			CompleteAddClient(FPlayCheckSessionResult(), Request.bContextSeen
				? FString::Printf(TEXT("timed out after %.0f s: player %d was created but never had a world, a viewport and a local player controller at once (it may still be connecting); it is left in the session -- StopSession ends it"),
					ElapsedSeconds, Request.ExpectedPlayer)
				: FString::Printf(TEXT("timed out after %.0f s waiting for player %d: no such client appeared, so the client may never have been created (the editor's late join can fail with only a message log warning)"),
					ElapsedSeconds, Request.ExpectedPlayer));
			return false;
		}
		return true;
	}
	if (!Request.WarmupStartSeconds.IsSet())
	{
		Request.WarmupStartSeconds = NowSeconds;
		UE_LOGF(LogPlayCheck, Log, "AddClient: player %d ready (a world, a viewport and a local player controller) after %.1f s; warming up for %.1f s",
			Request.ExpectedPlayer, ElapsedSeconds, Request.Options.WarmupSeconds);
	}
	const double WarmupElapsedSeconds = NowSeconds - Request.WarmupStartSeconds.GetValue();
	// As in TickStart: the deadline counts from the request, so a readiness or a warmup's end first seen past it fails.
	if (ElapsedSeconds > Request.Options.TimeoutSeconds)
	{
		CompleteAddClient(FPlayCheckSessionResult(), FString::Printf(
			TEXT("timed out after %.0f s with player %d ready (a world, a viewport and a local player controller), %.1f of the %.1f s warmup passed; it is left in the session -- StopSession ends it"),
			ElapsedSeconds, Request.ExpectedPlayer, FMath::Min(WarmupElapsedSeconds, static_cast<double>(Request.Options.WarmupSeconds)), Request.Options.WarmupSeconds));
		return false;
	}
	if (WarmupElapsedSeconds < Request.Options.WarmupSeconds)
	{
		return true;
	}
	FPlayCheckPlayer Player;
	const bool bFound = UE::PlayCheck::FindPlayerForWorld(*ClientContext->World(), Player);
	check(bFound);
	// A client whose connection failed travels to the default map on its own, as a Standalone instance.
	if (Player.Role != EPlayCheckPlayerRole::Client)
	{
		CompleteAddClient(FPlayCheckSessionResult(), FString::Printf(TEXT("player %d plays as %s, not as a client of the session (its connection may have failed); it is left in the session -- StopSession ends it"),
			Request.ExpectedPlayer, UE::PlayCheck::GetPlayerRoleName(Player.Role)));
		return false;
	}
	ReminimizeHeadlessClients(TEXT("AddClient"));
	FPlayCheckSessionResult Result;
	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		Result.Players.Add(UE::PlayCheck::DescribePlayerInfo(LivePlayer));
	}
	Result.AddedPlayer = Request.ExpectedPlayer;
	const bool bSetupApplied = FPlayCheckModule::GetRenderModes().IsSetupFullyApplied(Request.ExpectedPlayer);
	if (!bSetupApplied)
	{
		Result.UnappliedClientSetups.Add(Request.ExpectedPlayer);
		UE_LOGF(LogPlayCheck, Warning, "AddClient: player %d's setup was not fully applied: its window was not created as a floating window", Request.ExpectedPlayer);
	}
	UE_LOGF(LogPlayCheck, Log, "AddClient: player %d joined as a client after %.1f s, its setup %ls; %d player(s) in the session", Request.ExpectedPlayer, ElapsedSeconds,
		bSetupApplied ? TEXT("applied") : TEXT("not fully applied"), Result.Players.Num());
	CompleteAddClient(Result, FString());
	return false;
}

void FPlayCheckSessionControl::CompleteAddClient(const FPlayCheckSessionResult& Result, const FString& Error)
{
	check(AddClientRequest.IsSet());
	const TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone = MoveTemp(AddClientRequest->OnDone);
	const int32 ExpectedPlayer = AddClientRequest->ExpectedPlayer;
	// TickAddClient looks for the context on every tick before it can fail, so this covers the tick it failed on.
	const bool bContextSeen = AddClientRequest->bContextSeen;
	AddClientRequest.Reset();
	AddClientTickHandle.Reset();
	if (!Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "AddClient: failed -- %ls", *Error);
		// The editor creates the client's world context before its viewport, and the setup is applied as the viewport is
		// created: once the context exists the client is on its way, and its setup is applied or still to be. A client
		// that never got a context must not leave its setup to whatever client takes the number.
		if (bContextSeen)
		{
			UE_LOGF(LogPlayCheck, Log, "AddClient: player %d's world context exists, so the client is on its way; its setup is kept for its viewport (it goes with the session's setups when the session ends)",
				ExpectedPlayer);
		}
		else if (!FPlayCheckModule::GetRenderModes().RemoveUnappliedAddClientSetup(ExpectedPlayer, TEXT("AddClient failed before the editor created a world context with that number")))
		{
			UE_LOGF(LogPlayCheck, Log, "AddClient: no world context for player %d ever appeared, and its setup is already gone (the session's setups were cleared since)",
				ExpectedPlayer);
		}
	}
	OnDone(Result, Error);
}

bool FPlayCheckSessionControl::TickRemoveClient(const float /*DeltaSeconds*/)
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	check(RemoveClientRequest.IsSet());
	check(GEditor);
	FRemoveClientRequest& Request = RemoveClientRequest.GetValue();
	const int32 Number = Request.Options.Player;
	const double NowSeconds = FPlatformTime::Seconds();
	const double ElapsedSeconds = NowSeconds - Request.RequestSeconds;
	if (Request.bSessionShutDown || !GEditor->IsPlayingSessionInEditor())
	{
		CompleteRemoveClient(FPlayCheckSessionResult(), FString::Printf(TEXT("the play session ended before player %d had left"), Number));
		return false;
	}
	// The server destroys its controller for the client as it logs the client out.
	const bool bLoggedOut = !Request.ServerController.IsValid();
	if (bLoggedOut && !Request.bLoggedOutSeen)
	{
		Request.bLoggedOutSeen = true;
		UE_LOGF(LogPlayCheck, Log, "RemoveClient: the server logged player %d out after %.1f s", Number, ElapsedSeconds);
	}
	const FWorldContext* const ClientContext = FindPIEContext(Number);
	check(ClientContext);
	const UWorld* const ClientWorld = ClientContext->World();
	const bool bArrived = ClientWorld != nullptr && ClientWorld != Request.SessionWorld.Get() && ClientWorld->GetNetMode() == NM_Standalone
		&& ClientWorld->HasBegunPlay() && ClientContext->PendingNetGame == nullptr && ClientContext->TravelURL.IsEmpty();
	if (bArrived && !Request.ArrivedSeconds.IsSet())
	{
		Request.ArrivedSeconds = NowSeconds;
		UE_LOGF(LogPlayCheck, Log, "RemoveClient: player %d arrived in %ls after %.1f s", Number, *ClientWorld->GetOutermost()->GetName(), ElapsedSeconds);
	}
	if (!bLoggedOut || !bArrived)
	{
		// A client that left loads the default map inside one frame, before the server has read its close; the logout lands
		// a frame or two later, however long that load took.
		constexpr double LogoutGraceSeconds = 5.0;
		const bool bInGrace = Request.ArrivedSeconds.IsSet() && NowSeconds - Request.ArrivedSeconds.GetValue() <= LogoutGraceSeconds;
		if (ElapsedSeconds > Request.Options.TimeoutSeconds && !bInGrace)
		{
			CompleteRemoveClient(FPlayCheckSessionResult(), FString::Printf(
				TEXT("timed out after %.0f s: the server %s player %d out, and the client %s"), ElapsedSeconds,
				bLoggedOut ? TEXT("had logged") : TEXT("had not logged"), Number,
				bArrived ? TEXT("plays on its own") : *FString::Printf(TEXT("had not arrived on its own in the default map (its world: %s)"),
					ClientWorld != nullptr ? *ClientWorld->GetOutermost()->GetName() : TEXT("none"))));
			return false;
		}
		return true;
	}
	FPlayCheckSessionResult Result;
	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		Result.Players.Add(UE::PlayCheck::DescribePlayerInfo(LivePlayer));
	}
	Result.RemovedPlayer = Number;
	UE_LOGF(LogPlayCheck, Log, "RemoveClient: player %d left the session after %.1f s and plays on its own in %ls; %d player(s) live",
		Number, ElapsedSeconds, *ClientWorld->GetOutermost()->GetName(), Result.Players.Num());
	CompleteRemoveClient(Result, FString());
	return false;
}

void FPlayCheckSessionControl::CompleteRemoveClient(const FPlayCheckSessionResult& Result, const FString& Error)
{
	check(RemoveClientRequest.IsSet());
	const TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone = MoveTemp(RemoveClientRequest->OnDone);
	RemoveClientRequest.Reset();
	RemoveClientTickHandle.Reset();
	if (!Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning, "RemoveClient: failed -- %ls", *Error);
	}
	OnDone(Result, Error);
}

bool FPlayCheckSessionControl::TickStop(const float /*DeltaSeconds*/)
{
	check(StopRequest.IsSet());
	check(GEditor);
	FString Error;
	if (bShutdownFired)
	{
		UE_LOGF(LogPlayCheck, Log, "StopSession: the play session has shut down");
	}
	else if (!GEditor->IsPlaySessionInProgress())
	{
		// The engine's cancel paths end a session that never fully started without UE::Editor::PIE::OnShutdown.
		UE_LOGF(LogPlayCheck, Log, "StopSession: the play session is gone without a shutdown (its start was cancelled or failed)");
		ForgetEndedSessionOwner();
	}
	else if (CancelQueuedPlaySession())
	{
		UE_LOGF(LogPlayCheck, Log, "StopSession: a request queued while the session was ending was cancelled; nothing is left to shut down");
	}
	else if (FPlatformTime::Seconds() - StopRequest->RequestSeconds > StopTimeoutSeconds)
	{
		Error = FString::Printf(TEXT("the play session did not shut down within %.0f s"), StopTimeoutSeconds);
		UE_LOGF(LogPlayCheck, Warning, "StopSession: %ls", *Error);
	}
	else
	{
		// The end request needs a world; retried until one exists (a session can still be logging in).
		if (GEditor->PlayWorld != nullptr)
		{
			GEditor->RequestEndPlayMap();
		}
		return true;
	}
	const TFunction<void(const FString&)> OnDone = MoveTemp(StopRequest->OnDone);
	StopRequest.Reset();
	StopTickHandle.Reset();
	OnDone(Error);
	return false;
}

bool FPlayCheckSessionControl::CancelQueuedPlaySession()
{
	check(GEditor);
	// The end request needs a world. A request the editor has not started yet has none, and would start on the next
	// editor tick. Never while a session also plays without a world (its clients still logging in): the cancel also
	// resets that session's info, which the pending logins complete against.
	if (GEditor->PlayWorld != nullptr || !GEditor->IsPlaySessionRequestQueued() || GEditor->IsPlayingSessionInEditor())
	{
		return false;
	}
	GEditor->CancelRequestPlaySession();
	const bool bStartWaiting = StartRequest.IsSet() && StartRequest->Phase == EStartPhase::Requested;
	UE_LOGF(LogPlayCheck, Log, "StopSession: the play session was still queued, with no play world yet -- cancelled the request before the editor started it%ls",
		bStartWaiting ? TEXT("; the StartSession waiting on it fails") : TEXT(""));
	FPlayCheckModule::GetRenderModes().ClearPendingSetups(TEXT("StopSession cancelled the queued play session"));
	SessionGameMode.Reset();
	// A start still pending lets its owner go as it fails (CompleteStart), here or on its next tick.
	if (!StartRequest.IsSet())
	{
		SessionOwner.Reset();
	}
	if (bStartWaiting)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StartTickHandle);
		CompleteStart(FPlayCheckSessionResult(), TEXT("StopSession cancelled the play session before it started"));
	}
	return true;
}

int32 FPlayCheckSessionControl::CountReadyClients() const
{
	check(GEngine);
	int32 ReadyCount = 0;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (UE::PlayCheck::SessionControlPrivate::IsReadyPIEClient(WorldContext))
		{
			++ReadyCount;
		}
	}
	return ReadyCount;
}

FString FPlayCheckSessionControl::CheckRoles(const EPlayCheckSessionNetMode NetMode) const
{
	using namespace UE::PlayCheck::SessionControlPrivate;
	int32 ServerCount = 0;
	int32 HostCount = 0;
	int32 ClientCount = 0;
	int32 StandaloneCount = 0;
	TArray<FString> Roles;
	for (const FPlayCheckPlayer& Player : UE::PlayCheck::ListLivePlayers())
	{
		ServerCount += Player.Role == EPlayCheckPlayerRole::DedicatedServer ? 1 : 0;
		HostCount += Player.Role == EPlayCheckPlayerRole::ListenHost ? 1 : 0;
		ClientCount += Player.Role == EPlayCheckPlayerRole::Client ? 1 : 0;
		StandaloneCount += Player.Role == EPlayCheckPlayerRole::Standalone ? 1 : 0;
		Roles.Add(FString::Printf(TEXT("%d %s"), Player.Number, UE::PlayCheck::GetPlayerRoleName(Player.Role)));
	}
	bool bMatches = false;
	switch (NetMode)
	{
	case EPlayCheckSessionNetMode::PlayAsClient:
		bMatches = ServerCount > 0 && ClientCount > 0 && HostCount == 0 && StandaloneCount == 0;
		break;
	case EPlayCheckSessionNetMode::ListenServer:
		bMatches = HostCount == 1 && ServerCount == 0 && StandaloneCount == 0;
		break;
	case EPlayCheckSessionNetMode::Standalone:
		bMatches = StandaloneCount > 0 && ServerCount == 0 && HostCount == 0 && ClientCount == 0;
		break;
	}
	if (bMatches)
	{
		return FString();
	}
	// A net mode the game forced is refused as soon as the session starts (CheckStartedSettings).
	return FString::Printf(TEXT("requested %s but the players' roles don't match it (players: %s)"), GetPlayNetModeName(ToPlayNetMode(NetMode)),
		*FString::Join(Roles, TEXT(", ")));
}

void FPlayCheckSessionControl::ReminimizeHeadlessClients(const TCHAR* const Source)
{
	const FPlayCheckRenderModes& RenderModes = FPlayCheckModule::GetRenderModes();
	const TArray<int32> HeadlessPlayers = RenderModes.GetPendingHeadlessPlayers();
	if (HeadlessPlayers.IsEmpty())
	{
		return;
	}
	for (const FPlayCheckPlayer& Player : UE::PlayCheck::ListLivePlayers())
	{
		if (!HeadlessPlayers.Contains(Player.Number) || !Player.ViewportClient.IsValid())
		{
			continue;
		}
		// A setup says how the client started; a live SetRenderMode since may have switched it out of Headless, and its
		// window is then the user's or the agent's to keep up.
		const UGameViewportClient* const ViewportClient = Player.ViewportClient.Get();
		check(ViewportClient);
		const EPlayCheckRenderMode LiveMode = RenderModes.GetMode(*ViewportClient);
		if (LiveMode != EPlayCheckRenderMode::Headless)
		{
			UE_LOGF(LogPlayCheck, Log, "%ls: player %d started Headless but is %ls now; its window is left as it is", Source, Player.Number,
				UE::PlayCheck::GetRenderModeName(LiveMode));
			continue;
		}
		const TSharedPtr<SWindow> Window = FindFloatingWindow(Player);
		if (!Window.IsValid())
		{
			UE_LOGF(LogPlayCheck, Log, "%ls: player %d's Headless client plays in a level editor viewport, whose window belongs to the editor; not minimized",
				Source, Player.Number);
		}
		else if (Window->IsWindowMinimized())
		{
			UE_LOGF(LogPlayCheck, Log, "%ls: player %d's Headless window is still minimized", Source, Player.Number);
		}
		else
		{
			SnapshotWindowFieldsOnce(Player.WorldContextHandle);
			Window->Minimize();
			UE_LOGF(LogPlayCheck, Log, "%ls: player %d's Headless window had come back up; minimized again", Source, Player.Number);
		}
	}
}

void FPlayCheckSessionControl::OnPostStarted(const bool /*bIsSimulating*/)
{
	bPostStartedFired = true;
}

void FPlayCheckSessionControl::OnShutdown(const bool /*bIsSimulating*/)
{
	// Broadcast at the end of EndPlayMap, after the engine saved the windows' last positions.
	bShutdownFired = true;
	// Failed on its next tick rather than inside the engine's shutdown broadcast.
	if (AddClientRequest.IsSet())
	{
		AddClientRequest->bSessionShutDown = true;
	}
	if (RemoveClientRequest.IsSet())
	{
		RemoveClientRequest->bSessionShutDown = true;
	}
	RestoreWindowFields();
	ViewportSlots.Reset();
	FPlayCheckModule::GetRenderModes().ClearPendingSetups(TEXT("the play session shut down"));
	SessionGameMode.Reset();
	// A start still waiting fails on its next tick, which lets its owner go then.
	if (SessionOwner.IsSet() && !StartRequest.IsSet())
	{
		UE_LOGF(LogPlayCheck, Log, "PlayCheck: the play session for %ls has shut down", *DescribeSessionOwner());
		SessionOwner.Reset();
	}
}

void FPlayCheckSessionControl::RestoreWindowFields()
{
	if (!WindowFieldSnapshot.IsSet())
	{
		return;
	}
	using namespace UE::PlayCheck::SessionControlPrivate;
	ULevelEditorPlaySettings* const PlaySettings = GetMutableDefault<ULevelEditorPlaySettings>();
	const FString SavedByEngine = DescribeWindowFields(*PlaySettings);
	const FWindowFieldSnapshot& Snapshot = WindowFieldSnapshot.GetValue();
	TArray<FIntPoint>& Positions = PlaySettings->MultipleInstancePositions;
	TArray<int32> RestoredSlots;
	TArray<int32> OpenedSlots;
	for (const TPair<int32, FIntPoint>& Changed : Snapshot.ChangedSlots)
	{
		if (Snapshot.MultipleInstancePositions.IsValidIndex(Changed.Key) && Positions.IsValidIndex(Changed.Key))
		{
			Positions[Changed.Key] = Snapshot.MultipleInstancePositions[Changed.Key];
			RestoredSlots.Add(Changed.Key);
		}
	}
	// A slot the engine added this session for a window PlayCheck changed is dropped again, from the end only, so every
	// slot of a window PlayCheck left alone keeps its index. One with such a slot after it gets the place the engine opened
	// that window at.
	while (Positions.Num() > Snapshot.MultipleInstancePositions.Num() && Snapshot.ChangedSlots.Contains(Positions.Num() - 1))
	{
		RestoredSlots.Add(Positions.Num() - 1);
		Positions.Pop();
	}
	for (const TPair<int32, FIntPoint>& Changed : Snapshot.ChangedSlots)
	{
		if (!Snapshot.MultipleInstancePositions.IsValidIndex(Changed.Key) && Positions.IsValidIndex(Changed.Key))
		{
			Positions[Changed.Key] = Changed.Value;
			OpenedSlots.Add(Changed.Key);
		}
	}
	if (Snapshot.bPrimaryWindowChanged)
	{
		PlaySettings->LastSize = Snapshot.LastSize;
		PlaySettings->NewWindowPosition = Snapshot.NewWindowPosition;
		PlaySettings->NewWindowWidth = Snapshot.NewWindowWidth;
		PlaySettings->NewWindowHeight = Snapshot.NewWindowHeight;
	}
	const bool bPrimaryWindowChanged = Snapshot.bPrimaryWindowChanged;
	WindowFieldSnapshot.Reset();
	PlaySettings->PostEditChange();
	PlaySettings->SaveConfig();
	RestoredSlots.Sort();
	OpenedSlots.Sort();
	UE_LOGF(LogPlayCheck, Log, "PlayCheck put back the saved Play window fields of the windows it changed and saved them: slots [%ls]%ls%ls (now %ls; the engine had saved %ls)",
		*FString::JoinBy(RestoredSlots, TEXT(" "), [](const int32 Slot) { return FString::FromInt(Slot); }),
		bPrimaryWindowChanged ? TEXT(", LastSize and the New Window fields") : TEXT(""),
		OpenedSlots.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", slots [%s] set to where the engine opened their windows (new this session, before a slot PlayCheck did not change)"),
			*FString::JoinBy(OpenedSlots, TEXT(" "), [](const int32 Slot) { return FString::FromInt(Slot); })),
		*DescribeWindowFields(*PlaySettings), *SavedByEngine);
}

void FPlayCheckSessionControl::ForgetEndedSessionOwner()
{
	if (SessionOwner.IsSet() && !StartRequest.IsSet() && (GEditor == nullptr || !GEditor->IsPlaySessionInProgress()))
	{
		UE_LOGF(LogPlayCheck, Log, "PlayCheck: the play session for %ls ended without a shutdown; it has no owner now", *DescribeSessionOwner());
		SessionOwner.Reset();
	}
}

FString FPlayCheckSessionControl::DescribeSessionOwner() const
{
	check(SessionOwner.IsSet());
	return FString::Printf(TEXT("\"%s\" (started by StartSession at %s UTC, %.0f s ago)"), *SessionOwner->Name,
		*SessionOwner->StartedUtc.ToString(TEXT("%Y-%m-%d %H:%M:%S")), FPlatformTime::Seconds() - SessionOwner->StartedSeconds);
}
#endif

FPlayCheckSessionStatus FPlayCheckSessionControl::GetSessionStatus()
{
	check(IsInGameThread());
#if WITH_EDITOR
	ForgetEndedSessionOwner();
#endif
	FPlayCheckSessionStatus Status;
	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		Status.Players.Add(UE::PlayCheck::DescribePlayerInfo(LivePlayer));
	}
	Status.bHasPlayWorld = !Status.Players.IsEmpty();
	Status.State = Status.bHasPlayWorld ? EPlayCheckSessionState::Running : EPlayCheckSessionState::None;
#if WITH_EDITOR
	if (GEditor != nullptr)
	{
		if (StopRequest.IsSet())
		{
			Status.State = EPlayCheckSessionState::Stopping;
		}
		else if (StartRequest.IsSet())
		{
			Status.State = EPlayCheckSessionState::Starting;
		}
		else if (GEditor->IsPlaySessionInProgress())
		{
			Status.State = GEditor->PlayWorld == nullptr && GEditor->IsPlaySessionRequestQueued() ? EPlayCheckSessionState::Queued : EPlayCheckSessionState::Running;
		}
	}
	if (SessionOwner.IsSet())
	{
		Status.bStartedBySession = true;
		Status.Owner = SessionOwner->Name;
		Status.bOwnerNamed = SessionOwner->bNamed;
		Status.StartedUtc = SessionOwner->StartedUtc.ToIso8601();
		Status.SecondsSinceStart = FPlatformTime::Seconds() - SessionOwner->StartedSeconds;
	}
#endif
	UE_LOGF(LogPlayCheck, Verbose, "GetSessionStatus: %ls%ls, %d live player(s)", *UEnum::GetDisplayValueAsText(Status.State).ToString(),
		Status.bStartedBySession ? *FString::Printf(TEXT(" for \"%s\"%s"), *Status.Owner, Status.bOwnerNamed ? TEXT("") : TEXT(" (unowned)")) : TEXT(""),
		Status.Players.Num());
	return Status;
}

namespace UE::PlayCheck
{
	void StartSession(const FPlayCheckSessionOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone)
	{
		FPlayCheckModule::GetSessionControl().StartSession(Options, MoveTemp(OnDone));
	}

	void StopSession(const FString& Owner, const bool bForce, TFunction<void(const FString& Error)> OnDone)
	{
		FPlayCheckModule::GetSessionControl().StopSession(Owner, bForce, MoveTemp(OnDone));
	}

	void StopSession(TFunction<void(const FString& Error)> OnDone)
	{
		FPlayCheckModule::GetSessionControl().StopSession(FString(), false, MoveTemp(OnDone));
	}

	FPlayCheckSessionStatus GetSessionStatus()
	{
		return FPlayCheckModule::GetSessionControl().GetSessionStatus();
	}

	void AddClient(const FPlayCheckAddClientOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone)
	{
		FPlayCheckModule::GetSessionControl().AddClient(Options, MoveTemp(OnDone));
	}

	void RemoveClient(const FPlayCheckRemoveClientOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone)
	{
		FPlayCheckModule::GetSessionControl().RemoveClient(Options, MoveTemp(OnDone));
	}

	bool DescribeDesktop(FPlayCheckDesktop& OutDesktop, FString& OutError)
	{
		return FPlayCheckModule::GetSessionControl().DescribeDesktop(OutDesktop, OutError);
	}

	bool ArrangeWindows(const TConstArrayView<FPlayCheckWindowPlacement> Placements, FString& OutError)
	{
		return FPlayCheckModule::GetSessionControl().ArrangeWindows(Placements, OutError);
	}
}
