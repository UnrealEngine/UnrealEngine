// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetEditorAnimInstanceProxy.h"
#include "PhysicsAssetEditorAnimInstance.h"
#include "PhysicsAssetEditorModule.h"
#include "PhysicsAssetEditorSharedData.h"
#include "PhysicsAssetEditorSkeletalMeshComponent.h"

#include "HAL/IConsoleManager.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsActorHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsAdapters.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsJointHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsSimulation.h"
#include "PhysicsEngine/PhysicsAsset.h"

//PRAGMA_DISABLE_OPTIMIZATION

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsAssetEditorAnimInstanceProxy)

namespace
{
	// True while the editor is simulating with the RBAN solver. The preview instance also plays the animation while
	// the editor is not simulating, and the rigid body node must not run then.
	bool IsRunningRigidBodySimulation(const UAnimInstance& AnimInstance)
	{
		const UPhysicsAssetEditorSkeletalMeshComponent* EditorComponent = Cast<UPhysicsAssetEditorSkeletalMeshComponent>(AnimInstance.GetSkelMeshComponent());
		const FPhysicsAssetEditorSharedData* SharedData = EditorComponent ? EditorComponent->SharedData : nullptr;
		if ((SharedData == nullptr) || !SharedData->bRunningSimulation || (SharedData->PhysicsAsset == nullptr))
		{
			return false;
		}

		return SharedData->PhysicsAsset->SolverType == EPhysicsAssetSolverType::RBAN;
	}

	// Mirrors the timing selection in FAnimNode_RigidBody::EvaluateSkeletalControl_AnyThread, which lets
	// p.RigidBodyNode.DeferredSimulationForceDefault override the node's own setting.
	bool IsRigidBodySimulationDeferred(const FAnimNode_RigidBody& RigidBodyNode)
	{
		const IConsoleVariable* DeferredDefault = IConsoleManager::Get().FindConsoleVariable(TEXT("p.RigidBodyNode.DeferredSimulationDefault"));
		const IConsoleVariable* DeferredForceDefault = IConsoleManager::Get().FindConsoleVariable(TEXT("p.RigidBodyNode.DeferredSimulationForceDefault"));
		const bool bDeferredDefault = (DeferredDefault != nullptr) && DeferredDefault->GetBool();
		const bool bForceDefault = (DeferredForceDefault != nullptr) && DeferredForceDefault->GetBool();

		if ((RigidBodyNode.SimulationTiming == ESimulationTiming::Default) || bForceDefault)
		{
			return bDeferredDefault;
		}

		return RigidBodyNode.SimulationTiming == ESimulationTiming::Deferred;
	}
}

void FAnimNode_PhysicsAssetEditorPreviewPose::Evaluate_AnyThread(FPoseContext& Output)
{
	// FAnimPreviewInstanceProxy::Evaluate requires the game thread. That holds here because UAnimPreviewInstance never
	// runs parallel work (CanRunParallelWork returns false), which keeps the whole graph on the game thread.
	if (Proxy)
	{
		Proxy->FAnimPreviewInstanceProxy::Evaluate(Output);
	}
}

FPhysicsAssetEditorAnimInstanceProxy::FPhysicsAssetEditorAnimInstanceProxy()
	: TargetActor(nullptr)
	, HandleActor(nullptr)
	, HandleJoint(nullptr)
	, FloorActor(nullptr)
	, bWarnedDeferredSimulation(false)
{
}

FPhysicsAssetEditorAnimInstanceProxy::FPhysicsAssetEditorAnimInstanceProxy(UAnimInstance* InAnimInstance)
	: FAnimPreviewInstanceProxy(InAnimInstance)
	, TargetActor(nullptr)
	, HandleActor(nullptr)
	, HandleJoint(nullptr)
	, FloorActor(nullptr)
	, bWarnedDeferredSimulation(false)
{
}

FPhysicsAssetEditorAnimInstanceProxy::~FPhysicsAssetEditorAnimInstanceProxy()
{
}

void FPhysicsAssetEditorAnimInstanceProxy::Initialize(UAnimInstance* InAnimInstance)
{
	FAnimPreviewInstanceProxy::Initialize(InAnimInstance);
	ConstructNodes();

	UPhysicsAsset* PhysicsAsset = InAnimInstance->GetSkelMeshComponent()->GetPhysicsAsset();
	if (PhysicsAsset != nullptr)
	{
		SolverSettings = PhysicsAsset->SolverSettings;
		SolverIterations = PhysicsAsset->SolverIterations;
	}

	// Re-initialization rebuilds the rigid body node's simulation, which owned these handles
	TargetActor = nullptr;
	HandleActor = nullptr;
	HandleJoint = nullptr;
	FloorActor = nullptr;
}

void FPhysicsAssetEditorAnimInstanceProxy::ConstructNodes()
{
	PreviewPoseNode.Proxy = this;
	LocalToComponentSpace.LocalPose.SetLinkNode(&PreviewPoseNode);
	RagdollNode.ComponentPose.SetLinkNode(&LocalToComponentSpace);
	ComponentToLocalSpace.ComponentPose.SetLinkNode(&RagdollNode);

	RagdollNode.SimulationSpace = ESimulationSpace::WorldSpace;
	RagdollNode.ActualAlpha = 1.0f;

	// The editor manipulates the simulation from the game thread (grab, poke, floor), which is only safe when the
	// simulation is not running as a deferred task.
	RagdollNode.SimulationTiming = ESimulationTiming::Synchronous;
}

FAnimNode_Base* FPhysicsAssetEditorAnimInstanceProxy::GetCustomRootNode()
{
	return &ComponentToLocalSpace;
}

void FPhysicsAssetEditorAnimInstanceProxy::GetCustomNodes(TArray<FAnimNode_Base*>& OutNodes)
{
	OutNodes.Add(&PreviewPoseNode);
	OutNodes.Add(&LocalToComponentSpace);
	OutNodes.Add(&RagdollNode);
	OutNodes.Add(&ComponentToLocalSpace);
}

void FPhysicsAssetEditorAnimInstanceProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimPreviewInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);

	// Alpha switches the rigid body node between simulating and passing the preview animation through. The editor
	// manipulates the simulation from the game thread (grab, poke, floor), which is unsafe while a deferred simulation
	// task may be running, so the node is also kept passive in that case.
	const bool bSimulating = IsRunningRigidBodySimulation(*InAnimInstance);
	const bool bDeferred = IsRigidBodySimulationDeferred(RagdollNode);
	RagdollNode.Alpha = (bSimulating && !bDeferred) ? 1.0f : 0.0f;

	if (bSimulating && bDeferred && !bWarnedDeferredSimulation)
	{
		UE_LOGF(LogPhysicsAssetEditor, Warning, "Rigid body simulation is disabled in the Physics Asset Editor because p.RigidBodyNode.DeferredSimulationForceDefault forces deferred simulation, which cannot be manipulated safely from the editor.");
		bWarnedDeferredSimulation = true;
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::UpdateAnimationNode(const FAnimationUpdateContext& InContext)
{
	// The preview animation is updated before the graph rather than from PreviewPoseNode: the base update increments
	// the proxy's update counter, and the pose links in the graph must synchronize with the final value.
	if (IsSkeletonValid())
	{
		FAnimPreviewInstanceProxy::UpdateAnimationNode(InContext);
	}

	ComponentToLocalSpace.Update_AnyThread(InContext);
}

bool FPhysicsAssetEditorAnimInstanceProxy::Evaluate_WithRoot(FPoseContext& Output, FAnimNode_Base* InRootNode)
{
	ImmediatePhysics::FSimulation* Simulation = RagdollNode.GetSimulation();
	if (Simulation != nullptr)
	{
		Simulation->SetSolverSettings(
			SolverSettings.FixedTimeStep,
			SolverSettings.CullDistance,
			SolverSettings.MaxDepenetrationVelocity,
			SolverSettings.bUseLinearJointSolver,
			SolverSettings.PositionIterations,
			SolverSettings.VelocityIterations,
			SolverSettings.ProjectionIterations,
			SolverSettings.bUseManifolds);
	}

	if ((InRootNode != nullptr) && (InRootNode == GetRootNode()))
	{
		EvaluationCounter.Increment();
	}

	InRootNode->Evaluate_AnyThread(Output);
	return true;
}

void FPhysicsAssetEditorAnimInstanceProxy::AddImpulseAtLocation(FVector Impulse, FVector Location, FName BoneName)
{
	RagdollNode.AddImpulseAtLocation(Impulse, Location, BoneName);
}

void FPhysicsAssetEditorAnimInstanceProxy::Grab(FName InBoneName, const FVector& Location, const FRotator& Rotation, bool bRotationConstrained)
{
	ImmediatePhysics::FSimulation* Simulation = RagdollNode.GetSimulation();

	if (TargetActor != nullptr)
	{
		Ungrab();
	}

	for (int ActorIndex = 0; ActorIndex < Simulation->NumActors(); ++ActorIndex)
	{
		if (Simulation->GetActorHandle(ActorIndex)->GetName() == InBoneName)
		{
			TargetActor = Simulation->GetActorHandle(ActorIndex);
			break;
		}
	}

	if (TargetActor != nullptr)
	{
		FTransform HandleTransform = FTransform(Rotation, Location);
		HandleActor = Simulation->CreateActor(ImmediatePhysics::MakeKinematicActorSetup(nullptr, HandleTransform));
		HandleActor->SetWorldTransform(HandleTransform);
		HandleActor->SetKinematicTarget(HandleTransform);

		HandleJoint = Simulation->CreateJoint(ImmediatePhysics::MakeJointSetup(nullptr, TargetActor, HandleActor));
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::Ungrab()
{
	if (TargetActor != nullptr)
	{
		ImmediatePhysics::FSimulation* Simulation = RagdollNode.GetSimulation();
		Simulation->DestroyJoint(HandleJoint);
		Simulation->DestroyActor(HandleActor);
		TargetActor = nullptr;
		HandleActor = nullptr;
		HandleJoint = nullptr;
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::UpdateHandleTransform(const FTransform& NewTransform)
{
	if (HandleActor != nullptr)
	{
		HandleActor->SetKinematicTarget(NewTransform);
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::UpdateDriveSettings(bool bLinearSoft, float LinearStiffness, float LinearDamping)
{
	using namespace Chaos;
	if (HandleJoint != nullptr)
	{
		HandleJoint->SetSoftLinearSettings(bLinearSoft, LinearStiffness, LinearDamping);
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::CreateSimulationFloor(FBodyInstance* FloorBodyInstance, const FTransform& Transform)
{
	using namespace Chaos;

	DestroySimulationFloor();

	ImmediatePhysics::FSimulation* Simulation = RagdollNode.GetSimulation();
	if (Simulation != nullptr)
	{
		FloorActor = Simulation->CreateActor(ImmediatePhysics::MakeKinematicActorSetup(FloorBodyInstance, Transform));
		if (FloorActor != nullptr)
		{
			Simulation->AddToCollidingPairs(FloorActor);
		}
	}
}

void FPhysicsAssetEditorAnimInstanceProxy::DestroySimulationFloor()
{
	using namespace Chaos;
	ImmediatePhysics::FSimulation* Simulation = RagdollNode.GetSimulation();
	if ((Simulation != nullptr) && (FloorActor != nullptr))
	{
		Simulation->DestroyActor(FloorActor);
		FloorActor = nullptr;
	}
}

