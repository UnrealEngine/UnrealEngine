// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckInputRecord.h"

class APlayerController;

// The camera sample the next step is measured from. The manifest carries it across rows that have no sample; the index
// starts again after an mp4 frame without one, so a step is only ever between consecutive mp4 frames.
struct FPlayCheckCameraStep
{
	FVector PreviousLocation = FVector::ZeroVector;
	FRotator PreviousRotation = FRotator::ZeroRotator;
	bool bHasPrevious = false;
};

// The per-frame fields manifest.json's frame_timings[] rows and a Realtime client's mp4_frames.jsonl lines share, so the
// two keep one vocabulary: the same keys, units and absence forms.
namespace UE::PlayCheck
{
	// A frame's clocks and camera as its manifest row carries them. Only where the engine frame's world state is final: its
	// viewport's draw, or a tick after it in the same engine frame. OutViewingController is the controller the camera was
	// read through, null when the world has none.
	FPlayCheckFrameReadings ReadFrameReadings(UWorld* World, APlayerController*& OutViewingController);

	// A row's camera and subject keys, in the manifest's order and absence forms: camera_location_uu, camera_rotation_deg,
	// camera_fov_deg, camera_step_distance_uu, camera_step_rotation_deg, subject_distance_uu, subject_bearing_deg and
	// subject_id. A Camera writes its values, with the step from Step's sample when it has one, and becomes Step's sample;
	// Camera null writes the absence forms and leaves Step as it is.
	void WriteCameraRowFields(FJsonObject& Row, const FPlayCheckFrameCameraSample* Camera, FPlayCheckCameraStep& Step);

	// mp4_frames.jsonl's text: one condensed JSON object per LF-terminated line, line k (from 0) describing Frames[k], with
	// mp4_frame, mp4_time_seconds, mp4_duration_seconds, keyframe, engine_frame, wall_clock_time, world_elapsed_time,
	// world_tick_counter, world_time_seconds, the frame_timings camera keys (steps between consecutive mp4 frames),
	// input_held, input_events, input_unregistered and still (always null), in the rows' units and absence forms. Record
	// and InputFrames are both null (the three input keys are null on every line) or both set, InputFrames derived over
	// the frames' own engine frames, one entry per frame; a frame with no engine frame carries null input keys either way.
	FString MakeMp4FrameLines(TConstArrayView<FPlayCheckMp4Frame> Frames, const FPlayCheckPlayerInputRecord* Record,
		const FPlayCheckInputFrames* InputFrames);
}
