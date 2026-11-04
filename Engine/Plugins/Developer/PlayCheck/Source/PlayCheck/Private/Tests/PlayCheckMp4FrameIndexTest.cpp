// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "PlayCheckFrameRows.h"
#include "PlayCheckInputRecord.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckMp4FrameIndexTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	const TCHAR* const InputKeys[] = { TEXT("input_held"), TEXT("input_events"), TEXT("input_unregistered") };

	FPlayCheckMp4Frame MakeFrame(const int64 TimeHns, const int64 DurationHns, const bool bKeyframe, const int64 EngineFrame, const double WallClockSeconds)
	{
		FPlayCheckMp4Frame Frame;
		Frame.TimeHns = TimeHns;
		Frame.DurationHns = DurationHns;
		Frame.bKeyframe = bKeyframe;
		Frame.EngineFrame = EngineFrame;
		Frame.WallClockSeconds = WallClockSeconds;
		return Frame;
	}

	FPlayCheckFrameReadings MakeReadings(const double WorldElapsedTime, const int32 WorldTickCounter, const int64 EngineFrame, const double WorldTimeSeconds)
	{
		FPlayCheckFrameReadings Readings;
		Readings.WorldElapsedTime = WorldElapsedTime;
		Readings.WorldTickCounter = WorldTickCounter;
		Readings.EngineClock.EngineFrame = EngineFrame;
		Readings.EngineClock.WorldTimeSeconds = WorldTimeSeconds;
		return Readings;
	}

	FPlayCheckFrameCameraSample MakeCamera(const FVector& Location, const FRotator& Rotation)
	{
		FPlayCheckFrameCameraSample Camera;
		Camera.Location = Location;
		Camera.Rotation = Rotation;
		Camera.FieldOfViewDegrees = 90.0f;
		return Camera;
	}

	// The text split on "\n", each piece parsed; an unparseable piece is an invalid entry. The empty piece after the
	// last LF is dropped, so a text that does not end in LF keeps its last line.
	TArray<TSharedPtr<FJsonObject>> ParseLines(const FString& Text)
	{
		TArray<FString> Pieces;
		Text.ParseIntoArray(Pieces, TEXT("\n"), /*InCullEmpty=*/false);
		if (!Pieces.IsEmpty() && Pieces.Last().IsEmpty())
		{
			Pieces.Pop();
		}
		TArray<TSharedPtr<FJsonObject>> Lines;
		for (const FString& Piece : Pieces)
		{
			TSharedPtr<FJsonObject> Line;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Piece), Line);
			Lines.Add(Line);
		}
		return Lines;
	}

	bool IsNullField(const FJsonObject& Object, const TCHAR* const Key)
	{
		const TSharedPtr<FJsonValue> Value = Object.TryGetField(Key);
		return Value.IsValid() && Value->IsNull();
	}

	bool HoldsInput(const FJsonObject& Line, const TCHAR* const InputName)
	{
		const TArray<TSharedPtr<FJsonValue>>* Held = nullptr;
		return Line.TryGetArrayField(TEXT("input_held"), Held)
			&& Held->ContainsByPredicate([InputName](const TSharedPtr<FJsonValue>& Entry) { return Entry->AsObject()->GetStringField(TEXT("input")) == InputName; });
	}

	// The one event Line shows, or null when it shows none or several.
	TSharedPtr<FJsonObject> OnlyEvent(const FJsonObject& Line)
	{
		const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
		return Line.TryGetArrayField(TEXT("input_events"), Events) && Events->Num() == 1 ? (*Events)[0]->AsObject() : nullptr;
	}

	// The camera keys' absence forms, as a manifest row with no camera sample carries them.
	void TestCameraAbsent(FAutomationTestBase& Test, const FJsonObject& Line, const FString& What)
	{
		Test.TestTrue(*FString::Printf(TEXT("%s: camera_location_uu null"), *What), IsNullField(Line, TEXT("camera_location_uu")));
		Test.TestTrue(*FString::Printf(TEXT("%s: camera_rotation_deg null"), *What), IsNullField(Line, TEXT("camera_rotation_deg")));
		Test.TestEqual(*FString::Printf(TEXT("%s: camera_fov_deg"), *What), Line.GetNumberField(TEXT("camera_fov_deg")), -1.0);
		Test.TestEqual(*FString::Printf(TEXT("%s: camera_step_distance_uu"), *What), Line.GetNumberField(TEXT("camera_step_distance_uu")), -1.0);
		Test.TestEqual(*FString::Printf(TEXT("%s: camera_step_rotation_deg"), *What), Line.GetNumberField(TEXT("camera_step_rotation_deg")), -1.0);
		Test.TestEqual(*FString::Printf(TEXT("%s: subject_distance_uu"), *What), Line.GetNumberField(TEXT("subject_distance_uu")), -1.0);
		Test.TestTrue(*FString::Printf(TEXT("%s: subject_bearing_deg null"), *What), IsNullField(Line, TEXT("subject_bearing_deg")));
		Test.TestEqual(*FString::Printf(TEXT("%s: subject_id"), *What), Line.GetStringField(TEXT("subject_id")), FString());
	}
}

// One condensed, LF-terminated line per mp4 frame, line k describing frame k: its sample's time, duration and keyframe flag,
// its engine frame and wall clock, its readings' clocks and camera in the manifest rows' absence forms, its input state
// derived over the mp4 frames' own engine frames, and the still that shows it. Camera steps are only ever between
// consecutive mp4 frames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4FrameLinesTest, "PlayCheck.Capture.Mp4FrameLines", PlayCheckMp4FrameIndexTest::Flags)

bool FPlayCheckMp4FrameLinesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4FrameIndexTest;

	// Frame 103 lasts twice as long, as the frame before an encoder drop does; the last frame shows no known engine frame.
	TArray<FPlayCheckMp4Frame> Frames;
	Frames.Add(MakeFrame(0, 333333, true, 100, 50.0));
	Frames.Add(MakeFrame(333333, 333333, false, 101, 50.0333));
	Frames.Add(MakeFrame(666666, 666667, false, 103, 50.1));
	Frames.Add(MakeFrame(1333333, 333333, false, -1, -1.0));
	Frames[0].Readings = MakeReadings(1.5, 90, 100, 2.25);
	FPlayCheckFrameReadings CameraReadings = MakeReadings(1.6, 93, 103, 2.35);
	FPlayCheckFrameCameraSample Camera = MakeCamera(FVector(10.0, 20.0, 30.0), FRotator(1.0, 2.0, 3.0));
	Camera.SubjectDistanceUu = 250.0;
	Camera.SubjectBearingDegrees = -1.0;
	Camera.SubjectId = TEXT("BP_Hero");
	CameraReadings.Camera = Camera;
	Frames[2].Readings = CameraReadings;

	TMap<int64, FString> StillByEngineFrame;
	StillByEngineFrame.Add(101, TEXT("run_frame_0000.png"));

	FPlayCheckRecordedInputDesc KeyW;
	KeyW.Name = TEXT("W");
	KeyW.AskedName = TEXT("W");
	KeyW.Source = UE::PlayCheck::KeySource;
	KeyW.ValueType = EPlayCheckInputValueType::Boolean;
	KeyW.DeclarationIndex = 0;
	FPlayCheckPlayerInputRecord Record;
	Record.PlayerNumber = 0;
	Record.Inputs.Add(KeyW);
	Record.Events.Add(FPlayCheckInputEvent{ 100, 0, EPlayCheckInputEventKind::Press, FVector(1.0, 0.0, 0.0), 0.0 });
	Record.Events.Add(FPlayCheckInputEvent{ 102, 0, EPlayCheckInputEventKind::Release, FVector(1.0, 0.0, 0.0), 0.0 });
	const TArray<int64> EngineFrames = { 100, 101, 103, INDEX_NONE };
	const FPlayCheckInputFrames InputFrames = UE::PlayCheck::DeriveInputFrames(Record, EngineFrames, 0);

	const FString Text = UE::PlayCheck::MakeMp4FrameLines(Frames, StillByEngineFrame, &Record, &InputFrames);
	TestTrue(TEXT("the text ends in LF"), Text.EndsWith(TEXT("\n")));
	TestTrue(TEXT("engine_frame is condensed, so a grep finds it"), Text.Contains(TEXT("\"engine_frame\":101")));
	const TArray<TSharedPtr<FJsonObject>> Lines = ParseLines(Text);
	if (!TestEqual(TEXT("one line per mp4 frame"), Lines.Num(), 4))
	{
		return false;
	}
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		if (!TestTrue(*FString::Printf(TEXT("line %d parses"), LineIndex), Lines[LineIndex].IsValid()))
		{
			return false;
		}
	}

	const double ExpectedEngineFrames[] = { 100.0, 101.0, 103.0, -1.0 };
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FJsonObject& Line = *Lines[LineIndex];
		TestEqual(*FString::Printf(TEXT("line %d mp4_frame"), LineIndex), Line.GetNumberField(TEXT("mp4_frame")), static_cast<double>(LineIndex));
		TestEqual(*FString::Printf(TEXT("line %d mp4_time_seconds"), LineIndex), Line.GetNumberField(TEXT("mp4_time_seconds")),
			static_cast<double>(Frames[LineIndex].TimeHns) / 1.0e7, 1.0e-9);
		TestEqual(*FString::Printf(TEXT("line %d mp4_duration_seconds"), LineIndex), Line.GetNumberField(TEXT("mp4_duration_seconds")),
			static_cast<double>(Frames[LineIndex].DurationHns) / 1.0e7, 1.0e-9);
		TestTrue(*FString::Printf(TEXT("line %d keyframe only on line 0"), LineIndex), Line.GetBoolField(TEXT("keyframe")) == (LineIndex == 0));
		TestEqual(*FString::Printf(TEXT("line %d engine_frame"), LineIndex), Line.GetNumberField(TEXT("engine_frame")), ExpectedEngineFrames[LineIndex]);
		TestEqual(*FString::Printf(TEXT("line %d wall_clock_time"), LineIndex), Line.GetNumberField(TEXT("wall_clock_time")), Frames[LineIndex].WallClockSeconds);
		TestFalse(*FString::Printf(TEXT("line %d has no frame_difference_mean_abs"), LineIndex), Line.HasField(TEXT("frame_difference_mean_abs")));
	}

	TestEqual(TEXT("line 0 world_elapsed_time"), Lines[0]->GetNumberField(TEXT("world_elapsed_time")), 1.5);
	TestEqual(TEXT("line 0 world_tick_counter"), Lines[0]->GetNumberField(TEXT("world_tick_counter")), 90.0);
	TestEqual(TEXT("line 0 world_time_seconds"), Lines[0]->GetNumberField(TEXT("world_time_seconds")), 2.25);
	for (const int32 LineIndex : { 1, 3 })
	{
		TestEqual(*FString::Printf(TEXT("line %d world_elapsed_time sentinel"), LineIndex), Lines[LineIndex]->GetNumberField(TEXT("world_elapsed_time")), -1.0);
		TestEqual(*FString::Printf(TEXT("line %d world_tick_counter sentinel"), LineIndex), Lines[LineIndex]->GetNumberField(TEXT("world_tick_counter")), -1.0);
		TestEqual(*FString::Printf(TEXT("line %d world_time_seconds sentinel"), LineIndex), Lines[LineIndex]->GetNumberField(TEXT("world_time_seconds")), -1.0);
	}
	for (const int32 LineIndex : { 0, 1, 3 })
	{
		TestCameraAbsent(*this, *Lines[LineIndex], FString::Printf(TEXT("line %d"), LineIndex));
	}

	const TArray<TSharedPtr<FJsonValue>>* Location = nullptr;
	TestTrue(TEXT("line 2 camera_location_uu"), Lines[2]->TryGetArrayField(TEXT("camera_location_uu"), Location) && Location->Num() == 3
		&& (*Location)[0]->AsNumber() == 10.0 && (*Location)[1]->AsNumber() == 20.0 && (*Location)[2]->AsNumber() == 30.0);
	const TArray<TSharedPtr<FJsonValue>>* Rotation = nullptr;
	TestTrue(TEXT("line 2 camera_rotation_deg is pitch, yaw, roll"), Lines[2]->TryGetArrayField(TEXT("camera_rotation_deg"), Rotation) && Rotation->Num() == 3
		&& (*Rotation)[0]->AsNumber() == 1.0 && (*Rotation)[1]->AsNumber() == 2.0 && (*Rotation)[2]->AsNumber() == 3.0);
	TestEqual(TEXT("line 2 camera_fov_deg"), Lines[2]->GetNumberField(TEXT("camera_fov_deg")), 90.0);
	TestEqual(TEXT("line 2 has no step: it is the first frame with a camera"), Lines[2]->GetNumberField(TEXT("camera_step_distance_uu")), -1.0);
	TestEqual(TEXT("line 2 has no rotation step"), Lines[2]->GetNumberField(TEXT("camera_step_rotation_deg")), -1.0);
	TestEqual(TEXT("line 2 subject_distance_uu"), Lines[2]->GetNumberField(TEXT("subject_distance_uu")), 250.0);
	double SubjectBearing = 0.0;
	TestTrue(TEXT("line 2 subject_bearing_deg -1 is a legal bearing beside a subject, so it is a number"),
		Lines[2]->TryGetNumberField(TEXT("subject_bearing_deg"), SubjectBearing) && SubjectBearing == -1.0);
	TestEqual(TEXT("line 2 subject_id"), Lines[2]->GetStringField(TEXT("subject_id")), FString(TEXT("BP_Hero")));

	TestEqual(TEXT("line 1 names its still"), Lines[1]->GetStringField(TEXT("still")), FString(TEXT("run_frame_0000.png")));
	for (const int32 LineIndex : { 0, 2, 3 })
	{
		TestTrue(*FString::Printf(TEXT("line %d shows no still"), LineIndex), IsNullField(*Lines[LineIndex], TEXT("still")));
	}

	TestTrue(TEXT("line 0 holds W"), HoldsInput(*Lines[0], TEXT("W")));
	const TSharedPtr<FJsonObject> Press = OnlyEvent(*Lines[0]);
	TestTrue(TEXT("line 0 shows the press at 100, not between"), Press.IsValid() && Press->GetStringField(TEXT("kind")) == TEXT("press")
		&& Press->GetNumberField(TEXT("engine_frame")) == 100.0 && !Press->GetBoolField(TEXT("between")));
	TestTrue(TEXT("line 1 holds W"), HoldsInput(*Lines[1], TEXT("W")));
	TestFalse(TEXT("line 2 does not hold W"), HoldsInput(*Lines[2], TEXT("W")));
	const TSharedPtr<FJsonObject> Release = OnlyEvent(*Lines[2]);
	TestTrue(TEXT("line 2 shows the release at 102, between"), Release.IsValid() && Release->GetStringField(TEXT("kind")) == TEXT("release")
		&& Release->GetNumberField(TEXT("engine_frame")) == 102.0 && Release->GetBoolField(TEXT("between")));
	for (const TCHAR* const Key : InputKeys)
	{
		TestTrue(*FString::Printf(TEXT("line 3, with no engine frame, has %s null"), Key), IsNullField(*Lines[3], Key));
	}

	const TArray<TSharedPtr<FJsonObject>> LinesWithoutInput = ParseLines(UE::PlayCheck::MakeMp4FrameLines(Frames, StillByEngineFrame, nullptr, nullptr));
	TestEqual(TEXT("without a record, still one line per frame"), LinesWithoutInput.Num(), 4);
	for (int32 LineIndex = 0; LineIndex < LinesWithoutInput.Num(); ++LineIndex)
	{
		for (const TCHAR* const Key : InputKeys)
		{
			TestTrue(*FString::Printf(TEXT("without a record, line %d has %s null"), LineIndex, Key),
				LinesWithoutInput[LineIndex].IsValid() && IsNullField(*LinesWithoutInput[LineIndex], Key));
		}
	}

	// Steps: between two consecutive frames that both carry a camera, and never across a frame without one.
	TArray<FPlayCheckMp4Frame> StepFrames;
	for (int64 EngineFrame = 200; EngineFrame <= 203; ++EngineFrame)
	{
		FPlayCheckMp4Frame& Frame = StepFrames.Add_GetRef(MakeFrame((EngineFrame - 200) * 333333, 333333, EngineFrame == 200, EngineFrame, 60.0 + static_cast<double>(EngineFrame - 200)));
		Frame.Readings = MakeReadings(1.0, 1, EngineFrame, 1.0);
	}
	StepFrames[0].Readings->Camera = MakeCamera(FVector(0.0, 0.0, 0.0), FRotator(0.0, 0.0, 0.0));
	StepFrames[1].Readings->Camera = MakeCamera(FVector(3.0, 4.0, 0.0), FRotator(0.0, 90.0, 0.0));
	StepFrames[3].Readings->Camera = MakeCamera(FVector(3.0, 4.0, 0.0), FRotator(0.0, 90.0, 0.0));
	const TArray<TSharedPtr<FJsonObject>> StepLines = ParseLines(UE::PlayCheck::MakeMp4FrameLines(StepFrames, TMap<int64, FString>(), nullptr, nullptr));
	if (TestEqual(TEXT("four step lines"), StepLines.Num(), 4) && StepLines[1].IsValid() && StepLines[3].IsValid())
	{
		TestEqual(TEXT("line 1 steps 5 uu from line 0"), StepLines[1]->GetNumberField(TEXT("camera_step_distance_uu")), 5.0, 1.0e-6);
		TestEqual(TEXT("line 1 turns 90 degrees from line 0"), StepLines[1]->GetNumberField(TEXT("camera_step_rotation_deg")), 90.0, 1.0e-6);
		TestEqual(TEXT("line 3 has no step: the frame before it had no camera"), StepLines[3]->GetNumberField(TEXT("camera_step_distance_uu")), -1.0);
		TestEqual(TEXT("line 3 has no rotation step"), StepLines[3]->GetNumberField(TEXT("camera_step_rotation_deg")), -1.0);
	}

	// No sample: the same eight keys and absence forms as a manifest row without one, and the step left as it was.
	FJsonObject Row;
	FPlayCheckCameraStep Step;
	Step.PreviousLocation = FVector(7.0, 8.0, 9.0);
	Step.PreviousRotation = FRotator(4.0, 5.0, 6.0);
	Step.bHasPrevious = true;
	UE::PlayCheck::WriteCameraRowFields(Row, nullptr, Step);
	TestEqual(TEXT("eight camera keys"), Row.Values.Num(), 8);
	TestCameraAbsent(*this, Row, TEXT("no sample"));
	TestTrue(TEXT("no sample leaves the step as it was"), Step.bHasPrevious && Step.PreviousLocation == FVector(7.0, 8.0, 9.0)
		&& Step.PreviousRotation == FRotator(4.0, 5.0, 6.0));
	return true;
}

#endif
