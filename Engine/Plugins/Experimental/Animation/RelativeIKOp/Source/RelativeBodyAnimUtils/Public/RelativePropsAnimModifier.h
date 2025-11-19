// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RelativeBodyAnimModifier.h"
#include "MeshDescription.h"
#include "UObject/ObjectPtr.h"

#include "RelativePropsAnimModifier.generated.h"

class UPhysicsAsset;
class URelativePropsBakeAnimNotify;
class USkeletalMesh;
struct FAnimPose;
struct FReferenceSkeleton;

/**
 * Animation modifier for baking relative body relationships into anim notify
 */
UCLASS(meta = (IsBlueprintBase = true))
class RELATIVEBODYANIMUTILS_API URelativePropsAnimModifier : public URelativeBodyAnimModifier
{
	GENERATED_BODY()

public:
	/** Begin UAnimationModifier interface */
	virtual void OnApply_Implementation(UAnimSequence* InAnimation) override;
	/** End UAnimationModifier interface */

public:
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "PropsStaticMeshs"))
	TArray<TObjectPtr<UStaticMesh>> PropsStaticMeshs;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "PropsAttachBones"))
	TArray<FName> PropsAttachBones;

	/** The local offset transform that defines the attachment position on the props static mesh */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "PropsOffsetTransforms"))
	TArray<FTransform> PropsOffsetTransforms;

	/**  Relative Props Notify subclass to create */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (TitleProperty = "PropsNotifyClass"))
	TSubclassOf<URelativePropsBakeAnimNotify> PropsNotifyClass = nullptr;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (TitleProperty = "PropsFloorInfoBaking"))
	bool bPropsFloorInfoBaking = false;
protected:
	void GetPropsVertices(TArray<TArray<FVector3f>>& PropsVLocations, const FAnimPose& AnimPose);
};