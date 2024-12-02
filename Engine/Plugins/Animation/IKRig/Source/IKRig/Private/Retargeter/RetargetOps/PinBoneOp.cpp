// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "Engine/SkeletalMesh.h"

#include "IKRigObjectVersion.h"

#define LOCTEXT_NAMESPACE "UPinBoneOp"

void FPinBoneData::PostSerialize(const FArchive& Ar)
{
	
#if WITH_EDITORONLY_DATA
	
	if (Ar.IsLoading())
	{
		if (Ar.CustomVer(FIKRigObjectVersion::GUID) < FIKRigObjectVersion::PinBoneTypeAndOffsetsUpgraded)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			BoneToCopyTo.BoneName = BoneToPin_DEPRECATED;
			BoneToCopyFrom.BoneName = BoneToPinTo_DEPRECATED;
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}
	
#endif // WITH_EDITORONLY_DATA
	
}

const FTransform& FPinBoneData::GetParentTransform(int32 BoneIndex, const FRetargetSkeleton& Skeleton, const TArray<FTransform>& Pose)
{
	int32 ParentIndex = Skeleton.GetParentIndex(BoneIndex);
	if (ParentIndex == INDEX_NONE)
	{
		return FTransform::Identity;
	}

	return Pose[ParentIndex];
}

void FPinBoneData::CachePinData(ERetargetSourceOrTarget SkeletonToPinTo, const UIKRetargetProcessor* Processor)
{
	SourceScaleFactorUsedForCachedData = Processor->GetGlobalSettings().SourceScaleFactor;
	
	auto ScaleSourceGlobalTransform = [this](FTransform& InOutTransformToScale)
    {
    	InOutTransformToScale.SetTranslation( InOutTransformToScale.GetTranslation() * SourceScaleFactorUsedForCachedData );
    };

    // get skeletons we are copying from/to
    const FRetargetSkeleton& SkeletonToCopyFrom = Processor->GetSkeleton(SkeletonToPinTo);
    const FRetargetSkeleton& SkeletonToCopyTo = Processor->GetSkeleton(ERetargetSourceOrTarget::Target);

	// get relevant transforms from the retarget poses
    FTransform BoneToCopyFromRefPoseGlobal = SkeletonToCopyFrom.RetargetGlobalPose[BoneToCopyFrom.BoneIndex];
    FTransform BoneToCopyToRefPoseGlobal = SkeletonToCopyTo.RetargetGlobalPose[BoneToCopyTo.BoneIndex];
	FTransform BoneToCopyFromParentRefPoseGlobal = GetParentTransform(BoneToCopyFrom.BoneIndex, SkeletonToCopyFrom, SkeletonToCopyFrom.RetargetGlobalPose);
	FTransform BoneToCopyToParentRefPoseGlobal = GetParentTransform(BoneToCopyFrom.BoneIndex, SkeletonToCopyFrom, SkeletonToCopyFrom.RetargetGlobalPose);
	
	// scale transforms according to the source scale factor
    ScaleSourceGlobalTransform(BoneToCopyFromRefPoseGlobal);
    ScaleSourceGlobalTransform(BoneToCopyToRefPoseGlobal);
	ScaleSourceGlobalTransform(BoneToCopyFromParentRefPoseGlobal);
	ScaleSourceGlobalTransform(BoneToCopyToParentRefPoseGlobal);

	// cache offset from BoneToCopyFrom to BoneToCopyTo in ref pose
    OffsetFromBoneToCopyFromInRefPose = BoneToCopyFromRefPoseGlobal.GetRelativeTransform(BoneToCopyToRefPoseGlobal);
	// cache local transform of BoneToCopyFrom in ref pose
    LocalRefPoseBoneToCopyFrom = BoneToCopyFromParentRefPoseGlobal.GetRelativeTransform(BoneToCopyFromRefPoseGlobal);
	// cache local transform of BoneToCopyTo in ref pose
    LocalRefPoseBoneToCopyTo = BoneToCopyToParentRefPoseGlobal.GetRelativeTransform(BoneToCopyToRefPoseGlobal);
}

bool UPinBoneOp::Initialize(
	const UIKRetargetProcessor* Processor,
	const FRetargetSkeleton& SourceSkeleton,
	const FTargetSkeleton& TargetSkeleton,
	FIKRigLogger& Log)
{
	bool bFullyInitialized = true;
	for (FPinBoneData& PinData : BonesToPin)
	{
		PinData.BoneToCopyTo.BoneIndex = TargetSkeleton.FindBoneIndexByName(PinData.BoneToCopyTo.BoneName);
		
		if (PinTo == ERetargetSourceOrTarget::Source)
		{
			PinData.BoneToCopyFrom.BoneIndex = SourceSkeleton.FindBoneIndexByName(PinData.BoneToCopyFrom.BoneName);
		}
		else
		{
			PinData.BoneToCopyFrom.BoneIndex = TargetSkeleton.FindBoneIndexByName(PinData.BoneToCopyFrom.BoneName);
		}

		const bool bFoundBoneToPin = PinData.BoneToCopyTo.BoneIndex != INDEX_NONE;
		const bool bFoundBoneToPinTo = PinData.BoneToCopyFrom.BoneIndex != INDEX_NONE;
		if (!bFoundBoneToPin)
		{
			bFullyInitialized = false;
			Log.LogWarning(FText::Format(
				LOCTEXT("MissingSourceBone", "Pin Bone retarget op refers to non-existant bone to pin, {0}."),
				FText::FromName(PinData.BoneToCopyTo.BoneName)));
		}

		if (!bFoundBoneToPinTo)
		{
			bFullyInitialized = false;
			Log.LogWarning(FText::Format(
				LOCTEXT("MissingTargetBone", "Pin Bone retarget op refers to non-existant bone to pin to, {0}."),
				FText::FromName(PinData.BoneToCopyFrom.BoneName)));
		}

		// force reinitialization
		PinData.SourceScaleFactorUsedForCachedData = -1.0f;
	}

#if WITH_EDITOR
	if (bFullyInitialized)
	{
		Message = FText::Format(LOCTEXT("ReadyToRun", "Pinning {0} bones."), FText::AsNumber(BonesToPin.Num()));
	}
	else
	{
		Message = FText(LOCTEXT("MissingBonesWarning", "Bone(s) not found. See output log."));
	}

	// record skeletons for UI bone selector widgets
	SourceSkeletonAsset = SourceSkeleton.SkeletalMesh->GetSkeleton();
	TargetSkeletonAsset = TargetSkeleton.SkeletalMesh->GetSkeleton();
#endif

	// always treat this op as "initialized", individual pins will only execute if their prerequisites are met
	return true;
}

void UPinBoneOp::Run(
	const UIKRetargetProcessor* Processor,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	const TArray<FTransform>& PoseToCopyFrom = PinTo == ERetargetSourceOrTarget::Source ? InSourceGlobalPose : OutTargetGlobalPose;
	
	for (FPinBoneData& PinData : BonesToPin)
	{
		bool bValidBoneToCopyFrom = PoseToCopyFrom.IsValidIndex(PinData.BoneToCopyFrom.BoneIndex);
		bool bValidBoneToCopyTo = OutTargetGlobalPose.IsValidIndex(PinData.BoneToCopyTo.BoneIndex);
		if (!bValidBoneToCopyFrom || !bValidBoneToCopyTo)
		{
			continue; // disabled or not successfully initialized
		}

		// recache the offsets if the source is scaled differently
		if (!FMath::IsNearlyEqual(PinData.SourceScaleFactorUsedForCachedData, Processor->GetGlobalSettings().SourceScaleFactor))
		{
			PinData.CachePinData(PinTo, Processor);
		}

		// calculate new transform for bone to pin
		const FTransform NewTransform = GetNewBoneTransform(PinData, Processor, InSourceGlobalPose, OutTargetGlobalPose);
		// apply static local and global offsets
		const FTransform Result = LocalOffset * (NewTransform * GlobalOffset);

		// store result in output pose
		FTransform& BoneToCopyToTransform = OutTargetGlobalPose[PinData.BoneToCopyTo.BoneIndex];
		if (bCopyTranslation)
		{
			BoneToCopyToTransform.SetTranslation(Result.GetLocation());
		}
		if (bCopyRotation)
		{
			BoneToCopyToTransform.SetRotation(Result.GetRotation());
		}
		if (bCopyScale)
		{
			BoneToCopyToTransform.SetScale3D(Result.GetScale3D());
		}
	}
}

void UPinBoneOp::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar.UsingCustomVersion(FIKRigObjectVersion::GUID);

#if WITH_EDITORONLY_DATA
	if (Ar.IsLoading())
	{
		
		if (Ar.CustomVer(FIKRigObjectVersion::GUID) < FIKRigObjectVersion::PinBoneTypeAndOffsetsUpgraded)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS

			// load the boolean "bMaintainOffset" and convert it into the equivalent translation and rotation offset modes
			if (bMaintainOffset_DEPRECATED)
			{
				TranslationMode = EPinBoneTranslationMode::CopyGlobalPositionAndMaintainOffset;
				RotationMode = EPinBoneRotationMode::MaintainOffsetFromBoneToCopyFrom;
			}
			else
			{
				TranslationMode = EPinBoneTranslationMode::CopyGlobalPosition;
				RotationMode = EPinBoneRotationMode::CopyGlobalRotation;
			}

			// load the "PinType" enum and convert it into the equivalent trans/rot/scale toggles
			switch (PinType_DEPRECATED)
			{
			case EPinBoneType::FullTransform:
				{
					bCopyTranslation = true;
					bCopyRotation = true;
					bCopyScale = true;
					break;
				}
			case EPinBoneType::TranslateOnly:
				{
					bCopyTranslation = true;
					bCopyRotation = false;
					bCopyScale = false;
					break;
				}
			case EPinBoneType::RotateOnly:
				{
					bCopyTranslation = false;
					bCopyRotation = true;
					bCopyScale = false;
					break;
				}
			case EPinBoneType::ScaleOnly:
				{
					bCopyTranslation = false;
					bCopyRotation = false;
					bCopyScale = true;
					break;
				}
			default:
				break;
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}
#endif
}

USkeleton* UPinBoneOp::GetSkeleton(bool& bInvalidSkeletonIsError, const IPropertyHandle* PropertyHandle)
{
#if WITH_EDITOR
	if (UPinBoneOp* RunningInstance = Cast<UPinBoneOp>(EditorInstance))
	{
		FName PropertyName = PropertyHandle->GetProperty()->GetFName();
		if (PropertyName == GET_MEMBER_NAME_CHECKED(FPinBoneData, BoneToCopyTo))
		{
			const USkeleton* Skeleton = RunningInstance->PinTo == ERetargetSourceOrTarget::Source ? RunningInstance->TargetSkeletonAsset : RunningInstance->SourceSkeletonAsset;
			return const_cast<USkeleton*>(Skeleton);
		}

		if (PropertyName == GET_MEMBER_NAME_CHECKED(FPinBoneData, BoneToCopyFrom))
		{
			const USkeleton* Skeleton = RunningInstance->PinTo == ERetargetSourceOrTarget::Target ? RunningInstance->TargetSkeletonAsset : RunningInstance->SourceSkeletonAsset;
			return const_cast<USkeleton*>(Skeleton);
		}
	}
#endif
	
	ensureMsgf(false, TEXT("UPinBoneOp unable to get skeleton for UI widget."));
	return nullptr;
}

FTransform UPinBoneOp::GetNewBoneTransform(
	const FPinBoneData& PinData,
	const UIKRetargetProcessor* Processor,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose) const
{
	const TArray<FTransform>& PoseToCopyFrom = PinTo == ERetargetSourceOrTarget::Source ? InSourceGlobalPose : OutTargetGlobalPose;
	const FRetargetSkeleton& SkeletonToCopyFrom = Processor->GetSkeleton(PinTo);
	const FRetargetSkeleton& SkeletonToCopyTo = Processor->GetSkeleton(ERetargetSourceOrTarget::Target);

	// get the current translational offset of BoneToCopyFrom relative to it's parent
	auto GetBoneToCopyFromCurrentVector = [PoseToCopyFrom, SkeletonToCopyFrom, PinData]()
	{
		const FTransform& BoneToCopyFromCurrent = PoseToCopyFrom[PinData.BoneToCopyFrom.BoneIndex];
		const FTransform& ParentOfBoneToCopyFromCurrent = FPinBoneData::GetParentTransform(PinData.BoneToCopyFrom.BoneIndex, SkeletonToCopyFrom, PoseToCopyFrom);
		return BoneToCopyFromCurrent.GetTranslation() - ParentOfBoneToCopyFromCurrent.GetTranslation();
	};
	
	// the resulting offset to return
	FTransform Result = FTransform::Identity;

	// generate translational offset
	switch (TranslationMode)
	{
	case EPinBoneTranslationMode::CopyGlobalPosition:
		{
			Result.SetTranslation(PoseToCopyFrom[PinData.BoneToCopyFrom.BoneIndex].GetTranslation());
			break;
		}
		
	case EPinBoneTranslationMode::CopyGlobalPositionAndMaintainOffset:
		{
			const FTransform BoneToCopyFromTransform = PoseToCopyFrom[PinData.BoneToCopyFrom.BoneIndex];
			Result.SetTranslation((PinData.OffsetFromBoneToCopyFromInRefPose * BoneToCopyFromTransform).GetTranslation());
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPosition:
		{
			const FVector BoneToCopyFromCurrentVector = GetBoneToCopyFromCurrentVector();
			const FTransform& ParentOfBoneToCopyToCurrent = FPinBoneData::GetParentTransform(PinData.BoneToCopyTo.BoneIndex, SkeletonToCopyTo, OutTargetGlobalPose);
			Result.SetTranslation(ParentOfBoneToCopyToCurrent.GetTranslation() + BoneToCopyFromCurrentVector);
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPositionRelativeOffset:
		{
			const double RestPoseLengthDifference = PinData.LocalRefPoseBoneToCopyTo.GetTranslation().Size() - PinData.LocalRefPoseBoneToCopyFrom.GetTranslation().Size();
			const FVector BoneToCopyFromTranslationCurrent = GetBoneToCopyFromCurrentVector();
			double CurrentLength;
			FVector BoneToCopyFromTranslationNorm;
			BoneToCopyFromTranslationCurrent.ToDirectionAndLength(BoneToCopyFromTranslationNorm, CurrentLength);
			const FVector BoneToCopyFromRelativeOffset = BoneToCopyFromTranslationNorm * (CurrentLength + RestPoseLengthDifference);
		
			const FTransform& ParentOfBoneToCopyToCurrent = FPinBoneData::GetParentTransform(PinData.BoneToCopyTo.BoneIndex, SkeletonToCopyTo, OutTargetGlobalPose);
			Result.SetTranslation(ParentOfBoneToCopyToCurrent.GetTranslation() + BoneToCopyFromRelativeOffset);
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPositionRelativeScaled:
		{
			const double LengthOfBoneToCopyToInRefPose = PinData.LocalRefPoseBoneToCopyTo.GetTranslation().Size();
			const double LengthOfBoneToCopyFromInRefPose = PinData.LocalRefPoseBoneToCopyFrom.GetTranslation().Size();
			double RestPoseLengthRatio = 1.0f;
			if (LengthOfBoneToCopyFromInRefPose > KINDA_SMALL_NUMBER)
			{
				RestPoseLengthRatio = LengthOfBoneToCopyToInRefPose / LengthOfBoneToCopyFromInRefPose;
			}
		
			const FVector BoneToCopyFromTranslationCurrent = GetBoneToCopyFromCurrentVector();
			double CurrentLength;
			FVector BoneToCopyFromTranslationNorm;
			BoneToCopyFromTranslationCurrent.ToDirectionAndLength(BoneToCopyFromTranslationNorm, CurrentLength);
			const FVector BoneToCopyFromRelativeOffset = BoneToCopyFromTranslationNorm * (CurrentLength * RestPoseLengthRatio);
		
			const FTransform& ParentOfBoneToCopyToCurrent = FPinBoneData::GetParentTransform(PinData.BoneToCopyTo.BoneIndex, SkeletonToCopyTo, OutTargetGlobalPose);
			Result.SetTranslation(ParentOfBoneToCopyToCurrent.GetTranslation() + BoneToCopyFromRelativeOffset);
			break;
		}
		
	default:
		ensureAlwaysMsgf(false, TEXT("Missing translation offset mode."));
		break;
	}

	// generate rotational offset
	switch (RotationMode)
	{
	case EPinBoneRotationMode::CopyGlobalRotation:
		{
			Result.SetRotation(PoseToCopyFrom[PinData.BoneToCopyFrom.BoneIndex].GetRotation());
			break;
		}
	case EPinBoneRotationMode::MaintainOffsetFromBoneToCopyFrom:
		{
			const FTransform& BoneToCopyFromRefPoseGlobal = SkeletonToCopyFrom.RetargetGlobalPose[PinData.BoneToCopyFrom.BoneIndex];
			const FTransform& BoneToCopyToRefPoseGlobal = SkeletonToCopyTo.RetargetGlobalPose[PinData.BoneToCopyTo.BoneIndex];
			const FTransform Offset = BoneToCopyFromRefPoseGlobal.GetRelativeTransform(BoneToCopyToRefPoseGlobal);
			const FTransform BoneToCopyFromTransform = PoseToCopyFrom[PinData.BoneToCopyFrom.BoneIndex];
			Result.SetRotation((Offset * BoneToCopyFromTransform).GetRotation());
			break;
		}
		
	default:
		ensureAlwaysMsgf(false, TEXT("Missing rotation offset mode."));
		break;
	}

	return Result;
}

#undef LOCTEXT_NAMESPACE
