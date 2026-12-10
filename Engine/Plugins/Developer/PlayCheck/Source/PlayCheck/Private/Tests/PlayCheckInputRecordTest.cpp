// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "PlayCheckInputManifest.h"
#include "PlayCheckInputRecord.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckInputRecordTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	FPlayCheckRecordedInputDesc MakeInput(const TCHAR* const Name, const EPlayCheckInputValueType ValueType, const int32 DeclarationIndex,
		const bool bTriggerAxis = false)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Name;
		Input.AskedName = Name;
		Input.Source = TEXT("enhanced_input");
		Input.ValueType = ValueType;
		Input.DeclarationIndex = DeclarationIndex;
		Input.bTriggerAxis = bTriggerAxis;
		return Input;
	}

	void AddRecordedEvent(FPlayCheckPlayerInputRecord& Record, const int64 Frame, const int32 InputIndex, const EPlayCheckInputEventKind Kind, const FVector& Value)
	{
		Record.Events.Add(FPlayCheckInputEvent{ Frame, InputIndex, Kind, Value, 0.0 });
	}

	// Every Step-th engine frame from First to Last, as a capture at every=Step saves them.
	TArray<int64> SavedFrames(const int64 First, const int64 Last, const int64 Step)
	{
		TArray<int64> Frames;
		for (int64 Frame = First; Frame <= Last; Frame += Step)
		{
			Frames.Add(Frame);
		}
		return Frames;
	}

	const FPlayCheckInputChannelFrame* FindChannel(const FPlayCheckInputFrameState& Frame, const int32 InputIndex)
	{
		return Frame.Channels.FindByPredicate([InputIndex](const FPlayCheckInputChannelFrame& Channel) { return Channel.InputIndex == InputIndex; });
	}

	// The saved-frame age of InputIndex on each frame, INDEX_NONE where the input shows nothing.
	TArray<int32> AgesOf(const FPlayCheckInputFrames& Frames, const int32 InputIndex)
	{
		TArray<int32> Ages;
		for (const FPlayCheckInputFrameState& Frame : Frames.Frames)
		{
			const FPlayCheckInputChannelFrame* const Channel = FindChannel(Frame, InputIndex);
			Ages.Add(Channel != nullptr ? Channel->SavedFramesSinceEvent : INDEX_NONE);
		}
		return Ages;
	}
}

// A 30-tick hold recorded through the recorder is held on exactly its 30 frames at every=1, with its press and
// release shown on their own frames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDerivationTest, "PlayCheck.Input.Derivation", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputDerivationTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	FPlayCheckInputRecorder Recorder;
	const FPlayCheckRecordedInputDesc Move = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	const TArray<int32> Indices = Recorder.BeginDrive(2, TEXT("/Game/UEDPIE_2_Map"), 7, 100, TArray<FPlayCheckRecordedInputDesc>({ Move }));
	TestEqual(TEXT("one input index"), Indices.Num(), 1);
	const FPlayCheckRecordedInputState State{ FVector(0.0, 1.0, 0.0), TOptional<bool>() };
	for (int64 Frame = 101; Frame <= 130; ++Frame)
	{
		Recorder.RecordTick(2, 7, Indices[0], Frame, State);
	}
	Recorder.CloseInput(2, 7, Indices[0], 131);
	Recorder.EndDrive(2, 7, 130, TEXT("completed"), FString());

	const FPlayCheckPlayerInputRecord Record = Recorder.CopyRecord(2);
	TestEqual(TEXT("press and release recorded"), Record.Events.Num(), 2);
	TestTrue(TEXT("press on the first tick"), Record.Events.Num() == 2 && Record.Events[0].Kind == EPlayCheckInputEventKind::Press && Record.Events[0].Frame == 101);
	TestTrue(TEXT("release on the first tick without"), Record.Events.Num() == 2 && Record.Events[1].Kind == EPlayCheckInputEventKind::Release && Record.Events[1].Frame == 131);
	TestTrue(TEXT("drive recorded"), Record.Drives.Num() == 1 && Record.Drives[0].Outcome == TEXT("completed") && Record.Drives[0].EndFrame == 130);
	TestEqual(TEXT("an undriven player's copy is empty and carries its number"), Recorder.CopyRecord(3).PlayerNumber, 3);
	TestTrue(TEXT("revision moves"), Recorder.GetRevision(2) > 0);

	const TArray<int64> Saved = SavedFrames(90, 140, 1);
	const FPlayCheckInputFrames Frames = UE::PlayCheck::DeriveInputFrames(Record, Saved, 5);
	int32 HeldFrames = 0;
	for (int32 FrameIndex = 0; FrameIndex < Saved.Num(); ++FrameIndex)
	{
		const FPlayCheckInputChannelFrame* const Channel = FindChannel(Frames.Frames[FrameIndex], 0);
		const bool bHeld = Channel != nullptr && Channel->bHeld;
		const bool bExpectedHeld = Saved[FrameIndex] >= 101 && Saved[FrameIndex] <= 130;
		TestEqual(*FString::Printf(TEXT("held on frame %lld"), Saved[FrameIndex]), bHeld, bExpectedHeld);
		HeldFrames += bHeld ? 1 : 0;
		if (bHeld)
		{
			TestTrue(TEXT("held value"), Channel->HeldValue.Equals(FVector(0.0, 1.0, 0.0)));
		}
	}
	TestEqual(TEXT("held on exactly 30 frames"), HeldFrames, 30);
	const FPlayCheckInputChannelFrame* const PressFrame = FindChannel(Frames.Frames[Saved.IndexOfByKey(101)], 0);
	TestTrue(TEXT("press shown on its own frame"), PressFrame != nullptr && PressFrame->FreshEvents.Num() == 1
		&& PressFrame->FreshEvents[0].Kind == EPlayCheckInputEventKind::Press && !PressFrame->FreshEvents[0].bBetween);
	const FPlayCheckInputChannelFrame* const ReleaseFrame = FindChannel(Frames.Frames[Saved.IndexOfByKey(131)], 0);
	TestTrue(TEXT("release shown on its own frame"), ReleaseFrame != nullptr && ReleaseFrame->FreshEvents.Num() == 1
		&& ReleaseFrame->FreshEvents[0].Kind == EPlayCheckInputEventKind::Release && !ReleaseFrame->FreshEvents[0].bBetween && !ReleaseFrame->bHeld);
	TestEqual(TEXT("no input before the hold"), Frames.Frames[0].Channels.Num(), 0);
	TestTrue(TEXT("a row with no engine clock has no state"),
		UE::PlayCheck::DeriveInputFrames(Record, TArray<int64>({ 101, INDEX_NONE, 103 }), 5).Frames[1].Channels.IsEmpty());
	return true;
}

// A drive closes only the spans it opened: once drive A's jump has finished and drive B holds the same input, A closing its
// inputs again leaves B's span open. Two actions of one name in different folders are two inputs; a pathless direct input
// matches by name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputSpanOwnerTest, "PlayCheck.Input.SpanOwner", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputSpanOwnerTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	FPlayCheckInputRecorder Recorder;
	FPlayCheckRecordedInputDesc Move = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	Move.Path = TEXT("/Game/Input/IA_Move.IA_Move");
	FPlayCheckRecordedInputDesc Jump = MakeInput(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 1);
	Jump.Path = TEXT("/Game/Input/IA_Jump.IA_Jump");
	const TArray<int32> First = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 1, 10, TArray<FPlayCheckRecordedInputDesc>({ Move, Jump }));
	const FPlayCheckRecordedInputState Pressed{ FVector(1.0, 0.0, 0.0), TOptional<bool>() };
	Recorder.RecordTick(1, 1, First[0], 11, Pressed);
	Recorder.RecordTick(1, 1, First[1], 11, Pressed);
	Recorder.CloseInput(1, 1, First[1], 12);

	const TArray<int32> Second = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 2, 12, TArray<FPlayCheckRecordedInputDesc>({ Jump }));
	TestEqual(TEXT("the same action keeps its index"), Second[0], First[1]);
	Recorder.RecordTick(1, 2, Second[0], 13, Pressed);
	Recorder.RecordTick(1, 1, First[0], 13, Pressed);
	Recorder.CloseInput(1, 1, First[1], 14);
	const FPlayCheckPlayerInputRecord Record = Recorder.CopyRecord(1);
	const int32 JumpReleases = Record.Events.FilterByPredicate([&First](const FPlayCheckInputEvent& Event)
	{
		return Event.InputIndex == First[1] && Event.Kind == EPlayCheckInputEventKind::Release;
	}).Num();
	TestEqual(TEXT("drive 1 closing again leaves drive 2's span open: one release only"), JumpReleases, 1);
	Recorder.CloseInput(1, 2, Second[0], 14);
	TestEqual(TEXT("drive 2 closes its own span"), Recorder.CopyRecord(1).Events.FilterByPredicate([&First](const FPlayCheckInputEvent& Event)
	{
		return Event.InputIndex == First[1] && Event.Kind == EPlayCheckInputEventKind::Release;
	}).Num(), 2);

	FPlayCheckRecordedInputDesc OtherJump = Jump;
	OtherJump.Path = TEXT("/Game/Vehicles/IA_Jump.IA_Jump");
	const TArray<int32> Third = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 3, 20, TArray<FPlayCheckRecordedInputDesc>({ OtherJump }));
	TestNotEqual(TEXT("a same-named action in another folder is another input"), Third[0], First[1]);
	TestTrue(TEXT("pathless inputs match by name"), UE::PlayCheck::IsSameRecordedInput(TEXT("direct_move"), FString(), TEXT("direct_move"), FString()));
	TestFalse(TEXT("a pathless input never matches an asset"), UE::PlayCheck::IsSameRecordedInput(TEXT("IA_Jump"), FString(), TEXT("IA_Jump"), Jump.Path));

	// A game reading of an action is an entry of its own per driving key, never the injected action's.
	FPlayCheckRecordedInputDesc KeyW = MakeInput(TEXT("W"), EPlayCheckInputValueType::Boolean, 20);
	KeyW.Source = UE::PlayCheck::KeySource;
	KeyW.ReachedActionPaths = { Move.Path };
	FPlayCheckRecordedInputDesc ReadingW = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	ReadingW.AskedName.Reset();
	ReadingW.Path = Move.Path;
	ReadingW.Source = UE::PlayCheck::KeyReachSource;
	ReadingW.ReachingKey = TEXT("W");
	FPlayCheckRecordedInputDesc KeyD = KeyW;
	KeyD.Name = TEXT("D");
	FPlayCheckRecordedInputDesc ReadingD = ReadingW;
	ReadingD.ReachingKey = TEXT("D");
	const TArray<int32> Fourth = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 4, 30, TArray<FPlayCheckRecordedInputDesc>({ KeyW, ReadingW }));
	TestNotEqual(TEXT("a reading never shares the injected action's index"), Fourth[1], First[0]);
	TestNotEqual(TEXT("a key and its reading are two entries"), Fourth[0], Fourth[1]);
	const TArray<int32> Fifth = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 5, 30, TArray<FPlayCheckRecordedInputDesc>({ KeyD, ReadingD }));
	TestTrue(TEXT("another key's reading of the same action is another entry"), Fifth[1] != Fourth[1] && Fifth[1] != First[0]);
	FPlayCheckRecordedInputDesc KeyWAgain = KeyW;
	KeyWAgain.ReachedActionPaths = { Move.Path, TEXT("/Game/Input/IA_Dash.IA_Dash") };
	const TArray<int32> Sixth = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 6, 40, TArray<FPlayCheckRecordedInputDesc>({ KeyWAgain, ReadingW }));
	TestNotEqual(TEXT("a key whose reach changed is another entry"), Sixth[0], Fourth[0]);
	TestEqual(TEXT("its reading of the same action reuses that reading's index"), Sixth[1], Fourth[1]);
	const FPlayCheckPlayerInputRecord ReachRecord = Recorder.CopyRecord(1);
	TestTrue(TEXT("each key entry keeps the reach it had"), ReachRecord.Inputs[Fourth[0]].ReachedActionPaths == KeyW.ReachedActionPaths
		&& ReachRecord.Inputs[Sixth[0]].ReachedActionPaths == KeyWAgain.ReachedActionPaths);
	FPlayCheckRecordedInputDesc KeyWReordered = KeyW;
	KeyWReordered.ReachedActionPaths = { TEXT("/Game/Input/IA_Dash.IA_Dash"), Move.Path };
	const TArray<int32> Seventh = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 7, 50, TArray<FPlayCheckRecordedInputDesc>({ KeyWReordered }));
	TestEqual(TEXT("the same reach in another order is the same entry"), Seventh[0], Sixth[0]);
	return true;
}

// At every=3, a one-tick press between saved frames is a carried tap on the next one, both events between; a release
// and a press on the same frame are one change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputCarriedBetweenTest, "PlayCheck.Input.CarriedBetween", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputCarriedBetweenTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	FPlayCheckPlayerInputRecord Record;
	Record.PlayerNumber = 1;
	Record.Inputs.Add(MakeInput(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 1));
	Record.Inputs.Add(MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0));
	AddRecordedEvent(Record, 92, 1, EPlayCheckInputEventKind::Press, FVector(0.0, 1.0, 0.0));
	AddRecordedEvent(Record, 103, 0, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 104, 0, EPlayCheckInputEventKind::Release, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 110, 1, EPlayCheckInputEventKind::Release, FVector(0.0, 1.0, 0.0));
	AddRecordedEvent(Record, 110, 1, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 120, 1, EPlayCheckInputEventKind::Release, FVector(1.0, 0.0, 0.0));

	const TArray<FPlayCheckInputEvent> Collapsed = UE::PlayCheck::CollapseInputEvents(Record);
	TestEqual(TEXT("release and press on one frame collapse"), Collapsed.Num(), 5);
	const FPlayCheckInputEvent* const Change = Collapsed.FindByPredicate([](const FPlayCheckInputEvent& Event) { return Event.Frame == 110; });
	TestTrue(TEXT("one change carrying the new value"), Change != nullptr && Change->Kind == EPlayCheckInputEventKind::Change && Change->Value.Equals(FVector(1.0, 0.0, 0.0)));

	const TArray<int64> Saved = SavedFrames(99, 123, 3);
	const FPlayCheckInputFrames Frames = UE::PlayCheck::DeriveInputFrames(Record, Saved, 5);
	const FPlayCheckInputChannelFrame* const Tap = FindChannel(Frames.Frames[Saved.IndexOfByKey(105)], 0);
	TestTrue(TEXT("tap carried to the next saved frame"), Tap != nullptr && Tap->bCarriedTap && !Tap->bHeld && Tap->FreshEvents.Num() == 2);
	TestTrue(TEXT("both tap events between"), Tap != nullptr && Tap->FreshEvents.Num() == 2 && Tap->FreshEvents[0].bBetween && Tap->FreshEvents[1].bBetween);
	TestTrue(TEXT("tap not shown before"), FindChannel(Frames.Frames[Saved.IndexOfByKey(102)], 0) == nullptr);
	const FPlayCheckInputChannelFrame* const Changed = FindChannel(Frames.Frames[Saved.IndexOfByKey(111)], 1);
	TestTrue(TEXT("change shown once, between, still held"), Changed != nullptr && Changed->FreshEvents.Num() == 1
		&& Changed->FreshEvents[0].Kind == EPlayCheckInputEventKind::Change && Changed->FreshEvents[0].bBetween && Changed->bHeld
		&& Changed->HeldValue.Equals(FVector(1.0, 0.0, 0.0)));
	const FPlayCheckInputChannelFrame* const Before = FindChannel(Frames.Frames[Saved.IndexOfByKey(108)], 1);
	TestTrue(TEXT("old value held before the change"), Before != nullptr && Before->bHeld && Before->HeldValue.Equals(FVector(0.0, 1.0, 0.0)));
	const FPlayCheckInputChannelFrame* const Released = FindChannel(Frames.Frames[Saved.IndexOfByKey(120)], 1);
	TestTrue(TEXT("release on a saved frame is not between"), Released != nullptr && !Released->bHeld && Released->FreshEvents.Num() == 1
		&& !Released->FreshEvents[0].bBetween);
	return true;
}

// The after-effect is counted in saved frames: the same ages at every=1 and every=3, gone past AfterEffectFrames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputAfterEffectAgeTest, "PlayCheck.Input.AfterEffectAge", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputAfterEffectAgeTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	FPlayCheckPlayerInputRecord Record;
	Record.Inputs.Add(MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0));
	AddRecordedEvent(Record, 50, 0, EPlayCheckInputEventKind::Press, FVector(0.0, 1.0, 0.0));
	AddRecordedEvent(Record, 100, 0, EPlayCheckInputEventKind::Release, FVector(0.0, 1.0, 0.0));

	constexpr int32 AfterEffectFrames = 3;
	const TArray<int32> Expected = { INDEX_NONE, INDEX_NONE, 0, 1, 2, 3, INDEX_NONE, INDEX_NONE };
	const TArray<int32> EveryFrame = AgesOf(UE::PlayCheck::DeriveInputFrames(Record, SavedFrames(98, 105, 1), AfterEffectFrames), 0);
	const TArray<int32> EveryThird = AgesOf(UE::PlayCheck::DeriveInputFrames(Record, SavedFrames(94, 115, 3), AfterEffectFrames), 0);
	TestTrue(TEXT("every=1 ages"), EveryFrame == Expected);
	TestTrue(TEXT("every=3 ages"), EveryThird == Expected);
	TestTrue(TEXT("held before the release, so shown"), FindChannel(UE::PlayCheck::DeriveInputFrames(Record, TArray<int64>({ 98 }), AfterEffectFrames).Frames[0], 0) != nullptr);
	return true;
}

// The used set is what was held or changed in the saved range, in display group then declaration order.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputUsedSetTest, "PlayCheck.Input.UsedSet", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputUsedSetTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	FPlayCheckPlayerInputRecord Record;
	Record.Inputs.Add(MakeInput(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 0));
	Record.Inputs.Add(MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 5));
	Record.Inputs.Add(MakeInput(TEXT("IA_Throttle"), EPlayCheckInputValueType::Axis1D, 2, true));
	Record.Inputs.Add(MakeInput(TEXT("IA_Zoom"), EPlayCheckInputValueType::Axis1D, 1));
	Record.Inputs.Add(MakeInput(TEXT("IA_Look"), EPlayCheckInputValueType::Axis2D, 3));
	Record.Inputs.Add(MakeInput(TEXT("IA_Early"), EPlayCheckInputValueType::Axis2D, 4));
	AddRecordedEvent(Record, 10, 5, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 20, 5, EPlayCheckInputEventKind::Release, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 90, 1, EPlayCheckInputEventKind::Press, FVector(0.0, 1.0, 0.0));
	for (const int32 InputIndex : { 0, 2, 3, 4 })
	{
		AddRecordedEvent(Record, 105, InputIndex, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	}
	Record.Events.StableSort([](const FPlayCheckInputEvent& First, const FPlayCheckInputEvent& Second) { return First.Frame < Second.Frame; });

	const FPlayCheckInputFrames Frames = UE::PlayCheck::DeriveInputFrames(Record, SavedFrames(100, 110, 2), 5);
	const TArray<int32> Expected = { 4, 1, 2, 3, 0 };
	TestTrue(*FString::Printf(TEXT("used set and order: %s"), *FString::JoinBy(Frames.UsedInputs, TEXT(","), [](const int32 Index) { return FString::FromInt(Index); })),
		Frames.UsedInputs == Expected);
	// The live display's window: open-ended from the frame a capture began on.
	const int64 OpenWindow[] = { 95, TNumericLimits<int64>::Max() };
	TestTrue(TEXT("an input held when an open-ended window opens is used, with every input changed after it"),
		UE::PlayCheck::DeriveInputFrames(Record, OpenWindow, 0).UsedInputs == Expected);
	TestEqual(TEXT("display group of a trigger"), UE::PlayCheck::GetInputDisplayGroup(Record.Inputs[2]), 1);
	TestEqual(TEXT("display group of a Boolean"), UE::PlayCheck::GetInputDisplayGroup(Record.Inputs[0]), 3);
	TestTrue(TEXT("input used only before the range shows nothing"), !Frames.Frames.ContainsByPredicate(
		[](const FPlayCheckInputFrameState& Frame) { return FindChannel(Frame, 5) != nullptr; }));

	// A key whose reading of the action it reaches stays zero still brings that reading into the used set: the reading
	// opens on the key's first tick whatever its value and closes with the key, so the burn-in always has its control.
	FPlayCheckInputRecorder Recorder;
	FPlayCheckRecordedInputDesc KeyW = MakeInput(TEXT("W"), EPlayCheckInputValueType::Boolean, 20);
	KeyW.Source = UE::PlayCheck::KeySource;
	KeyW.ReachedActionPaths = { TEXT("/Game/Input/IA_Move.IA_Move") };
	FPlayCheckRecordedInputDesc ReadingW = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	ReadingW.AskedName.Reset();
	ReadingW.Path = TEXT("/Game/Input/IA_Move.IA_Move");
	ReadingW.Source = UE::PlayCheck::KeyReachSource;
	ReadingW.ReachingKey = TEXT("W");
	const TArray<int32> KeyIndices = Recorder.BeginDrive(4, TEXT("/Game/UEDPIE_4_Map"), 1, 100, TArray<FPlayCheckRecordedInputDesc>({ KeyW, ReadingW }));
	for (int64 Frame = 101; Frame <= 108; ++Frame)
	{
		Recorder.RecordTick(4, 1, KeyIndices[0], Frame, FPlayCheckRecordedInputState{ FVector(1.0, 0.0, 0.0), TOptional<bool>() });
		Recorder.RecordTick(4, 1, KeyIndices[1], Frame, FPlayCheckRecordedInputState{ FVector::ZeroVector, TOptional<bool>() });
	}
	Recorder.CloseInput(4, 1, KeyIndices[0], 109);
	Recorder.CloseInput(4, 1, KeyIndices[1], 109);
	const FPlayCheckInputFrames KeyFrames = UE::PlayCheck::DeriveInputFrames(Recorder.CopyRecord(4), SavedFrames(100, 110, 2), 5);
	TestTrue(TEXT("a zero reading is used with its key"), KeyFrames.UsedInputs.Contains(KeyIndices[0]) && KeyFrames.UsedInputs.Contains(KeyIndices[1]));
	TestTrue(TEXT("and held with it"), KeyFrames.Frames.ContainsByPredicate([&KeyIndices](const FPlayCheckInputFrameState& Frame)
	{
		const FPlayCheckInputChannelFrame* const Reading = FindChannel(Frame, KeyIndices[1]);
		return Reading != nullptr && Reading->bHeld && Reading->HeldValue.IsZero();
	}));
	return true;
}

// Tolerated runs are forgiven, longer runs and never-registered spans are flagged whole, a Boolean latches, and an
// input with no reading is never flagged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputRegistrationTrackerTest, "PlayCheck.Input.RegistrationTracker", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputRegistrationTrackerTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	{
		FPlayCheckRegistrationTracker Tracker(false, 1);
		TestTrue(TEXT("first unregistered tick is tolerated"), Tracker.Observe(1, false).IsEmpty());
		TestTrue(TEXT("registered"), Tracker.Observe(2, true).IsEmpty());
		TestTrue(TEXT("tolerated again"), Tracker.Observe(3, false).IsEmpty());
		TestTrue(TEXT("a run past the tolerance flags every tick of it"), Tracker.Observe(4, false) == TArray<int64>({ 3, 4 }));
		TestTrue(TEXT("the run goes on flagging"), Tracker.Observe(5, false) == TArray<int64>({ 5 }));
		TestTrue(TEXT("registered again"), Tracker.Observe(6, true).IsEmpty());
		TestTrue(TEXT("a span that registered owes nothing at its end"), Tracker.Finish().IsEmpty());
	}
	{
		FPlayCheckRegistrationTracker Tracker(true, 1);
		TestTrue(TEXT("a one-tick press inside the tolerance"), Tracker.Observe(10, false).IsEmpty());
		TestTrue(TEXT("a span that never registered is flagged whole"), Tracker.Finish() == TArray<int64>({ 10 }));
	}
	{
		FPlayCheckRegistrationTracker Tracker(true, 0);
		TestTrue(TEXT("Boolean registered"), Tracker.Observe(1, true).IsEmpty());
		TestTrue(TEXT("a Boolean stays registered"), Tracker.Observe(2, false).IsEmpty() && Tracker.Observe(3, false).IsEmpty());
		TestTrue(TEXT("latched Boolean owes nothing"), Tracker.Finish().IsEmpty());
	}

	// Through the recorder: an input with no reading is never flagged; an unregistered one is merged into ranges,
	// counted on its drive and warned about once.
	FPlayCheckInputRecorder Recorder;
	FPlayCheckRecordedInputDesc Direct = MakeInput(TEXT("direct_move"), EPlayCheckInputValueType::Axis2D, 9);
	Direct.Source = TEXT("direct");
	FPlayCheckRecordedInputDesc Move = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	Move.bReadsGameRegistration = true;
	const TArray<int32> Indices = Recorder.BeginDrive(1, TEXT("/Game/UEDPIE_1_Map"), 3, 0, TArray<FPlayCheckRecordedInputDesc>({ Direct, Move }));
	AddExpectedMessagePlain(TEXT("the game did not register IA_Move"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	for (int64 Frame = 1; Frame <= 6; ++Frame)
	{
		Recorder.RecordTick(1, 3, Indices[0], Frame, FPlayCheckRecordedInputState{ FVector(0.0, 1.0, 0.0), TOptional<bool>() });
		Recorder.RecordTick(1, 3, Indices[1], Frame, FPlayCheckRecordedInputState{ FVector(0.0, 1.0, 0.0), TOptional<bool>(Frame == 1 || Frame == 2) });
	}
	Recorder.CloseInput(1, 3, Indices[0], 7);
	Recorder.CloseInput(1, 3, Indices[1], 7);
	Recorder.EndDrive(1, 3, 6, TEXT("completed"), FString());
	const FPlayCheckPlayerInputRecord Record = Recorder.CopyRecord(1);
	TestEqual(TEXT("one merged range"), Record.Unregistered.Num(), 1);
	TestTrue(TEXT("range covers ticks 3..6 on IA_Move"), Record.Unregistered.Num() == 1 && Record.Unregistered[0].InputIndex == Indices[1]
		&& Record.Unregistered[0].FirstFrame == 3 && Record.Unregistered[0].LastFrame == 6);
	TestEqual(TEXT("unregistered ticks counted on the drive"), Recorder.GetUnregisteredTicks(1, 3, Indices[1]), 4);
	TestEqual(TEXT("no reading, no flag"), Recorder.GetUnregisteredTicks(1, 3, Indices[0]), 0);

	const FPlayCheckInputFrames Frames = UE::PlayCheck::DeriveInputFrames(Record, TArray<int64>({ 2, 4, 8 }), 0);
	const FPlayCheckInputChannelFrame* const Flagged = FindChannel(Frames.Frames[1], Indices[1]);
	TestTrue(TEXT("frame inside the range is flagged"), Flagged != nullptr && Flagged->bUnregistered);
	const FPlayCheckInputChannelFrame* const Carried = FindChannel(Frames.Frames[2], Indices[1]);
	TestTrue(TEXT("a range ending since the previous saved frame is carried"), Carried != nullptr && Carried->bUnregistered);
	const FPlayCheckInputChannelFrame* const DirectFrame = FindChannel(Frames.Frames[1], Indices[0]);
	TestTrue(TEXT("the input with no reading is not flagged"), DirectFrame != nullptr && !DirectFrame->bUnregistered);
	return true;
}

// Null on a row with no input state, three empty arrays on a recorded row with nothing to show, and the shapes of
// a row that holds, changes and flags.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputRowJsonTest, "PlayCheck.Input.RowJson", PlayCheckInputRecordTest::Flags)

bool FPlayCheckInputRowJsonTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputRecordTest;
	const TCHAR* const Keys[] = { TEXT("input_held"), TEXT("input_events"), TEXT("input_unregistered") };

	FJsonObject NullRow;
	UE::PlayCheck::WriteInputRowNull(NullRow);
	for (const TCHAR* const Key : Keys)
	{
		const TSharedPtr<FJsonValue> Value = NullRow.TryGetField(Key);
		TestTrue(*FString::Printf(TEXT("%s is null"), Key), Value.IsValid() && Value->IsNull());
	}

	FPlayCheckPlayerInputRecord Record;
	Record.PlayerNumber = 2;
	FJsonObject EmptyRow;
	UE::PlayCheck::WriteInputRowFields(EmptyRow, Record, FPlayCheckInputFrameState{ 100, {} });
	for (const TCHAR* const Key : Keys)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		TestTrue(*FString::Printf(TEXT("%s is an empty array"), Key), EmptyRow.TryGetArrayField(Key, Array) && Array->IsEmpty());
	}

	Record.Inputs.Add(MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0));
	Record.Inputs.Add(MakeInput(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 1));
	FPlayCheckInputFrameState Frame;
	Frame.EngineFrame = 104;
	FPlayCheckInputChannelFrame& Move = Frame.Channels.AddDefaulted_GetRef();
	Move.InputIndex = 0;
	Move.bHeld = true;
	Move.HeldValue = FVector(0.0, 1.0, 0.0);
	Move.bUnregistered = true;
	FPlayCheckInputChannelFrame& Jump = Frame.Channels.AddDefaulted_GetRef();
	Jump.InputIndex = 1;
	Jump.FreshEvents.Add(FPlayCheckInputShownEvent{ EPlayCheckInputEventKind::Press, 103, FVector(1.0, 0.0, 0.0), true });
	FJsonObject Row;
	UE::PlayCheck::WriteInputRowFields(Row, Record, Frame);
	const TArray<TSharedPtr<FJsonValue>>* Held = nullptr;
	TestTrue(TEXT("one held input"), Row.TryGetArrayField(TEXT("input_held"), Held) && Held != nullptr && Held->Num() == 1);
	if (Held != nullptr && Held->Num() == 1)
	{
		const TSharedPtr<FJsonObject> HeldObject = (*Held)[0]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* Value = nullptr;
		TestEqual(TEXT("held input name"), HeldObject->GetStringField(TEXT("input")), FString(TEXT("IA_Move")));
		TestTrue(TEXT("an Axis2D value has two components"), HeldObject->TryGetArrayField(TEXT("value"), Value) && Value->Num() == 2
			&& (*Value)[1]->AsNumber() == 1.0);
	}
	const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
	TestTrue(TEXT("one event"), Row.TryGetArrayField(TEXT("input_events"), Events) && Events != nullptr && Events->Num() == 1);
	if (Events != nullptr && Events->Num() == 1)
	{
		const TSharedPtr<FJsonObject> EventObject = (*Events)[0]->AsObject();
		TestEqual(TEXT("event kind"), EventObject->GetStringField(TEXT("kind")), FString(TEXT("press")));
		TestEqual(TEXT("event frame"), EventObject->GetNumberField(TEXT("engine_frame")), 103.0);
		TestTrue(TEXT("event between"), EventObject->GetBoolField(TEXT("between")));
	}
	const TArray<TSharedPtr<FJsonValue>>* Unregistered = nullptr;
	TestTrue(TEXT("unregistered names the input"), Row.TryGetArrayField(TEXT("input_unregistered"), Unregistered) && Unregistered->Num() == 1
		&& (*Unregistered)[0]->AsString() == TEXT("IA_Move"));

	AddRecordedEvent(Record, 103, 1, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 104, 1, EPlayCheckInputEventKind::Release, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(Record, 300, 1, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	const TSharedRef<FJsonObject> Top = UE::PlayCheck::MakeInputManifestJson(Record, 100, 200);
	const TArray<TSharedPtr<FJsonValue>>* TopEvents = nullptr;
	TestTrue(TEXT("top-level events in the window only"), Top->TryGetArrayField(TEXT("events"), TopEvents) && TopEvents->Num() == 2);
	const TArray<TSharedPtr<FJsonValue>>* TopInputs = nullptr;
	TestTrue(TEXT("top-level inputs list the used input"), Top->TryGetArrayField(TEXT("inputs"), TopInputs) && TopInputs->Num() == 1
		&& (*TopInputs)[0]->AsObject()->GetStringField(TEXT("value_type")) == TEXT("Boolean"));
	const TArray<TSharedPtr<FJsonValue>>* NoReaches = nullptr;
	TestTrue(TEXT("an action reaches nothing"), TopInputs != nullptr && TopInputs->Num() == 1
		&& (*TopInputs)[0]->AsObject()->TryGetArrayField(TEXT("reaches"), NoReaches) && NoReaches->IsEmpty());
	TestEqual(TEXT("top-level player"), Top->GetNumberField(TEXT("player")), 2.0);

	// A driven key and the game's reading of the action it reaches: only the key is written, with what it reaches.
	FPlayCheckRecordedInputDesc KeyW = MakeInput(TEXT("W"), EPlayCheckInputValueType::Boolean, 20);
	KeyW.Source = UE::PlayCheck::KeySource;
	KeyW.ReachedActionPaths = { TEXT("/Game/Input/IA_Move.IA_Move") };
	FPlayCheckRecordedInputDesc ReadingW = MakeInput(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	ReadingW.Path = TEXT("/Game/Input/IA_Move.IA_Move");
	ReadingW.Source = UE::PlayCheck::KeyReachSource;
	ReadingW.ReachingKey = TEXT("W");
	FPlayCheckPlayerInputRecord KeyRecord;
	KeyRecord.PlayerNumber = 2;
	KeyRecord.Inputs = { KeyW, ReadingW };
	FPlayCheckInputFrameState KeyFrame;
	KeyFrame.EngineFrame = 104;
	FPlayCheckInputChannelFrame& KeyChannel = KeyFrame.Channels.AddDefaulted_GetRef();
	KeyChannel.InputIndex = 0;
	KeyChannel.bHeld = true;
	KeyChannel.HeldValue = FVector(1.0, 0.0, 0.0);
	FPlayCheckInputChannelFrame& ReadingChannel = KeyFrame.Channels.AddDefaulted_GetRef();
	ReadingChannel.InputIndex = 1;
	ReadingChannel.bHeld = true;
	ReadingChannel.HeldValue = FVector(0.0, 1.0, 0.0);
	FJsonObject KeyRow;
	UE::PlayCheck::WriteInputRowFields(KeyRow, KeyRecord, KeyFrame);
	const TArray<TSharedPtr<FJsonValue>>* KeyHeld = nullptr;
	TestTrue(TEXT("input_held lists the key only"), KeyRow.TryGetArrayField(TEXT("input_held"), KeyHeld) && KeyHeld->Num() == 1
		&& (*KeyHeld)[0]->AsObject()->GetStringField(TEXT("input")) == TEXT("W"));

	AddRecordedEvent(KeyRecord, 103, 0, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0));
	AddRecordedEvent(KeyRecord, 103, 1, EPlayCheckInputEventKind::Press, FVector(0.0, 1.0, 0.0));
	const TSharedRef<FJsonObject> KeyTop = UE::PlayCheck::MakeInputManifestJson(KeyRecord, 100, 200);
	const TArray<TSharedPtr<FJsonValue>>* KeyInputs = nullptr;
	TestTrue(TEXT("inputs[] lists the key and no reading"), KeyTop->TryGetArrayField(TEXT("inputs"), KeyInputs) && KeyInputs->Num() == 1
		&& (*KeyInputs)[0]->AsObject()->GetStringField(TEXT("input")) == TEXT("W")
		&& (*KeyInputs)[0]->AsObject()->GetStringField(TEXT("source")) == UE::PlayCheck::KeySource);
	const TArray<TSharedPtr<FJsonValue>>* Reaches = nullptr;
	TestTrue(TEXT("the key reaches IA_Move, by name and path"), KeyInputs != nullptr && KeyInputs->Num() == 1
		&& (*KeyInputs)[0]->AsObject()->TryGetArrayField(TEXT("reaches"), Reaches) && Reaches->Num() == 1
		&& (*Reaches)[0]->AsObject()->GetStringField(TEXT("input")) == TEXT("IA_Move")
		&& (*Reaches)[0]->AsObject()->GetStringField(TEXT("path")) == TEXT("/Game/Input/IA_Move.IA_Move"));
	const TArray<TSharedPtr<FJsonValue>>* KeyEvents = nullptr;
	TestTrue(TEXT("events[] has the key's press and no reading's"), KeyTop->TryGetArrayField(TEXT("events"), KeyEvents) && KeyEvents->Num() == 1
		&& (*KeyEvents)[0]->AsObject()->GetStringField(TEXT("input")) == TEXT("W"));
	return true;
}

#endif
