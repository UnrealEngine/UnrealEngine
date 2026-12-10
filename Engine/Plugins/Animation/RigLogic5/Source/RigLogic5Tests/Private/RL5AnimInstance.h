// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"

#include "AnimNode_RL5.h"

#include "RL5AnimInstance.generated.h"

class FRL5RigInstance;
struct FRL5MeshStreamingState;
class UAnimSequenceBase;

// The source of the native host's node: the reference pose, the curves of an animation played in
// a loop and, over them, the control values set on the mesh and on the instance.
struct FRL5ControlSource : public FAnimNode_Base
{
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;

	// Kept alive by URL5AnimInstance::Animation.
	const UAnimSequenceBase* Animation = nullptr;
	double Time = 0.0;
	FBlendedHeapCurve Controls;
};

USTRUCT()
struct FRL5AnimInstanceProxy : public FAnimInstanceProxy
{
	GENERATED_BODY()

public:
	FRL5AnimInstanceProxy() = default;
	explicit FRL5AnimInstanceProxy(UAnimInstance* InAnimInstance)
		: FAnimInstanceProxy(InAnimInstance)
	{
	}

	FAnimNode_RL5 Node;

protected:
	virtual void Initialize(UAnimInstance* InAnimInstance) override;
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual FAnimNode_Base* GetCustomRootNode() override;
	virtual void GetCustomNodes(TArray<FAnimNode_Base*>& OutNodes) override;

private:
	FRL5ControlSource ControlSource;
	// Of the control values last copied into ControlSource.
	uint32 ControlsHash = 0;
};

// The tests' host of the RigLogic 5 node on a skeletal mesh component with no anim graph asset, on a mesh carrying a
// DNA3 asset: the rig's inputs are the mesh's URL5PreviewUserData, where it carries one, and the control values set
// here, which win over the mesh's.
UCLASS(MinimalAPI, Transient, NotBlueprintable, meta = (DisplayName = "RigLogic 5"))
class URL5AnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	// Curve is the curve the rig reads a raw control from: "<object>_<attribute>" for the control
	// named "<object>.<attribute>". A name no control reads is an anim curve of that name and no more.
	UFUNCTION(BlueprintCallable, Category = "RigLogic 5")
	void SetControl(FName Curve, float Value);

	UFUNCTION(BlueprintPure, Category = "RigLogic 5")
	float GetControl(FName Curve) const;

	UFUNCTION(BlueprintCallable, Category = "RigLogic 5")
	void ResetControls();

	// The node's rig instance. Game thread.
	const FRL5RigInstance* GetRigInstance() const;
	// The streaming state the node's binds read in place of its mesh's; null: the mesh's again. False before the node's
	// first bind. Game thread.
	bool SetStreamingState(const FRL5MeshStreamingState* State);

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;

private:
	friend struct FRL5AnimInstanceProxy;

	// The control values SetControl sets; no details panel edits them.
	UPROPERTY()
	TMap<FName, float> Controls;

	// The animation the proxy's source reads on a worker thread.
	UPROPERTY(Transient)
	TObjectPtr<const UAnimSequenceBase> Animation;
};
