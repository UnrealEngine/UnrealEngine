// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "PlayCheckPlayers.generated.h"

#define UE_API PLAYCHECK_API

class APawn;
class APlayerController;
class SWindow;
class UGameInstance;
class UGameViewportClient;
class ULocalPlayer;
class UWorld;

// What a player is in its session, from its world's net mode. A dedicated server has no viewport and
// can be neither filmed nor driven; a listen host is the server and a local player at once.
UENUM(BlueprintType)
enum class EPlayCheckPlayerRole : uint8
{
	DedicatedServer,
	ListenHost,
	Client,
	Standalone
};

// How much of its world a player's window renders. Every player is Full until a render mode is applied
// to it; Light and Headless are set by the render-mode controller (SetRenderMode, playcheck.render).
UENUM(BlueprintType)
enum class EPlayCheckRenderMode : uint8
{
	// Renders as it always has.
	Full,
	// Lumen GI, Lumen reflections and virtual-shadow-map caching off, resolution capped by playcheck.LightMaxRenderWidth.
	Light,
	// World rendering off and view states released; HUD and UMG still draw, simulation and input are unchanged.
	Headless
};

// One live player, resolved from its world context at the moment it was asked for. A player is named by
// the number in its PIE window title -- FWorldContext::PIEInstance, so "Client 2" is 2 and the dedicated
// server or listen host is 0 -- and that number is an identity, never an index: a play session with
// several servers leaves gaps in it. Everything below is weak because the record outlives no session, but may be
// held across a tick in which the session ends.
struct FPlayCheckPlayer
{
	// FWorldContext::PIEInstance; 0 in -game, where PIEInstance is INDEX_NONE.
	int32 Number = INDEX_NONE;
	EPlayCheckPlayerRole Role = EPlayCheckPlayerRole::Standalone;
	ENetMode NetMode = NM_Standalone;
	FName WorldContextHandle;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UGameInstance> GameInstance;
	TWeakObjectPtr<ULocalPlayer> LocalPlayer;
	// The controller whose view the player's window shows (UE::PlayCheckScene::FindViewingPlayerController):
	// never a remote client's controller in a server's world.
	TWeakObjectPtr<APlayerController> Controller;
	// The world context's own viewport client. Null for a dedicated server, which draws nowhere.
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	// The window the viewport is in. For a client in a level editor viewport this is an editor window (the
	// main one, or a floating window holding that viewport), which a window operation must never move, resize
	// or minimize: window operations act on the client's own floating PIE window instead.
	TWeakPtr<SWindow> Window;
	bool bWindowIsMainEditorWindow = false;
	EPlayCheckRenderMode RenderMode = EPlayCheckRenderMode::Full;

	// True when the player has a live viewport a frame can be grabbed from.
	UE_API bool HasViewport() const;
};

// A player as a result or a manifest names it: what was acted on, readable after the session has gone.
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckPlayerRef
{
	GENERATED_BODY()

	// The number in the player's PIE window title (0 is the server or listen host, and the only player in
	// -game); INDEX_NONE when no player was resolved.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	int32 Number = INDEX_NONE;

	// The player's world package, whose name carries its number: /Game/Maps/UEDPIE_2_<Map> is player 2's. The
	// same form manifest.json's time_dilation and slowed_worlds name worlds in.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString World;

	// The controller whose view the player's window shows; empty for a dedicated server.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString Controller;

	// The pawn that controller possesses; empty when it possesses none.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString Pawn;
};

// The three show flags Light turns off, as one client's own UGameViewportClient::EngineShowFlags hold them. EngineShowFlags
// is not reflected, so this is how a caller sees what a client actually renders with.
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckRenderShowFlags
{
	GENERATED_BODY()

	// The LumenGlobalIllumination show flag: Lumen's diffuse global illumination.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bLumenGlobalIllumination = false;

	// The LumenReflections show flag: Lumen's reflections.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bLumenReflections = false;

	// The VirtualShadowMapPersistentData show flag: virtual shadow map pages cached across frames.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bVirtualShadowMapPersistentData = false;
};

// Everything ListPlayers and playcheck.players report about one live player, read at the moment it was asked
// for. Facts only: it names the player a selector would take, and nothing remembers which one was chosen.
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckPlayerInfo
{
	GENERATED_BODY()

	// The number in the player's PIE window title, the number every selector takes. An identity, never an
	// index: numbers can have gaps.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	int32 Number = INDEX_NONE;

	// What the player is in its session, from its world's net mode.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	EPlayCheckPlayerRole Role = EPlayCheckPlayerRole::Standalone;

	// The world's net mode: "DedicatedServer", "ListenServer", "Client" or "Standalone".
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString NetMode;

	// True when the player has a live viewport a frame can be grabbed from; false for a dedicated server.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bHasViewport = false;

	// The size of the player's viewport in pixels: its on-screen size, which a bShowUI capture films it at (other captures
	// film at their Resolution, and while one holds it this reports that size). For a client in its own floating window, a
	// StartSession or ArrangeWindows window rect's Width and Height set it. Zero with no viewport.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FIntPoint ViewportSize = FIntPoint::ZeroValue;

	// How much of its world the player's window renders.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	EPlayCheckRenderMode RenderMode = EPlayCheckRenderMode::Full;

	// The fraction of its window's width the player renders at before upscaling: 1 for a Full player, under 1 for a
	// Light player whose render width is capped.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	float RenderFraction = 1.0f;

	// The Light show flags as the player's own viewport client holds them now; all false with no viewport.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FPlayCheckRenderShowFlags ShowFlags;

	// The top-left corner of the player's window on the desktop, in screen pixels; zero with no window.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FIntPoint WindowPosition = FIntPoint::ZeroValue;

	// The size of the player's whole window in screen pixels, title bar and border included; zero with no window.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FIntPoint WindowSize = FIntPoint::ZeroValue;

	// True for the client playing in the level editor's viewport: its window is the whole editor.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bWindowIsMainEditorWindow = false;

	// True when the player's window is minimized.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bWindowMinimized = false;

	// The viewport client's bDisableWorldRendering as it stands this frame: a loading screen or a render mode
	// can switch the world off while the window keeps drawing its UI.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bWorldRenderingDisabled = false;

	// The player's world package, as player references and manifest.json name worlds.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString World;

	// The pawn the player's viewing controller possesses; empty when none.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	FString Pawn;

	// True when the player's world has a local player controller to view from and drive.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bHasLocalController = false;

	// True for the player an empty selector picks, the one every call without a selector acts on.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Players")
	bool bIsDefault = false;
};

// The one player resolver every PlayCheck subsystem goes through: capture, camera, drive and the
// console commands name players by number and get them back from here, never from GEngine->GameViewport,
// GWorld or GEditor->PlayWorld, which between frames hold whichever PIE instance the editor ticked or drew
// last. It keeps no state of its own: every call resolves the players it names against the live world contexts.
namespace UE::PlayCheck
{
	// Resolves a selector of player numbers to live players, deduplicated and ascending by number. An empty
	// selector resolves to the default player (ResolveDefaultPlayWorld's), or to no player at all when no
	// play world is live. False, with an error naming every live player and its role, when the selector
	// names a number no live player has; OutPlayers is then empty.
	UE_API bool ResolvePlayers(TConstArrayView<int32> Selector, TArray<FPlayCheckPlayer>& OutPlayers, FString& OutError);

	// ResolvePlayers for one number.
	UE_API bool ResolvePlayer(int32 Number, FPlayCheckPlayer& OutPlayer, FString& OutError);

	// The default player's world, the one every call without a selector acts on: the first PIE or Game
	// context whose game instance has a local player controller -- Client 1 in Play As Client, the host's
	// own player as a listen server -- else the first PIE or Game world at all. A networked world comes before
	// a Standalone one, so a client that has left the session (RemoveClient) is not the default while another
	// plays on. Null when none is live.
	UE_API UWorld* ResolveDefaultPlayWorld();

	// The live player whose world this is. False for a world no PIE or Game context owns.
	UE_API bool FindPlayerForWorld(const UWorld& World, FPlayCheckPlayer& OutPlayer);

	// Every PIE or Game context that has a world, as a player, ascending by number.
	UE_API TArray<FPlayCheckPlayer> ListLivePlayers();

	// The world whose time dilation governs CaptureWorld. AWorldSettings::TimeDilation is replicated, so on
	// a network client the value that governs the simulation is the in-process server's: a client
	// redirects to the first dedicated-server or listen-host play world, never a client that has left and plays
	// on its own. A standalone or server world is its own authority, and a client with no server in this process
	// is left as itself.
	UE_API UWorld* ResolveTimeDilationWorld(UWorld* CaptureWorld);

	// Every distinct authority world in the session -- each dedicated server, listen host and standalone
	// world -- ascending by player number. A Dilation capture slows all of them, so every client in the
	// process films at one speed.
	UE_API TArray<UWorld*> ResolveAuthorityWorlds();

	// The player as a result or a manifest names it.
	UE_API FPlayCheckPlayerRef MakePlayerRef(const FPlayCheckPlayer& Player);

	// Player PlayerNumber's pawn as FilmingWorld holds it: its own pawn in its own world, the copy replicated
	// to every other client's world. Matched by APlayerState::GetPlayerId(), which is replicated and unique per
	// player, so a bot of the same pawn class never matches. Null, with the reason, for the dedicated server,
	// a player with no player state yet or no pawn, or a pawn not (yet) in that world.
	UE_API APawn* FindPlayerPawnInWorld(int32 PlayerNumber, const UWorld& FilmingWorld, FString& OutError);

	// The live player whose pawn this is, in whichever world holds this copy of it: FindPlayerPawnInWorld's match
	// the other way round. INDEX_NONE for a pawn no player possesses (a bot, an empty vehicle).
	UE_API int32 FindPlayerNumberForPawn(const APawn& Pawn);

	// "player 2 (client, /Game/Maps/UEDPIE_2_<Map>, controller ..., pawn ..., viewport 1280x720)", for log lines.
	UE_API FString DescribePlayer(const FPlayCheckPlayer& Player);

	// The facts ListPlayers reports about one player, read from its live world and window now.
	UE_API FPlayCheckPlayerInfo DescribePlayerInfo(const FPlayCheckPlayer& Player);

	// Every live player's DescribePlayerInfo facts, one line per player ascending by number, for logs and
	// errors; a single line saying so when nothing is playing.
	UE_API FString DescribeLivePlayers();

	// Switches every player Selector names (the default player when empty) to Mode. Every player is checked first and
	// nothing switches when any is refused: a number not playing, or a player with no viewport (the dedicated
	// server). False with the reason in OutError; OutPlayers holds the players switched.
	UE_API bool SetRenderMode(TConstArrayView<int32> Selector, EPlayCheckRenderMode Mode, TArray<FPlayCheckPlayer>& OutPlayers, FString& OutError);

	// The role and render mode as manifest.json spells them: the enumerator's own name.
	UE_API const TCHAR* GetPlayerRoleName(EPlayCheckPlayerRole Role);
	UE_API const TCHAR* GetRenderModeName(EPlayCheckRenderMode RenderMode);
}

#undef UE_API
