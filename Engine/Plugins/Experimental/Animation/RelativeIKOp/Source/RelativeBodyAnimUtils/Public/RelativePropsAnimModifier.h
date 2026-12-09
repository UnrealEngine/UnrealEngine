// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RelativeBodyAnimModifier.h"
#include "UObject/ObjectPtr.h"

#include "RelativePropsAnimModifier.generated.h"

class UPhysicsAsset;
class URelativePropsBakeAnimNotify;
class USkeletalMesh;
struct FMeshDescription;

USTRUCT(MinimalAPI, BlueprintType)
struct FPropsInfo
{
	GENERATED_BODY()
	// Prop mesh to preview
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	TObjectPtr<UStaticMesh> PropStaticMeshAsset;
	
	// Prop mesh to preview
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	TObjectPtr<USkeletalMesh> PropSkeletalMeshAsset;
	
	// Prop that require contact position to be stable or pinned
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	bool GlueToPropWhenContact = false;
	
	// Prop that decide character position, which will be used to change pelvis transform
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
    bool PropIsPelvisOffsetAnchors = false;
    
	// Prop that is fixed for relative IK
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	bool PropIsForceFixed = false;
	
	// Prop that stays in global environment
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	bool PropIsForceGlobal = false;

	// Prop that moves rapidly or should be excluded from the damping/regularization process
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	bool PropIsForceUndamped = false;

	// Source skeletal mesh bone to attach prop to
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	FName SocketName;

	// Local transform of prop relative to attach bone
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	FTransform AttachTransform;
	
	// Prop mesh to anim sequence
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	TObjectPtr<UAnimSequence> PropAnimSequence;
	
	// Prop mesh to anim sequence start time
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	float PropAnimStartTime = 0.0f;
	
	// Prop mesh to anim sequence is looping
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	bool PropAnimIsLooping = true;

public:
	FMeshDescription* GetMeshDescription(int32 LodIndex) const;
};

/**
 * Animation modifier for baking relative body relationships into anim notify
 */
UCLASS(meta = (IsBlueprintBase = true))
class URelativePropsAnimModifier : public URelativeBodyAnimModifier
{
	GENERATED_BODY()

public:
	/** Begin UAnimationModifier interface */
	RELATIVEBODYANIMUTILS_API virtual void OnApply_Implementation(UAnimSequence* InAnimation) override;
	/** End UAnimationModifier interface */

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "SocketName"))
	TArray<FPropsInfo> PropsData;

	/**  Relative Props Notify subclass to create */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (TitleProperty = "PropsNotifyClass"))
	TSubclassOf<URelativePropsBakeAnimNotify> PropsNotifyClass = nullptr;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (TitleProperty = "PropsFloorInfoBaking"))
	bool bPropsFloorInfoBaking = false;
	
};