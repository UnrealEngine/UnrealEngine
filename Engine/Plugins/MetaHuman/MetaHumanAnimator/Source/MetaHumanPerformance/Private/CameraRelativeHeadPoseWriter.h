// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimData/AttributeIdentifier.h"

class IAnimationDataController;
class UAnimSequence;
class UMetaHumanPerformance;
class UScriptStruct;

namespace UE::MetaHuman
{
// Resolves the selected camera's pose in the reference (scan) frame, UE axes - the same frame as
// the exported head transform (Head_InRefCameraSpace_*), so the two are co-framed and can be
// composed to place the head relative to the camera. Returns identity for the reference camera and
// when the calibration is unavailable (missing footage, empty calibrations, or an unrecognized
// camera name).
//
// Calibrations[i].Transform is camera i's extrinsic - it maps the reference (scan) frame into
// camera i's frame, in OpenCV axes (the reference camera itself has identity extrinsics). The
// camera's pose is therefore its inverse, converted OpenCV->UE - the inter-eye rigid transform for a
// non-reference (e.g. stereo) camera. Mirrors the level sequence's InverseCameraExtrinsics.
FTransform ResolveCameraPoseInReferenceFrame(const UMetaHumanPerformance* InPerformance);

// Registers the Head_/Camera_InRefCameraSpace_* float attributes on the root bone at construction and
// lays down the static camera key there (a single key holds across the range). WriteHeadKey() then
// keys the solved head pose per frame.
//
// Coordinate frame of the exported poses: both channels write a rigid transform in the
// reference-camera (scan) frame, UE axes, cm - a translation (cm) plus a quaternion.
//
// The head channel carries the solved head pose (FrameAnimData.Pose = the solver's mesh->scan
// transform). It is mesh-origin-anchored: its translation is the mesh origin in the reference frame,
// NOT the head position. It is always in that frame, whichever camera is selected.
//
// The camera channel (see ResolveCameraPoseInReferenceFrame) carries the selected camera's pose in
// that same frame. In UE FTransform order, Head * inv(Camera) gives the head pose relative to the
// camera.
class FCameraRelativeHeadPoseWriter
{
public:
	FCameraRelativeHeadPoseWriter(IAnimationDataController& InController, UAnimSequence* InAnimSequence, const FName& InBoneName, UScriptStruct* InFloatStruct, const FTransform& InCameraTransform, bool bInShouldTransact);

	void WriteHeadKey(float InFrameTime, const FTransform& InPose);

private:
	// Camera-relative head pose carried as float animation attributes on the root bone (the same pattern
	// as the timecode attribute). A rigid transform is decomposed into 7 scalar floats: translation
	// Tx/Ty/Tz (cm) and a unit quaternion Qx/Qy/Qz/Qw. The translation is the mesh origin in the
	// reference frame, NOT the head position - hence the suffixes deliberately avoid "Location"/"Position"
	// naming; see the class's frame note above.
	static constexpr const TCHAR* PoseAttributeSuffixes[] = {
		TEXT("Tx"), TEXT("Ty"), TEXT("Tz"),
		TEXT("Qx"), TEXT("Qy"), TEXT("Qz"), TEXT("Qw")
	};

	void AddChannel(UAnimSequence* InAnimSequence, const FName& InBoneName, const FString& InPrefix, TArray<FAnimationAttributeIdentifier>& OutIdentifiers);
	void WriteChannelKeys(const TArray<FAnimationAttributeIdentifier>& InIdentifiers, float InFrameTime, const FTransform& InTransform);

	IAnimationDataController& Controller;
	UScriptStruct* FloatStruct = nullptr;
	bool bShouldTransact = false;
	FTransform CameraTransform = FTransform::Identity;

	TArray<FAnimationAttributeIdentifier> HeadPoseAttributeIdentifiers;
	TArray<FAnimationAttributeIdentifier> CameraPoseAttributeIdentifiers;
};

} // namespace UE::MetaHuman
