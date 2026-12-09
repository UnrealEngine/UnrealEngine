// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationModifier.h"
#include "RelativePropsAnimModifier.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#include "RelativeGraphAnimModifier.generated.h"

class UPhysicsAsset;
class URelativeBodyAnnotationData;
class USkeletalMesh;

USTRUCT(MinimalAPI, BlueprintType)
struct FPropPropPairs
{
	GENERATED_BODY()
	// Prop A
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	int32 PropAIdx = INDEX_NONE;
	
	// Prop B
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop", meta=(ReinitializeOnEdit))
	int32 PropBIdx = INDEX_NONE;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FNodeNodePairs
{
	GENERATED_BODY()
	// Node A
	UPROPERTY(EditAnywhere, Category = "Node", meta=(ReinitializeOnEdit))
	FName NodeA = FName("None");
	// Node B
	UPROPERTY(EditAnywhere, Category = "Node", meta=(ReinitializeOnEdit))
	FName NodeB = FName("None");
	
	// Bake specified edge if possible, or delet edge baking 
	UPROPERTY(EditAnywhere, Category = "Node", meta=(ReinitializeOnEdit))
	bool bBaking = true;
};

/**
 * Animation modifier for baking relative body (+ optional props) relationships directly into the unified graph-data anim notify (URelativeGraphBakeAnimNotify)
 */
UCLASS(meta = (IsBlueprintBase = true))
class URelativeGraphAnimModifier : public UAnimationModifier
{
	GENERATED_BODY()

public:
	/** Begin UAnimationModifier interface */
	RELATIVEBODYANIMUTILS_API virtual void OnApply_Implementation(UAnimSequence* InAnimation) override;
	RELATIVEBODYANIMUTILS_API virtual void OnRevert_Implementation(UAnimSequence* InAnimation) override;
	/** End UAnimationModifier interface */

public:
	// Montage path containing this sequence, set to path string for smooth transitions in multi-sequence montages
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	FString MontagePath = "";
	
	/** Rate used to sample the animation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Units = "Hz", UIMin = 1))
	int SampleRate = 30;
	
	// DEPRECATED: Threshold for determining if a bone pair can be considered to be having contact
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	float ContactThreshold = 5.0f;

	// Body skeletal mesh to bake distances for
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TObjectPtr<USkeletalMesh> SkeletalMeshAsset;

	/** The asset to bake the annotation into. Unset, the bake writes to the asset the sequence already uses, else to "<Sequence>_RelIK" next to it */
	UPROPERTY(EditAnywhere, Category = "Settings", AdvancedDisplay)
	TSoftObjectPtr<URelativeBodyAnnotationData> AnnotationAsset;

	// Used for computing local scale-transforms for tracking/effector bodies
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TObjectPtr<UPhysicsAsset> PhysicsAssetOverride;

	// "Static" FK tracking bodies to be checked against effector bodies
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FName> TrackingBodyNames;

	// Movable IK goal bodies
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FName> EffectorBodyNames;

	// Props Info
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (TitleProperty = "SocketName"))
	TArray<FPropsInfo> PropsData;
	
	// Prop Prop Edge Info
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (ReinitializeOnEdit))
	TArray<FPropPropPairs> PropPropEdges;
	
	// Bake tracking body-floor interactions
	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bBodyFloorBaking = false;
	
	// Bake effector-floor interactions
	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bEffectorFloorBaking = false;
	
	// Bake prop-floor interactions
	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bPropsFloorInfoBaking = false;
	
	// Bake tracking body-floor interactions
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FName> BodyFloorPelvisAnchors = {};
	
	// Temporal smoothing amount
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0"))
	int32 TemporalSmoothingRadius = 5;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bBakeOldGraphNotify = false;
	
	// Node-Node Edge Info
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Settings", meta = (ReinitializeOnEdit), AdvancedDisplay)
	TArray<FNodeNodePairs> NodeNodeEdges;

protected:
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, meta = (Category = "Settings"))
	TArray<FAnimationAttributeIdentifier> GeneratedAttributes;

	UPhysicsAsset* GetPhysicsAsset() const;
};
