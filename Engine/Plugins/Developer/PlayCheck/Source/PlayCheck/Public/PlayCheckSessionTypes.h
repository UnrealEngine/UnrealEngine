// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "PlayCheckPlayers.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "PlayCheckSessionTypes.generated.h"

#define UE_API PLAYCHECK_API

class AGameModeBase;

/** How a session StartSession opens is networked. Every mode runs every instance in the editor's own process. */
UENUM(BlueprintType)
enum class EPlayCheckSessionNetMode : uint8
{
	/** A dedicated server (player 0, no window) and NumClients clients. */
	PlayAsClient,
	/** A listen server whose host plays (player 0) and NumClients - 1 clients. */
	ListenServer,
	/** NumClients unconnected instances, each its own authority. */
	Standalone
};

/** A window's place on the desktop, in desktop pixels. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckWindowRect
{
	GENERATED_BODY()

	/** The left edge of the window, title bar and border included, in desktop pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 X = 0;

	/** The top edge of the window, title bar included, in desktop pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Y = 0;

	/** The width of the window's client area: the viewport's on-screen pixel width, which a bShowUI capture films at (other captures film at their Resolution). 1..16384. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Width = 0;

	/** The height of the window's client area: the viewport's on-screen pixel height, which a bShowUI capture films at (other captures film at their Resolution). 1..16384. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Height = 0;
};

/** How one client of a session starts: applied when its window is created, before its first frame. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckSessionClient
{
	GENERATED_BODY()

	/** The player this applies to, by the number its PIE window title shows ("Client 2" is 2, the listen host 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Player = INDEX_NONE;

	/** The render mode the client starts in. Headless never renders a world frame and its window starts minimized. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	EPlayCheckRenderMode RenderMode = EPlayCheckRenderMode::Full;

	/** Where the client's floating window opens; unset leaves the engine's own placement. Not applied to a client in a level editor viewport, whose window belongs to the editor. */
	UPROPERTY(EditAnywhere, Category = "PlayCheck|Session")
	TOptional<FPlayCheckWindowRect> Window;
};

/** Everything one StartSession call sets up. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckSessionOptions
{
	GENERATED_BODY()

	/** The editor's "Number of Players": clients besides the dedicated server for PlayAsClient, players including the host for ListenServer, instances for Standalone. 1..10. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 NumClients = 2;

	/** How the session is networked. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	EPlayCheckSessionNetMode NetMode = EPlayCheckSessionNetMode::PlayAsClient;

	/** The game mode the session plays: unset keeps the map's own; set, it replaces the map's World Settings game mode for the server, the listen host or each Standalone instance (clients spawn none) until the first travel, though a ?game= URL option or the game instance can still replace it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	TSubclassOf<AGameModeBase> GameMode;

	/** True plays the first client in the active level editor viewport; false (the default) opens every client in its own floating window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	bool bFirstClientInLevelViewport = false;

	/** Per-client setups, at most one per player number. A client without one renders Full with the engine's placement. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	TArray<FPlayCheckSessionClient> Clients;

	/** Seconds waited after every expected client has a world, a viewport and a local controller, before the session counts as started. Less than TimeoutSeconds, which the warmup runs inside. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	float WarmupSeconds = 2.0f;

	/** Seconds from the request until StartSession gives up, naming how many clients were ready; the warmup counts toward it. A session that started is left running. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	float TimeoutSeconds = 120.0f;

	/** Who the session is for: a short name that other agents sharing this editor will see, such as your task's. GetSessionStatus and every refusal name it, and StopSession then refuses a caller that does not pass the same Owner unless it sets bForce. Empty starts an unowned session that any caller may stop, which GetSessionStatus lists under a generated name. At most 128 characters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	FString Owner;
};

/** Everything one AddClient call sets up. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckAddClientOptions
{
	GENERATED_BODY()

	/** The render mode the new client starts in. Headless never renders a world frame and its window starts minimized. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	EPlayCheckRenderMode RenderMode = EPlayCheckRenderMode::Full;

	/** Where the new client's floating window opens; unset leaves the engine's own placement. */
	UPROPERTY(EditAnywhere, Category = "PlayCheck|Session")
	TOptional<FPlayCheckWindowRect> Window;

	/** Seconds waited after the new client has a world, a viewport and a local controller, before it counts as joined. Less than TimeoutSeconds, which the warmup runs inside. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	float WarmupSeconds = 2.0f;

	/** Seconds from the request until AddClient gives up, naming the player number it waited for; the warmup counts toward it. A client that was created is left in the session. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	float TimeoutSeconds = 120.0f;
};

/** Everything one RemoveClient call sets up. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckRemoveClientOptions
{
	GENERATED_BODY()

	/** The client to take out, by its PIE window title number as ListPlayers reports it. Never the dedicated server or the listen host. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Player = INDEX_NONE;

	/** Seconds from the request until RemoveClient gives up, naming whether the server had logged the client out and whether the client had left. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	float TimeoutSeconds = 30.0f;
};

/** What a started session holds, or a session AddClient added a client to or RemoveClient took one out of. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckSessionResult
{
	GENERATED_BODY()

	/** Every live player as ListPlayers reports it, ascending by number. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	TArray<FPlayCheckPlayerInfo> Players;

	/** The player numbers of setups not fully applied: no client had that number, or its window rect was for a client in a level editor viewport. From AddClient, the new client's number or nothing. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	TArray<int32> UnappliedClientSetups;

	/** The number of the client AddClient added, as its PIE window title shows it; INDEX_NONE otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	int32 AddedPlayer = INDEX_NONE;

	/** The number of the client RemoveClient took out, which Players still lists as a Standalone player of its own; INDEX_NONE otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	int32 RemovedPlayer = INDEX_NONE;

	/** From StartSession, the session's owner: its Owner, or the generated name of an unowned session. Empty otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FString Owner;
};

/** Where the editor's play session is. */
UENUM(BlueprintType)
enum class EPlayCheckSessionState : uint8
{
	/** Nothing plays and nothing is requested. */
	None,
	/** A play request is queued and has no play world yet: the editor's Play button's, another tool's, or one a StartSession gave up waiting for. */
	Queued,
	/** A StartSession is waiting for its clients, their warmup and the lighting settle. */
	Starting,
	/** A play session runs. */
	Running,
	/** A StopSession is waiting for the session to shut down. */
	Stopping
};

/** Who holds the editor's play session, and where it is. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckSessionStatus
{
	GENERATED_BODY()

	/** Where the session is. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	EPlayCheckSessionState State = EPlayCheckSessionState::None;

	/** Whether StartSession started it, or is starting it. False for a session from the editor's Play button or another tool, which has no owner. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	bool bStartedBySession = false;

	/** The Owner its StartSession named, or the generated name of an unowned session; empty when StartSession did not start it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FString Owner;

	/** Whether its StartSession named Owner: only then does StopSession refuse another caller without bForce. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	bool bOwnerNamed = false;

	/** When StartSession was called for it, in UTC (ISO 8601); empty when StartSession did not start it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FString StartedUtc;

	/** Seconds since StartSession was called for it; 0 when StartSession did not start it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	double SecondsSinceStart = 0.0;

	/** Whether anything is playing, as ListPlayers reports it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	bool bHasPlayWorld = false;

	/** Every live player as ListPlayers reports it, ascending by number. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	TArray<FPlayCheckPlayerInfo> Players;
};

/** One window change for ArrangeWindows. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckWindowPlacement
{
	GENERATED_BODY()

	/** The player whose window this is, by its PIE window title number. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	int32 Player = INDEX_NONE;

	/** The window's new place and client size; unset leaves it where it is. */
	UPROPERTY(EditAnywhere, Category = "PlayCheck|Session")
	TOptional<FPlayCheckWindowRect> Rect;

	/** Minimize the window. Its client keeps running; a minimized window draws nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	bool bMinimize = false;

	/** Restore a minimized window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck|Session")
	bool bRestore = false;
};

/** One monitor of the desktop, in desktop pixels. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckMonitor
{
	GENERATED_BODY()

	/** The monitor's friendly name, or its system name when it has none. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FString Name;

	/** The system's identifier for the monitor. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FString Id;

	/** The top-left corner of the whole display. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FIntPoint DisplayPosition = FIntPoint::ZeroValue;

	/** The size of the whole display. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FIntPoint DisplaySize = FIntPoint::ZeroValue;

	/** The top-left corner of the work area: the display without the taskbar and docked bars. Place windows inside it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FIntPoint WorkAreaPosition = FIntPoint::ZeroValue;

	/** The size of the work area. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	FIntPoint WorkAreaSize = FIntPoint::ZeroValue;

	/** The DPI scale at the work area's centre (1 is 96 DPI). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	float DpiScale = 1.0f;

	/** True for the primary monitor. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	bool bPrimary = false;
};

/** The desktop windows can be placed on. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckDesktop
{
	GENERATED_BODY()

	/** Every monitor. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	TArray<FPlayCheckMonitor> Monitors;

	/** The index in Monitors of the monitor the editor's main window is on; INDEX_NONE when it can't be told. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Session")
	int32 EditorMonitor = INDEX_NONE;
};

// Session control (PlayCheckSessionControl.h, private to this module): starting and stopping a play session with every
// client's net mode, render mode and window set up, adding a late-joining client, taking a client out, and placing client
// windows live. Starting, stopping, adding, removing and arranging need the editor and refuse in -game, saying so.
namespace UE::PlayCheck
{
	// Starts a Play In Editor session as Options describes, in the editor's own process. OnDone runs on the game thread
	// once every expected client has a world, a viewport and a local controller and the warmup has passed, with the
	// players; or with an error: a session already running or queued, invalid options, a timeout naming how many clients
	// were ready, or a session that is not the one asked for -- a net mode or client count the game forced, or roles that
	// don't match the requested net mode (the session is then ended first).
	UE_API void StartSession(const FPlayCheckSessionOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone);

	// Adds a late-joining client to the running Play In Editor session, as the editor's Add Client button does, with
	// Options' render mode and window rect applied as its window is created. OnDone runs on the game thread once the client
	// has a world, a viewport and a local controller, the warmup has passed and it plays as a client, with every player and
	// the new client's number; or with an error: no single-process Play As Client or Listen Server session running, a
	// StartSession, StopSession or AddClient still pending, a capture filming, invalid options, a client that joined as
	// something else, or a timeout naming the player number it waited for.
	UE_API void AddClient(const FPlayCheckAddClientOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone);

	// Takes one client out of the running Play In Editor session, as a player leaving does, while the server and every other
	// client play on: its drives are cancelled, then it disconnects. OnDone runs on the game thread once the server has logged
	// it out and the client plays on its own in the game's default map, with every player and the removed client's number;
	// or with an error: no single-process Play As Client or Listen Server session running, another session request pending,
	// a player that is not a connected client (the listen host, the dedicated server, one that has left or is still joining
	// or travelling), the server travelling, invalid options, or a timeout naming what it waited for.
	UE_API void RemoveClient(const FPlayCheckRemoveClientOptions& Options, TFunction<void(const FPlayCheckSessionResult& Result, const FString& Error)> OnDone);

	// Ends the running play session for Owner; OnDone runs once it has shut down, with an empty error, or with the reason it
	// could not. A session whose StartSession named an owner other than Owner (compared ignoring case) is refused, naming that
	// owner and when it started, unless bForce.
	UE_API void StopSession(const FString& Owner, bool bForce, TFunction<void(const FString& Error)> OnDone);

	// StopSession for a caller that names no owner and does not force: it ends any session but one whose StartSession named
	// an owner.
	UE_API void StopSession(TFunction<void(const FString& Error)> OnDone);

	// Who holds the editor's play session and where it is, with every live player. Outside the editor only the players and
	// whether they play are known.
	UE_API FPlayCheckSessionStatus GetSessionStatus();

	// Every monitor's display rect, work area and DPI scale, and which one the editor is on. False with the reason in OutError
	// in a process that has not started Slate (one with no UI).
	UE_API bool DescribeDesktop(FPlayCheckDesktop& OutDesktop, FString& OutError);

	// Moves, resizes, minimizes or restores client windows live. Every placement is checked first and nothing changes when
	// any is refused: a player not playing, the dedicated server (no window), a client in a level editor viewport, docked
	// or floating (its window belongs to the editor), or an invalid rect. False with the reason in OutError.
	UE_API bool ArrangeWindows(TConstArrayView<FPlayCheckWindowPlacement> Placements, FString& OutError);
}

#undef UE_API
