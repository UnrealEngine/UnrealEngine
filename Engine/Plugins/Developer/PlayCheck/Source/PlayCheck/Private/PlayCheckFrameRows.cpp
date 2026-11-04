// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckFrameRows.h"
#include "PlayCheckInputManifest.h"
#include "Dom/JsonValue.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

void UE::PlayCheck::WriteCameraRowFields(FJsonObject& Row, const FPlayCheckFrameCameraSample* const Camera, FPlayCheckCameraStep& Step)
{
	// The staged camera, as flat siblings of the clocks rather than a nested object: the
	// entries are already flat and the reader of this file is an agent scanning text. The
	// unit is in every key because a unit conversion at a boundary is the exact defect class
	// this record must not invite: every value is Unreal centimetres and degrees. "step" and
	// not "velocity" or "delta", because frames are every=N ticks apart and "velocity" would
	// invite division by a tick that is not there.
	// Every key is written on every entry -- a frame with no sample carries the absence FORM
	// rather than dropping the key, which is how a reader tells "this path records no camera"
	// from "this key is missing". Which form each key uses is set out below.
	const bool bCameraSamplePresent = Camera != nullptr;

	TArray<TSharedPtr<FJsonValue>> CameraLocationArray;
	TArray<TSharedPtr<FJsonValue>> CameraRotationArray;
	double CameraFieldOfViewDegrees = -1.0;
	double CameraStepDistanceUu = -1.0;
	double CameraStepRotationDegrees = -1.0;
	double SubjectDistanceUu = -1.0;
	double SubjectBearingDegrees = -1.0;
	FString SubjectId;
	if (bCameraSamplePresent)
	{
		CameraLocationArray.Add(MakeShared<FJsonValueNumber>(Camera->Location.X));
		CameraLocationArray.Add(MakeShared<FJsonValueNumber>(Camera->Location.Y));
		CameraLocationArray.Add(MakeShared<FJsonValueNumber>(Camera->Location.Z));
		// Pitch/yaw/roll, matching FRotator's own field order, so no quaternion ends up in
		// text and no reader has to guess the convention.
		CameraRotationArray.Add(MakeShared<FJsonValueNumber>(Camera->Rotation.Pitch));
		CameraRotationArray.Add(MakeShared<FJsonValueNumber>(Camera->Rotation.Yaw));
		CameraRotationArray.Add(MakeShared<FJsonValueNumber>(Camera->Rotation.Roll));
		CameraFieldOfViewDegrees = Camera->FieldOfViewDegrees;
		SubjectDistanceUu = Camera->SubjectDistanceUu;
		SubjectBearingDegrees = Camera->SubjectBearingDegrees;
		SubjectId = Camera->SubjectId;

		if (Step.bHasPrevious)
		{
			CameraStepDistanceUu = FVector::Dist(Step.PreviousLocation, Camera->Location);
			CameraStepRotationDegrees = FMath::RadiansToDegrees(
				Step.PreviousRotation.Quaternion().AngularDistance(
					Camera->Rotation.Quaternion()));
		}
		Step.PreviousLocation = Camera->Location;
		Step.PreviousRotation = Camera->Rotation;
		Step.bHasPrevious = true;
	}

	// Absence is written as JSON null for the two quantities whose -1.0 sentinel COLLIDES with a
	// legal value, and as -1.0 for the ones whose domain excludes negatives (the field of view,
	// the two step magnitudes and the subject distance). A camera at -1,-1,-1 uu is a real
	// position, a rotation of -1,-1,-1 deg is a real orientation, and a subject bearing of -1.0
	// deg is one degree clockwise of +X -- FMath::Atan2 in degrees spans (-180, 180] -- so a
	// consumer testing those against -1 for "absent" would misclassify real frames. null is the
	// form the rest of this manifest already uses for absence (mp4_path, mp4_error,
	// playback_fps_requested), and subject_id == "" stays the authoritative subject test.
	//
	// frame_difference_mean_abs, which a manifest row carries before these keys, takes the null
	// form even though a mean of absolute differences cannot be negative either, and that is the
	// same rule applied to a different input rather than an inconsistency: the first row's
	// absence there is STRUCTURAL and permanent (frame 0 has no predecessor and never will)
	// rather than a measurement that was attempted and failed, and that column exists to be
	// SCANNED, where a -1.0 among small positives is the most visually salient number in the
	// index and reads as the biggest event in the capture. camera_step_distance_uu keeps its
	// published -1.0 and carries a documented warning that a reader averaging the column without
	// filtering the sentinel is wrong by one frame; that warning is exactly why the trap is not
	// reproduced here.
	if (bCameraSamplePresent)
	{
		Row.SetArrayField(TEXT("camera_location_uu"), CameraLocationArray);
		Row.SetArrayField(TEXT("camera_rotation_deg"), CameraRotationArray);
	}
	else
	{
		Row.SetField(TEXT("camera_location_uu"), MakeShared<FJsonValueNull>());
		Row.SetField(TEXT("camera_rotation_deg"), MakeShared<FJsonValueNull>());
	}
	Row.SetNumberField(TEXT("camera_fov_deg"), CameraFieldOfViewDegrees);
	Row.SetNumberField(TEXT("camera_step_distance_uu"), CameraStepDistanceUu);
	Row.SetNumberField(TEXT("camera_step_rotation_deg"), CameraStepRotationDegrees);
	Row.SetNumberField(TEXT("subject_distance_uu"), SubjectDistanceUu);
	if (SubjectId.IsEmpty())
	{
		Row.SetField(TEXT("subject_bearing_deg"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Row.SetNumberField(TEXT("subject_bearing_deg"), SubjectBearingDegrees);
	}
	Row.SetStringField(TEXT("subject_id"), SubjectId);
}

FString UE::PlayCheck::MakeMp4FrameLines(const TConstArrayView<FPlayCheckMp4Frame> Frames, const TMap<int64, FString>& StillByEngineFrame,
	const FPlayCheckPlayerInputRecord* const Record, const FPlayCheckInputFrames* const InputFrames)
{
	check((Record == nullptr) == (InputFrames == nullptr));
	check(InputFrames == nullptr || InputFrames->Frames.Num() == Frames.Num());

	FString Lines;
	FPlayCheckCameraStep Step;
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		const FPlayCheckMp4Frame& Frame = Frames[FrameIndex];
		const FPlayCheckFrameReadings* const Readings = Frame.Readings.GetPtrOrNull();

		// The rows' keys and absence forms. No frame_difference_mean_abs: an mp4 frame has no PNG to measure.
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("mp4_frame"), FrameIndex);
		Row->SetNumberField(TEXT("mp4_time_seconds"), static_cast<double>(Frame.TimeHns) / 1.0e7);
		Row->SetNumberField(TEXT("mp4_duration_seconds"), static_cast<double>(Frame.DurationHns) / 1.0e7);
		Row->SetBoolField(TEXT("keyframe"), Frame.bKeyframe);
		Row->SetNumberField(TEXT("engine_frame"), static_cast<double>(Frame.EngineFrame));
		Row->SetNumberField(TEXT("wall_clock_time"), Frame.WallClockSeconds);
		Row->SetNumberField(TEXT("world_elapsed_time"), Readings != nullptr ? Readings->WorldElapsedTime : -1.0);
		Row->SetNumberField(TEXT("world_tick_counter"), Readings != nullptr ? Readings->WorldTickCounter : -1);
		Row->SetNumberField(TEXT("world_time_seconds"), Readings != nullptr ? Readings->EngineClock.WorldTimeSeconds : -1.0);

		// A step is only ever between consecutive mp4 frames: one without a camera starts it again.
		const FPlayCheckFrameCameraSample* const Camera = Readings != nullptr ? Readings->Camera.GetPtrOrNull() : nullptr;
		if (Camera == nullptr)
		{
			Step = FPlayCheckCameraStep();
		}
		WriteCameraRowFields(*Row, Camera, Step);

		if (Record != nullptr && InputFrames->Frames[FrameIndex].EngineFrame != INDEX_NONE)
		{
			WriteInputRowFields(*Row, *Record, InputFrames->Frames[FrameIndex]);
		}
		else
		{
			WriteInputRowNull(*Row);
		}

		const FString* const Still = Frame.EngineFrame >= 0 ? StillByEngineFrame.Find(Frame.EngineFrame) : nullptr;
		if (Still != nullptr)
		{
			Row->SetStringField(TEXT("still"), *Still);
		}
		else
		{
			Row->SetField(TEXT("still"), MakeShared<FJsonValueNull>());
		}

		FString Line;
		FJsonSerializer::Serialize(Row, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line));
		Lines += Line;
		Lines += TEXT("\n");
	}
	return Lines;
}
