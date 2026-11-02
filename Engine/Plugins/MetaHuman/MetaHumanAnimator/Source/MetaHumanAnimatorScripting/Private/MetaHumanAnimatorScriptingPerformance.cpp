// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorScriptingSubsystem.h"
#include "MetaHumanAnimatorScriptingUtils.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "FrameAnimationData.h"
#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"
#include "MetaHumanPerformance.h"
#include "MetaHumanPerformanceExportUtils.h"
#include "UObject/Package.h"

FMetaHumanPerformanceProcessingReadiness UMetaHumanAnimatorScriptingSubsystem::GetProcessingReadiness(UMetaHumanPerformance* Performance)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	FMetaHumanPerformanceProcessingReadiness Readiness;
	if (!ValidateAssetArgument(Performance, TEXT("Performance"), false))
	{
		return Readiness;
	}
	check(Performance);

	Readiness.bCanProcess = Performance->CanProcess();
	if (!Readiness.bCanProcess)
	{
		Readiness.Reason = Performance->GetCannotProcessTooltipText().ToString();
		if (Readiness.Reason.IsEmpty())
		{
			Readiness.Reason = TEXT("The Performance cannot be processed with its current settings.");
		}
	}
	return Readiness;
}

TArray<FMetaHumanPerformanceHeadPose> UMetaHumanAnimatorScriptingSubsystem::GetHeadPoses(UMetaHumanPerformance* Performance, int32 StartFrame, int32 EndFrame)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	TArray<FMetaHumanPerformanceHeadPose> HeadPoses;
	if (!ValidateAssetArgument(Performance, TEXT("Performance"), false))
	{
		return HeadPoses;
	}
	check(Performance);

	const int64 FrameCount = Performance->AnimationData.Num();
	const int64 End = EndFrame == -1 ? FrameCount : EndFrame;
	if (StartFrame < 0 || StartFrame > FrameCount)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("StartFrame"), FString::Printf(
			TEXT("StartFrame %d is outside the animation, which has %lld frames. Pass a frame from 0 to %lld."), StartFrame, FrameCount, FrameCount));
		return HeadPoses;
	}
	if (End < StartFrame || End > FrameCount)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("EndFrame"), FString::Printf(
			TEXT("EndFrame %d must be from StartFrame (%d) to the frame count (%lld), or -1 for the end of the animation."), EndFrame, StartFrame, FrameCount));
		return HeadPoses;
	}

	HeadPoses.Reserve(static_cast<int32>(End - StartFrame));
	for (int64 Frame = StartFrame; Frame < End; ++Frame)
	{
		const FTransform& Pose = Performance->AnimationData[Frame].Pose;

		FMetaHumanPerformanceHeadPose& HeadPose = HeadPoses.AddDefaulted_GetRef();
		HeadPose.FrameNumber = static_cast<int32>(Frame);
		// As UMetaHumanPerformance::HasValidAnimationPose tells a solved pose from an unprocessed frame's zero transform.
		HeadPose.bIsValid = Pose.IsValid();
		if (HeadPose.bIsValid)
		{
			HeadPose.Transform = Pose;
		}
	}
	return HeadPoses;
}

FMetaHumanPerformanceExportCapabilities UMetaHumanAnimatorScriptingSubsystem::GetExportCapabilities(UMetaHumanPerformance* Performance)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	FMetaHumanPerformanceExportCapabilities Capabilities;
	if (!ValidateAssetArgument(Performance, TEXT("Performance"), false))
	{
		return Capabilities;
	}
	check(Performance);

	Capabilities.bCanExportFaceAnimation = UMetaHumanPerformanceExportUtils::CanExportFaceAnimation(Performance);
	Capabilities.bCanExportBodyAnimation = UMetaHumanPerformanceExportUtils::CanExportBodyAnimation(Performance);
	Capabilities.bCanExportHeadMovement = UMetaHumanPerformanceExportUtils::CanExportHeadMovement(Performance);
	// CanExportVideoTrack and CanExportDepthTrack read the footage's sequences without checking there is footage.
	const bool bHasFootage = IsValid(Performance->FootageCaptureData);
	Capabilities.bCanExportVideoTrack = bHasFootage && UMetaHumanPerformanceExportUtils::CanExportVideoTrack(Performance);
	Capabilities.bCanExportDepthTrack = bHasFootage && UMetaHumanPerformanceExportUtils::CanExportDepthTrack(Performance);
	Capabilities.bCanExportAudioTrack = UMetaHumanPerformanceExportUtils::CanExportAudioTrack(Performance);
	Capabilities.bCanExportLensDistortion = UMetaHumanPerformanceExportUtils::CanExportLensDistortion(Performance);

	// CanExportIdentity reads the Identity's Face without checking there is one.
	const bool bIdentityHasFace = !Performance->Identity || Performance->Identity->FindPartOfClass<UMetaHumanIdentityFace>() != nullptr;
	Capabilities.bCanExportIdentity = bIdentityHasFace && UMetaHumanPerformanceExportUtils::CanExportIdentity(Performance);

	return Capabilities;
}

TArray<FString> UMetaHumanAnimatorScriptingSubsystem::GetAnimationCurveNames(UMetaHumanPerformance* Performance)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	TArray<FString> CurveNames;
	if (!ValidateAssetArgument(Performance, TEXT("Performance"), false))
	{
		return CurveNames;
	}
	check(Performance);

	CurveNames = Performance->GetAnimationCurveNames().Array();
	CurveNames.Sort();
	return CurveNames;
}

TArray<FString> UMetaHumanAnimatorScriptingSubsystem::GetCurvesMissingFromSkeleton(UMetaHumanPerformance* Performance, UObject* TargetSkeletonOrSkeletalMesh)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	TArray<FString> MissingCurves;
	if (!ValidateAssetArgument(Performance, TEXT("Performance"), false)
		|| !ValidateAssetArgument(TargetSkeletonOrSkeletalMesh, TEXT("TargetSkeletonOrSkeletalMesh"), false))
	{
		return MissingCurves;
	}
	check(Performance && TargetSkeletonOrSkeletalMesh);

	if (!TargetSkeletonOrSkeletalMesh->IsA<USkeleton>() && !TargetSkeletonOrSkeletalMesh->IsA<USkeletalMesh>())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("TargetSkeletonOrSkeletalMesh"), FString::Printf(
			TEXT("'%s' is a %s. Pass a Skeleton or a Skeletal Mesh."), *TargetSkeletonOrSkeletalMesh->GetName(), *TargetSkeletonOrSkeletalMesh->GetClass()->GetName()));
		return MissingCurves;
	}

	// The check an Animation Sequence export makes before it records the curves.
	UMetaHumanPerformanceExportAnimationSettings* Settings = NewObject<UMetaHumanPerformanceExportAnimationSettings>(GetTransientPackage());
	Settings->TargetSkeletonOrSkeletalMesh = TargetSkeletonOrSkeletalMesh;
	if (!Settings->GetTargetSkeleton())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("TargetSkeletonOrSkeletalMesh"), FString::Printf(
			TEXT("Skeletal Mesh '%s' has no Skeleton. Pass a Skeleton, or a Skeletal Mesh with one."), *TargetSkeletonOrSkeletalMesh->GetName()));
		return MissingCurves;
	}

	Settings->IsTargetSkeletonCompatible(Performance->GetAnimationCurveNames(), MissingCurves);
	MissingCurves.Sort();
	return MissingCurves;
}
