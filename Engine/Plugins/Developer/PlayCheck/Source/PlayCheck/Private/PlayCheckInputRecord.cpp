// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckInputRecord.h"
#include "PlayCheckInputManifest.h"
#include "PlayCheckModule.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

namespace PlayCheckInputRecord
{
	constexpr double ValueChangeTolerance = 1e-4;
	constexpr int32 MaxMismatchToleranceFrames = 30;

	TAutoConsoleVariable<int32> CVarMismatchToleranceFrames(
		TEXT("capture.InputDisplay.MismatchToleranceFrames"),
		1,
		TEXT("How many consecutive ticks an injected Enhanced Input action may go unregistered by the game before those ticks ")
		TEXT("are flagged as not registered (0..30, default 1). It allows the engine's one-tick delay in applying injected input; ")
		TEXT("a held input the game never registers at all is flagged whatever this is. A flag is a diagnostic only: the drive keeps running."),
		ECVF_Default);

	int32 GetMismatchToleranceFrames()
	{
		return FMath::Clamp(CVarMismatchToleranceFrames.GetValueOnGameThread(), 0, MaxMismatchToleranceFrames);
	}

	// Newest first: the drive a tick belongs to is almost always one of the last few a player ran.
	int32 FindRecordedDriveIndex(const TArray<FPlayCheckRecordedDrive>& Drives, const int32 DriveId)
	{
		for (int32 DriveIndex = Drives.Num() - 1; DriveIndex >= 0; --DriveIndex)
		{
			if (Drives[DriveIndex].DriveId == DriveId)
			{
				return DriveIndex;
			}
		}
		return INDEX_NONE;
	}
}

// ============================================================================
// FPlayCheckRegistrationTracker
// ============================================================================

FPlayCheckRegistrationTracker::FPlayCheckRegistrationTracker(const bool bInBoolean, const int32 InToleranceFrames)
	: bBoolean(bInBoolean)
	, ToleranceFrames(InToleranceFrames)
{
	check(InToleranceFrames >= 0);
}

TArray<int64> FPlayCheckRegistrationTracker::Observe(const int64 Frame, const bool bRegistered)
{
	if (bRegistered || (bBoolean && bEverRegistered))
	{
		bEverRegistered = true;
		UnregisteredRun.Reset();
		bRunFlagged = false;
		return TArray<int64>();
	}
	UnregisteredRun.Add(Frame);
	if (bRunFlagged)
	{
		return TArray<int64>({ Frame });
	}
	if (UnregisteredRun.Num() > ToleranceFrames)
	{
		bRunFlagged = true;
		return UnregisteredRun;
	}
	return TArray<int64>();
}

TArray<int64> FPlayCheckRegistrationTracker::Finish()
{
	TArray<int64> Owed;
	if (!bEverRegistered && !bRunFlagged)
	{
		Owed = MoveTemp(UnregisteredRun);
	}
	UnregisteredRun.Reset();
	bRunFlagged = false;
	return Owed;
}

// ============================================================================
// FPlayCheckInputRecorder
// ============================================================================

struct FPlayCheckInputRecorder::FOpenSpan
{
	int32 DriveId = 0;
	FVector LastValue = FVector::ZeroVector;
	TOptional<FPlayCheckRegistrationTracker> Tracker;
};

struct FPlayCheckInputRecorder::FPlayerState
{
	FPlayCheckPlayerInputRecord Record;
	TMap<int32, FOpenSpan> OpenSpans;
	// The inputs each running drive has already warned about, so a drive warns once per input.
	TMap<int32, TSet<int32>> WarnedInputsByDrive;
	uint32 Revision = 0;
};

FPlayCheckInputRecorder::FPlayCheckInputRecorder() = default;
FPlayCheckInputRecorder::~FPlayCheckInputRecorder() = default;

FPlayCheckInputRecorder::FPlayerState* FPlayCheckInputRecorder::FindPlayer(const int32 PlayerNumber)
{
	TUniquePtr<FPlayerState>* const Player = Players.Find(PlayerNumber);
	return Player != nullptr ? Player->Get() : nullptr;
}

const FPlayCheckInputRecorder::FPlayerState* FPlayCheckInputRecorder::FindPlayer(const int32 PlayerNumber) const
{
	const TUniquePtr<FPlayerState>* const Player = Players.Find(PlayerNumber);
	return Player != nullptr ? Player->Get() : nullptr;
}

TArray<int32> FPlayCheckInputRecorder::BeginDrive(const int32 PlayerNumber, const FString& PlayerWorld, const int32 DriveId, const int64 StartFrame,
	const TConstArrayView<FPlayCheckRecordedInputDesc> Inputs)
{
	check(IsInGameThread());
	TUniquePtr<FPlayerState>& Slot = Players.FindOrAdd(PlayerNumber);
	if (Slot.IsValid() && Slot->Record.PlayerWorld != PlayerWorld)
	{
		UE_LOGF(LogPlayCheck, Log, "input record: player %d now plays in %ls rather than %ls, so its record of %d input(s) and %d event(s) starts again",
			PlayerNumber, *PlayerWorld, *Slot->Record.PlayerWorld, Slot->Record.Inputs.Num(), Slot->Record.Events.Num());
		const uint32 Revision = Slot->Revision;
		Slot = MakeUnique<FPlayerState>();
		Slot->Revision = Revision;
	}
	if (!Slot.IsValid())
	{
		Slot = MakeUnique<FPlayerState>();
	}
	FPlayerState& Player = *Slot;
	Player.Record.PlayerNumber = PlayerNumber;
	Player.Record.PlayerWorld = PlayerWorld;

	TArray<int32> Indices;
	for (const FPlayCheckRecordedInputDesc& Input : Inputs)
	{
		int32 InputIndex = Player.Record.Inputs.IndexOfByPredicate([&Input](const FPlayCheckRecordedInputDesc& Recorded)
		{
			return UE::PlayCheck::IsSameRecordedInput(Recorded, Input);
		});
		if (InputIndex == INDEX_NONE)
		{
			InputIndex = Player.Record.Inputs.Add(Input);
		}
		else
		{
			Player.Record.Inputs[InputIndex].AskedName = Input.AskedName;
		}
		Indices.Add(InputIndex);
	}

	FPlayCheckRecordedDrive& Drive = Player.Record.Drives.AddDefaulted_GetRef();
	Drive.DriveId = DriveId;
	Drive.StartFrame = StartFrame;
	Drive.EndFrame = StartFrame;
	Drive.Outcome = TEXT("running");
	Drive.InputIndices = Indices;
	Drive.UnregisteredTicks.Init(0, Indices.Num());
	if (Player.Record.Drives.Num() > MaxDrivesPerPlayer)
	{
		TSet<int32> Dropped;
		for (const FPlayCheckRecordedDrive& Recorded : Player.Record.Drives)
		{
			if (Dropped.Num() >= Player.Record.Drives.Num() / 2)
			{
				break;
			}
			if (CanDropDrive(Player, Recorded))
			{
				Dropped.Add(Recorded.DriveId);
			}
		}
		Player.Record.Drives.RemoveAll([&Dropped](const FPlayCheckRecordedDrive& Recorded) { return Dropped.Contains(Recorded.DriveId); });
		UE_LOGF(LogPlayCheck, Log, "input record: player %d reached %d recorded drives, so its oldest %d ended ones were dropped; %d remain",
			PlayerNumber, MaxDrivesPerPlayer + 1, Dropped.Num(), Player.Record.Drives.Num());
	}
	++Player.Revision;
	UE_LOGF(LogPlayCheck, Verbose, "input record: drive %d on player %d records %d input(s) from frame %lld", DriveId, PlayerNumber, Indices.Num(), StartFrame);
	return Indices;
}

void FPlayCheckInputRecorder::AddEvent(FPlayerState& Player, const FPlayCheckInputEvent& Event)
{
	TArray<FPlayCheckInputEvent>& Events = Player.Record.Events;
	// Events arrive almost in frame order: a channel closed by one drive can land a frame ahead of another drive's tick.
	int32 InsertIndex = Events.Num();
	while (InsertIndex > 0 && Events[InsertIndex - 1].Frame > Event.Frame)
	{
		--InsertIndex;
	}
	FPlayCheckInputEvent& Inserted = Events.Insert_GetRef(Event, InsertIndex);
	Inserted.Sequence = ++Player.Record.LastEventSequence;
	UE_LOGF(LogPlayCheck, VeryVerbose, "input record: player %d event %llu: %ls %ls (%ls, entry %d) on frame %lld at %ls", Player.Record.PlayerNumber,
		Inserted.Sequence, UE::PlayCheck::GetInputEventKindName(Event.Kind), *Player.Record.Inputs[Event.InputIndex].Name,
		*Player.Record.Inputs[Event.InputIndex].Source, Event.InputIndex, Event.Frame, *Event.Value.ToCompactString());
	if (Events.Num() > MaxEventsPerPlayer)
	{
		const int32 Dropped = Events.Num() / 2;
		// An input still held across the cut keeps the event that holds it, at its own frame: a held input that does not
		// change has no later event, so without it every frame after the cut would read the input as released.
		TMap<int32, FPlayCheckInputEvent> HeldAcrossCut;
		for (int32 EventIndex = 0; EventIndex < Dropped; ++EventIndex)
		{
			const FPlayCheckInputEvent& DroppedEvent = Events[EventIndex];
			if (DroppedEvent.Kind == EPlayCheckInputEventKind::Release)
			{
				HeldAcrossCut.Remove(DroppedEvent.InputIndex);
			}
			else
			{
				HeldAcrossCut.Add(DroppedEvent.InputIndex, DroppedEvent);
			}
		}
		UE_LOGF(LogPlayCheck, Warning,
			"input record: player %d reached %d recorded input events, so its oldest %d (frames %lld..%lld) were dropped, keeping the events of the %d "
			"input(s) still held across them; captures filmed over those frames lose their input data",
			Player.Record.PlayerNumber, Events.Num(), Dropped, Events[0].Frame, Events[Dropped - 1].Frame, HeldAcrossCut.Num());
		Events.RemoveAt(0, Dropped);
		const int64 OldestKept = Events[0].Frame;
		TArray<FPlayCheckInputEvent> KeptEvents;
		HeldAcrossCut.GenerateValueArray(KeptEvents);
		KeptEvents.Sort([](const FPlayCheckInputEvent& First, const FPlayCheckInputEvent& Second)
		{
			return First.Frame != Second.Frame ? First.Frame < Second.Frame : First.Sequence < Second.Sequence;
		});
		Events.Insert(MoveTemp(KeptEvents), 0);
		// The drives and unregistered ranges over the dropped frames go with them; a running drive is kept, since its
		// ticks still land on it, and so is one that still owns an open span, whose flagged ticks still land on it.
		Player.Record.Unregistered.RemoveAll([OldestKept](const FPlayCheckInputRange& Range) { return Range.LastFrame < OldestKept; });
		Player.Record.Drives.RemoveAll([OldestKept, &Player](const FPlayCheckRecordedDrive& Drive)
		{
			return Drive.EndFrame < OldestKept && CanDropDrive(Player, Drive);
		});
	}
}

bool FPlayCheckInputRecorder::CanDropDrive(const FPlayerState& Player, const FPlayCheckRecordedDrive& Drive)
{
	return Drive.Outcome != TEXT("running")
		&& !Algo::AnyOf(Player.OpenSpans, [&Drive](const TPair<int32, FOpenSpan>& Span) { return Span.Value.DriveId == Drive.DriveId; });
}

void FPlayCheckInputRecorder::AddUnregistered(FPlayerState& Player, const int32 DriveId, const int32 InputIndex, const TConstArrayView<int64> Frames,
	const FVector& Value)
{
	TArray<FPlayCheckInputRange>& Ranges = Player.Record.Unregistered;
	int32 Added = 0;
	for (const int64 Frame : Frames)
	{
		FPlayCheckInputRange* const Last = [&Ranges, InputIndex]() -> FPlayCheckInputRange*
		{
			for (int32 RangeIndex = Ranges.Num() - 1; RangeIndex >= 0; --RangeIndex)
			{
				if (Ranges[RangeIndex].InputIndex == InputIndex)
				{
					return &Ranges[RangeIndex];
				}
			}
			return nullptr;
		}();
		if (Last != nullptr && Frame >= Last->FirstFrame && Frame <= Last->LastFrame)
		{
			continue;
		}
		++Added;
		if (Last != nullptr && Frame == Last->LastFrame + 1)
		{
			Last->LastFrame = Frame;
			continue;
		}
		FPlayCheckInputRange& Range = Ranges.AddDefaulted_GetRef();
		Range.InputIndex = InputIndex;
		Range.FirstFrame = Frame;
		Range.LastFrame = Frame;
	}

	const FString& InputName = Player.Record.Inputs[InputIndex].Name;
	const int32 DriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player.Record.Drives, DriveId);
	check(DriveIndex != INDEX_NONE);
	FPlayCheckRecordedDrive* const Drive = &Player.Record.Drives[DriveIndex];
	const int32 Position = Drive->InputIndices.IndexOfByKey(InputIndex);
	check(Position != INDEX_NONE);
	Drive->UnregisteredTicks[Position] += Added;

	bool bAlreadyWarned = false;
	Player.WarnedInputsByDrive.FindOrAdd(DriveId).Add(InputIndex, &bAlreadyWarned);
	if (!bAlreadyWarned && !Frames.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"drive %d on player %d: the game did not register %ls on frame %lld (value sent %ls) -- the drive keeps running, and every such frame is flagged in the capture manifest's input_unregistered and in the drive result's UnregisteredFrames",
			DriveId, Player.Record.PlayerNumber, *InputName, Frames[0], *Value.ToCompactString());
	}
}

void FPlayCheckInputRecorder::RecordTick(const int32 PlayerNumber, const int32 DriveId, const int32 InputIndex, const int64 Frame,
	const FPlayCheckRecordedInputState& State)
{
	check(IsInGameThread());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	check(Player->Record.Inputs.IsValidIndex(InputIndex));
	const FPlayCheckRecordedInputDesc& Input = Player->Record.Inputs[InputIndex];

	FOpenSpan* Span = Player->OpenSpans.Find(InputIndex);
	if (Span == nullptr)
	{
		Span = &Player->OpenSpans.Add(InputIndex);
		Span->DriveId = DriveId;
		Span->LastValue = State.Value;
		if (Input.bReadsGameRegistration)
		{
			Span->Tracker.Emplace(Input.ValueType == EPlayCheckInputValueType::Boolean, PlayCheckInputRecord::GetMismatchToleranceFrames());
		}
		AddEvent(*Player, FPlayCheckInputEvent{ Frame, InputIndex, EPlayCheckInputEventKind::Press, State.Value, FPlatformTime::Seconds() });
	}
	else if (!State.Value.Equals(Span->LastValue, PlayCheckInputRecord::ValueChangeTolerance))
	{
		Span->LastValue = State.Value;
		AddEvent(*Player, FPlayCheckInputEvent{ Frame, InputIndex, EPlayCheckInputEventKind::Change, State.Value, FPlatformTime::Seconds() });
	}

	const int32 DriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player->Record.Drives, DriveId);
	check(DriveIndex != INDEX_NONE);
	Player->Record.Drives[DriveIndex].EndFrame = FMath::Max(Player->Record.Drives[DriveIndex].EndFrame, Frame);

	if (Span->Tracker.IsSet() && State.GameRegistered.IsSet())
	{
		const TArray<int64> Flagged = Span->Tracker->Observe(Frame, State.GameRegistered.GetValue());
		if (!Flagged.IsEmpty())
		{
			AddUnregistered(*Player, Span->DriveId, InputIndex, Flagged, State.Value);
		}
	}
	++Player->Revision;
}

void FPlayCheckInputRecorder::CloseInput(const int32 PlayerNumber, const int32 DriveId, const int32 InputIndex, const int64 FirstFrameWithout)
{
	check(IsInGameThread());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	FOpenSpan* const Span = Player->OpenSpans.Find(InputIndex);
	// A channel that never carried a tick opened no span; one whose input another drive holds now is not this drive's.
	if (Span == nullptr || Span->DriveId != DriveId)
	{
		return;
	}
	if (Span->Tracker.IsSet())
	{
		const TArray<int64> Owed = Span->Tracker->Finish();
		if (!Owed.IsEmpty())
		{
			AddUnregistered(*Player, Span->DriveId, InputIndex, Owed, Span->LastValue);
		}
	}
	AddEvent(*Player, FPlayCheckInputEvent{ FirstFrameWithout, InputIndex, EPlayCheckInputEventKind::Release, Span->LastValue, FPlatformTime::Seconds() });
	Player->OpenSpans.Remove(InputIndex);
	++Player->Revision;
}

void FPlayCheckInputRecorder::HandOverInput(const int32 PlayerNumber, const int32 DriveId, const int32 NewDriveId, const int32 InputIndex)
{
	check(IsInGameThread());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	FOpenSpan* const Span = Player->OpenSpans.Find(InputIndex);
	if (Span == nullptr || Span->DriveId != DriveId)
	{
		UE_LOGF(LogPlayCheck, Verbose, "input record: drive %d on player %d has no open span on %ls to hand to drive %d, which opens its own",
			DriveId, PlayerNumber, *Player->Record.Inputs[InputIndex].Name, NewDriveId);
		return;
	}
	const int32 NewDriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player->Record.Drives, NewDriveId);
	check(NewDriveIndex != INDEX_NONE && Player->Record.Drives[NewDriveIndex].InputIndices.Contains(InputIndex));
	// Settled before the span changes hands, so the old drive's count is final, before its result is read, and the new drive's
	// own tolerance starts from its first reading.
	if (Span->Tracker.IsSet())
	{
		const TArray<int64> Owed = Span->Tracker->Finish();
		if (!Owed.IsEmpty())
		{
			AddUnregistered(*Player, DriveId, InputIndex, Owed, Span->LastValue);
		}
	}
	Span->DriveId = NewDriveId;
	++Player->Revision;
	UE_LOGF(LogPlayCheck, Verbose, "input record: player %d's %ls (entry %d) passes from drive %d to drive %d, held on", PlayerNumber,
		*Player->Record.Inputs[InputIndex].Name, InputIndex, DriveId, NewDriveId);
}

void FPlayCheckInputRecorder::RecordRegistration(const int32 PlayerNumber, const int32 DriveId, const int32 InputIndex, const int64 Frame, const bool bRegistered)
{
	check(IsInGameThread());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	FOpenSpan* const Span = Player->OpenSpans.Find(InputIndex);
	if (Span == nullptr || Span->DriveId != DriveId || !Span->Tracker.IsSet())
	{
		return;
	}
	const TArray<int64> Flagged = Span->Tracker->Observe(Frame, bRegistered);
	if (!Flagged.IsEmpty())
	{
		AddUnregistered(*Player, DriveId, InputIndex, Flagged, Span->LastValue);
	}
	++Player->Revision;
}

void FPlayCheckInputRecorder::RecordPlayerBlocked(const int32 PlayerNumber, const int32 DriveId, const int64 Frame, const TConstArrayView<FString> Reasons)
{
	check(IsInGameThread());
	check(!Reasons.IsEmpty());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	const int32 DriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player->Record.Drives, DriveId);
	check(DriveIndex != INDEX_NONE);
	TArray<FPlayCheckBlockedRange>& Ranges = Player->Record.Drives[DriveIndex].PlayerBlocked;
	if (!Ranges.IsEmpty() && Ranges.Last().LastFrame + 1 == Frame && Ranges.Last().Reasons == Reasons)
	{
		Ranges.Last().LastFrame = Frame;
	}
	else
	{
		Ranges.Add({ .FirstFrame = Frame, .LastFrame = Frame, .Reasons = TArray<FString>(Reasons) });
		UE_LOGF(LogPlayCheck, Verbose, "input record: drive %d on player %d reaches the game on frame %lld where a real player's input would not (%ls)",
			DriveId, PlayerNumber, Frame, *FString::Join(Reasons, TEXT(", ")));
	}
	++Player->Revision;
}

void FPlayCheckInputRecorder::EndDrive(const int32 PlayerNumber, const int32 DriveId, const int64 EndFrame, const FString& Outcome, const FString& Error)
{
	check(IsInGameThread());
	FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	const int32 DriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player->Record.Drives, DriveId);
	check(DriveIndex != INDEX_NONE);
	FPlayCheckRecordedDrive* const Drive = &Player->Record.Drives[DriveIndex];
	// A queued tick recorded after a cancel is already past EndFrame.
	Drive->EndFrame = FMath::Max(Drive->EndFrame, EndFrame);
	Drive->Outcome = Outcome;
	Drive->Error = Error;
	Player->WarnedInputsByDrive.Remove(DriveId);
	++Player->Revision;
	int32 UnregisteredTotal = 0;
	for (const int32 Ticks : Drive->UnregisteredTicks)
	{
		UnregisteredTotal += Ticks;
	}
	UE_LOGF(LogPlayCheck, Verbose, "input record: drive %d on player %d ended %ls on frame %lld; %d tick(s) were not registered by the game",
		DriveId, PlayerNumber, *Outcome, EndFrame, UnregisteredTotal);
}

const FPlayCheckPlayerInputRecord* FPlayCheckInputRecorder::FindRecord(const int32 PlayerNumber) const
{
	const FPlayerState* const Player = FindPlayer(PlayerNumber);
	return Player != nullptr ? &Player->Record : nullptr;
}

FPlayCheckPlayerInputRecord FPlayCheckInputRecorder::CopyRecord(const int32 PlayerNumber) const
{
	check(IsInGameThread());
	if (const FPlayCheckPlayerInputRecord* const Record = FindRecord(PlayerNumber))
	{
		return *Record;
	}
	FPlayCheckPlayerInputRecord Empty;
	Empty.PlayerNumber = PlayerNumber;
	return Empty;
}

uint32 FPlayCheckInputRecorder::GetRevision(const int32 PlayerNumber) const
{
	const FPlayerState* const Player = FindPlayer(PlayerNumber);
	return Player != nullptr ? Player->Revision : 0;
}

TArray<int32> FPlayCheckInputRecorder::GetRecordedPlayers() const
{
	TArray<int32> PlayerNumbers;
	Players.GetKeys(PlayerNumbers);
	return PlayerNumbers;
}

int32 FPlayCheckInputRecorder::GetUnregisteredTicks(const int32 PlayerNumber, const int32 DriveId, const int32 InputIndex) const
{
	const FPlayerState* const Player = FindPlayer(PlayerNumber);
	check(Player);
	const int32 DriveIndex = PlayCheckInputRecord::FindRecordedDriveIndex(Player->Record.Drives, DriveId);
	check(DriveIndex != INDEX_NONE);
	const FPlayCheckRecordedDrive* const Drive = &Player->Record.Drives[DriveIndex];
	const int32 Position = Drive->InputIndices.IndexOfByKey(InputIndex);
	check(Position != INDEX_NONE);
	return Drive->UnregisteredTicks[Position];
}

// ============================================================================
// Derivation
// ============================================================================

int32 UE::PlayCheck::GetInputDisplayGroup(const FPlayCheckRecordedInputDesc& Input)
{
	switch (Input.ValueType)
	{
	case EPlayCheckInputValueType::Axis2D:
	case EPlayCheckInputValueType::Axis3D:
		return 0;
	case EPlayCheckInputValueType::Axis1D:
		return Input.bTriggerAxis ? 1 : 2;
	case EPlayCheckInputValueType::Boolean:
		return 3;
	}
	checkNoEntry();
	return 3;
}

bool UE::PlayCheck::IsBeforeInDisplayOrder(const FPlayCheckPlayerInputRecord& Record, const int32 FirstInputIndex, const int32 SecondInputIndex)
{
	const FPlayCheckRecordedInputDesc& First = Record.Inputs[FirstInputIndex];
	const FPlayCheckRecordedInputDesc& Second = Record.Inputs[SecondInputIndex];
	const int32 FirstGroup = GetInputDisplayGroup(First);
	const int32 SecondGroup = GetInputDisplayGroup(Second);
	if (FirstGroup != SecondGroup)
	{
		return FirstGroup < SecondGroup;
	}
	if (First.DeclarationIndex != Second.DeclarationIndex)
	{
		return First.DeclarationIndex < Second.DeclarationIndex;
	}
	return FirstInputIndex < SecondInputIndex;
}

bool UE::PlayCheck::IsSameRecordedInput(const FString& FirstName, const FString& FirstPath, const FString& SecondName, const FString& SecondPath)
{
	if (!FirstPath.IsEmpty() && !SecondPath.IsEmpty())
	{
		return FirstPath == SecondPath;
	}
	return FirstPath.IsEmpty() == SecondPath.IsEmpty() && FirstName == SecondName;
}

bool UE::PlayCheck::IsSameRecordedInput(const FPlayCheckRecordedInputDesc& First, const FPlayCheckRecordedInputDesc& Second)
{
	const bool bSameReach = First.ReachedActionPaths.Num() == Second.ReachedActionPaths.Num()
		&& Algo::AllOf(First.ReachedActionPaths, [&Second](const FString& Path) { return Second.ReachedActionPaths.Contains(Path); });
	return First.Source == Second.Source && First.ReachingKey == Second.ReachingKey && bSameReach
		&& IsSameRecordedInput(First.Name, First.Path, Second.Name, Second.Path);
}

bool UE::PlayCheck::IsKeyReach(const FPlayCheckRecordedInputDesc& Input)
{
	return Input.Source == KeyReachSource;
}

bool UE::PlayCheck::IsFoldedKey(const FPlayCheckRecordedInputDesc& Input)
{
	return Input.Source == KeySource && !Input.ReachedActionPaths.IsEmpty();
}

TArray<FPlayCheckInputEvent> UE::PlayCheck::CollapseInputEvents(const FPlayCheckPlayerInputRecord& Record)
{
	TArray<FPlayCheckInputEvent> Collapsed;
	Collapsed.Reserve(Record.Events.Num());
	for (const FPlayCheckInputEvent& Event : Record.Events)
	{
		bool bMerged = false;
		if (Event.Kind != EPlayCheckInputEventKind::Change)
		{
			const EPlayCheckInputEventKind Partner = Event.Kind == EPlayCheckInputEventKind::Press ? EPlayCheckInputEventKind::Release : EPlayCheckInputEventKind::Press;
			for (int32 CollapsedIndex = Collapsed.Num() - 1; CollapsedIndex >= 0 && Collapsed[CollapsedIndex].Frame == Event.Frame; --CollapsedIndex)
			{
				FPlayCheckInputEvent& Candidate = Collapsed[CollapsedIndex];
				if (Candidate.InputIndex == Event.InputIndex && Candidate.Kind == Partner)
				{
					// The input never went idle: one change to the pressed value.
					if (Event.Kind == EPlayCheckInputEventKind::Press)
					{
						Candidate.Value = Event.Value;
						Candidate.WallSeconds = Event.WallSeconds;
					}
					Candidate.Kind = EPlayCheckInputEventKind::Change;
					bMerged = true;
					break;
				}
			}
		}
		if (!bMerged)
		{
			Collapsed.Add(Event);
		}
	}
	return Collapsed;
}

FPlayCheckInputFrames UE::PlayCheck::DeriveInputFrames(const FPlayCheckPlayerInputRecord& Record, const TConstArrayView<int64> SavedEngineFrames,
	const int32 AfterEffectFrames)
{
	FPlayCheckInputFrames Result;
	Result.Frames.SetNum(SavedEngineFrames.Num());
	int64 FirstSaved = TNumericLimits<int64>::Max();
	int64 LastSaved = TNumericLimits<int64>::Lowest();
	for (int32 FrameIndex = 0; FrameIndex < SavedEngineFrames.Num(); ++FrameIndex)
	{
		const int64 EngineFrame = SavedEngineFrames[FrameIndex];
		if (EngineFrame < 0)
		{
			Result.Frames[FrameIndex].EngineFrame = INDEX_NONE;
			continue;
		}
		Result.Frames[FrameIndex].EngineFrame = EngineFrame;
		FirstSaved = FMath::Min(FirstSaved, EngineFrame);
		LastSaved = FMath::Max(LastSaved, EngineFrame);
	}
	if (FirstSaved > LastSaved)
	{
		return Result;
	}

	const TArray<FPlayCheckInputEvent> Events = CollapseInputEvents(Record);
	const int32 InputCount = Record.Inputs.Num();

	// Each event's first saved frame: the first one at or after it. Saved frames are in engine-frame order.
	TArray<int32> ShownIndex;
	ShownIndex.Init(INDEX_NONE, Events.Num());
	int32 Pointer = 0;
	for (int32 EventIndex = 0; EventIndex < Events.Num(); ++EventIndex)
	{
		const int64 EventFrame = Events[EventIndex].Frame;
		if (EventFrame < FirstSaved || EventFrame > LastSaved)
		{
			continue;
		}
		while (Pointer < SavedEngineFrames.Num() && SavedEngineFrames[Pointer] < EventFrame)
		{
			++Pointer;
		}
		if (Pointer < SavedEngineFrames.Num())
		{
			ShownIndex[EventIndex] = Pointer;
		}
	}

	TArray<TArray<int32>> EventsByInput;
	TArray<TArray<int32>> ShownEventsByInput;
	EventsByInput.SetNum(InputCount);
	ShownEventsByInput.SetNum(InputCount);
	for (int32 EventIndex = 0; EventIndex < Events.Num(); ++EventIndex)
	{
		const int32 InputIndex = Events[EventIndex].InputIndex;
		check(Record.Inputs.IsValidIndex(InputIndex));
		EventsByInput[InputIndex].Add(EventIndex);
		if (ShownIndex[EventIndex] != INDEX_NONE)
		{
			ShownEventsByInput[InputIndex].Add(EventIndex);
		}
	}

	// The event holding an input's state at an engine frame: its last event at or before it.
	const auto LastEventAtOrBefore = [&Events, &EventsByInput](const int32 InputIndex, const int64 EngineFrame) -> const FPlayCheckInputEvent*
	{
		const FPlayCheckInputEvent* Found = nullptr;
		for (const int32 EventIndex : EventsByInput[InputIndex])
		{
			if (Events[EventIndex].Frame > EngineFrame)
			{
				break;
			}
			Found = &Events[EventIndex];
		}
		return Found;
	};
	const auto IsHeldEvent = [](const FPlayCheckInputEvent* const Event)
	{
		return Event != nullptr && Event->Kind != EPlayCheckInputEventKind::Release;
	};

	for (int32 InputIndex = 0; InputIndex < InputCount; ++InputIndex)
	{
		const bool bHeldAtStart = IsHeldEvent(LastEventAtOrBefore(InputIndex, FirstSaved));
		const bool bChangedInside = EventsByInput[InputIndex].ContainsByPredicate(
			[&Events, FirstSaved, LastSaved](const int32 EventIndex) { return Events[EventIndex].Frame >= FirstSaved && Events[EventIndex].Frame <= LastSaved; });
		if (bHeldAtStart || bChangedInside)
		{
			Result.UsedInputs.Add(InputIndex);
		}
	}
	Result.UsedInputs.Sort([&Record](const int32 First, const int32 Second) { return IsBeforeInDisplayOrder(Record, First, Second); });

	// Per input, how many of its events are at or before the saved frame being read, and how many of its shown events are
	// shown by then. Saved frames ascend, so each cursor only moves forward, once over the record for the whole capture.
	TArray<int32> HeldCursors;
	HeldCursors.Init(0, InputCount);
	TArray<int32> ShownCursors;
	ShownCursors.Init(0, InputCount);

	int64 PreviousSaved = INDEX_NONE;
	for (int32 FrameIndex = 0; FrameIndex < SavedEngineFrames.Num(); ++FrameIndex)
	{
		const int64 EngineFrame = SavedEngineFrames[FrameIndex];
		if (EngineFrame < 0)
		{
			continue;
		}
		FPlayCheckInputFrameState& FrameState = Result.Frames[FrameIndex];
		for (const int32 InputIndex : Result.UsedInputs)
		{
			FPlayCheckInputChannelFrame Channel;
			Channel.InputIndex = InputIndex;
			const TArray<int32>& InputEvents = EventsByInput[InputIndex];
			int32& HeldCursor = HeldCursors[InputIndex];
			while (HeldCursor < InputEvents.Num() && Events[InputEvents[HeldCursor]].Frame <= EngineFrame)
			{
				++HeldCursor;
			}
			const FPlayCheckInputEvent* const HeldBy = HeldCursor > 0 ? &Events[InputEvents[HeldCursor - 1]] : nullptr;
			Channel.bHeld = IsHeldEvent(HeldBy);
			Channel.HeldValue = Channel.bHeld ? HeldBy->Value : FVector::ZeroVector;

			int32 LastShownIndex = INDEX_NONE;
			const TArray<int32>& ShownEvents = ShownEventsByInput[InputIndex];
			int32& ShownCursor = ShownCursors[InputIndex];
			while (ShownCursor < ShownEvents.Num() && ShownIndex[ShownEvents[ShownCursor]] <= FrameIndex)
			{
				const FPlayCheckInputEvent& Event = Events[ShownEvents[ShownCursor]];
				if (ShownIndex[ShownEvents[ShownCursor]] == FrameIndex)
				{
					Channel.FreshEvents.Add(FPlayCheckInputShownEvent{ Event.Kind, Event.Frame, Event.Value, Event.Frame != EngineFrame });
				}
				++ShownCursor;
			}
			if (ShownCursor > 0)
			{
				LastShownIndex = ShownIndex[ShownEvents[ShownCursor - 1]];
				Channel.LastEventKind = Events[ShownEvents[ShownCursor - 1]].Kind;
			}
			if (LastShownIndex != INDEX_NONE && FrameIndex - LastShownIndex <= AfterEffectFrames)
			{
				Channel.SavedFramesSinceEvent = FrameIndex - LastShownIndex;
			}
			Channel.bCarriedTap = !Channel.bHeld
				&& Channel.FreshEvents.ContainsByPredicate([](const FPlayCheckInputShownEvent& Event) { return Event.Kind == EPlayCheckInputEventKind::Press; })
				&& Channel.FreshEvents.ContainsByPredicate([](const FPlayCheckInputShownEvent& Event) { return Event.Kind == EPlayCheckInputEventKind::Release; });
			Channel.bUnregistered = Record.Unregistered.ContainsByPredicate([InputIndex, EngineFrame, PreviousSaved](const FPlayCheckInputRange& Range)
			{
				return Range.InputIndex == InputIndex
					&& ((Range.FirstFrame <= EngineFrame && EngineFrame <= Range.LastFrame)
						|| (PreviousSaved != INDEX_NONE && Range.LastFrame > PreviousSaved && Range.LastFrame < EngineFrame));
			});
			if (Channel.bHeld || !Channel.FreshEvents.IsEmpty() || Channel.SavedFramesSinceEvent != INDEX_NONE || Channel.bUnregistered)
			{
				FrameState.Channels.Add(MoveTemp(Channel));
			}
		}
		PreviousSaved = EngineFrame;
	}
	return Result;
}
