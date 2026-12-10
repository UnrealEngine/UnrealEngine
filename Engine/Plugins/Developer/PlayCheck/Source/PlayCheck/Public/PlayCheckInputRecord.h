// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#define UE_API PLAYCHECK_API

// The record of every input PlayCheck injects, per player, as the drive manager's channels describe it. Plain
// data: it knows no channel type and no input plugin, so a new kind of drive channel is recorded by describing
// its inputs and reporting their values, and every surface that draws inputs (the manifest, the live display,
// the burn-in) reads the same record.

enum class EPlayCheckInputValueType : uint8
{
	Boolean,
	Axis1D,
	Axis2D,
	Axis3D,
};

// One input a channel holds, as the record names it.
struct FPlayCheckRecordedInputDesc
{
	// Stable within a player: an injected action's own name, the direct fallback's direct_move, direct_turn and
	// direct_jump, a driven key's engine name, or for a game reading the action's name.
	FString Name;

	// What the agent asked for: a role, a name or a path. Empty when the input was not asked for by name.
	FString AskedName;

	// The input's asset path; empty when it has none.
	FString Path;

	// Where the input goes: "enhanced_input", "direct", "key" (UE::PlayCheck::KeySource) or "key_reach"
	// (UE::PlayCheck::KeyReachSource), or whatever a later channel names itself.
	FString Source;

	// On a key, the asset path of every action its mappings fed, directly or through its paired 2D axis, when its drive
	// started; empty for a key nothing maps and for every other input.
	TArray<FString> ReachedActionPaths;

	// On a game reading, the engine name of the key driving it; empty otherwise.
	FString ReachingKey;

	EPlayCheckInputValueType ValueType = EPlayCheckInputValueType::Boolean;

	// An Axis1D mapped to a gamepad trigger axis key.
	bool bTriggerAxis = false;

	// The input's position in the player's applied mappings when the drive started; inputs no mapping holds
	// (the direct fallback) come after every mapped one.
	int32 DeclarationIndex = INDEX_NONE;

	// Whether the channel reports the game's own reading of the input (FPlayCheckRecordedInputState::GameRegistered).
	bool bReadsGameRegistration = false;
};

// One described input's state on the tick that just ran.
struct FPlayCheckRecordedInputState
{
	// The value applied, in the input's own value type: a Boolean is X, an Axis1D X, an Axis2D X/Y.
	FVector Value = FVector::ZeroVector;

	// Whether the game registered the input on that tick; unset when the channel has no reading.
	TOptional<bool> GameRegistered;
};

enum class EPlayCheckInputEventKind : uint8
{
	Press,
	Change,
	Release,
};

struct FPlayCheckInputEvent
{
	// The engine frame the event happened on: a press's first tick, a change's first tick at the new value, and
	// a release's first tick without the input.
	int64 Frame = 0;
	int32 InputIndex = INDEX_NONE;
	EPlayCheckInputEventKind Kind = EPlayCheckInputEventKind::Press;
	FVector Value = FVector::ZeroVector;

	// FPlatformTime::Seconds when the event was recorded.
	double WallSeconds = 0.0;

	// The order the record received its events in, from 1, set by the recorder. Events are kept in frame order, so one that
	// lands a frame behind another is inserted before it; a reader that follows a growing record goes by this.
	uint64 Sequence = 0;
};

// Consecutive ticks of one input the game did not register.
struct FPlayCheckInputRange
{
	int32 InputIndex = INDEX_NONE;
	int64 FirstFrame = 0;
	int64 LastFrame = 0;
};

// Consecutive ticks a drive carried while a real player's input could not have reached the game, for the same reasons.
struct FPlayCheckBlockedRange
{
	int64 FirstFrame = 0;
	int64 LastFrame = 0;

	// What kept a real player's input from the game, as the capture manifest names it.
	TArray<FString> Reasons;
};

struct FPlayCheckRecordedDrive
{
	int32 DriveId = 0;
	int64 StartFrame = 0;

	// The drive's last input tick so far; its last input tick once it has ended. A drive cancelled, or handing its input over
	// to a newer drive, whose input was queued a tick ahead also records that queued tick, which lands after it ended, so its
	// EndFrame can be one past the drive result's EndFrame (its last tick the drive manager advanced or handed over). The game's
	// reading of a handed-over queued tick is the newer drive's, whose result's frames hold it.
	int64 EndFrame = 0;

	// "running", "completed", "failed", "cancelled" or "cut_short".
	FString Outcome;
	FString Error;

	// The record's index of each input the drive held.
	TArray<int32> InputIndices;

	// Per InputIndices entry, the ticks the game did not register.
	TArray<int32> UnregisteredTicks;

	// The ticks it carried while the player's input mode or game viewport kept a real player's input from the game.
	TArray<FPlayCheckBlockedRange> PlayerBlocked;
};

// Everything PlayCheck injected into one player.
struct FPlayCheckPlayerInputRecord
{
	int32 PlayerNumber = INDEX_NONE;
	FString PlayerWorld;
	TArray<FPlayCheckRecordedInputDesc> Inputs;

	// In frame order. Past FPlayCheckInputRecorder::MaxEventsPerPlayer the oldest half goes, but for the event that holds
	// each input still held across the cut.
	TArray<FPlayCheckInputEvent> Events;

	// The Sequence of the newest event received: how many this record has received, the oldest dropped at the cap included.
	uint64 LastEventSequence = 0;
	TArray<FPlayCheckInputRange> Unregistered;
	TArray<FPlayCheckRecordedDrive> Drives;
};

// Decides which ticks of one held input the game did not register. A run of consecutive unregistered readings
// longer than the tolerance is flagged whole, which forgives the engine's own delay before injected input takes
// effect; a span with no registered reading at all is flagged whole when it closes, so a one-tick press the game
// ignored is still flagged. A Boolean stays registered for the rest of its span once registered, because a
// press-type trigger fires once.
class FPlayCheckRegistrationTracker
{
public:
	UE_API FPlayCheckRegistrationTracker(bool bInBoolean, int32 InToleranceFrames);

	// The ticks that became unregistered with this reading.
	UE_API TArray<int64> Observe(int64 Frame, bool bRegistered);

	// The ticks still owed when the span closes, or passes to another drive: every tick of a span that never registered, not yet
	// flagged. The run of unregistered readings starts again from the next one; a Boolean already registered stays so.
	UE_API TArray<int64> Finish();

private:
	bool bBoolean = false;
	int32 ToleranceFrames = 0;
	bool bEverRegistered = false;
	bool bRunFlagged = false;
	TArray<int64> UnregisteredRun;
};

// Builds every player's record from the drive manager's shared drive path. Game thread only.
class FPlayCheckInputRecorder
{
public:
	static constexpr int32 MaxEventsPerPlayer = 200000;

	// Past this many drives in one player's record the oldest half of those ended goes. A hold extended drive after drive at the
	// same value adds a drive each time and no event, so the event cap alone would never bound them.
	static constexpr int32 MaxDrivesPerPlayer = 10000;

	UE_API FPlayCheckInputRecorder();
	UE_API ~FPlayCheckInputRecorder();

	// A drive has started: each described input's index in the player's record. An input already recorded, matched by
	// the two-desc UE::PlayCheck::IsSameRecordedInput, keeps its index and has its AskedName refreshed. A different
	// world for the same player number starts that player's record again, since numbers are reused by the next session.
	UE_API TArray<int32> BeginDrive(int32 PlayerNumber, const FString& PlayerWorld, int32 DriveId, int64 StartFrame,
		TConstArrayView<FPlayCheckRecordedInputDesc> Inputs);

	// The input carried tick Frame at State.
	UE_API void RecordTick(int32 PlayerNumber, int32 DriveId, int32 InputIndex, int64 Frame, const FPlayCheckRecordedInputState& State);

	// DriveId's input is no longer applied from FirstFrameWithout on. A span another drive has opened on the same input
	// since is left open.
	UE_API void CloseInput(int32 PlayerNumber, int32 DriveId, int32 InputIndex, int64 FirstFrameWithout);

	// DriveId's open span on the input becomes NewDriveId's, which records, flags and closes it from here as its own: one input held on
	// from one drive into the next, with no release and no new press between them. Each drive is charged only for the ticks it
	// carried: the readings DriveId left unsettled are settled as if its span closed (owed to it when the span never registered,
	// charged to no one otherwise, a run within the tolerance being unconfirmed), and NewDriveId's tolerance starts afresh. Nothing
	// happens when DriveId has no open span on it (it never carried a tick). NewDriveId must have begun, holding the input.
	UE_API void HandOverInput(int32 PlayerNumber, int32 DriveId, int32 NewDriveId, int32 InputIndex);

	// The game's reading of a tick already recorded with none, now that it has run: the tick a drive's queued input carried after it
	// handed the input over, which DriveId, holding the span now, observes as the first tick its own budget counts. Nothing happens
	// when DriveId holds no open span on the input.
	UE_API void RecordRegistration(int32 PlayerNumber, int32 DriveId, int32 InputIndex, int64 Frame, bool bRegistered);

	// DriveId carried tick Frame while a real player's input could not have reached the game, for Reasons. Consecutive ticks with the same
	// reasons extend one range.
	UE_API void RecordPlayerBlocked(int32 PlayerNumber, int32 DriveId, int64 Frame, TConstArrayView<FString> Reasons);

	UE_API void EndDrive(int32 PlayerNumber, int32 DriveId, int64 EndFrame, const FString& Outcome, const FString& Error);

	UE_API const FPlayCheckPlayerInputRecord* FindRecord(int32 PlayerNumber) const;

	// The player's record; an empty one carrying the number when nothing was injected into that player.
	UE_API FPlayCheckPlayerInputRecord CopyRecord(int32 PlayerNumber) const;

	// Changes whenever the player's record does.
	UE_API uint32 GetRevision(int32 PlayerNumber) const;

	// Every player number with a record.
	UE_API TArray<int32> GetRecordedPlayers() const;

	// The ticks of DriveId's input the game did not register.
	UE_API int32 GetUnregisteredTicks(int32 PlayerNumber, int32 DriveId, int32 InputIndex) const;

private:
	struct FOpenSpan;
	struct FPlayerState;

	FPlayerState* FindPlayer(int32 PlayerNumber);
	const FPlayerState* FindPlayer(int32 PlayerNumber) const;
	static void AddEvent(FPlayerState& Player, const FPlayCheckInputEvent& Event);
	static void AddUnregistered(FPlayerState& Player, int32 DriveId, int32 InputIndex, TConstArrayView<int64> Frames, const FVector& Value);

	// Whether a drive's record may be dropped: it has ended and owns no open span, whose flagged ticks would land on it.
	static bool CanDropDrive(const FPlayerState& Player, const FPlayCheckRecordedDrive& Drive);

	TMap<int32, TUniquePtr<FPlayerState>> Players;
};

// One event as a saved frame shows it.
struct FPlayCheckInputShownEvent
{
	EPlayCheckInputEventKind Kind = EPlayCheckInputEventKind::Press;
	int64 Frame = 0;
	FVector Value = FVector::ZeroVector;

	// It happened on an engine frame that was not saved, and is shown on the next saved one.
	bool bBetween = false;
};

// One input on one saved frame.
struct FPlayCheckInputChannelFrame
{
	int32 InputIndex = INDEX_NONE;
	bool bHeld = false;
	FVector HeldValue = FVector::ZeroVector;

	// The events first shown on this frame.
	TArray<FPlayCheckInputShownEvent> FreshEvents;

	// Saved frames since the frame that first showed the input's latest event: 0 on that frame, INDEX_NONE once
	// more than the after-effect length have passed or before any event.
	int32 SavedFramesSinceEvent = INDEX_NONE;
	EPlayCheckInputEventKind LastEventKind = EPlayCheckInputEventKind::Press;

	// A press and its release both first shown on this frame, with the input not held on it.
	bool bCarriedTap = false;

	// The game did not register the input on this frame, or on a tick since the previous saved frame.
	bool bUnregistered = false;
};

struct FPlayCheckInputFrameState
{
	// INDEX_NONE for a saved frame with no engine clock, which has no input state.
	int64 EngineFrame = INDEX_NONE;

	// Only the inputs with something to show, in display order.
	TArray<FPlayCheckInputChannelFrame> Channels;
};

struct FPlayCheckInputFrames
{
	// One per saved frame, in the order given.
	TArray<FPlayCheckInputFrameState> Frames;

	// The inputs held or changed between the first and last saved frame, in display order.
	TArray<int32> UsedInputs;
};

namespace UE::PlayCheck
{
	// A key_reach entry is the game's reading of one action while PlayCheck holds one key that feeds it.
	inline constexpr const TCHAR* KeySource = TEXT("key");
	inline constexpr const TCHAR* KeyReachSource = TEXT("key_reach");

	UE_API bool IsKeyReach(const FPlayCheckRecordedInputDesc& Input);

	// A driven key that reaches at least one action, which the display folds into the actions it reaches.
	UE_API bool IsFoldedKey(const FPlayCheckRecordedInputDesc& Input);

	// Display order's first key: 0 for an Axis2D or Axis3D, 1 for a trigger Axis1D, 2 for any other Axis1D,
	// 3 for a Boolean. DeclarationIndex orders inputs within a group.
	UE_API int32 GetInputDisplayGroup(const FPlayCheckRecordedInputDesc& Input);

	// Display order: group, then DeclarationIndex, then the record's index.
	UE_API bool IsBeforeInDisplayOrder(const FPlayCheckPlayerInputRecord& Record, int32 FirstInputIndex, int32 SecondInputIndex);

	// One input of a player: the same asset path when both have one, else the same name. Two actions of one name in
	// different folders are different inputs; the direct fallback, which has no path, is matched by name.
	UE_API bool IsSameRecordedInput(const FString& FirstName, const FString& FirstPath, const FString& SecondName, const FString& SecondPath);

	// One recorded entry: the same Source, ReachingKey and ReachedActionPaths in any order, then the same input by the
	// rule above, so a key driven before and after its reach changed is two entries, each with the reach it had.
	// BeginDrive uses it; the four-argument form stays for the live display, where an action's injected and reading
	// entries must meet on one control.
	UE_API bool IsSameRecordedInput(const FPlayCheckRecordedInputDesc& First, const FPlayCheckRecordedInputDesc& Second);

	// The record's events with a release and a press of one input on the same frame merged into one change
	// carrying the new value, in frame order.
	UE_API TArray<FPlayCheckInputEvent> CollapseInputEvents(const FPlayCheckPlayerInputRecord& Record);

	// Per saved frame, what the record held and what changed. SavedEngineFrames is each saved frame's engine
	// frame in the order the frames are saved (INDEX_NONE for one with no engine clock). An event is first shown
	// on the first saved frame at or after it, marked between when that frame is a later one; events before the
	// first saved frame or after the last are not shown. After-effect ages are counted in saved frames.
	UE_API FPlayCheckInputFrames DeriveInputFrames(const FPlayCheckPlayerInputRecord& Record, TConstArrayView<int64> SavedEngineFrames,
		int32 AfterEffectFrames);
}

#undef UE_API
