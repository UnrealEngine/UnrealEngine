// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/Interface_BoneReferenceSkeletonProvider.h"
#include "Retargeter/IKRetargetOps.h"

#include "PinBoneOp.generated.h"

#define LOCTEXT_NAMESPACE "RetargetOps"

UENUM()
enum class EPinBoneType : uint8
{
	FullTransform,
	TranslateOnly,
	RotateOnly,
	ScaleOnly
};

USTRUCT(BlueprintType)
struct FPinBoneData
{
	GENERATED_BODY()

	void PostSerialize(const FArchive& Ar);
	
	static const FTransform& GetParentTransform(int32 BoneIndex, const FRetargetSkeleton& Skeleton, const TArray<FTransform>& Pose);

	void CachePinData(ERetargetSourceOrTarget SkeletonToPinTo, const UIKRetargetProcessor* Processor);

	// The bone to be affected by this op. Will have its transform modified to match the BoneToCopyFrom
	UPROPERTY(EditAnywhere, Category=Settings)
	FBoneReference BoneToCopyTo;
	// The bone to copy transform from.
	UPROPERTY(EditAnywhere, Category=Settings)
	FBoneReference BoneToCopyFrom;

	// the scale factor used to calculate all the cached offset (lazy evaluated when scale factor is modified)
	float SourceScaleFactorUsedForCachedData;
	// the local transform of the BoneToCopyTo in the ref pose
	FTransform LocalRefPoseBoneToCopyTo;
	// the local transform of the BoneToCopyTo in the ref pose
	FTransform LocalRefPoseBoneToCopyFrom;
	// the relative transform between the BoneToCopyFrom and BoneToCopyTo in the reference pose
	FTransform OffsetFromBoneToCopyFromInRefPose;

	// deprecated properties
	UPROPERTY(meta=(DeprecatedProperty))
	FName BoneToPin_DEPRECATED;
	UPROPERTY(meta=(DeprecatedProperty))
	FName BoneToPinTo_DEPRECATED;
};

template<>
struct TStructOpsTypeTraits<FPinBoneData> : public TStructOpsTypeTraitsBase2<FPinBoneData>
{
	enum
	{
		WithPostSerialize = true,
	};
};

UENUM()
enum class EPinBoneTranslationMode : uint8
{
	// Copy the global position of BoneToCopyFrom
	CopyGlobalPosition,
	// Copy the local translation (relative to parent), in global space, from BoneToCopyFrom to BoneToCopyTo
	CopyLocalPosition,
	// Copy the local translation, in global space, from BoneToCopyFrom to BoneToCopyTo and add the difference in lengths in the reference pose
	CopyLocalPositionRelativeOffset,
	// Copy the local translation, in global space, from BoneToCopyFrom to BoneToCopyTo and scale by the relative lengths in the reference pose
	CopyLocalPositionRelativeScaled,
	// Copy the global position of BoneToCopyFrom, and add the local offset between BoneToCopyFrom and BoneToCopyTo in the reference pose
	CopyGlobalPositionAndMaintainOffset,
};

UENUM()
enum class EPinBoneRotationMode : uint8
{
	// no offset is maintained
	CopyGlobalRotation,
	// maintains rotation offset between BoneToCopyTo and BoneToCopyFrom in the reference pose
	MaintainOffsetFromBoneToCopyFrom
};

UCLASS(BlueprintType, EditInlineNew)
class IKRIG_API UPinBoneOp : public URetargetOpBase, public IBoneReferenceSkeletonProvider
{
	GENERATED_BODY()

public:
	
	virtual bool Initialize(
	const UIKRetargetProcessor* Processor,
		const FRetargetSkeleton& SourceSkeleton,
		const FTargetSkeleton& TargetSkeleton,
		FIKRigLogger& Log) override;
	
	virtual void Run(
		const UIKRetargetProcessor* Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	// UObject interface
	virtual void Serialize(FArchive& Ar) override;
	// ~END UObject interface

	// IBoneReferenceSkeletonProvider overrides.
	virtual USkeleton* GetSkeleton(bool& bInvalidSkeletonIsError, const IPropertyHandle* PropertyHandle) override;
	// ~END IBoneReferenceSkeletonProvider overrides.

	// A list of bone-pairs to copy transforms between
	UPROPERTY(EditAnywhere, Category=Settings)
	TArray<FPinBoneData> BonesToPin;

	// Which skeleton to use to copy animation from (usually the target).
	UPROPERTY(EditAnywhere, Category=Settings, meta=(DisplayName="Skeleton To Copy From"))
	ERetargetSourceOrTarget PinTo = ERetargetSourceOrTarget::Target;

	// Copy the translation of the bone.
	UPROPERTY(EditAnywhere, Category=Settings)
	bool bCopyTranslation = true;

	// Copy the rotation of the bone.
	UPROPERTY(EditAnywhere, Category=Settings)
	bool bCopyRotation = true;
	
	// Copy the scale of the bone.
	UPROPERTY(EditAnywhere, Category=Settings)
	bool bCopyScale = true;

	// The method used to calculate the translation of the bone.
	UPROPERTY(EditAnywhere, Category=Settings)
	EPinBoneTranslationMode TranslationMode;

	// The method used to calculate the rotation of the bone.
	UPROPERTY(EditAnywhere, Category=Settings)
	EPinBoneRotationMode RotationMode;

	// A manual offset to apply in global space
	UPROPERTY(EditAnywhere, Category=Settings)
	FTransform GlobalOffset;

	// A manual offset to apply in local space
	UPROPERTY(EditAnywhere, Category=Settings)
	FTransform LocalOffset;
	
#if WITH_EDITOR
	virtual FText GetNiceName() const override { return FText(LOCTEXT("OpName", "Pin Bone")); };
	virtual FText WarningMessage() const override { return Message; };
	FText Message;

private:
	USkeleton* SourceSkeletonAsset;
	USkeleton* TargetSkeletonAsset;
#endif

private:

	FTransform GetNewBoneTransform(
		const FPinBoneData& PinData,
		const UIKRetargetProcessor* Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) const;

	UE_DEPRECATED(5.6, "Uses separate translation/rotation offset modes")
	UPROPERTY()
	bool bMaintainOffset_DEPRECATED = true;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(5.6, "Uses separate translate/rotate/scale checkboxes")
	UPROPERTY()
	EPinBoneType PinType_DEPRECATED;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

#undef LOCTEXT_NAMESPACE
