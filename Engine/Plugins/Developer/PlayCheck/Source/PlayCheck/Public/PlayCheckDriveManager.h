// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "PlayCheckInputRecord.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckDriveManager.generated.h"

#define UE_API PLAYCHECK_API

class AActor;
class APawn;
class APlayerController;
class UEnhancedInputLocalPlayerSubsystem;
class UInputAction;
class UWorld;

// What a finished drive did, measured on the engine frame counter and the world clock it ran on.
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckDriveResult
{
	GENERATED_BODY()

	// The drive's id, as the call that started it returned it.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	int32 DriveId = 0;

	// What was driven, as the drive is named in the log.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	FString Description;

	// The names of the actions, keys (or direct channels) the drive held.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	TArray<FString> Inputs;

	// The engine frame the drive was started on; its first input tick is the next one.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	int64 StartFrame = 0;

	// The engine frame of the drive's last input tick, the counter a manifest row's engine_frame uses.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	int64 EndFrame = 0;

	// EndFrame - StartFrame: the number of ticks that carried input.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	int32 Frames = 0;

	// World (dilated game) seconds those ticks spanned.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	double WorldSeconds = 0.0;

	// The number in the PIE window title of the player the drive ran on; INDEX_NONE when its world belonged to
	// no play context.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	int32 PlayerNumber = INDEX_NONE;

	// That player's world package, as player references and manifest.json name worlds.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	FString PlayerWorld;

	// The controller the drive's input went to.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	FString PlayerController;

	// Per Inputs entry, the ticks the game did not register that input on: a diagnostic, never a failure. Always
	// 0 for a key and for the direct fallback, which have no game reading to compare.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	TArray<int32> UnregisteredFrames;

	// What the caller should know about how the drive's input reached the game, though it did not fail: a debug
	// binding a key ran, a mode a real player's input would not get through, something else touching the input
	// as the drive ended, a key reading that disagreed with what was sent.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	TArray<FString> Notes;

	// An aim's angle in degrees between the player's view and its target as the drive ended; -1 for every other drive.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Drive")
	double AimErrorDegrees = -1.0;
};

// A running drive as GetActiveDrives reports it.
struct FPlayCheckActiveDriveInfo
{
	int32 DriveId = 0;
	FString Description;

	// The inputs it still carries.
	TArray<FString> Inputs;

	// The player it runs on, as recorded when it started.
	FPlayCheckPlayerRef Player;
};

// One input action the local player can trigger right now: an action its applied mapping contexts map,
// as the player's input last rebuilt them.
struct FPlayCheckInputAction
{
	const UInputAction* Action = nullptr;

	// Every key mapped to the action, player remaps included.
	TArray<FKey> Keys;

	// True when an Enhanced Input component in the player's input stack binds an event or a value to the action:
	// the controller's or the possessed pawn's while its input is enabled, or one an actor or widget pushed when it
	// enabled input. A game can still read an action with no binding (polling its value), so false is a hint, not a
	// verdict.
	bool bBound = false;
};

// One key of a legacy mapping.
struct FPlayCheckLegacyKeyMapping
{
	FKey Key;

	// An axis key's scale; 1 for an action key.
	float Scale = 1.0f;

	// The modifier keys an action key needs held with it (LeftShift, LeftControl, LeftAlt, LeftCommand).
	TArray<FKey> Modifiers;
};

// One legacy action or axis mapping the player input maps: the project's defaults with the player's remaps,
// and the engine's own (what a DefaultPawn or a spectator binds).
struct FPlayCheckLegacyMapping
{
	FName Name;
	bool bAxis = false;

	// True when an input component in the player's input stack (the controller's or the possessed pawn's while its input
	// is enabled, or one an actor or widget pushed) binds the name, as an action binding for an action mapping or an
	// axis binding for an axis one. A game can still read a mapping with no binding, so false is a hint, not a verdict.
	bool bBound = false;

	// One of UPlayerInput's engine-defined mappings rather than the project's.
	bool bEngineDefined = false;

	// The player inverts this axis, so every key's value reaches its bindings negated.
	bool bInverted = false;

	TArray<FPlayCheckLegacyKeyMapping> Keys;
};

// A debug exec binding: a console command the player input runs on the key's press (and an OnRelease part of it on its
// release), as a real key's would, in a build that runs them.
struct FPlayCheckDebugBinding
{
	FKey Key;
	FString Command;

	// The modifier keys it needs held; empty runs it on the key alone.
	TArray<FKey> Modifiers;
};

// Puppets players' pawns through the project's own Enhanced Input actions, frame-aligned, with every
// input released on its budget, on cancellation, when play ends and when the world changes under it.
// Every drive belongs to one player, recorded when it starts: drives on different players run side by
// side, and one runs for as long as its own world lives, whichever world is the default player's.
//
// Frame alignment: a drive is started from outside the world tick (a tool call, a console command), so
// the earliest world tick it can affect is the next one, N+1. It therefore begins with a continuous
// injection Enhanced Input re-applies by itself, plus a one-shot injection that the player controller
// processes on N+1 when the continuous one would only arrive on N+2 (see below). A budget of F
// frames covers ticks N+1..N+F exactly, and the drive finishes once its last input frame has ticked;
// the one exception is a drive that takes over a held input whose old drive had already queued N+1,
// which carries the old value on N+1 and its own on N+2..N+F (see the hand-over below).
// The manager advances on the module's core ticker, after the world tick. When the continuous
// injection is re-applied is the engine's choice
// (EnhancedInput.ApplyForcedInputAtConsumeTime): at consume time, the tick it drives, so input stops on
// the tick that spends the budget; otherwise after the world tick for the NEXT tick, so it stops one
// tick earlier and the queued tick carries the last of it. The direct fallback always queues ahead.
//
// A key is driven as its device would drive it at the player controller, so every mapping the player
// input evaluates runs: legacy action and axis mappings, input-component key bindings and Enhanced Input
// contexts. What sits above the controller (the console, UI widgets, CommonUI actions, viewport input
// handlers) never sees it. Like any device input it always queues ahead, and a key the game has not read
// the release of yet is refused to the next drive.
//
// Continuous injection is one slot per action on the player's subsystem, shared with every other tool
// that injects. PlayCheck starts its own with a modifier of its own, so it knows the slot as its own while
// that modifier is still in it. A drive whose injection something else stops, restarts or changes fails
// rather than report input it no longer applied, and holding an action something else is already
// injecting is refused.
//
// Budgets are world seconds and/or frames; whichever is reached first ends the input. World time stops
// while paused and crawls under time dilation, so every drive is also bounded by a safety ceiling:
// input still held once a drive has spanned more than MaxDriveFrames engine frames AND more than
// MaxDriveRealSeconds real seconds is released, and the drive fails rather than finishing as if its
// budget had been spent.
//
// A drive on an input the same player already holds through a running drive takes that input over: the
// old drive gives it up without releasing it, and completes once it holds nothing more, its result
// noting where the input went, and the new one holds it at its own value for its own budget, so the game
// sees one continuous hold, and so does the input record. A button is not pressed again, and input the
// old drive already queued for the next tick still carries that tick, the new value landing on the one
// after and covering one tick less than the budget, which a start note of the new drive says. A
// one-frame input cannot take over a held one, and an input whose release is already queued cannot be
// taken over.
//
// An aim steers the look it holds every tick instead of holding one value: it reads how far the view turned for
// the value the tick that just ran carried, learns the game's degrees per unit of look from that, sign included,
// and sets the next value to close the angle left, until the view is within its tolerance of the target or its
// frames run out. It never writes the control rotation. Its look is neither taken over nor handed over.
class FPlayCheckDriveManager
{
public:
	static constexpr double MaxDriveSeconds = 120.0;
	static constexpr int32 MaxDriveFrames = 7200;
	static constexpr double MaxDriveRealSeconds = 2.0 * MaxDriveSeconds;
	static constexpr double MaxClearanceDistance = 20000.0;
	static constexpr double MinAimToleranceDegrees = 0.1;
	static constexpr double MaxAimToleranceDegrees = 30.0;

	// Called once, on the game thread, when a drive or a wait ends. Error is empty on success.
	using FOnDriveFinished = TFunction<void(const FPlayCheckDriveResult& Result, const FString& Error)>;
	using FOnWaitFinished = TFunction<void(int64 FrameReached, double WorldSecondsElapsed, const FString& Error)>;

	struct FInjectionRequest
	{
		// Exactly one of Action and Key.
		const UInputAction* Action = nullptr;
		FKey Key;

		// Read in the action's own value type: Boolean X != 0, Axis1D X, Axis2D X/Y, Axis3D X/Y/Z. A key
		// takes X: an axis key's value on every tick it is held; a button is held down.
		FVector Value = FVector::ZeroVector;

		double Seconds = 0.0;
		int32 Frames = 0;

		// What the agent asked for (a role, a name or a path), as the input record labels the action.
		FString AskedName;

		// The action's own name, or the key's as the engine names it.
		UE_API FString GetInputName() const;
	};

	struct FAimRequest
	{
		// The look action to steer, its X turning the view's yaw and its Y its pitch; null steers the MouseX and MouseY keys
		// instead, for a look a legacy axis mapping or key binding reads.
		const UInputAction* LookAction = nullptr;

		// What the agent asked for, as the input record labels the action.
		FString AskedName;

		// The actor to aim at, followed as it moves: the middle of its root shape, else of all its parts, else its location. Unset
		// aims at Location.
		TWeakObjectPtr<const AActor> Actor;
		FVector Location = FVector::ZeroVector;

		double ToleranceDegrees = 1.0;
		int32 Frames = 0;
	};

	struct FDrive;

	// A drive PrepareInjection or PrepareDirect built and checked but has not started: no input has been
	// applied. BeginBatch starts it; dropping it starts nothing.
	class FPreparedDrive
	{
	public:
		UE_API FPreparedDrive();
		UE_API ~FPreparedDrive();
		UE_API FPreparedDrive(FPreparedDrive&& Other);
		UE_API FPreparedDrive& operator=(FPreparedDrive&& Other);

	private:
		friend class FPlayCheckDriveManager;
		TUniquePtr<FDrive> Drive;
	};

	FPlayCheckDriveManager();
	~FPlayCheckDriveManager();
	UE_NONCOPYABLE(FPlayCheckDriveManager);

	// Hold each requested action at its value through Enhanced Input, and each requested key through the player
	// controller, all starting on the same tick, each stopped on its own budget. Returns the drive id, or 0 with the
	// reason in OutError.
	UE_API int32 StartInjection(UWorld& World, APlayerController& Controller, const TArray<FInjectionRequest>& Requests,
		const FString& Description, FString& OutError);

	// The fallback for a pawn with no Enhanced Input actions: AddMovementInput, SetControlRotation and
	// Jump written straight onto the pawn, so none of the project's bindings run. Move is (right,
	// forward) relative to the control yaw; Turn is (yaw, pitch) degrees per world second, with pitch
	// held within +/-89. Returns the drive id, or 0 with the reason in OutError.
	UE_API int32 StartDirect(UWorld& World, APlayerController& Controller, APawn& Pawn, const FVector2D& Move,
		const FVector2D& Turn, bool bJump, double Seconds, int32 Frames, FString& OutError);

	// StartInjection's checks and channels without starting anything: every refusal it can make for the
	// player's own drive is made here -- budgets, an action or key named twice, a controller with no local player,
	// no Enhanced Input subsystem for an action or player input for a key, holding for more than one frame an action
	// something other than PlayCheck is already injecting, a one-frame press of a Boolean action something else
	// injects pressed, a button something else holds down. What the drive's input will do that a real player's
	// would not, or more than the caller asked for (a debug exec binding a button runs, a UI-only input mode, a
	// viewport that ignores input, a key mapped to an action the same drive injects), becomes one of its start
	// notes. False with the reason in OutError.
	UE_API bool PrepareInjection(UWorld& World, APlayerController& Controller, const TArray<FInjectionRequest>& Requests,
		const FString& Description, FPreparedDrive& OutDrive, FString& OutError);

	// StartDirect's checks and channels without starting anything (a jump for a pawn that is not a
	// Character is refused here). False with the reason in OutError.
	UE_API bool PrepareDirect(UWorld& World, APlayerController& Controller, APawn& Pawn, const FVector2D& Move,
		const FVector2D& Turn, bool bJump, double Seconds, int32 Frames, FPreparedDrive& OutDrive, FString& OutError);

	// An aim (see the class comment): PrepareInjection's checks and channels for the look, and the view measured now, with the first
	// value it sends. A look action that is not 2D or 3D, a tolerance out of range, a target at the view point itself and a target
	// actor already gone are refused. False with the reason in OutError.
	UE_API bool PrepareAim(UWorld& World, APlayerController& Controller, const FAimRequest& Request, const FString& Description,
		FPreparedDrive& OutDrive, FString& OutError);

	// Validates an aim's tolerance the way PrepareAim does.
	static UE_API bool ValidateAimTolerance(double ToleranceDegrees, FString& OutError);

	// Start every prepared drive on this tick, or none of them: every input each one holds is checked against
	// the inputs running drives hold and against the rest of the batch before any input is applied or handed
	// over, so a refusal leaves every player as it was. An input a running drive holds is taken over from it
	// (see the class comment); a running drive left holding nothing completes here, its result noting where its
	// input went. Returns the drive ids in the order given, or an empty array with the reason, naming the
	// refused player, in OutError.
	UE_API TArray<int32> BeginBatch(TArray<FPreparedDrive>&& Drives, FString& OutError);

	// Call OnFinished when DriveId ends -- at once when it already has. False when no running or
	// recently finished drive has that id.
	UE_API bool WatchDrive(int32 DriveId, FOnDriveFinished OnFinished);

	// The notes a running or recently finished drive started with (PrepareInjection); its result carries them too,
	// with any its channels added as it ran.
	UE_API TArray<FString> GetStartNotes(int32 DriveId) const;

	// Complete OnFinished once Frames more engine frames have ticked in World.
	UE_API void WaitFrames(UWorld& World, int32 Frames, FOnWaitFinished OnFinished);

	// Complete OnFinished once World's game clock has advanced Seconds; fail it once that clock has not moved for
	// MaxStalledWaitWallSeconds of wall time.
	UE_API void WaitWorldSeconds(UWorld& World, double Seconds, FOnWaitFinished OnFinished);

	// Cancel every running drive, releasing its input now. Returns how many were running.
	UE_API int32 ReleaseAll();

	// Cancel the running drives of the players named, releasing their input now, and leave every other
	// player's drives running. Returns how many were cancelled.
	UE_API int32 Release(TConstArrayView<int32> PlayerNumbers);

	// Cancel the running drives with these ids, releasing their input now. Returns how many were running.
	UE_API int32 Cancel(TConstArrayView<int32> DriveIds);

	// Every running drive: its id, description, player and the inputs it still carries.
	UE_API TArray<FPlayCheckActiveDriveInfo> GetActiveDrives() const;

	// Advance every drive and wait through the frame that just ticked. Called from the module's core
	// ticker, which runs after the world tick.
	void Tick();

	// Fail every drive and wait running in World, releasing its input while the world still exists.
	void OnWorldBeginTearDown(const UWorld& World);

	// Fail everything still running, for module shutdown. A listener told of a failure may start another
	// drive or wait, so the module repeats this until IsIdle.
	void Shutdown();

	// No drive or wait running, no completion waiting to be delivered and no release waiting for its tick.
	bool IsIdle() const { return RunningDrives.IsEmpty() && RunningWaits.IsEmpty() && PendingDeliveries.IsEmpty() && DeferredReleases.IsEmpty(); }

	// Every action the local player's applied mapping contexts map, each once, highest context priority
	// first. Empty when the controller has no local player or no context is applied.
	static UE_API TArray<FPlayCheckInputAction> GetActiveInputActions(const APlayerController& Controller);

	// The indices into Actions of every action Key reaches: one whose mapped Keys hold the key or the paired 2D axis it
	// feeds (MouseX feeds Mouse2D, Gamepad_LeftY feeds Gamepad_Left2D).
	static UE_API TArray<int32> FindReachedActions(TConstArrayView<FPlayCheckInputAction> Actions, const FKey& Key);

	static UEnhancedInputLocalPlayerSubsystem* GetEnhancedInputSubsystem(const APlayerController& Controller);

	// The action a role stands for. First match wins: an action whose own name or object path is the
	// role (case-insensitive name); an action whose name without its IA_ prefix is the role; an action
	// with the role as a word of its name. In the last two, move and look only match axis actions and
	// jump only a Boolean one, and an action the player's input binds (bBound) beats one it does not. Null,
	// with the reason (listing every mapped action), when none or more than one matches. A resolve to an
	// action nothing binds logs a warning unless bWarnUnbound is false, for a caller that resolves every few ticks.
	static UE_API const UInputAction* ResolveAction(const FString& Role, const TArray<FPlayCheckInputAction>& Actions,
		FString& OutError, bool bWarnUnbound = true);

	// Every input a drive on Controller can record, described as the input record describes it, in declaration
	// order: each of Actions (GetActiveInputActions for Controller) with its value type and whether it maps a
	// gamepad trigger axis, or, when Controller has no Enhanced Input player input at all, the direct fallback's
	// direct_move, direct_turn and direct_jump. Empty mappings on a controller that has Enhanced Input add nothing.
	// Keys are not listed: any key can be driven, and a driven key that reaches no listed action shows once a drive has
	// recorded it.
	static UE_API TArray<FPlayCheckRecordedInputDesc> DescribeDrivableInputs(const APlayerController& Controller,
		TConstArrayView<FPlayCheckInputAction> Actions);

	// The value an action takes from flat X, Y, Z components: a Boolean action is pressed when X != 0,
	// an Axis1D takes X, an Axis2D X/Y and an Axis3D X/Y/Z. A non-zero component the action's value
	// type does not have is refused, never dropped, and so is a Boolean with X == 0.
	static UE_API bool ValueFromComponents(const UInputAction& Action, const FVector& Components, FVector& OutValue,
		FString& OutError);

	// The key a name stands for, as the engine names keys (W, SpaceBar, LeftMouseButton, MouseX,
	// Gamepad_RightX), case-insensitively. A paired 2D or 3D axis (Mouse2D, Gamepad_Left2D), a touch or
	// gesture key, a virtual key and AnyKey are refused: a 2D axis is driven through its own X and Y keys.
	// False with the reason in OutError.
	static UE_API bool ResolveKey(const FString& Name, FKey& OutKey, FString& OutError);

	// The value a key takes from flat X, Y, Z components: an axis key takes X, a button is pressed when
	// X != 0. A non-zero Y or Z is refused, and so are a button with X == 0 and an X a float cannot hold.
	static UE_API bool KeyValueFromComponents(const FKey& Key, const FVector& Components, FVector& OutValue, FString& OutError);

	// Every legacy action and axis mapping Controller's player input maps: action mappings, then axis mappings,
	// each the project's in the order declared and then the engine's own. Empty when the controller has no
	// player input.
	static UE_API TArray<FPlayCheckLegacyMapping> GetLegacyMappings(const APlayerController& Controller);

	// Every key an input component in the player's input stack binds directly, rather than through a mapping: key,
	// axis key and vector axis bindings. The stack is what the controller reads: its own and its pawn's (or
	// spectator's) components while their input is enabled, an input-enabled level script's, and the ones pushed
	// onto it. Each once, in the order found.
	static UE_API TArray<FKey> GetBoundKeys(const APlayerController& Controller);

	// Every debug exec binding the controller's player input would run, in the order declared. Empty in a shipping
	// build and under -NoDebugExecBindings, where none runs.
	static UE_API TArray<FPlayCheckDebugBinding> GetDebugBindings(const APlayerController& Controller);

	// "Boolean", "Axis1D", "Axis2D" or "Axis3D".
	static UE_API const TCHAR* GetValueTypeName(const UInputAction& Action);

	// How far Pawn can travel along a horizontal heading before the stage runs out: its root collision
	// shape is swept from where it stands (a Character's capsule lifted by its step height) and the floor
	// is traced every step for an edge, ignoring the pawn and every actor attached to it. MaxDistance when
	// nothing blocks the span. Negative, with the reason in OutError, on a bad argument or a pawn with no
	// collision component at its root.
	static UE_API double MeasureClearRun(const APawn& Pawn, const FVector2D& Direction, double MaxDistance, FString& OutError);

	// Validates a drive budget the way every drive entry point does.
	static UE_API bool ValidateBudget(const TCHAR* What, double Seconds, int32 Frames, FString& OutError);

	// Every input the drives have injected, per player.
	const FPlayCheckInputRecorder& GetInputRecorder() const { return InputRecorder; }

	// One input a drive holds for its own budget; defined in the .cpp.
	struct FChannel;

private:
	struct FWait;
	struct FFinishedDrive;
	struct FDeferredRelease;
	struct FAim;

	// Records the player World belongs to on a drive being prepared, for its errors and its result.
	static void RecordPlayer(FDrive& Drive, UWorld& World, APlayerController& Controller);

	// The refusal for a channel whose input a running drive already holds and cannot hand over to it, or whose release from a
	// drive that just ended the game has not read yet; empty when the input is free, or when OutHolderId (0 otherwise) names the
	// running drive that hands it over.
	FString DescribeHeldInput(const FDrive& Drive, const FChannel& Channel, int32& OutHolderId) const;

	// Moves the input Channel, Predecessor's running channel, holds to Successor, a channel of a drive about to begin, which owns it
	// from here: the old channel finishes, sending and queueing no release, after recording the ticks its input carried or still
	// carries, and its HeldInputs entry is freed for Begin. True when input the old drive already queued carries the next tick.
	bool HandOverInput(const FDrive& Predecessor, FChannel& Channel, FChannel& Successor);

	// Passes the record of the input Handed gave up: each recorded input it shares with the new drive's channel goes on as one open
	// span, now that drive's, so the record reads one continuous hold that changes only if the value does; Handed's others close from
	// FirstFrameWithout on. With no new channel's inputs (its drive failed to begin, releasing the input), all of them close.
	void HandOverRecord(const FDrive& Predecessor, const FChannel& Handed, int32 SuccessorDriveId, TConstArrayView<int32> SuccessorInputIndices,
		int64 FirstFrameWithout);

	// Whether a release of the input HeldKey names is waiting to be sent or to be read by the game.
	bool IsReleasePending(const FString& HeldKey) const;

	// Takes what the channel released, or still has to, into DeferredReleases, so its input stays refused until the game
	// has read the release.
	void TakeReleases(const FDrive& Drive, FChannel& Channel);

	int32 Begin(TUniquePtr<FDrive> Drive, FString& OutError);

	// Ends every running drive ShouldCancel picks, releasing its input, and delivers the results. Asked for while
	// RunningDrives is being walked, it only marks the drives, which RunRequestedCancels ends once the walk is done.
	int32 CancelWhere(TFunctionRef<bool(const FDrive&)> ShouldCancel);
	void RunRequestedCancels();
	bool Advance(FDrive& Drive, int64 Frame);

	// Records the tick Frame every channel still applying input carried.
	void RecordTicks(const FDrive& Drive, int64 Frame);

	// Records the tick Frame one channel carried. Of a tick the drive it took its input over from had queued, which that drive recorded,
	// it records only the game's reading, once the tick has run. bQueued: the tick is still to run, so the game has no reading of it yet.
	void RecordChannelTick(const FDrive& Drive, FChannel& Channel, int64 Frame, bool bQueued);

	// Closes the recorded inputs of the drive's finished channels, or of every channel, from FirstFrameWithout on; each
	// channel's inputs are closed once.
	void CloseRecordedInputs(FDrive& Drive, int64 FirstFrameWithout, bool bFinishedChannelsOnly);

	// Releases the drive's held inputs and closes its record. bQueuedInputLands: the drive is cancelled while its world
	// plays on, so a channel that queued its input a tick ahead still carries the next tick, which is recorded.
	void End(FDrive& Drive, bool bAbort, bool bQueuedInputLands = false);

	enum class EOutcome : uint8
	{
		Completed,
		CutShort,
		Cancelled,
		Failed,
	};
	static const TCHAR* GetOutcomeName(EOutcome Outcome);

	// Error is empty exactly when the drive completed.
	void Finish(int32 DriveIndex, EOutcome Outcome, const FString& Error);
	void FailWait(int32 WaitIndex, const FString& Error);
	void Deliver(const FFinishedDrive& Finished);

	// Runs the callbacks queued while RunningDrives and RunningWaits were being walked, so a callback
	// that starts, cancels or waits on a drive cannot disturb the walk.
	void FlushDeliveries();

	// Lifts the editor's background throttle and Slate's responsive-mode throttle while any drive or wait runs, and hands
	// them back once none does. A backgrounded editor otherwise drops PIE to a few frames a second, so a drive of N frames
	// spans seconds and game logic timed by frame intervals sees gaps it never would in play.
	void UpdateThrottleOptOut();

	TArray<TUniquePtr<FDrive>> RunningDrives;
	TArray<TUniquePtr<FWait>> RunningWaits;

	// Which running drive holds each injected action (by local player and action path), each driven key (by local
	// player and key name) or each pawn's direct channel.
	TMap<FString, int32> HeldInputs;

	// Recently finished drives, so a watch that arrives after the drive ended still gets its result.
	TArray<FFinishedDrive> FinishedDrives;

	TMultiMap<int32, FOnDriveFinished> Watchers;

	TArray<TFunction<void()>> PendingDeliveries;

	// Releases still to be sent or read; defined in the .cpp.
	TArray<FDeferredRelease> DeferredReleases;

	// The start notes already logged as warnings, by their warn-once id: a debug binding is warned about once per key and command.
	TSet<FString> WarnedStartNotes;

	// True while RunningDrives is being walked: a key a drive sends can run a debug binding whose command reaches back into
	// the manager.
	bool bWalkingDrives = false;

	// UpdateThrottleOptOut's state: whether the throttles are lifted, and the editor opt-out it registered.
	bool bThrottleLifted = false;
	FDelegateHandle EditorThrottleOptOutHandle;

	FPlayCheckInputRecorder InputRecorder;

	int32 NextDriveId = 1;

	// The engine's own clock, summed from each engine frame's delta: wall time, or the fixed step under a Fixed capture, and
	// still running while the editor has stopped ticking a world. The safety ceilings measure real seconds on it.
	double EngineClockSeconds = 0.0;
	int64 EngineClockFrame = INDEX_NONE;
};

#undef UE_API
