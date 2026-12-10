// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckPlayers.h"
#include "ShowFlags/LightingShowFlags.h"

#include "Algo/Unique.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Docking/TabManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "PlayCheckModule.h"
#include "PlayCheckRenderModes.h"
#include "PlayCheckSceneSnapshot.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"
#include "UObject/Package.h"
#include "Widgets/SWindow.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckPlayers)

bool FPlayCheckPlayer::HasViewport() const
{
	const UGameViewportClient* const LiveViewportClient = ViewportClient.Get();
	return LiveViewportClient != nullptr && LiveViewportClient->Viewport != nullptr;
}

namespace UE::PlayCheck
{
namespace
{
	bool IsPlayContext(const FWorldContext& WorldContext)
	{
		return (WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game)
			&& WorldContext.World() != nullptr;
	}

	EPlayCheckPlayerRole RoleForNetMode(const ENetMode NetMode)
	{
		switch (NetMode)
		{
		case NM_DedicatedServer: return EPlayCheckPlayerRole::DedicatedServer;
		case NM_ListenServer:    return EPlayCheckPlayerRole::ListenHost;
		case NM_Client:          return EPlayCheckPlayerRole::Client;
		case NM_Standalone:      return EPlayCheckPlayerRole::Standalone;
		default:                 break;
		}
		checkNoEntry();
		return EPlayCheckPlayerRole::Standalone;
	}

	// The net mode as ListPlayers spells it. The engine's own ToString(ENetMode) puts spaces in two of them.
	const TCHAR* GetNetModeName(const ENetMode NetMode)
	{
		switch (NetMode)
		{
		case NM_DedicatedServer: return TEXT("DedicatedServer");
		case NM_ListenServer:    return TEXT("ListenServer");
		case NM_Client:          return TEXT("Client");
		case NM_Standalone:      return TEXT("Standalone");
		default:                 break;
		}
		checkNoEntry();
		return TEXT("Unknown");
	}

	// The role as a person reads it in an error or a log line.
	const TCHAR* DescribeRole(const EPlayCheckPlayerRole Role)
	{
		switch (Role)
		{
		case EPlayCheckPlayerRole::DedicatedServer: return TEXT("dedicated server");
		case EPlayCheckPlayerRole::ListenHost:      return TEXT("listen host");
		case EPlayCheckPlayerRole::Client:          return TEXT("client");
		case EPlayCheckPlayerRole::Standalone:      return TEXT("standalone");
		}
		checkNoEntry();
		return TEXT("unknown");
	}

	// The world's package name, the form manifest.json's time_dilation and slowed_worlds name worlds in, so
	// every world a manifest names reads the same.
	FString WorldPackageName(const UWorld* const World)
	{
		return World != nullptr ? World->GetOutermost()->GetName() : FString();
	}

	FPlayCheckPlayer MakePlayer(const FWorldContext& WorldContext)
	{
		UWorld* const ContextWorld = WorldContext.World();
		check(ContextWorld);

		FPlayCheckPlayer Player;
		// -game has one Game context with no PIE instance; it is the only player there is.
		Player.Number = WorldContext.PIEInstance == INDEX_NONE ? 0 : WorldContext.PIEInstance;
		Player.NetMode = ContextWorld->GetNetMode();
		Player.Role = RoleForNetMode(Player.NetMode);
		Player.WorldContextHandle = WorldContext.ContextHandle;
		Player.World = ContextWorld;
		Player.GameInstance = WorldContext.OwningGameInstance;

		APlayerController* const ViewingController = UE::PlayCheckScene::FindViewingPlayerController(*ContextWorld);
		Player.Controller = ViewingController;
		ULocalPlayer* LocalPlayer = ViewingController != nullptr ? ViewingController->GetLocalPlayer() : nullptr;
		if (LocalPlayer == nullptr && WorldContext.OwningGameInstance != nullptr)
		{
			LocalPlayer = WorldContext.OwningGameInstance->GetFirstGamePlayer();
		}
		Player.LocalPlayer = LocalPlayer;

		// The context's own viewport client, which is the window this player's frames are drawn in. A
		// dedicated server's context has none.
		UGameViewportClient* const ContextViewportClient = WorldContext.GameViewport;
		Player.ViewportClient = ContextViewportClient;
		if (ContextViewportClient != nullptr)
		{
			Player.RenderMode = FPlayCheckModule::GetRenderModes().GetMode(*ContextViewportClient);
			const TSharedPtr<SWindow> ViewportWindow = ContextViewportClient->GetWindow();
			Player.Window = ViewportWindow;
			Player.bWindowIsMainEditorWindow = ViewportWindow.IsValid()
				&& ViewportWindow == FGlobalTabmanager::Get()->GetRootWindow();
		}
		return Player;
	}

	// "live players: 0 (dedicated server), 1 (client)", the short list an error names.
	FString SummarizeLivePlayers(const TArray<FPlayCheckPlayer>& LivePlayers)
	{
		if (LivePlayers.IsEmpty())
		{
			return TEXT("no PIE or -game player is live");
		}
		TArray<FString> Descriptions;
		for (const FPlayCheckPlayer& LivePlayer : LivePlayers)
		{
			Descriptions.Add(FString::Printf(TEXT("%d (%s)"), LivePlayer.Number, DescribeRole(LivePlayer.Role)));
		}
		return FString::Printf(TEXT("live players: %s"), *FString::Join(Descriptions, TEXT(", ")));
	}
}

TArray<FPlayCheckPlayer> ListLivePlayers()
{
	check(GEngine);
	TArray<FPlayCheckPlayer> LivePlayers;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (IsPlayContext(WorldContext))
		{
			LivePlayers.Add(MakePlayer(WorldContext));
		}
	}
	// Stable: two contexts with no PIE instance (a -game world beside an automation test's) keep their order.
	LivePlayers.StableSort([](const FPlayCheckPlayer& Left, const FPlayCheckPlayer& Right)
	{
		return Left.Number < Right.Number;
	});
	return LivePlayers;
}

UWorld* ResolveDefaultPlayWorld()
{
	check(GEngine);
	// A PIE context can exist before its world does, and under multi-client PIE the first context can be a
	// dedicated-server instance with no local player to take a view target from. Skip the former outright,
	// and prefer a world with a local player over one without. A client that has left a networked session
	// plays on its own in the default map: while a networked world with a local player remains, it is the default.
	UWorld* FirstNetworkedWorldWithLocalPlayer = nullptr;
	UWorld* FirstPlayWorldWithLocalPlayer = nullptr;
	UWorld* FirstPlayWorld = nullptr;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (!IsPlayContext(WorldContext))
		{
			continue;
		}
		UWorld* const ContextWorld = WorldContext.World();
		check(ContextWorld);
		if (FirstPlayWorld == nullptr)
		{
			FirstPlayWorld = ContextWorld;
		}
		if (WorldContext.OwningGameInstance == nullptr
			|| WorldContext.OwningGameInstance->GetFirstLocalPlayerController(ContextWorld) == nullptr)
		{
			continue;
		}
		if (FirstPlayWorldWithLocalPlayer == nullptr)
		{
			FirstPlayWorldWithLocalPlayer = ContextWorld;
		}
		if (ContextWorld->GetNetMode() != NM_Standalone)
		{
			FirstNetworkedWorldWithLocalPlayer = ContextWorld;
			break;
		}
	}
	return FirstNetworkedWorldWithLocalPlayer != nullptr ? FirstNetworkedWorldWithLocalPlayer
		: FirstPlayWorldWithLocalPlayer != nullptr ? FirstPlayWorldWithLocalPlayer : FirstPlayWorld;
}

bool FindPlayerForWorld(const UWorld& World, FPlayCheckPlayer& OutPlayer)
{
	check(GEngine);
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (IsPlayContext(WorldContext) && WorldContext.World() == &World)
		{
			OutPlayer = MakePlayer(WorldContext);
			return true;
		}
	}
	return false;
}

bool ResolvePlayers(const TConstArrayView<int32> Selector, TArray<FPlayCheckPlayer>& OutPlayers, FString& OutError)
{
	OutPlayers.Reset();
	OutError.Reset();

	if (Selector.IsEmpty())
	{
		UWorld* const DefaultWorld = ResolveDefaultPlayWorld();
		if (DefaultWorld == nullptr)
		{
			UE_LOGF(LogPlayCheck, Verbose, "ResolvePlayers: no selector and no PIE or -game world is live -- no player resolved");
			return true;
		}
		FPlayCheckPlayer DefaultPlayer;
		const bool bFound = FindPlayerForWorld(*DefaultWorld, DefaultPlayer);
		check(bFound);
		OutPlayers.Add(DefaultPlayer);
		UE_LOGF(LogPlayCheck, Verbose, "ResolvePlayers: no selector -- the default player is %ls", *DescribePlayer(DefaultPlayer));
		return true;
	}

	TArray<int32> Numbers(Selector.GetData(), Selector.Num());
	Numbers.Sort();
	const int32 UniqueCount = Algo::Unique(Numbers);
	Numbers.SetNum(UniqueCount);

	const TArray<FPlayCheckPlayer> LivePlayers = ListLivePlayers();
	for (const int32 Number : Numbers)
	{
		const FPlayCheckPlayer* const LivePlayer = LivePlayers.FindByPredicate([Number](const FPlayCheckPlayer& Candidate)
		{
			return Candidate.Number == Number;
		});
		if (LivePlayer == nullptr)
		{
			OutPlayers.Reset();
			OutError = FString::Printf(TEXT("player %d is not playing -- %s"), Number, *SummarizeLivePlayers(LivePlayers));
			UE_LOGF(LogPlayCheck, Warning, "ResolvePlayers: %ls", *OutError);
			return false;
		}
		OutPlayers.Add(*LivePlayer);
	}
	return true;
}

bool ResolvePlayer(const int32 Number, FPlayCheckPlayer& OutPlayer, FString& OutError)
{
	TArray<FPlayCheckPlayer> Resolved;
	if (!ResolvePlayers(MakeArrayView(&Number, 1), Resolved, OutError))
	{
		return false;
	}
	check(Resolved.Num() == 1);
	OutPlayer = Resolved[0];
	return true;
}

UWorld* ResolveTimeDilationWorld(UWorld* const CaptureWorld)
{
	check(GEngine);
	if (CaptureWorld == nullptr || CaptureWorld->GetNetMode() != NM_Client)
	{
		return CaptureWorld;
	}
	// A server, never a client that has left the session and plays on its own.
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		UWorld* const ContextWorld = WorldContext.World();
		if (IsPlayContext(WorldContext) && (ContextWorld->GetNetMode() == NM_DedicatedServer || ContextWorld->GetNetMode() == NM_ListenServer))
		{
			return ContextWorld;
		}
	}
	return CaptureWorld;
}

TArray<UWorld*> ResolveAuthorityWorlds()
{
	TArray<UWorld*> AuthorityWorlds;
	for (const FPlayCheckPlayer& LivePlayer : ListLivePlayers())
	{
		UWorld* const PlayerWorld = LivePlayer.World.Get();
		check(PlayerWorld);
		if (LivePlayer.NetMode != NM_Client)
		{
			AuthorityWorlds.AddUnique(PlayerWorld);
		}
	}
	return AuthorityWorlds;
}

FPlayCheckPlayerRef MakePlayerRef(const FPlayCheckPlayer& Player)
{
	FPlayCheckPlayerRef PlayerRef;
	PlayerRef.Number = Player.Number;
	PlayerRef.World = WorldPackageName(Player.World.Get());
	const APlayerController* const LiveController = Player.Controller.Get();
	if (LiveController != nullptr)
	{
		PlayerRef.Controller = LiveController->GetName();
		const APawn* const Pawn = LiveController->GetPawn();
		if (Pawn != nullptr)
		{
			PlayerRef.Pawn = Pawn->GetName();
		}
	}
	return PlayerRef;
}

APawn* FindPlayerPawnInWorld(const int32 PlayerNumber, const UWorld& FilmingWorld, FString& OutError)
{
	FPlayCheckPlayer SubjectPlayer;
	if (!ResolvePlayer(PlayerNumber, SubjectPlayer, OutError))
	{
		return nullptr;
	}
	if (SubjectPlayer.Role == EPlayCheckPlayerRole::DedicatedServer)
	{
		OutError = FString::Printf(TEXT("player %d is the dedicated server and has no pawn; name a client's number instead (%s)"), PlayerNumber,
			*SummarizeLivePlayers(ListLivePlayers()));
		return nullptr;
	}
	const APlayerController* const SubjectController = SubjectPlayer.Controller.Get();
	const APlayerState* const SubjectState = SubjectController != nullptr ? SubjectController->PlayerState.Get() : nullptr;
	if (SubjectState == nullptr)
	{
		OutError = FString::Printf(TEXT("player %d has no player state yet, so its pawn cannot be told from any other"), PlayerNumber);
		return nullptr;
	}
	const int32 PlayerId = SubjectState->GetPlayerId();

	FPlayCheckPlayer FilmingPlayer;
	const bool bFilmingWorldIsPlayer = FindPlayerForWorld(FilmingWorld, FilmingPlayer);
	const FString FilmingName = bFilmingWorldIsPlayer ? FString::Printf(TEXT("player %d's world"), FilmingPlayer.Number) : FilmingWorld.GetName();
	for (TActorIterator<APawn> Iterator(&FilmingWorld); Iterator; ++Iterator)
	{
		const APlayerState* const CandidateState = Iterator->GetPlayerState();
		if (CandidateState != nullptr && !CandidateState->IsABot() && CandidateState->GetPlayerId() == PlayerId)
		{
			UE_LOGF(LogPlayCheck, Verbose, "FindPlayerPawnInWorld: player %d (player id %d) is %ls in %ls", PlayerNumber, PlayerId, *Iterator->GetName(), *FilmingName);
			return *Iterator;
		}
	}
	const APawn* const OwnPawn = SubjectController->GetPawn();
	if (OwnPawn == nullptr)
	{
		OutError = FString::Printf(TEXT("player %d possesses no pawn right now"), PlayerNumber);
	}
	else if (OwnPawn->GetWorld() == &FilmingWorld)
	{
		OutError = FString::Printf(TEXT("player %d's pawn %s has no player state yet, so it cannot be told from any other"), PlayerNumber, *OwnPawn->GetName());
	}
	else
	{
		OutError = FString::Printf(TEXT("player %d's pawn (%s in its own world, player id %d) is not in %s yet%s; player %d's own world always holds it"),
			PlayerNumber, *OwnPawn->GetName(), PlayerId, *FilmingName,
			FilmingWorld.GetNetMode() == NM_Client ? TEXT(", or is too far from that client to be network-relevant to it") : TEXT(""), PlayerNumber);
	}
	UE_LOGF(LogPlayCheck, Verbose, "FindPlayerPawnInWorld: %ls", *OutError);
	return nullptr;
}

int32 FindPlayerNumberForPawn(const APawn& Pawn)
{
	// A bot's player state never went through a login, so its player id can repeat an unregistered player's.
	const APlayerState* const PawnState = Pawn.GetPlayerState();
	if (PawnState == nullptr || PawnState->IsABot())
	{
		return INDEX_NONE;
	}
	for (const FPlayCheckPlayer& LivePlayer : ListLivePlayers())
	{
		const APlayerController* const LiveController = LivePlayer.Controller.Get();
		const APlayerState* const LiveState = LiveController != nullptr ? LiveController->PlayerState.Get() : nullptr;
		if (LiveState != nullptr && LiveState->GetPlayerId() == PawnState->GetPlayerId())
		{
			return LivePlayer.Number;
		}
	}
	return INDEX_NONE;
}

FString DescribePlayer(const FPlayCheckPlayer& Player)
{
	const FPlayCheckPlayerRef PlayerRef = MakePlayerRef(Player);
	const UGameViewportClient* const LiveViewportClient = Player.ViewportClient.Get();
	const FString ViewportText = Player.HasViewport()
		? FString::Printf(TEXT("viewport %dx%d%s"), LiveViewportClient->Viewport->GetSizeXY().X, LiveViewportClient->Viewport->GetSizeXY().Y,
			Player.bWindowIsMainEditorWindow ? TEXT(" in the level editor") : TEXT(""))
		: FString(TEXT("no viewport"));
	return FString::Printf(TEXT("player %d (%s, %s, controller %s, pawn %s, %s)"),
		Player.Number, DescribeRole(Player.Role),
		PlayerRef.World.IsEmpty() ? TEXT("no world") : *PlayerRef.World,
		PlayerRef.Controller.IsEmpty() ? TEXT("none") : *PlayerRef.Controller,
		PlayerRef.Pawn.IsEmpty() ? TEXT("none") : *PlayerRef.Pawn,
		*ViewportText);
}

FPlayCheckPlayerInfo DescribePlayerInfo(const FPlayCheckPlayer& Player)
{
	const FPlayCheckPlayerRef PlayerRef = MakePlayerRef(Player);

	FPlayCheckPlayerInfo Info;
	Info.Number = Player.Number;
	Info.Role = Player.Role;
	Info.NetMode = GetNetModeName(Player.NetMode);
	Info.bHasViewport = Player.HasViewport();
	Info.RenderMode = Player.RenderMode;
	Info.bWindowIsMainEditorWindow = Player.bWindowIsMainEditorWindow;
	Info.World = PlayerRef.World;
	Info.Pawn = PlayerRef.Pawn;

	const TSharedPtr<SWindow> PlayerWindow = Player.Window.Pin();
	if (PlayerWindow.IsValid())
	{
		const FVector2f Position = PlayerWindow->GetPositionInScreen();
		const FVector2f Size = PlayerWindow->GetSizeInScreen();
		Info.WindowPosition = FIntPoint(FMath::RoundToInt(Position.X), FMath::RoundToInt(Position.Y));
		Info.WindowSize = FIntPoint(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y));
		Info.bWindowMinimized = PlayerWindow->IsWindowMinimized();
	}

	const UGameViewportClient* const LiveViewportClient = Player.ViewportClient.Get();
	Info.bWorldRenderingDisabled = LiveViewportClient != nullptr && LiveViewportClient->bDisableWorldRendering;
	if (LiveViewportClient != nullptr)
	{
		Info.RenderFraction = Player.RenderMode == EPlayCheckRenderMode::Full ? 1.0f : FPlayCheckModule::GetRenderModes().GetLastSecondaryFraction(*LiveViewportClient);
		if (Info.bHasViewport)
		{
			Info.ViewportSize = LiveViewportClient->Viewport->GetSizeXY();
			Info.ShowFlags.bLumenGlobalIllumination = LiveViewportClient->EngineShowFlags.As<FLightingShowFlags>().LumenGlobalIllumination != 0;
			Info.ShowFlags.bLumenReflections = LiveViewportClient->EngineShowFlags.As<FLightingShowFlags>().LumenReflections != 0;
			Info.ShowFlags.bVirtualShadowMapPersistentData = LiveViewportClient->EngineShowFlags.As<FLightingShowFlags>().VirtualShadowMapPersistentData != 0;
		}
	}

	const APlayerController* const LiveController = Player.Controller.Get();
	Info.bHasLocalController = LiveController != nullptr && LiveController->IsLocalController();

	const UWorld* const DefaultWorld = ResolveDefaultPlayWorld();
	Info.bIsDefault = DefaultWorld != nullptr && DefaultWorld == Player.World.Get();
	return Info;
}

FString DescribeLivePlayers()
{
	const TArray<FPlayCheckPlayer> LivePlayers = ListLivePlayers();
	if (LivePlayers.IsEmpty())
	{
		return TEXT("no PIE or -game player is live");
	}
	TArray<FString> Lines;
	for (const FPlayCheckPlayer& LivePlayer : LivePlayers)
	{
		const FPlayCheckPlayerInfo Info = DescribePlayerInfo(LivePlayer);
		const FString WindowText = Info.WindowSize == FIntPoint::ZeroValue
			? FString(TEXT("none"))
			: FString::Printf(TEXT("%dx%d at %d,%d%s%s"), Info.WindowSize.X, Info.WindowSize.Y, Info.WindowPosition.X, Info.WindowPosition.Y,
				Info.bWindowIsMainEditorWindow ? TEXT(" (the main editor window)") : TEXT(""),
				Info.bWindowMinimized ? TEXT(" (minimized)") : TEXT(""));
		const FString ViewportText = Info.bHasViewport ? FString::Printf(TEXT("%dx%d"), Info.ViewportSize.X, Info.ViewportSize.Y) : FString(TEXT("no"));
		Lines.Add(FString::Printf(TEXT("player %d: role=%s net_mode=%s viewport=%s render_mode=%s render_fraction=%.3f show_flags=lumen_gi:%d,lumen_reflections:%d,vsm_persistent:%d world_rendering=%s window=%s world=%s pawn=%s local_controller=%s%s"),
			Info.Number, GetPlayerRoleName(Info.Role), *Info.NetMode,
			*ViewportText,
			GetRenderModeName(Info.RenderMode), Info.RenderFraction,
			Info.ShowFlags.bLumenGlobalIllumination ? 1 : 0, Info.ShowFlags.bLumenReflections ? 1 : 0, Info.ShowFlags.bVirtualShadowMapPersistentData ? 1 : 0,
			Info.bWorldRenderingDisabled ? TEXT("off") : TEXT("on"),
			*WindowText,
			Info.World.IsEmpty() ? TEXT("none") : *Info.World,
			Info.Pawn.IsEmpty() ? TEXT("none") : *Info.Pawn,
			Info.bHasLocalController ? TEXT("yes") : TEXT("no"),
			Info.bIsDefault ? TEXT(" (default: an empty selector picks this player)") : TEXT("")));
	}
	return FString::Join(Lines, TEXT("\n"));
}

bool SetRenderMode(const TConstArrayView<int32> Selector, const EPlayCheckRenderMode Mode, TArray<FPlayCheckPlayer>& OutPlayers, FString& OutError)
{
	OutPlayers.Reset();
	TArray<FPlayCheckPlayer> Players;
	if (!ResolvePlayers(Selector, Players, OutError))
	{
		return false;
	}
	if (Players.IsEmpty())
	{
		OutError = TEXT("nothing is playing -- start Play In Editor or a -game session first");
		return false;
	}
	for (const FPlayCheckPlayer& Player : Players)
	{
		if (!Player.HasViewport())
		{
			OutError = Player.Role == EPlayCheckPlayerRole::DedicatedServer
				? FString::Printf(TEXT("player %d is the dedicated server and has no viewport, so it has no render mode to set -- nothing was switched"), Player.Number)
				: FString::Printf(TEXT("player %d has no viewport, so it has no render mode to set (%s) -- nothing was switched"), Player.Number, *DescribePlayer(Player));
			UE_LOGF(LogPlayCheck, Warning, "SetRenderMode: %ls", *OutError);
			return false;
		}
	}
	FPlayCheckRenderModes& RenderModes = FPlayCheckModule::GetRenderModes();
	for (const FPlayCheckPlayer& Player : Players)
	{
		const bool bSwitched = RenderModes.SetMode(Player, Mode, OutError);
		check(bSwitched);
		OutPlayers.Add(Player);
	}
	return true;
}

const TCHAR* GetPlayerRoleName(const EPlayCheckPlayerRole Role)
{
	switch (Role)
	{
	case EPlayCheckPlayerRole::DedicatedServer: return TEXT("DedicatedServer");
	case EPlayCheckPlayerRole::ListenHost:      return TEXT("ListenHost");
	case EPlayCheckPlayerRole::Client:          return TEXT("Client");
	case EPlayCheckPlayerRole::Standalone:      return TEXT("Standalone");
	}
	checkNoEntry();
	return TEXT("Unknown");
}

const TCHAR* GetRenderModeName(const EPlayCheckRenderMode RenderMode)
{
	switch (RenderMode)
	{
	case EPlayCheckRenderMode::Full:     return TEXT("Full");
	case EPlayCheckRenderMode::Light:    return TEXT("Light");
	case EPlayCheckRenderMode::Headless: return TEXT("Headless");
	}
	checkNoEntry();
	return TEXT("Unknown");
}
}
