// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CameraRelativeHeadPoseWriter.h"

#include "CameraCalibration.h"
#include "CaptureData.h"
#include "MetaHumanPerformance.h"
#include "MetaHumanPerformanceLog.h"
#include "OpenCVHelperLocal.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AnimData/IAnimationDataController.h"

namespace UE::MetaHuman
{

FTransform ResolveCameraPoseInReferenceFrame(const UMetaHumanPerformance* InPerformance)
{
	FTransform CameraTransform = FTransform::Identity;

	if (InPerformance->FootageCaptureData && !InPerformance->FootageCaptureData->CameraCalibrations.IsEmpty())
	{
		TArray<FCameraCalibration> Calibrations;
		TArray<TPair<FString, FString>> StereoReconstructionPairs;
		InPerformance->FootageCaptureData->CameraCalibrations[0]->ConvertToTrackerNodeCameraModels(Calibrations, StereoReconstructionPairs);

		const int32 CameraViewIndex = InPerformance->FootageCaptureData->CameraCalibrations[0]->GetCalibrationIndexByName(InPerformance->Camera);
		if (Calibrations.IsValidIndex(CameraViewIndex))
		{
			CameraTransform = FTransform(Calibrations[CameraViewIndex].Transform.Inverse());
			FOpenCVHelperLocal::ConvertOpenCVToUnreal(CameraTransform);
		}
		else
		{
			UE_LOGF(LogMetaHumanPerformance, Warning, "Selected camera '%ls' was not found in the calibration (%d camera(s)); falling back to identity for Camera_InRefCameraSpace.",
				*InPerformance->Camera, Calibrations.Num());
		}
	}
	else
	{
		UE_LOGF(LogMetaHumanPerformance, Warning, "Cannot resolve the pose for camera '%ls': %ls; falling back to identity for Camera_InRefCameraSpace.",
			*InPerformance->Camera,
			InPerformance->FootageCaptureData ? TEXT("the footage capture data has no camera calibrations") : TEXT("the performance has no footage capture data"));
	}

	return CameraTransform;
}

FCameraRelativeHeadPoseWriter::FCameraRelativeHeadPoseWriter(IAnimationDataController& InController, UAnimSequence* InAnimSequence, const FName& InBoneName, UScriptStruct* InFloatStruct, const FTransform& InCameraTransform, bool bInShouldTransact)
	: Controller(InController)
	, FloatStruct(InFloatStruct)
	, bShouldTransact(bInShouldTransact)
	, CameraTransform(InCameraTransform)
{
	AddChannel(InAnimSequence, InBoneName, TEXT("Head_InRefCameraSpace_"), HeadPoseAttributeIdentifiers);
	AddChannel(InAnimSequence, InBoneName, TEXT("Camera_InRefCameraSpace_"), CameraPoseAttributeIdentifiers);

	// The camera pose is static per take, so it is keyed once here; a single key holds across the
	// whole range, so it need not be re-keyed per frame.
	WriteChannelKeys(CameraPoseAttributeIdentifiers, 0.0f, CameraTransform);
}

void FCameraRelativeHeadPoseWriter::WriteHeadKey(float InFrameTime, const FTransform& InPose)
{
	WriteChannelKeys(HeadPoseAttributeIdentifiers, InFrameTime, InPose);
}

void FCameraRelativeHeadPoseWriter::AddChannel(UAnimSequence* InAnimSequence, const FName& InBoneName, const FString& InPrefix, TArray<FAnimationAttributeIdentifier>& OutIdentifiers)
{
	OutIdentifiers.Reserve(static_cast<int32>(UE_ARRAY_COUNT(PoseAttributeSuffixes)));
	for (const TCHAR* Suffix : PoseAttributeSuffixes)
	{
		const FName AttributeName(*(InPrefix + Suffix));
		const FAnimationAttributeIdentifier Identifier = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(InAnimSequence, AttributeName, InBoneName, FloatStruct);
		Controller.AddAttribute(Identifier, bShouldTransact);
		OutIdentifiers.Add(Identifier);
	}
}

void FCameraRelativeHeadPoseWriter::WriteChannelKeys(const TArray<FAnimationAttributeIdentifier>& InIdentifiers, float InFrameTime, const FTransform& InTransform)
{
	const FVector Location = InTransform.GetLocation();
	const FQuat Rotation = InTransform.GetRotation();

	// The Qx/Qy/Qz/Qw components are serialized verbatim; a non-unit quaternion would be reconstructed
	// by the consumer as an incorrect rotation, silently, since it is already baked into the export.
	ensureMsgf(Rotation.IsNormalized(), TEXT("Non-unit rotation quaternion (length^2=%f) at t=%.4f; the emitted rotation will be incorrect."),
		Rotation.SizeSquared(), InFrameTime);

	const float Values[] = {
		static_cast<float>(Location.X), static_cast<float>(Location.Y), static_cast<float>(Location.Z),
		static_cast<float>(Rotation.X), static_cast<float>(Rotation.Y), static_cast<float>(Rotation.Z), static_cast<float>(Rotation.W)
	};
	static_assert(UE_ARRAY_COUNT(PoseAttributeSuffixes) == UE_ARRAY_COUNT(Values), "Pose attribute suffix count must match the transform DOF count (3 translation + 4 quaternion)");

	for (int32 Index = 0; Index < InIdentifiers.Num() && Index < static_cast<int32>(UE_ARRAY_COUNT(Values)); ++Index)
	{
		float Value = Values[Index];
		Controller.SetAttributeKey(InIdentifiers[Index], InFrameTime, &Value, FloatStruct, bShouldTransact);
	}
}

} // namespace UE::MetaHuman
