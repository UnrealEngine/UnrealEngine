// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckSessionTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "PlayCheckSessionToolset.generated.h"

/** Every live player of the play session, and the one a call without a player selector acts on. */
USTRUCT(BlueprintType)
struct FPlayCheckPlayerList
{
	GENERATED_BODY()

	/** Whether anything is playing. False with an empty list when Play In Editor is not running. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bHasPlayWorld = false;

	/** Every live player, ascending by number: the dedicated server too, which has no viewport and can be neither filmed nor driven. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckPlayerInfo> Players;

	/** The number of the player an empty selector picks, INDEX_NONE when nothing is playing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 DefaultPlayer = INDEX_NONE;
};

class UAsyncFunctionResultVoid;

/** What StartSession, AddClient and RemoveClient return: the session's players. */
UCLASS(BlueprintType)
class UPlayCheckSessionAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckSessionResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckSessionResult(InValue), Value);
	}

	/** The started session, or the session a client was added to. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSessionResult Value;
};

/**
 * Starts, stops and lays out Play In Editor sessions for PlayCheck, multiplayer included, adds late-joining clients and
 * takes clients out as players leaving do: net mode, client count, each client's window size (the on-screen size, which a
 * bShowUI capture films; others film at its Resolution) and render mode (Light or Headless to save video memory). Lists
 * players by their PIE window title number ("Client 2" is 2; 0 is the server or listen host), the number PlayCheck
 * tools take; none means the first client (the host in a Listen Server session). Reports who holds the session, for agents
 * sharing one editor. Starting, stopping, adding and removing clients and arranging need the editor.
 */
UCLASS(MinimalAPI)
class UPlayCheckSessionToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Reports every live player: its number, role, net mode, whether it has a viewport and the viewport's size
	 * (the on-screen size a bShowUI capture films; while a capture holds a Resolution, that size), its render mode, its
	 * window's position and whole size, its world and pawn, whether it has a local controller, and which player an empty selector picks. Starts and changes nothing.
	 * @return Whether anything is playing, the players ascending by number, and the default player's number.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckPlayerList ListPlayers();

	/**
	 * Switches players' render modes live, so many clients can run without exhausting video memory. Full renders as
	 * always. Light turns off Lumen and virtual-shadow-map caching for that client and caps its render width (1280 by
	 * default), upscaled to the window: much cheaper and still filmable. Headless stops drawing the world but keeps
	 * simulating, animating and taking input like a rendered client; it cannot be filmed until switched back. Every
	 * setting is handed back when play ends; ListPlayers reports each player's mode.
	 * @param Mode Full, Light or Headless.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. Every one is checked before any switches; the dedicated server has no viewport and is refused.
	 * @return True once every named player is switched.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool SetRenderMode(EPlayCheckRenderMode Mode, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Starts a Play In Editor session in one call, every client set up before its first frame (editor only): the net mode
	 * (PlayAsClient: a dedicated server and NumClients clients; ListenServer: a playing host and NumClients - 1 clients;
	 * Standalone: NumClients unconnected instances), the client count, an optional GameMode class replacing the map's own
	 * until the first travel, and per client its render mode and window rect, whose
	 * Width and Height are the viewport's on-screen size (DescribeDesktop gives the monitors). A capture films that size only
	 * with bShowUI on; otherwise it films at its Resolution setting (1920x1080 by default) whatever the window's size. Clients
	 * without a setup render Full with the engine's placement. Completes once every client has a
	 * world, a viewport and a local controller, WarmupSeconds have passed and Lumen lighting has been settled (a few frames);
	 * a project may need its own readiness wait after
	 * that (a pawn spawned). Fails once TimeoutSeconds have passed, warmup included. Refused while a play session runs or is
	 * queued. When the game forces another net mode or client count, the session is ended at once and the call fails naming
	 * both. A plugin that refuses play (unresolved Verse script errors, for one) fails it, and the error quotes the editor's
	 * play warnings (the plugin's reason, when it gives one) and the errors logged meanwhile: fix those and start again, as
	 * a tool call cannot answer the editor's prompt to continue. The user's own play settings are untouched, and saved
	 * window positions are put back when the session ends. Agents sharing an editor share its one session: name yourself
	 * with Owner, and the refusal another caller gets names you and when you started, and StopSession from them is refused
	 * unless they force it. Refused while a session runs, naming its owner when StartSession started it.
	 * @param Options The client count, net mode, game mode, per-client setups, warmup, timeout and owner.
	 * @return The players as ListPlayers reports them, the numbers of setups not fully applied (no such client, or a rect for a client in a level editor viewport), and the session's Owner (a generated name when none was given).
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UPlayCheckSessionAsyncResult* StartSession(const FPlayCheckSessionOptions& Options);

	/**
	 * Adds a late-joining client to the running Play In Editor session (editor only), as the editor's Add Client button does:
	 * it connects to the dedicated server or listen host, takes the next player number, and opens in a new floating window,
	 * which takes focus. Its render mode and window rect are set before its first frame, as StartSession's per-client setups
	 * are. Completes once the client has a world, a viewport and a local controller, WarmupSeconds have passed and it plays as
	 * a client; fails once TimeoutSeconds have passed, warmup included, naming the player number it waited for (the client may
	 * never have been created; one that was stays in the session). Refused while a StartSession, StopSession or another
	 * AddClient is pending, while a capture films, and for a Standalone, Simulate In Editor, multi-process or online-login
	 * session. The client plays until the session ends.
	 * @param Options The new client's render mode, optional window rect, warmup and timeout.
	 * @return Every player as ListPlayers reports them, AddedPlayer naming the new client, and its number in UnappliedClientSetups when its setup was not fully applied.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UPlayCheckSessionAsyncResult* AddClient(const FPlayCheckAddClientOptions& Options);

	/**
	 * Takes one client out of the running Play In Editor session as a player leaving does, while the server and every other
	 * client play on (editor only): the client disconnects, as the disconnect console command does (a game's own quit flow,
	 * such as a menu's leave button, can do more), and the server logs it out. Its running drives are cancelled first, and a
	 * capture filming it ends with world_teardown. Every instance shares the editor's process, so the client's load of the
	 * default map holds the whole session for that moment. Closing any Play In Editor window ends the whole session, so the
	 * client's window stays open: it plays on its own in the game's default map under the same number, which ListPlayers
	 * reports as Standalone, and an empty selector no longer picks it while another player with a local controller is in the
	 * session. A new client joins only through AddClient, under the next number. Completes once the server has logged the
	 * client out and the client has arrived in the default map; fails once TimeoutSeconds have passed, naming which of the
	 * two had happened. Refused for the listen host or the dedicated
	 * server (StopSession ends the session), a player that is not a connected client (one that has left, or is still joining
	 * or travelling), while the server travels, for a Standalone, Simulate In Editor or multi-process session, and while a
	 * StartSession, StopSession, AddClient or another RemoveClient is pending.
	 * @param Options The client's player number and the timeout.
	 * @return Every player as ListPlayers reports them, the removed client among them as Standalone, and RemovedPlayer naming it.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UPlayCheckSessionAsyncResult* RemoveClient(const FPlayCheckRemoveClientOptions& Options);

	/**
	 * Ends the running Play In Editor session and completes once it has shut down (editor only). A session requested but not
	 * started yet is cancelled at once, failing the StartSession waiting on it. Refused when nothing is running or requested,
	 * and when the session's StartSession named an Owner other than yours, naming that owner and when it started: it is
	 * another agent's, so wait for it (GetSessionStatus) and force it only when its owner has clearly left it. An unowned
	 * session, or one the editor's Play button started, is ended for any caller: GetSessionStatus says whose a session is;
	 * leave one you did not start running unless asked.
	 * @param Owner The Owner you gave StartSession (compared ignoring case); empty when you gave none.
	 * @param bForce End the session even though another caller owns it.
	 * @return Completes with no value once the session has shut down.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UAsyncFunctionResultVoid* StopSession(const FString& Owner = TEXT(""), bool bForce = false);

	/**
	 * Reports who holds the editor's play session and where it is, so agents sharing one editor can tell a session in use
	 * from an abandoned one: None, Queued (a Play request StartSession did not make, with no world yet), Starting (a
	 * StartSession waiting for its clients), Running or Stopping; for a session StartSession started, its Owner (a generated
	 * name when none was given), whether that owner was named, and when it started; and every live player as ListPlayers
	 * reports it. Starts and changes nothing.
	 * @return The session's state, owner, start time and players.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckSessionStatus GetSessionStatus();

	/**
	 * Reports the desktop: every monitor's display rect, work area (place windows inside it) and DPI scale, which is the
	 * primary, and which one the editor is on. There are no canned layouts: choose rects from this and pass them to
	 * StartSession or ArrangeWindows. Starts and changes nothing; refused in a process with no UI.
	 * @return The monitors and the editor's monitor index.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckDesktop DescribeDesktop();

	/**
	 * Moves, resizes, minimizes or restores client windows of the running Play In Editor session live (editor only); resizing
	 * changes the on-screen size a bShowUI capture films at (other captures film at their Resolution), and a minimized client
	 * keeps running and draws nothing. A resize during a capture holding a Resolution takes its final shape once the capture
	 * ends. Windows are never closed
	 * (closing one ends the whole session). Every placement is checked before any window
	 * changes: the dedicated server has no window, and a client in a level editor viewport, docked or in a floating editor window,
	 * is refused because its window belongs to the editor. The saved Play position of every window it changes is put back once
	 * the session ends.
	 * @param Windows One placement per player: the window-title number, an optional Rect (desktop pixels; Width and Height are the viewport's on-screen size), bMinimize or bRestore.
	 * @return Every live player as ListPlayers reports it after the change.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static FPlayCheckPlayerList ArrangeWindows(const TArray<FPlayCheckWindowPlacement>& Windows);
};
