// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckRenderModes.h"
#include "ShowFlags/LightingShowFlags.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "PlayCheckLightingSettle.h"
#include "PlayCheckModule.h"
#include "PlayCheckSessionControl.h"
#include "PlayCheckSessionPreset.h"
#include "PlayCheckViewExtension.h"
#include "SceneViewExtension.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWindow.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#endif

namespace
{
	// Per-window scene-buffer sizing while PlayCheck manages a session: the editor otherwise always grows the scene
	// textures to the largest window any client ever had.
	struct FPlayCheckManagedCVar
	{
		const TCHAR* Name;
		const TCHAR* Value;
	};
	constexpr FPlayCheckManagedCVar PlayCheckManagedCVars[] =
	{
		{ TEXT("r.SceneRenderTargetResizeMethodForceOverride"), TEXT("1") },
		{ TEXT("r.SceneRenderTargetResizeMethod"), TEXT("0") },
	};

	// The tick options whose pose or bone refresh depends on the mesh being rendered, which a Headless client never
	// does: every option but AlwaysTickPoseAndRefreshBones. AlwaysTickPose (a Character's default, Lyra's heroes) ticks
	// the pose but refreshes bones only when rendered, so it is lifted too. Measured in Lyra, comparing one moving pawn's
	// foot_r as a Full client renders it and as a Headless client simulates it: lifting only the render-only options,
	// the Headless copy's bone never moved (mean 34.8 uu, max 64.6 uu apart over 95 frames); with AlwaysTickPose lifted
	// as well, the two copies match.
	bool IsLiftedAnimTickOption(const EVisibilityBasedAnimTickOption Option)
	{
		return Option != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	}

	// The rule IsLiftedAnimTickOption applies, as the walk's log line names it.
	const TCHAR* const AnimTickLiftRuleName = TEXT("also AlwaysTickPose");

	FString GetAnimTickOptionName(const EVisibilityBasedAnimTickOption Option)
	{
		return StaticEnum<EVisibilityBasedAnimTickOption>()->GetNameStringByValue(static_cast<int64>(Option));
	}
}

FPlayCheckRenderModes::FPlayCheckRenderModes()
	: ManagedCVarTag(TEXT("PlayCheckRenderModes"))
{
	// Bound for the module's lifetime; it acts only while setups are pending.
	ViewportCreatedHandle = UGameViewportClient::OnViewportCreated().AddRaw(this, &FPlayCheckRenderModes::OnViewportCreated);
}

FPlayCheckRenderModes::~FPlayCheckRenderModes()
{
	UGameViewportClient::OnViewportCreated().Remove(ViewportCreatedHandle);
	EndSession(TEXT("the PlayCheck module is shutting down"));
}

int32 FPlayCheckRenderModes::FindClientIndex(const UGameViewportClient& ViewportClient) const
{
	return Clients.IndexOfByPredicate([&ViewportClient](const FClientState& State) { return State.ViewportClient.Get() == &ViewportClient; });
}

int32 FPlayCheckRenderModes::FindClientIndexByRenderTarget(const FRenderTarget& RenderTarget) const
{
	return Clients.IndexOfByPredicate([&RenderTarget](const FClientState& State)
	{
		const UGameViewportClient* const ViewportClient = State.ViewportClient.Get();
		return ViewportClient != nullptr && ViewportClient->Viewport != nullptr
			&& static_cast<const FRenderTarget*>(ViewportClient->Viewport) == &RenderTarget;
	});
}

EPlayCheckRenderMode FPlayCheckRenderModes::GetMode(const UGameViewportClient& ViewportClient) const
{
	const int32 ClientIndex = FindClientIndex(ViewportClient);
	return ClientIndex == INDEX_NONE ? EPlayCheckRenderMode::Full : Clients[ClientIndex].Mode;
}

float FPlayCheckRenderModes::GetLastSecondaryFraction(const UGameViewportClient& ViewportClient) const
{
	const int32 ClientIndex = FindClientIndex(ViewportClient);
	return ClientIndex == INDEX_NONE ? 1.0f : Clients[ClientIndex].LastSecondaryFraction;
}

bool FPlayCheckRenderModes::IsPlayViewport(const FViewport& Viewport) const
{
	check(GEngine);
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if ((WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game)
			&& WorldContext.GameViewport != nullptr && WorldContext.GameViewport->Viewport == &Viewport)
		{
			return true;
		}
	}
	return false;
}

float FPlayCheckRenderModes::GetSecondaryFractionCap(const FRenderTarget& RenderTarget, const int32 LightMaxRenderWidth) const
{
	const int32 ClientIndex = FindClientIndexByRenderTarget(RenderTarget);
	if (ClientIndex == INDEX_NONE)
	{
		return 1.0f;
	}
	const FClientState& State = Clients[ClientIndex];
	if (State.Mode == EPlayCheckRenderMode::Headless && !State.bWorldRenderingHeld)
	{
		return TinyFrameSecondaryFraction;
	}
	if (State.Mode != EPlayCheckRenderMode::Light)
	{
		return 1.0f;
	}
	const int32 ViewportWidth = RenderTarget.GetSizeXY().X;
	return ViewportWidth > 0 ? FMath::Min(1.0f, static_cast<float>(FMath::Max(1, LightMaxRenderWidth)) / ViewportWidth) : 1.0f;
}

void FPlayCheckRenderModes::RecordAppliedSecondaryFraction(const FRenderTarget& RenderTarget, const float AppliedFraction)
{
	const int32 ClientIndex = FindClientIndexByRenderTarget(RenderTarget);
	if (ClientIndex != INDEX_NONE)
	{
		Clients[ClientIndex].LastSecondaryFraction = AppliedFraction;
	}
}

bool FPlayCheckRenderModes::SetMode(const FPlayCheckPlayer& Player, const EPlayCheckRenderMode Mode, FString& OutError, const bool bAtWindowCreation)
{
	check(IsInGameThread());
	if (!Player.HasViewport())
	{
		OutError = Player.Role == EPlayCheckPlayerRole::DedicatedServer
			? FString::Printf(TEXT("player %d is the dedicated server and has no viewport, so it has no render mode to set"), Player.Number)
			: FString::Printf(TEXT("player %d has no viewport, so it has no render mode to set (%s)"), Player.Number, *UE::PlayCheck::DescribePlayer(Player));
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckRenderModes: %ls", *OutError);
		return false;
	}
	UGameViewportClient* const ViewportClient = Player.ViewportClient.Get();
	check(ViewportClient);

	int32 ClientIndex = FindClientIndex(*ViewportClient);
	const EPlayCheckRenderMode PriorMode = ClientIndex == INDEX_NONE ? EPlayCheckRenderMode::Full : Clients[ClientIndex].Mode;
	if (PriorMode == Mode)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d is already %ls", Player.Number, UE::PlayCheck::GetRenderModeName(Mode));
		return true;
	}

	// The first switch to Light or Headless puts the session under PlayCheck's management; Full never does.
	if (Mode != EPlayCheckRenderMode::Full && !bManagingSession)
	{
		BeginManagedSession();
	}

	if (Mode == EPlayCheckRenderMode::Full)
	{
		check(ClientIndex != INDEX_NONE);
		RestoreClient(Clients[ClientIndex], TEXT("switched to Full"));
		Clients.RemoveAt(ClientIndex);
		UpdateAnimTickHook();
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d switched %ls -> Full", Player.Number, UE::PlayCheck::GetRenderModeName(PriorMode));
		// A client leaving Headless rendered nothing, and one leaving Light rendered without Lumen, so Lumen has nothing
		// current cached for it: settle its lighting. (Headless -> Light needs none: Light renders without Lumen.)
		UE::PlayCheck::LightingSettle::Request(TEXT("render_mode_changed"), { ViewportClient->GetWorld() });
		// As OnWorldBeginTearDown: a -game process has no play session to end with, so its session ends with its last client.
		if (!GIsEditor && Clients.IsEmpty())
		{
			EndSession(TEXT("no tracked client is left"));
		}
		return true;
	}

	if (ClientIndex == INDEX_NONE)
	{
		ClientIndex = Clients.AddDefaulted();
		Clients[ClientIndex].ViewportClient = ViewportClient;
		Clients[ClientIndex].PlayerNumber = Player.Number;
	}
	FClientState& State = Clients[ClientIndex];
	if (PriorMode == EPlayCheckRenderMode::Headless)
	{
		RestoreWorldRendering(State, *ViewportClient);
		if (const UWorld* const ClientWorld = ViewportClient->GetWorld())
		{
			RestoreForcedAnimTicks(ClientWorld, TEXT("it left Headless"));
		}
	}
	HoldLightShowFlags(State, *ViewportClient);
	State.Mode = Mode;
	// A client whose window is only now being created has rendered nothing, so there is no history for tiny frames to shrink.
	State.TinyFramesRemaining = Mode == EPlayCheckRenderMode::Headless && !bAtWindowCreation ? TinyFrameCount : 0;
	State.bAnimTickWalkLogged = false;
	State.LastSecondaryFraction = 1.0f;
	if (!State.BeginDrawHandle.IsValid())
	{
		State.BeginDrawHandle = ViewportClient->OnBeginDraw().AddRaw(this, &FPlayCheckRenderModes::OnClientBeginDraw,
			TWeakObjectPtr<UGameViewportClient>(ViewportClient));
	}
	UpdateAnimTickHook();
	if (Mode == EPlayCheckRenderMode::Headless && bAtWindowCreation)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d switched %ls -> Headless at window creation (world rendering off before its first frame)",
			Player.Number, UE::PlayCheck::GetRenderModeName(PriorMode));
		EngageHeadless(State, *ViewportClient);
		return true;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d switched %ls -> %ls%ls%ls", Player.Number,
		UE::PlayCheck::GetRenderModeName(PriorMode), UE::PlayCheck::GetRenderModeName(Mode),
		bAtWindowCreation ? TEXT(" at window creation") : TEXT(""),
		Mode == EPlayCheckRenderMode::Headless ? *FString::Printf(TEXT(" (%d tiny frames at a %.2f secondary fraction, then world rendering off)"),
			TinyFrameCount, TinyFrameSecondaryFraction) : TEXT(""));
	return true;
}

void FPlayCheckRenderModes::SetPendingSetups(const TConstArrayView<FPlayCheckSessionClient> Setups)
{
	check(IsInGameThread());
	PendingSetups = Setups;
	PendingSetupSource = EPendingSetupSource::StartSession;
	FullyAppliedSetupPlayers.Reset();
	AddClientSetupPlayers.Reset();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: %d StartSession client setup(s) pending, applied as each client's window is created", PendingSetups.Num());
}

void FPlayCheckRenderModes::AddPendingSetup(const FPlayCheckSessionClient& Setup)
{
	check(IsInGameThread());
	const int32 ReplacedCount = PendingSetups.RemoveAll([&Setup](const FPlayCheckSessionClient& Pending) { return Pending.Player == Setup.Player; });
	FullyAppliedSetupPlayers.Remove(Setup.Player);
	PendingSetups.Add(Setup);
	AddClientSetupPlayers.Add(Setup.Player);
	// A plain Play without the preset has no setups; marked, so the preset is not loaded over this one at window creation.
	if (PendingSetupSource == EPendingSetupSource::None)
	{
		PendingSetupSource = EPendingSetupSource::AddClient;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: AddClient setup for player %d pending (render mode %ls, %ls), applied as its window is created; %d setup(s) pending in all%ls",
		Setup.Player, UE::PlayCheck::GetRenderModeName(Setup.RenderMode),
		Setup.Window.IsSet() ? *FString::Printf(TEXT("window %dx%d at %d,%d"), Setup.Window->Width, Setup.Window->Height, Setup.Window->X, Setup.Window->Y) : TEXT("the engine's placement"),
		PendingSetups.Num(), ReplacedCount > 0 ? TEXT(" (it replaced the pending setup that named that player)") : TEXT(""));
}

bool FPlayCheckRenderModes::IsSetupFullyApplied(const int32 Player) const
{
	return FullyAppliedSetupPlayers.Contains(Player);
}

bool FPlayCheckRenderModes::RemoveUnappliedAddClientSetup(const int32 Player, const TCHAR* const Reason)
{
	check(IsInGameThread());
	// SetPendingSetups and ClearPendingSetups forget AddClient's players, so a later session's own setup is never dropped here.
	if (!AddClientSetupPlayers.Contains(Player) || FullyAppliedSetupPlayers.Contains(Player))
	{
		return false;
	}
	const int32 RemovedCount = PendingSetups.RemoveAll([Player](const FPlayCheckSessionClient& Pending) { return Pending.Player == Player; });
	check(RemovedCount == 1);
	AddClientSetupPlayers.Remove(Player);
	// Back to how a plain Play without the preset started, so the session's later clients are treated as before.
	if (PendingSetupSource == EPendingSetupSource::AddClient && PendingSetups.IsEmpty())
	{
		PendingSetupSource = EPendingSetupSource::None;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: AddClient setup for player %d removed before any client with that number was created (%ls), so a client that arrives later with that number starts without it; %d setup(s) pending",
		Player, Reason, PendingSetups.Num());
	return true;
}

void FPlayCheckRenderModes::ClearPendingSetups(const TCHAR* const Reason)
{
	if (PendingSetupSource == EPendingSetupSource::None)
	{
		return;
	}
	const TCHAR* const SourceName = PendingSetupSource == EPendingSetupSource::StartSession ? TEXT("StartSession")
		: PendingSetupSource == EPendingSetupSource::Preset ? TEXT("preset") : TEXT("AddClient");
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: %d pending %ls client setup(s) cleared (%ls)%ls", PendingSetups.Num(), SourceName, Reason,
		PendingSetupSource != EPendingSetupSource::AddClient && !AddClientSetupPlayers.IsEmpty()
			? *FString::Printf(TEXT(", %d of them added by AddClient"), AddClientSetupPlayers.Num()) : TEXT(""));
	PendingSetups.Reset();
	FullyAppliedSetupPlayers.Reset();
	AddClientSetupPlayers.Reset();
	PendingSetupSource = EPendingSetupSource::None;
}

TArray<int32> FPlayCheckRenderModes::GetUnappliedSetupPlayers() const
{
	TArray<int32> Unapplied;
	for (const FPlayCheckSessionClient& Setup : PendingSetups)
	{
		if (!FullyAppliedSetupPlayers.Contains(Setup.Player))
		{
			Unapplied.Add(Setup.Player);
		}
	}
	return Unapplied;
}

TArray<int32> FPlayCheckRenderModes::GetPendingHeadlessPlayers() const
{
	TArray<int32> HeadlessPlayers;
	for (const FPlayCheckSessionClient& Setup : PendingSetups)
	{
		if (Setup.RenderMode == EPlayCheckRenderMode::Headless)
		{
			HeadlessPlayers.Add(Setup.Player);
		}
	}
	return HeadlessPlayers;
}

void FPlayCheckRenderModes::OnViewportCreated()
{
#if WITH_EDITOR
	check(GEngine);
	// PlayLevel.cpp sets GEngine->GameViewport to the new client just before broadcasting. Only PIE clients are set up:
	// other game viewports broadcast too (Pitfall 10).
	UGameViewportClient* const ViewportClient = GEngine->GameViewport;
	const FWorldContext* const WorldContext = ViewportClient != nullptr ? GEngine->GetWorldContextFromGameViewport(ViewportClient) : nullptr;
	if (WorldContext == nullptr || WorldContext->WorldType != EWorldType::PIE || WorldContext->World() == nullptr)
	{
		return;
	}
	// A play-in-editor world can exist without a Play session started from the editor: the client worlds of a net test
	// harness are created that way. There is no session to read a viewport slot or client setups from.
	if (GEditor != nullptr && !GEditor->GetPlayInEditorSessionInfo().IsSet())
	{
		return;
	}
	FPlayCheckSessionControl& SessionControl = FPlayCheckModule::GetSessionControl();
	SessionControl.RecordViewportSlot(*WorldContext);
	if (PendingSetupSource == EPendingSetupSource::None)
	{
		const UPlayCheckSessionPreset* const Preset = GetDefault<UPlayCheckSessionPreset>();
		if (!Preset->bApplyOnPlay)
		{
			return;
		}
		PendingSetups = Preset->Clients;
		PendingSetupSource = EPendingSetupSource::Preset;
		FullyAppliedSetupPlayers.Reset();
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: applying the saved PlayCheck session preset (%d client setup(s)) to this Play session -- playcheck.preset clear turns it off",
			PendingSetups.Num());
	}
	const int32 PlayerNumber = WorldContext->PIEInstance;
	const FPlayCheckSessionClient* const Setup = PendingSetups.FindByPredicate([PlayerNumber](const FPlayCheckSessionClient& Candidate) { return Candidate.Player == PlayerNumber; });
	if (Setup == nullptr)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d has no client setup; Full with the engine's placement", PlayerNumber);
		return;
	}
	const bool bAddClientSetup = AddClientSetupPlayers.Contains(PlayerNumber);
	FPlayCheckPlayer Player;
	const bool bFound = UE::PlayCheck::FindPlayerForWorld(*WorldContext->World(), Player);
	check(bFound);
	TArray<FString> Applied;
	bool bFullyApplied = true;
	if (Setup->RenderMode != EPlayCheckRenderMode::Full)
	{
		FString Error;
		const bool bSwitched = SetMode(Player, Setup->RenderMode, Error, true);
		check(bSwitched);
		Applied.Add(FString::Printf(TEXT("render mode %s"), UE::PlayCheck::GetRenderModeName(Setup->RenderMode)));
	}
	const TSharedPtr<SWindow> Window = SessionControl.FindFloatingWindow(*WorldContext);
	if (Window.IsValid() && (Setup->Window.IsSet() || Setup->RenderMode == EPlayCheckRenderMode::Headless))
	{
		SessionControl.SnapshotWindowFieldsOnce(WorldContext->ContextHandle);
	}
	if (Setup->Window.IsSet())
	{
		const FPlayCheckWindowRect& Rect = Setup->Window.GetValue();
		if (Window.IsValid())
		{
			SessionControl.PlaceWindow(*Window, *ViewportClient, Rect);
			Applied.Add(FString::Printf(TEXT("window %dx%d at %d,%d"), Rect.Width, Rect.Height, Rect.X, Rect.Y));
		}
		else
		{
			bFullyApplied = false;
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckRenderModes: player %d plays in a level editor viewport, whose window belongs to the editor -- its window rect is not applied",
				PlayerNumber);
		}
	}
	if (Setup->RenderMode == EPlayCheckRenderMode::Headless && Window.IsValid())
	{
		// Minimized, never closed: closing any PIE window ends the whole session.
		Window->Minimize();
		Applied.Add(TEXT("window minimized"));
		// AddClient re-minimizes once its client is ready, as StartSession does.
		if (PendingSetupSource == EPendingSetupSource::Preset && !bAddClientSetup)
		{
			SessionControl.ScheduleHeadlessReminimize();
		}
	}
	if (bFullyApplied)
	{
		FullyAppliedSetupPlayers.Add(PlayerNumber);
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d set up at window creation from the %ls: %ls", PlayerNumber,
		bAddClientSetup ? TEXT("AddClient options") : PendingSetupSource == EPendingSetupSource::StartSession ? TEXT("StartSession options") : TEXT("saved preset"),
		Applied.IsEmpty() ? TEXT("nothing to change") : *FString::Join(Applied, TEXT(", ")));
#endif
}

void FPlayCheckRenderModes::BeginManagedSession()
{
	check(!bManagingSession);
	bManagingSession = true;
	ManagedCVarPriorValues.Reset();
	TArray<FString> Changes;
	for (const FPlayCheckManagedCVar& ManagedCVar : PlayCheckManagedCVars)
	{
		IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(ManagedCVar.Name);
		check(CVar);
		ManagedCVarPriorValues.Add(CVar->GetString());
		CVar->Set(ManagedCVar.Value, ECVF_SetByTemp, ManagedCVarTag);
		Changes.Add(FString::Printf(TEXT("%s=%s->%s"), ManagedCVar.Name, *ManagedCVarPriorValues.Last(), *CVar->GetString()));
		if (CVar->GetString() != ManagedCVar.Value)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckRenderModes: %ls=%ls is held at a higher priority than ECVF_SetByTemp, so per-window scene-buffer sizing cannot set it to %ls -- scene textures may stay sized to the largest window",
				ManagedCVar.Name, *CVar->GetString(), ManagedCVar.Value);
		}
	}
	if (!ViewExtension.IsValid())
	{
		ViewExtension = FSceneViewExtensions::NewExtension<FPlayCheckViewExtension>(*this);
	}
#if WITH_EDITOR
	PieEndHandle = UE::Editor::PIE::OnEnd.AddLambda([this](const bool /*bIsSimulating*/)
	{
		EndSession(TEXT("Play In Editor ended"));
	});
#endif
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: managing the play session -- per-window scene-buffer sizing engaged (%ls)",
		*FString::Join(Changes, TEXT(" ")));
}

void FPlayCheckRenderModes::ReleaseManagedCVars()
{
	TArray<FString> Changes;
	for (int32 CVarIndex = 0; CVarIndex < UE_ARRAY_COUNT(PlayCheckManagedCVars); ++CVarIndex)
	{
		const FPlayCheckManagedCVar& ManagedCVar = PlayCheckManagedCVars[CVarIndex];
		IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(ManagedCVar.Name);
		check(CVar);
		const FString HeldValue = CVar->GetString();
		CVar->Unset(ECVF_SetByTemp, ManagedCVarTag);
		Changes.Add(FString::Printf(TEXT("%s=%s->%s (before the session: %s)"), ManagedCVar.Name, *HeldValue, *CVar->GetString(),
			ManagedCVarPriorValues.IsValidIndex(CVarIndex) ? *ManagedCVarPriorValues[CVarIndex] : TEXT("?")));
	}
	ManagedCVarPriorValues.Reset();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: per-window scene-buffer sizing released (%ls)", *FString::Join(Changes, TEXT(" ")));
}

void FPlayCheckRenderModes::HoldLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient)
{
	if (State.bShowFlagsHeld)
	{
		return;
	}
	FEngineShowFlags& ShowFlags = ViewportClient.EngineShowFlags;
	State.bPriorLumenGlobalIllumination = ShowFlags.As<FLightingShowFlags>().LumenGlobalIllumination;
	State.bPriorLumenReflections = ShowFlags.As<FLightingShowFlags>().LumenReflections;
	State.bPriorVirtualShadowMapPersistentData = ShowFlags.As<FLightingShowFlags>().VirtualShadowMapPersistentData;
	ShowFlags.AsMutable<FLightingShowFlags>().SetLumenGlobalIllumination(false);
	ShowFlags.AsMutable<FLightingShowFlags>().SetLumenReflections(false);
	ShowFlags.AsMutable<FLightingShowFlags>().SetVirtualShadowMapPersistentData(false);
	State.bShowFlagsHeld = true;
	State.bShowFlagOverrideLogged = false;
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d show flag LumenGlobalIllumination %d -> %d",
		State.PlayerNumber, State.bPriorLumenGlobalIllumination ? 1 : 0, ShowFlags.As<FLightingShowFlags>().LumenGlobalIllumination ? 1 : 0);
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d show flag LumenReflections %d -> %d",
		State.PlayerNumber, State.bPriorLumenReflections ? 1 : 0, ShowFlags.As<FLightingShowFlags>().LumenReflections ? 1 : 0);
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d show flag VirtualShadowMapPersistentData %d -> %d",
		State.PlayerNumber, State.bPriorVirtualShadowMapPersistentData ? 1 : 0, ShowFlags.As<FLightingShowFlags>().VirtualShadowMapPersistentData ? 1 : 0);
}

void FPlayCheckRenderModes::ReassertLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient)
{
	// A flag found on was written by something else (a `show` command, a game setting): that writer's value is what
	// Full hands back, and the flag goes off again for this frame.
	FEngineShowFlags& ShowFlags = ViewportClient.EngineShowFlags;
	bool bOverridden = false;
	if (ShowFlags.As<FLightingShowFlags>().LumenGlobalIllumination)
	{
		State.bPriorLumenGlobalIllumination = true;
		ShowFlags.AsMutable<FLightingShowFlags>().SetLumenGlobalIllumination(false);
		bOverridden = true;
	}
	if (ShowFlags.As<FLightingShowFlags>().LumenReflections)
	{
		State.bPriorLumenReflections = true;
		ShowFlags.AsMutable<FLightingShowFlags>().SetLumenReflections(false);
		bOverridden = true;
	}
	if (ShowFlags.As<FLightingShowFlags>().VirtualShadowMapPersistentData)
	{
		State.bPriorVirtualShadowMapPersistentData = true;
		ShowFlags.AsMutable<FLightingShowFlags>().SetVirtualShadowMapPersistentData(false);
		bOverridden = true;
	}
	if (bOverridden && !State.bShowFlagOverrideLogged)
	{
		State.bShowFlagOverrideLogged = true;
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: something turned a Light show flag of player %d back on; turned off again (said once per switch)",
			State.PlayerNumber);
	}
}

void FPlayCheckRenderModes::RestoreLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient)
{
	if (!State.bShowFlagsHeld)
	{
		return;
	}
	FEngineShowFlags& ShowFlags = ViewportClient.EngineShowFlags;
	const auto RestoreFlag = [&State](const TCHAR* const FlagName, const bool bCurrent, const bool bPrior, const TFunctionRef<void(bool)> SetFlag)
	{
		if (bCurrent)
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d show flag %ls was turned on by something else since the last frame; left on",
				State.PlayerNumber, FlagName);
			return;
		}
		SetFlag(bPrior);
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d show flag %ls %d -> %d (restored)", State.PlayerNumber, FlagName, 0, bPrior ? 1 : 0);
	};
	RestoreFlag(TEXT("LumenGlobalIllumination"), ShowFlags.As<FLightingShowFlags>().LumenGlobalIllumination, State.bPriorLumenGlobalIllumination,
		[&ShowFlags](const bool bValue) { ShowFlags.AsMutable<FLightingShowFlags>().SetLumenGlobalIllumination(bValue); });
	RestoreFlag(TEXT("LumenReflections"), ShowFlags.As<FLightingShowFlags>().LumenReflections, State.bPriorLumenReflections,
		[&ShowFlags](const bool bValue) { ShowFlags.AsMutable<FLightingShowFlags>().SetLumenReflections(bValue); });
	RestoreFlag(TEXT("VirtualShadowMapPersistentData"), ShowFlags.As<FLightingShowFlags>().VirtualShadowMapPersistentData, State.bPriorVirtualShadowMapPersistentData,
		[&ShowFlags](const bool bValue) { ShowFlags.AsMutable<FLightingShowFlags>().SetVirtualShadowMapPersistentData(bValue); });
	State.bShowFlagsHeld = false;
}

void FPlayCheckRenderModes::EngageHeadless(FClientState& State, UGameViewportClient& ViewportClient)
{
	check(!State.bWorldRenderingHeld);
	State.bPriorDisableWorldRendering = ViewportClient.bDisableWorldRendering;
	ViewportClient.bDisableWorldRendering = true;
	State.bWorldRenderingHeld = true;
	State.bWorldRenderingOverrideLogged = false;
	// The player is not rendered from this frame on, so its temporal histories (TSR, Lumen, HZB) are released; the
	// states come back empty, lazily, from CalcSceneView.
	UGameInstance* const GameInstance = ViewportClient.GetGameInstance();
	check(GameInstance);
	int32 ReleasedCount = 0;
	for (ULocalPlayer* const LocalPlayer : GameInstance->GetLocalPlayers())
	{
		check(LocalPlayer);
		LocalPlayer->ReleaseViewStates();
		++ReleasedCount;
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckRenderModes: player %d is Headless -- world rendering off (bDisableWorldRendering was %d), view states of %d local player(s) released",
		State.PlayerNumber, State.bPriorDisableWorldRendering ? 1 : 0, ReleasedCount);
}

void FPlayCheckRenderModes::ReassertWorldRenderingOff(FClientState& State, UGameViewportClient& ViewportClient)
{
	if (ViewportClient.bDisableWorldRendering)
	{
		return;
	}
	// A loading screen hiding, SetEnableWorldRendering(true) or any other writer: its value is what leaving Headless
	// hands back, and the world stays unrendered.
	State.bPriorDisableWorldRendering = false;
	ViewportClient.bDisableWorldRendering = true;
	if (!State.bWorldRenderingOverrideLogged)
	{
		State.bWorldRenderingOverrideLogged = true;
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: something set player %d's bDisableWorldRendering false while it is Headless; set back to true before its world render",
			State.PlayerNumber);
	}
	else
	{
		UE_LOGF(LogPlayCheck, Verbose, "FPlayCheckRenderModes: player %d's bDisableWorldRendering was set false again; set back to true", State.PlayerNumber);
	}
}

void FPlayCheckRenderModes::RestoreWorldRendering(FClientState& State, UGameViewportClient& ViewportClient)
{
	if (!State.bWorldRenderingHeld)
	{
		return;
	}
	State.bWorldRenderingHeld = false;
	if (!ViewportClient.bDisableWorldRendering)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d's bDisableWorldRendering was set false by something else since the last frame; left false",
			State.PlayerNumber);
		return;
	}
	ViewportClient.bDisableWorldRendering = State.bPriorDisableWorldRendering;
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d world rendering restored (bDisableWorldRendering 1 -> %d)",
		State.PlayerNumber, State.bPriorDisableWorldRendering ? 1 : 0);
}

void FPlayCheckRenderModes::RestoreClient(FClientState& State, const TCHAR* const Reason)
{
	UGameViewportClient* const ViewportClient = State.ViewportClient.Get();
	if (ViewportClient == nullptr)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d's viewport client is gone (%ls); nothing to restore", State.PlayerNumber, Reason);
		return;
	}
	const UWorld* const ClientWorld = ViewportClient->GetWorld();
	if (State.Mode == EPlayCheckRenderMode::Headless && ClientWorld != nullptr)
	{
		RestoreForcedAnimTicks(ClientWorld, Reason);
	}
	RestoreWorldRendering(State, *ViewportClient);
	RestoreLightShowFlags(State, *ViewportClient);
	if (State.BeginDrawHandle.IsValid())
	{
		ViewportClient->OnBeginDraw().Remove(State.BeginDrawHandle);
		State.BeginDrawHandle.Reset();
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d restored from %ls (%ls)", State.PlayerNumber,
		UE::PlayCheck::GetRenderModeName(State.Mode), Reason);
}

void FPlayCheckRenderModes::OnClientBeginDraw(const TWeakObjectPtr<UGameViewportClient> WeakViewportClient)
{
	// Broadcast by the client itself, before its view family is built and before its bDisableWorldRendering check.
	UGameViewportClient* const ViewportClient = WeakViewportClient.Get();
	check(ViewportClient);
	const int32 ClientIndex = FindClientIndex(*ViewportClient);
	check(ClientIndex != INDEX_NONE);
	FClientState& State = Clients[ClientIndex];
	ReassertLightShowFlags(State, *ViewportClient);
	if (State.Mode != EPlayCheckRenderMode::Headless)
	{
		return;
	}
	if (State.TinyFramesRemaining > 0)
	{
		--State.TinyFramesRemaining;
	}
	else if (!State.bWorldRenderingHeld)
	{
		EngageHeadless(State, *ViewportClient);
	}
	else
	{
		ReassertWorldRenderingOff(State, *ViewportClient);
	}
}

void FPlayCheckRenderModes::UpdateAnimTickHook()
{
	const bool bAnyHeadless = Clients.ContainsByPredicate([](const FClientState& State) { return State.Mode == EPlayCheckRenderMode::Headless; });
	if (bAnyHeadless && !PreActorTickHandle.IsValid())
	{
		PreActorTickHandle = FWorldDelegates::OnWorldPreActorTick.AddRaw(this, &FPlayCheckRenderModes::OnWorldPreActorTick);
	}
	else if (!bAnyHeadless && PreActorTickHandle.IsValid())
	{
		FWorldDelegates::OnWorldPreActorTick.Remove(PreActorTickHandle);
		PreActorTickHandle.Reset();
	}
}

void FPlayCheckRenderModes::OnWorldPreActorTick(UWorld* const World, const ELevelTick /*TickType*/, const float /*DeltaSeconds*/)
{
	check(World);
	// One pass a frame, at the first world's tick, covers every Headless world: anything spawned or re-set since the
	// last frame is lifted before its own tick reads the option.
	if (LastMeshWalkFrame == GFrameCounter)
	{
		return;
	}
	LastMeshWalkFrame = GFrameCounter;
	TMap<const UWorld*, FClientState*> HeadlessWorlds;
	for (FClientState& State : Clients)
	{
		UGameViewportClient* const ViewportClient = State.ViewportClient.Get();
		const UWorld* const ClientWorld = ViewportClient != nullptr ? ViewportClient->GetWorld() : nullptr;
		if (State.Mode == EPlayCheckRenderMode::Headless && ClientWorld != nullptr && !ClientWorld->bIsTearingDown)
		{
			HeadlessWorlds.Add(ClientWorld, &State);
		}
		// Also held between draws: a minimized window never draws, so its draw hook alone would leave a loading screen's
		// false in place for anything that reads the flag.
		if (State.bWorldRenderingHeld && ViewportClient != nullptr)
		{
			ReassertWorldRenderingOff(State, *ViewportClient);
		}
	}
	if (HeadlessWorlds.IsEmpty())
	{
		return;
	}
	const double StartSeconds = FPlatformTime::Seconds();
	int32 WalkedCount = 0;
	int32 LiftedCount = 0;
	int32 UpdateRateHeldCount = 0;
	for (USkinnedMeshComponent* const Mesh : TObjectRange<USkinnedMeshComponent>())
	{
		FClientState* const* const OwningState = HeadlessWorlds.Find(Mesh->GetWorld());
		if (OwningState == nullptr)
		{
			continue;
		}
		++WalkedCount;
		const bool bLiftTickOption = IsLiftedAnimTickOption(Mesh->VisibilityBasedAnimTickOption);
		const bool bHoldUpdateRate = Mesh->bEnableUpdateRateOptimizations != 0;
		if (!bLiftTickOption && !bHoldUpdateRate)
		{
			continue;
		}
		// The value found is the latest any writer wanted, so it is the one leaving Headless hands back.
		FForcedMeshPriors& Priors = ForcedMeshPriors.FindOrAdd(Mesh);
		if (bLiftTickOption)
		{
			UE_LOGF(LogPlayCheck, Verbose, "FPlayCheckRenderModes: player %d lifted %ls from %ls to AlwaysTickPoseAndRefreshBones",
				(*OwningState)->PlayerNumber, *Mesh->GetPathName(), *GetAnimTickOptionName(Mesh->VisibilityBasedAnimTickOption));
			Priors.bTickOptionForced = true;
			Priors.PriorTickOption = Mesh->VisibilityBasedAnimTickOption;
			Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			++LiftedCount;
		}
		if (bHoldUpdateRate)
		{
			// Never rendered, the mesh would otherwise evaluate at its non-rendered update rate (bRecentlyRendered stays false).
			UE_LOGF(LogPlayCheck, Verbose, "FPlayCheckRenderModes: player %d held %ls's update rate optimisations off",
				(*OwningState)->PlayerNumber, *Mesh->GetPathName());
			Priors.bUpdateRateOptimizationsForced = true;
			Mesh->bEnableUpdateRateOptimizations = false;
			++UpdateRateHeldCount;
		}
	}
	// Entries of meshes destroyed since the last frame.
	int32 PrunedCount = 0;
	for (TMap<TWeakObjectPtr<USkinnedMeshComponent>, FForcedMeshPriors>::TIterator Iterator = ForcedMeshPriors.CreateIterator(); Iterator; ++Iterator)
	{
		if (!Iterator.Key().IsValid())
		{
			Iterator.RemoveCurrent();
			++PrunedCount;
		}
	}
	TArray<int32> UnloggedPlayers;
	for (const TPair<const UWorld*, FClientState*>& HeadlessWorld : HeadlessWorlds)
	{
		if (!HeadlessWorld.Value->bAnimTickWalkLogged)
		{
			HeadlessWorld.Value->bAnimTickWalkLogged = true;
			UnloggedPlayers.Add(HeadlessWorld.Value->PlayerNumber);
		}
	}
	if (!UnloggedPlayers.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckRenderModes: player %ls's skinned-mesh walk took %.3f ms over %d meshes in %d Headless world(s), %d lifted to AlwaysTickPoseAndRefreshBones (rule: %ls), %d with update rate optimisations held off, %d stale entries pruned (said once per switch)",
			*FString::JoinBy(UnloggedPlayers, TEXT(","), [](const int32 Number) { return FString::FromInt(Number); }),
			(FPlatformTime::Seconds() - StartSeconds) * 1000.0, WalkedCount, HeadlessWorlds.Num(), LiftedCount, AnimTickLiftRuleName,
			UpdateRateHeldCount, PrunedCount);
	}
}

void FPlayCheckRenderModes::RestoreForcedAnimTicks(const UWorld* const World, const TCHAR* const Reason)
{
	int32 RestoredCount = 0;
	int32 KeptCount = 0;
	for (TMap<TWeakObjectPtr<USkinnedMeshComponent>, FForcedMeshPriors>::TIterator Iterator = ForcedMeshPriors.CreateIterator(); Iterator; ++Iterator)
	{
		USkinnedMeshComponent* const Mesh = Iterator.Key().Get();
		if (Mesh != nullptr && World != nullptr && Mesh->GetWorld() != World)
		{
			continue;
		}
		if (Mesh != nullptr)
		{
			const FForcedMeshPriors& Priors = Iterator.Value();
			bool bAnyKept = false;
			if (Priors.bTickOptionForced)
			{
				if (Mesh->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
				{
					Mesh->VisibilityBasedAnimTickOption = Priors.PriorTickOption;
				}
				else
				{
					bAnyKept = true;
				}
			}
			if (Priors.bUpdateRateOptimizationsForced)
			{
				if (!Mesh->bEnableUpdateRateOptimizations)
				{
					Mesh->bEnableUpdateRateOptimizations = true;
				}
				else
				{
					bAnyKept = true;
				}
			}
			++(bAnyKept ? KeptCount : RestoredCount);
		}
		Iterator.RemoveCurrent();
	}
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckRenderModes: gave %d lifted skinned mesh(es) their tick option and update rate optimisations back in %ls (%ls); %d had a setting changed by something else since, which was left",
		RestoredCount, World != nullptr ? *World->GetName() : TEXT("every world"), Reason, KeptCount);
}

void FPlayCheckRenderModes::OnWorldBeginTearDown(const UWorld& World)
{
	if (!bManagingSession && Clients.IsEmpty())
	{
		return;
	}
	// LoadMap and seamless travel tear the old world down while the surviving viewport client still points at it:
	// the client's mode, its draw binding and its held settings stay, and only the world's own state goes.
	if (!ForcedMeshPriors.IsEmpty())
	{
		RestoreForcedAnimTicks(&World, TEXT("its world is being torn down"));
	}
	for (int32 ClientIndex = Clients.Num() - 1; ClientIndex >= 0; --ClientIndex)
	{
		FClientState& State = Clients[ClientIndex];
		const UGameViewportClient* const ViewportClient = State.ViewportClient.Get();
		if (ViewportClient == nullptr)
		{
			RestoreClient(State, TEXT("its viewport client is gone"));
			Clients.RemoveAt(ClientIndex);
			continue;
		}
		if (ViewportClient->GetWorld() == &World)
		{
			State.TinyFramesRemaining = 0;
			State.LastSecondaryFraction = 1.0f;
			State.bAnimTickWalkLogged = false;
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: player %d's world %ls is being torn down; the player stays %ls in the next one",
				State.PlayerNumber, *World.GetName(), UE::PlayCheck::GetRenderModeName(State.Mode));
		}
	}
	UpdateAnimTickHook();
	// In the editor the session ends with PIE (UE::Editor::PIE::OnEnd); a -game process has no such end, so its
	// session ends once no client is left to manage.
	if (!GIsEditor && Clients.IsEmpty())
	{
		EndSession(TEXT("no tracked client is left"));
	}
}

void FPlayCheckRenderModes::EndSession(const TCHAR* const Reason)
{
	if (!bManagingSession && Clients.IsEmpty())
	{
		return;
	}
	for (FClientState& State : Clients)
	{
		RestoreClient(State, Reason);
	}
	Clients.Reset();
	RestoreForcedAnimTicks(nullptr, Reason);
	UpdateAnimTickHook();
#if WITH_EDITOR
	if (PieEndHandle.IsValid())
	{
		UE::Editor::PIE::OnEnd.Remove(PieEndHandle);
		PieEndHandle.Reset();
	}
#endif
	if (bManagingSession)
	{
		ReleaseManagedCVars();
		bManagingSession = false;
	}
	if (ViewExtension.IsValid())
	{
		ViewExtension->Detach();
		ViewExtension.Reset();
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckRenderModes: session ended (%ls) -- every client Full, nothing held", Reason);
}
