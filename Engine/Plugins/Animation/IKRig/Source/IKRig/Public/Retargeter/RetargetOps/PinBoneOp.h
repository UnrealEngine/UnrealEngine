// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOps.h"

#include "PinBoneOp.generated.h"

#define LOCTEXT_NAMESPACE "PinBoneOp"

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

	void CachePinData(ERetargetSourceOrTarget InSkeletonToCopyFrom, const FIKRetargetProcessor& Processor);

	// The bone to copy FROM.
	UPROPERTY(EditAnywhere, Category=Settings, meta=(ReinitializeOnEdit))
	FBoneReference BoneToCopyFrom;
	// The bone to copy TO. Will have its transform pinned to BoneToCopyFrom
	UPROPERTY(EditAnywhere, Category=Settings, meta=(ReinitializeOnEdit))
	FBoneReference BoneToCopyTo;

	// the scale factor used to calculate all the cached offset (lazy evaluated when scale factor is modified)
	double SourceScaleFactor;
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

USTRUCT(BlueprintType, meta = (DisplayName = "Pin Bone Settings"))
struct IKRIG_API FIKRetargetPinBoneOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()
	
	/** A list of bone-pairs to copy transforms between */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Setup, meta=(ReinitializeOnEdit))
	TArray<FPinBoneData> BonesToPin;

	/** Which skeleton to copy animation from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	ERetargetSourceOrTarget SkeletonToCopyFrom = ERetargetSourceOrTarget::Target;

	/** Copy the translation of the bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	bool bCopyTranslation = true;

	/** Copy the rotation of the bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	bool bCopyRotation = true;
	
	/** Copy the scale of the bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	bool bCopyScale = true;

	/** Update children bone transforms (recursively). */
	UPROPERTY(EditAnywhere, Category=Settings)
	bool bPropagateToChildren = false;

	/** The method used to calculate the translation of the bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	EPinBoneTranslationMode TranslationMode = EPinBoneTranslationMode::CopyGlobalPosition;

	/** The method used to calculate the rotation of the bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	EPinBoneRotationMode RotationMode = EPinBoneRotationMode::CopyGlobalRotation;

	/** A manual offset to apply in global space */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	FTransform GlobalOffset;

	/** A manual offset to apply in local space */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	FTransform LocalOffset;

#if WITH_EDITOR
	virtual USkeleton* GetSkeleton(const FName InPropertyName) override;
#endif
};

USTRUCT(BlueprintType, meta = (DisplayName = "Pin Bones"))
struct IKRIG_API FIKRetargetPinBoneOp : public FIKRetargetOpBase
{
	GENERATED_BODY()

	virtual bool Initialize(
		const FIKRetargetProcessor& Processor,
		const FRetargetSkeleton& SourceSkeleton,
		const FTargetSkeleton& TargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& Log) override;
	
	virtual void Run(
		FIKRetargetProcessor& Processor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	virtual FIKRetargetOpSettingsBase* GetSettings() override;

	virtual void SetSettings(const FIKRetargetOpSettingsBase* InSettings) override;
	
	virtual const UScriptStruct* GetSettingsType() const override;
	
	virtual const UScriptStruct* GetType() const override;

	virtual const UClass* GetControllerType() const override;

	UPROPERTY()
	FIKRetargetPinBoneOpSettings Settings;
	
#if WITH_EDITOR
	virtual FText GetWarningMessage() const override;
#endif

private:

	bool bFoundAllBonesToPin = false;

	FTransform GetNewBoneTransform(
		const FPinBoneData& PinData,
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) const;
};

/* The blueprint/python API for editing a Pin Bone Op */
UCLASS(BlueprintType)
class IKRIG_API UIKRetargetPinBoneController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()
	
public:
	/* Get the current op settings as a struct.
	 * @return FIKRetargetPinBoneOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	FIKRetargetPinBoneOpSettings GetSettings();

	/* Set the op settings. Input is a custom struct type for this op.
	 * @param InSettings a FIKRetargetPinBoneOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	void SetSettings(FIKRetargetPinBoneOpSettings InSettings);

	/* Clear all the bone pairs */
	UFUNCTION(BlueprintCallable, Category = BonePairs)
	void ClearAllBonePairs();

	/* Clear all the bone pairs
	 * @param InBoneToCopyFrom the name of the bone to copy animation from
	 * @param InBoneToCopyTo the name of the bone to apply animation to
	 * NOTE: if the bone to copy to is already present in the op, it will be updated with the new bone to copy from. */
	UFUNCTION(BlueprintCallable, Category = BonePairs)
	void SetBonePair(const FName InBoneToCopyFrom, const FName InBoneToCopyTo);

	/* Get all the bone pairs currently stored in the op.
	 * @return a map with target bones as keys and source bones as values. */
	UFUNCTION(BlueprintCallable, Category = BonePairs)
	TMap<FName,FName> GetAllBonePairs();
};

//
// BEGIN DEPRECATED UOBJECT-based OP
//
PRAGMA_DISABLE_DEPRECATION_WARNINGS
UCLASS(Deprecated)
class
UE_DEPRECATED(5.6, "This type has been replaced with FIKRetargetCurveRemapOp.")
IKRIG_API UDEPRECATED_PinBoneOp : public UDEPRECATED_RetargetOpBase
{
	GENERATED_BODY()

public:
	
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct) override
	{
		OutInstancedStruct.InitializeAs(FIKRetargetPinBoneOp::StaticStruct());
		FIKRetargetPinBoneOp& NewOp = OutInstancedStruct.GetMutable<FIKRetargetPinBoneOp>();
		NewOp.Settings.BonesToPin = BonesToPin;
		NewOp.Settings.SkeletonToCopyFrom = PinTo;
		NewOp.Settings.bCopyTranslation = bCopyTranslation;
		NewOp.Settings.bCopyRotation = bCopyRotation;
		NewOp.Settings.bCopyScale = bCopyScale;
		NewOp.Settings.TranslationMode = TranslationMode;
		NewOp.Settings.RotationMode = RotationMode;
		NewOp.Settings.GlobalOffset = GlobalOffset;
		NewOp.Settings.LocalOffset = LocalOffset;
	};

	// UObject interface
	virtual void Serialize(FArchive& Ar) override;
	// ~END UObject interface
	
	UPROPERTY()
	TArray<FPinBoneData> BonesToPin;
	UPROPERTY()
	ERetargetSourceOrTarget PinTo = ERetargetSourceOrTarget::Target;
	UPROPERTY()
	bool bCopyTranslation = true;
	UPROPERTY()
	bool bCopyRotation = true;
	UPROPERTY()
	bool bCopyScale = true;
	UPROPERTY()
	EPinBoneTranslationMode TranslationMode;
	UPROPERTY()
	EPinBoneRotationMode RotationMode;
	UPROPERTY()
	FTransform GlobalOffset;
	UPROPERTY()
	FTransform LocalOffset;

private:

	UE_DEPRECATED(5.6, "Uses separate translation/rotation offset modes")
	UPROPERTY()
	bool bMaintainOffset_DEPRECATED = true;
	
	UE_DEPRECATED(5.6, "Uses separate translate/rotate/scale checkboxes")
	UPROPERTY()
	EPinBoneType PinType_DEPRECATED;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
