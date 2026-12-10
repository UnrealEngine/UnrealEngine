// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Misc/Optional.h"
#include "PlayCheckSessionTypes.h"
#include "UObject/StrongObjectPtr.h"

class APlayerController;
class SWindow;
class UGameViewportClient;
struct FPlayCheckPlayer;
struct FWorldContext;
namespace UE::PlayCheckScene { class FLogSubscription; }

// Starts and stops play sessions for agents, adds late-joining clients and places client windows: the editor plumbing
// behind UE::PlayCheck::StartSession, StopSession, AddClient, DescribeDesktop and ArrangeWindows.
//
// StartSession copies the editor's play settings, sets the net mode, the client count and one process on the copy, and
// requests the session with it, so the user's own settings are never changed. Each client's setup is handed to
// FPlayCheckRenderModes, which applies it as the client's window is created. A watcher on the core ticker checks, as soon
// as the session has started, that it has the net mode and client count asked for: a game can rewrite them inside the
// copied settings (Lyra forces Standalone on maps that ask for it). It completes the request once every expected client
// has a world, a viewport and a local controller and the warmup has passed, and the roles match the net mode. A session
// that is not the one asked for is ended and reported, never handed back as a success.
//
// AddClient asks the editor for a late joiner (UEditorEngine::RequestLateJoin, the Add Client button), which the editor
// creates on its next tick as the next PIE instance, so its player number is known before the request. Its setup is
// added to FPlayCheckRenderModes' pending setups; a watcher completes the request once that client is ready, its warmup
// has passed and it plays as a client.
//
// RemoveClient takes a client out as a player leaving does: the client disconnects (UEngine::HandleDisconnect). The engine
// has no way to close one PIE instance, so the client stays open with its number, window and viewport, travelling to the
// game's default map as a Standalone instance; a watcher completes the request once the server's controller for it is gone
// (logged out) and the client has arrived there. There is no dropped-connection variant: a client's network failure
// broadcasts the process-wide disconnect delegate, and in one process AGameMode on the server aborts its match on it.
//
// Owners: agents sharing one editor share its one play session. StartSession records who the session is for (its Owner, or a
// generated name) and when it was requested, until the session shuts down; refusals and GetSessionStatus name them, and
// StopSession refuses to end a named owner's session for another caller unless forced.
//
// Window positions (Pitfall 6): the engine saves every PIE window's last position and size into the play settings CDO and
// its ini when play ends. The first time PlayCheck changes a window in a session (places, minimizes or restores it), the
// CDO's window fields are snapshotted, and each window it changes is noted by the engine's slot for it. Once the session
// has shut down (UE::Editor::PIE::OnShutdown, after the engine's own save) only those windows' saved positions are put
// back -- and the primary client's size and New Window fields only when PlayCheck changed that client's window -- so a
// PlayCheck layout never becomes the user's Play placement, while the user's own moves of other windows are kept.
//
// PlayCheck never closes a PIE window: closing any of them ends the whole session. Owned by FPlayCheckModule; game thread
// only; every body needs the editor and refuses in -game, but DescribeDesktop, which needs only Slate.
class FPlayCheckSessionControl
{
public:
	FPlayCheckSessionControl();
	~FPlayCheckSessionControl();

	FPlayCheckSessionControl(const FPlayCheckSessionControl&) = delete;
	FPlayCheckSessionControl& operator=(const FPlayCheckSessionControl&) = delete;

	void StartSession(const FPlayCheckSessionOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone);
	void StopSession(const FString& Owner, bool bForce, TFunction<void(const FString&)> OnDone);
	FPlayCheckSessionStatus GetSessionStatus();
	void AddClient(const FPlayCheckAddClientOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone);
	void RemoveClient(const FPlayCheckRemoveClientOptions& Options, TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone);

	// True from an AddClient request until it completes or fails, with the player number the late joiner is to get in
	// OutExpectedPlayer (INDEX_NONE when false). The editor creates the client on a later tick, and its new window takes
	// focus, so a capture must not start meanwhile.
	bool IsAddClientPending(int32& OutExpectedPlayer) const;

	bool DescribeDesktop(FPlayCheckDesktop& OutDesktop, FString& OutError) const;
	bool ArrangeWindows(TConstArrayView<FPlayCheckWindowPlacement> Placements, FString& OutError);

	// The floating PIE window of the client WorldContext holds, the only kind of window PlayCheck moves, resizes or
	// minimizes; null for a client in a level editor viewport (docked, or in a floating editor window), whose window
	// belongs to the editor. WorldContext is a PIE client's, never a dedicated server's.
	TSharedPtr<SWindow> FindFloatingWindow(const FWorldContext& WorldContext) const;

	// FindFloatingWindow for a live player with a viewport client, in the editor.
	TSharedPtr<SWindow> FindFloatingWindow(const FPlayCheckPlayer& Player) const;

	// Called for every PIE client as its viewport is created: notes the engine's window slot for it (the index its
	// position is saved under), whether that slot is the primary client's, and where the engine opened the window.
	void RecordViewportSlot(const FWorldContext& ClientContext);

	// Called as a saved preset minimizes a Headless client's window at creation on a plain Play: re-minimizes the preset's
	// Headless windows once PresetReminimizeDelaySeconds have passed since the last such call (Pitfall 7). StartSession
	// re-minimizes once its clients are ready instead.
	void ScheduleHeadlessReminimize();

	// Called before every change PlayCheck makes to a client's window (place, minimize, restore): snapshots the CDO's
	// window fields the first time in a session and notes the client's slot, so its saved fields are put back at shutdown.
	void SnapshotWindowFieldsOnce(FName ClientContextHandle);

	// Moves Window to Rect's position and sizes it so ViewportClient's viewport is Rect's size; the caller has called
	// SnapshotWindowFieldsOnce. Slate's own client-to-window size conversion leaves a PIE viewport a few rows off, so the
	// size and position are measured once Slate has laid the window out and corrected over the next frames.
	void PlaceWindow(SWindow& Window, UGameViewportClient& ViewportClient, const FPlayCheckWindowRect& Rect);

	// False, with the reason, for a size outside 1..16384 or a rect on no monitor's work area (unless the editor renders
	// off screen, where there are no monitors).
	bool ValidateRect(const FPlayCheckWindowRect& Rect, const TCHAR* What, FString& OutError) const;

	// The longest StopSession waits for the session to shut down.
	static constexpr double StopTimeoutSeconds = 60.0;

	// The most times one placement's size is corrected before PlayCheck gives up with a warning.
	static constexpr int32 MaxWindowSizeCorrections = 4;

	// How long after a preset's last Headless window was minimized at creation it is minimized again if it came back up.
	static constexpr float PresetReminimizeDelaySeconds = 1.0f;

	// The most lines of each kind a failed StartSession quotes from the log (the latest), and the most characters of each.
	static constexpr int32 MaxQuotedLogLines = 8;
	static constexpr int32 MaxQuotedLogChars = 400;

	// The longest Owner StartSession takes.
	static constexpr int32 MaxOwnerChars = 128;

private:
	// A placed window whose viewport has not yet been measured at its rect's size.
	struct FWindowSizeCorrection
	{
		TWeakPtr<SWindow> Window;
		TWeakObjectPtr<UGameViewportClient> ViewportClient;
		FPlayCheckWindowRect Rect;
		int32 Corrections = 0;
		int32 FramesSinceReshape = 0;
	};

	bool TickWindowSizeCorrections(float DeltaSeconds);

	TArray<FWindowSizeCorrection> WindowSizeCorrections;
	FTSTicker::FDelegateHandle WindowSizeCorrectionTickHandle;

#if WITH_EDITOR
	enum class EStartPhase : uint8
	{
		// Requested; waiting for UE::Editor::PIE::OnPostStarted.
		Requested,
		// Started; waiting for every expected client to be ready, then the warmup.
		WaitingForClients,
		// The session is not the one asked for (a forced net mode or client count, or roles that don't match): it is being
		// ended before the request fails.
		EndingMismatched
	};

	struct FStartRequest
	{
		FPlayCheckSessionOptions Options;
		TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone;
		EStartPhase Phase = EStartPhase::Requested;
		double RequestSeconds = 0.0;
		double PhaseStartSeconds = 0.0;
		TOptional<double> WarmupStartSeconds;
		int32 LastReadyCount = INDEX_NONE;
		FString MismatchError;
		// StartSession settles lighting (UE::PlayCheck::LightingSettle) once every client is ready and the warmup has
		// passed, and completes only once that settle has run its frames. A client losing readiness clears it, so the
		// settle runs again after the new warmup.
		bool bSettleRequested = false;
		// The warnings and errors logged while the request waits. A plugin that refuses play -- Verse's unresolved script
		// errors, for one -- only logs why (on LogPlayLevel, the script errors as errors of their own) and cancels the request.
		TSharedPtr<UE::PlayCheckScene::FLogSubscription> Log;
		// Drained from Log every tick: the latest MaxQuotedLogLines of the editor's play warnings and errors, and of every
		// other error, how many older ones were let go, and how many lines Log dropped.
		TArray<FString> QuotedPlayLines;
		TArray<FString> QuotedErrorLines;
		int32 UnquotedCount = 0;
		int64 DroppedCount = 0;
	};

	struct FStopRequest
	{
		TFunction<void(const FString&)> OnDone;
		double RequestSeconds = 0.0;
	};

	struct FAddClientRequest
	{
		FPlayCheckAddClientOptions Options;
		TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone;
		// The PIE instance number the editor gives the late joiner: the session's PIEInstanceCount at the request.
		int32 ExpectedPlayer = INDEX_NONE;
		double RequestSeconds = 0.0;
		TOptional<double> WarmupStartSeconds;
		bool bContextSeen = false;
		// Set by UE::Editor::PIE::OnShutdown: the session the client was to join has ended.
		bool bSessionShutDown = false;
	};

	struct FRemoveClientRequest
	{
		FPlayCheckRemoveClientOptions Options;
		TFunction<void(const FPlayCheckSessionResult&, const FString&)> OnDone;
		double RequestSeconds = 0.0;
		// The server's controller for the client, gone once the server has logged it out.
		TWeakObjectPtr<APlayerController> ServerController;
		// The client's world in the session, which the default map replaces.
		TWeakObjectPtr<UWorld> SessionWorld;
		TOptional<double> ArrivedSeconds;
		bool bLoggedOutSeen = false;
		bool bSessionShutDown = false;
	};

	bool TickStart(float DeltaSeconds);
	bool TickStop(float DeltaSeconds);
	bool TickAddClient(float DeltaSeconds);
	bool TickRemoveClient(float DeltaSeconds);
	void CompleteStart(const FPlayCheckSessionResult& Result, const FString& Error);

	// Moves the lines Request's log holds into its quoted lines.
	static void DrainStartLog(FStartRequest& Request);

	// Error for a session that ended before it was ready, followed by the lines quoted from Request's log: the editor's play
	// warnings and errors, then every other error. Ends the request's log.
	static FString ExplainEndedStart(FStartRequest& Request, const TCHAR* Error);
	void CompleteAddClient(const FPlayCheckSessionResult& Result, const FString& Error);
	void CompleteRemoveClient(const FPlayCheckSessionResult& Result, const FString& Error);

	// For StopSession: cancels a play session request the editor has not started yet, which has no world for the end
	// request, drops its pending client setups and fails the StartSession waiting on it. False, changing nothing, when no
	// request is queued, a play world exists, or a session also plays without a world (its clients still logging in).
	bool CancelQueuedPlaySession();

	// Ends the session the request started because it is not the session asked for; the request fails with Error once
	// the session is gone.
	void EndMismatchedSession(FStartRequest& Request, const FString& Error, double NowSeconds);

	// Empty when the session the engine started has the net mode and client count Options asked for. A game can rewrite
	// both in the copied settings before its instances are created (Lyra forces Standalone on maps that ask for it).
	FString CheckStartedSettings(const FPlayCheckSessionOptions& Options) const;

	// The PIE contexts that have a game viewport and a local player controller.
	int32 CountReadyClients() const;

	// Empty when the live players' roles are what NetMode makes, otherwise the error naming the roles.
	FString CheckRoles(EPlayCheckSessionNetMode NetMode) const;

	// Minimizes the floating window, when not minimized, of every client whose pending setup is Headless and that is still
	// Headless; one switched out of Headless live is left alone (Pitfall 7: an owned window under
	// PIEAlwaysOnTop can come back up when its owner activates). Source names the setups' origin in the log.
	void ReminimizeHeadlessClients(const TCHAR* Source);

	void OnPostStarted(bool bIsSimulating);
	void OnShutdown(bool bIsSimulating);

	// Puts back the CDO window fields of the windows PlayCheck changed this session, and saves them.
	void RestoreWindowFields();

	TOptional<FStartRequest> StartRequest;
	FTSTicker::FDelegateHandle StartTickHandle;
	bool bPostStartedFired = false;

	TOptional<FStopRequest> StopRequest;
	FTSTicker::FDelegateHandle StopTickHandle;
	bool bShutdownFired = false;

	TOptional<FAddClientRequest> AddClientRequest;
	FTSTicker::FDelegateHandle AddClientTickHandle;

	TOptional<FRemoveClientRequest> RemoveClientRequest;
	FTSTicker::FDelegateHandle RemoveClientTickHandle;

	// StartSession's GameMode, from the request until the session shuts down or its start fails with no session left. The
	// engine holds the class in its queued request and its session info, which the garbage collector does not see, and
	// sets it again on each late joiner's world settings; a class loaded only for the call would otherwise be collected.
	TStrongObjectPtr<UClass> SessionGameMode;

	// Who StartSession started the session for, from its request until the session has ended and no start is pending: set
	// whenever StartRequest is. A toolset call carries no caller identity, so the owner is the name the caller gave, and
	// only a named owner's session is refused to other callers.
	struct FSessionOwner
	{
		FString Name;
		bool bNamed = false;
		FDateTime StartedUtc;
		double StartedSeconds = 0.0;
	};
	TOptional<FSessionOwner> SessionOwner;
	int32 UnownedSessionCount = 0;

	// Lets the owner go once its session has ended without UE::Editor::PIE::OnShutdown (a queued request the engine
	// cancelled, a session that failed as it began) and no start is pending.
	void ForgetEndedSessionOwner();

	// "'Name' (started by StartSession at <UTC time>, <N> s ago)", for refusals and logs; SessionOwner is set.
	FString DescribeSessionOwner() const;

	// The pending re-minimize of a preset's Headless clients (ScheduleHeadlessReminimize).
	FTSTicker::FDelegateHandle PresetReminimizeTickHandle;

	struct FWindowFieldSnapshot
	{
		TArray<FIntPoint> MultipleInstancePositions;
		FIntPoint LastSize = FIntPoint::ZeroValue;
		FIntPoint NewWindowPosition = FIntPoint::ZeroValue;
		int32 NewWindowWidth = 0;
		int32 NewWindowHeight = 0;

		// The slots of the windows PlayCheck changed, each with where the engine opened its window, and whether one of them
		// is the primary client's.
		TMap<int32, FIntPoint> ChangedSlots;
		bool bPrimaryWindowChanged = false;
	};
	TOptional<FWindowFieldSnapshot> WindowFieldSnapshot;

	// Each PIE client's window slot, by world context handle, from its viewport's creation until the session shuts down.
	struct FViewportSlot
	{
		int32 ViewportIndex = INDEX_NONE;
		bool bPrimary = false;
		// Where the engine opened the client's floating window; can be unset for a client in a level editor viewport.
		TOptional<FIntPoint> OpenedPosition;
	};
	TMap<FName, FViewportSlot> ViewportSlots;

	FDelegateHandle PostStartedHandle;
	FDelegateHandle ShutdownHandle;
#endif
};
