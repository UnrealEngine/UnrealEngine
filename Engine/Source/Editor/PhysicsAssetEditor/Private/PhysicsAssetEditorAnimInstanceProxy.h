// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimPreviewInstance.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimNode_LinkedInputPose.h"
#include "Animation/AnimNode_SequencePlayer.h"
#include "Animation/AnimNodeSpaceConversions.h"
#include "BoneControllers/AnimNode_RigidBody.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsDeclares.h"

#include "PhysicsAssetEditorAnimInstanceProxy.generated.h"

class UAnimSequence;

/**
 * Source pose for the physics asset editor's rigid body graph. Evaluates the preview animation through the owning
 * proxy so that the animation feeds the simulation instead of bypassing it. The proxy updates the preview animation
 * itself before updating the graph (see FPhysicsAssetEditorAnimInstanceProxy::UpdateAnimationNode), so this node
 * only evaluates.
 */
USTRUCT()
struct FAnimNode_PhysicsAssetEditorPreviewPose : public FAnimNode_Base
{
	GENERATED_BODY()

	// FAnimNode_Base interface
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;
	// End of FAnimNode_Base interface

	/** Proxy that owns this node and evaluates the preview animation */
	FAnimPreviewInstanceProxy* Proxy = nullptr;
};

/** Proxy override for this UAnimInstance-derived class */
USTRUCT()
struct FPhysicsAssetEditorAnimInstanceProxy : public FAnimPreviewInstanceProxy
{
	GENERATED_BODY()

public:
	FPhysicsAssetEditorAnimInstanceProxy();

	FPhysicsAssetEditorAnimInstanceProxy(UAnimInstance* InAnimInstance);

	virtual ~FPhysicsAssetEditorAnimInstanceProxy();

	virtual void Initialize(UAnimInstance* InAnimInstance) override;
	virtual FAnimNode_Base* GetCustomRootNode() override;
	virtual void GetCustomNodes(TArray<FAnimNode_Base*>& OutNodes) override;

	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual void UpdateAnimationNode(const FAnimationUpdateContext& InContext) override;
	virtual bool Evaluate_WithRoot(FPoseContext& Output, FAnimNode_Base* InRootNode) override;

	virtual void AddImpulseAtLocation(FVector Impulse, FVector Location, FName BoneName = NAME_None) override;

	virtual void Grab(FName InBoneName, const FVector& Location, const FRotator& Rotation, bool bRotationConstrained);
	virtual void Ungrab();
	virtual void UpdateHandleTransform(const FTransform& NewTransform);
	virtual void UpdateDriveSettings(bool bLinearSoft, float LinearStiffness, float LinearDamping);
	virtual void CreateSimulationFloor(FBodyInstance* FloorBodyInstance, const FTransform& Transform);
	virtual void DestroySimulationFloor();

private:
	void ConstructNodes();

	FAnimNode_PhysicsAssetEditorPreviewPose PreviewPoseNode;
	FAnimNode_ConvertLocalToComponentSpace LocalToComponentSpace;
	FAnimNode_RigidBody RagdollNode;
	FAnimNode_ConvertComponentToLocalSpace ComponentToLocalSpace;
	FPhysicsAssetSolverSettings SolverSettings;
	FSolverIterations SolverIterations;

	ImmediatePhysics::FActorHandle* TargetActor;
	ImmediatePhysics::FActorHandle* HandleActor;
	ImmediatePhysics::FJointHandle* HandleJoint;
	ImmediatePhysics::FActorHandle* FloorActor;

	/** Set once the deferred simulation warning has been logged, so it is not repeated every frame */
	bool bWarnedDeferredSimulation;
};
