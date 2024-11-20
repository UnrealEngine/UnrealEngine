// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolver.h"

#include "AnimNode_RigidBodyWithControl.h"
#include "PhysicsControlPoseData.h"

#include "ControlRig.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"

#include "Engine/World.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsActorHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsJointHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsSimulation.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsChaos/ImmediatePhysicsSimulation_Chaos.h"

#include "Physics/Experimental/PhysScene_Chaos.h"

#include "Chaos/ParticleHandle.h"
#include "Chaos/PBDJointConstraints.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/ShapeInstance.h"
#include "Chaos/Capsule.h"
#include "Chaos/ChaosScene.h"
#include "Chaos/PBDJointConstraintUtilities.h"

#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/BodySetup.h"

DEFINE_LOG_CATEGORY(LogRigPhysics);

//======================================================================================================================
FRigPhysicsSolver::FRigPhysicsSolver(
	TObjectPtr<UControlRig>                     InOwningControlRig,
	const FRigPhysicsSolverSettings&            InSolverSettings,
	const FRigPhysicsSimulationSpaceSettings&   InSimulationSpaceSettings)
	: OwningControlRig(InOwningControlRig)
	, SolverSettings(InSolverSettings)
	, SimulationSpaceSettings(InSimulationSpaceSettings)
{
	// Danny TODO temporary hackery to allow creation in worker thread
	Chaos::CVars::bEnableAsyncInitBody = true;
}

//======================================================================================================================
void FRigPhysicsSolver::AddBody(FRigComponentKey RigComponentKey)
{
	// Just make the record for now. The body details may change, so only actually instantiate later.
	FRigBodyRecord& Record = BodyRecords.Add(RigComponentKey);
}

//======================================================================================================================
void FRigPhysicsSolver::InitialiseSimulation()
{
	DestroyPhysicsSimulation();

	Simulation = MakeShared<ImmediatePhysics::FSimulation>();
}

//======================================================================================================================
void FRigPhysicsSolver::DestroyPhysicsSimulation()
{
	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		FRigBodyRecord& Record = BodyRecordPair.Value;
		if (Record.ArticulationJointHandle)
		{
			Simulation->DestroyJoint(Record.ArticulationJointHandle);
			Record.ArticulationJointHandle = nullptr;
		}
		if (Record.ActorHandle)
		{
			Simulation->DestroyActor(Record.ActorHandle);
			Record.ActorHandle = nullptr;
		}
	}

	for (ImmediatePhysics::FActorHandle* ActorHandle : AdditionalActorHandles)
	{
		Simulation->DestroyActor(ActorHandle);
	}
	AdditionalActorHandles.Empty();

	Simulation.Reset();
}

//======================================================================================================================
static void SetCommonProperties(const FRigPhysicsCollisionShape& Shape, FKShapeElem& ShapeElem)
{
	ShapeElem.RestOffset = Shape.RestOffset;
	ShapeElem.SetName(Shape.Name);
	ShapeElem.SetContributeToMass(Shape.bContributeToMass);
#ifdef PER_SHAPE_COLLISION
	// Note that FKShapeElem supports enabling/disabling collision per shape, but this is discarded by the immediate
	// solver.
	ShapeElem.SetCollisionEnabled(Shape.CollisionEnabled);
#endif
}

//======================================================================================================================
static Chaos::EJointMotionType GetMotionTypeFromLimitValue(float Value)
{
	if (Value > 0)
	{
		return Chaos::EJointMotionType::Limited;
	}
	else if (Value < 0)
	{
		return Chaos::EJointMotionType::Free;
	}
	else
	{
		return Chaos::EJointMotionType::Locked;
	}
}

//======================================================================================================================
ImmediatePhysics::FActorHandle* FRigPhysicsSolver::CreateBody(
	const FRigPhysicsCollision& Collision, 
	const FRigPhysicsDynamics*  Dynamics, 
	const FTransform&           BodyRelSimSpaceTM) const
{
	// Danny TODO Use the correct materials (potentially tricky since we may be called on
	// any thread - see the RBAN code for reference).

	// This appears to be the only way
	UBodySetup* BodySetup = NewObject<UBodySetup>();
	BodySetup->CollisionTraceFlag = CTF_UseSimpleAsComplex;

	// Note that the base class (FKShapeElem) for the shapes has got additional
	// functionality such as enable/disable collision etc.

	bool bAddedCollision = false;
	for (const FRigPhysicsCollisionBox& Shape : Collision.Boxes)
	{
		FKBoxElem Elem(Shape.Extents.X, Shape.Extents.Y, Shape.Extents.Z);
		SetCommonProperties(Shape, Elem);
		Elem.Center = Shape.TM.GetTranslation();
		Elem.Rotation = Shape.TM.Rotator();
		BodySetup->AggGeom.BoxElems.Add(Elem);
		bAddedCollision = true;
	}

	for (const FRigPhysicsCollisionSphere& Shape : Collision.Spheres)
	{
		FKSphereElem Elem(Shape.Radius);
		SetCommonProperties(Shape, Elem);
		Elem.Center = Shape.TM.GetTranslation();
		// Note that there is no rotation
		BodySetup->AggGeom.SphereElems.Add(Elem);
		bAddedCollision = true;
	}

	for (const FRigPhysicsCollisionCapsule& Shape : Collision.Capsules)
	{
		FKSphylElem Elem(Shape.Radius, Shape.Length);
		SetCommonProperties(Shape, Elem);
		Elem.Center = Shape.TM.GetTranslation();
		Elem.Rotation = Shape.TM.Rotator();
		BodySetup->AggGeom.SphylElems.Add(Elem);
		bAddedCollision = true;
	}

	// This is a bit odd, but in order to create a low-level immediate physics representation, you
	// have to create a high-level temporary one.
	//
	// See USkeletalMeshComponent::InstantiatePhysicsAsset_Internal for how it's done in RBAN (which
	// makes body instances, converts to immediate physics actors, and then discards the body instances).
	FBodyInstance BodyInstance;
	if (Dynamics)
	{
		BodyInstance.bSimulatePhysics = true;
		BodyInstance.bEnableGravity = true;
		BodyInstance.SetMassOverride(Dynamics->Mass);
	}
	else
	{
		BodyInstance.bSimulatePhysics = false;
	}
	BodyInstance.InitBody(BodySetup, BodyRelSimSpaceTM, nullptr, nullptr);

	ImmediatePhysics::FActorHandle* ActorHandle = Dynamics ?
		Simulation->CreateDynamicActor(&BodyInstance, BodyRelSimSpaceTM) :
		Simulation->CreateKinematicActor(&BodyInstance, BodyRelSimSpaceTM);

	// Creation is guaranteed to return something
	check(ActorHandle);

	Simulation->AddToCollidingPairs(ActorHandle);

	if (bAddedCollision && Dynamics)
	{
		// Note that particles are always created disabled. They will simulate when disabled,
		// but won't collide!
		ActorHandle->SetEnabled(true);
	}

	return ActorHandle;
}


//======================================================================================================================
void FRigPhysicsSolver::Instantiate()
{
	if (!bNeedToInstantiate)
	{
		return;
	}

	InitialiseSimulation();

	if (!SolverSettings.Collision.IsEmpty())
	{
		FTransform BodyRelSimSpaceTM = ConvertCollisionSpaceTransformToSimSpace(FTransform());

		ImmediatePhysics::FActorHandle* EnvironmentActorHandle = CreateBody(
			SolverSettings.Collision, nullptr, BodyRelSimSpaceTM);
		AdditionalActorHandles.Add(EnvironmentActorHandle);
	}

	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		const FRigComponentKey& ComponentKey = BodyRecordPair.Key;
		FRigBodyRecord& Record = BodyRecordPair.Value;

		if (const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			const FRigPhysicsCollision& Collision = PhysicsComponent->Collision;
			const FRigPhysicsDynamics& Dynamics = PhysicsComponent->Dynamics;
			const FPhysicsControlModifierData& BodyData = PhysicsComponent->BodyData;

			FRigElementKey SourceKey = PhysicsComponent->BodySolverSettings.SourceBone;
			if (!SourceKey.IsValid())
			{
				SourceKey = ComponentKey.ElementKey;
			}

			FTransform BodyRelComponentTM;
			// What should we do if the key is not valid? 
			if (SourceKey.IsValid())
			{
				BodyRelComponentTM = Hierarchy->GetGlobalTransform(SourceKey);
			}

			FTransform BodyRelSimSpaceTM = ConvertComponentSpaceTransformToSimSpace(BodyRelComponentTM);

			Record.ActorHandle = CreateBody(Collision, &Dynamics, BodyRelSimSpaceTM);

			// Note that these data will be applied in the PrePhysics update
			Record.BodyData = BodyData;
		}
	}

	// Once all the bodies are created, we can make their articulations
	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		FRigComponentKey& ChildBodyComponentKey = BodyRecordPair.Key;
		FRigBodyRecord& ChildBodyRecord = BodyRecordPair.Value;

		ImmediatePhysics::FActorHandle* ChildActorHandle = ChildBodyRecord.ActorHandle;
		if (!ChildActorHandle)
		{
			continue;
		}

		if (const FRigPhysicsComponent* ChildPhysicsComponent = Cast<FRigPhysicsComponent>(
			Hierarchy->FindComponent(ChildBodyComponentKey)))
		{
			const FRigPhysicsArticulation& Articulation = ChildPhysicsComponent->Articulation;
			if (!Articulation.bEnable)
			{
				continue;
			}

			// Now we need to find the parent body (etc) for the articulation
			FRigComponentKey ParentBodyComponentKey = Articulation.ParentBody;

			// And along the way we will discover various other things
			FRigElementKey ChildBoneKey = ChildBodyComponentKey.ElementKey;
			if (!ChildBoneKey.IsValid())
			{
				continue;
			}

			if (!ParentBodyComponentKey.IsValid())
			{
				// Physics bodies are parented to a bone - we want the parent of the bone
				FRigElementKey ParentBoneKey = Hierarchy->GetFirstParent(ChildBoneKey);
				// Now we have the regular bone, we want the physics element that is the child
				if (ParentBoneKey.IsValid())
				{
					TArray<FRigComponentKey> ComponentKeys = Hierarchy->GetComponentKeys(ParentBoneKey);
					for (FRigComponentKey ComponentKey : ComponentKeys)
					{
						const FRigBaseComponent* BaseComponent = Hierarchy->FindComponent(ComponentKey);
						// Danny TODO what's the best way to find/check this?!
						if (Cast<FRigPhysicsComponent>(BaseComponent))
						{
							ParentBodyComponentKey = ComponentKey;
							break;
						}
					}
				}
			}

			const FRigPhysicsComponent* ParentPhysicsComponent = 
				Cast<FRigPhysicsComponent>(Hierarchy->FindComponent(ParentBodyComponentKey));
			if (!ParentPhysicsComponent)
			{
				continue;
			}

			FRigBodyRecord* ParentRecord = nullptr;
			ImmediatePhysics::FActorHandle* ParentActorHandle = nullptr;

			// Find the record that corresponds to the parent, so we can see if there is a parent actor
			for (TPair<FRigComponentKey, FRigBodyRecord>& OtherBodyRecordPair : BodyRecords)
			{
				FRigComponentKey& OtherBodyComponentKey = OtherBodyRecordPair.Key;
				FRigBodyRecord& OtherBodyRecord = OtherBodyRecordPair.Value;
				if (OtherBodyComponentKey == ParentPhysicsComponent->GetKey())
				{
					ParentRecord = &OtherBodyRecord;
					ParentActorHandle = OtherBodyRecord.ActorHandle;
					break;
				}
			}
			if (!ParentRecord)
			{
				continue;
			}

			// Make the articulation (joint constraint). 
			// UE likes to treat Body1 (index 0) as the child, and Body2 (index 1) as the parent

			FTransform ParentCoMTransform = ParentActorHandle->GetLocalCoMTransform();
			FTransform ChildCoMTransform = ChildActorHandle->GetLocalCoMTransform();


			Chaos::FPBDJointSettings ConstraintSettings;
			if (Articulation.bAutoCalculateChildOffset)
			{
				// Danny TODO - is the "non-override" actually always simply the identity TM?
				ConstraintSettings.ConnectorTransforms[0] = FTransform();
			}
			ConstraintSettings.ConnectorTransforms[0] = 
				Articulation.ExtraChildOffset * ConstraintSettings.ConnectorTransforms[0];

			if (Articulation.bAutoCalculateParentOffset)
			{
				// Danny TODO is it right to use the TM of the child bone relative to parent bone?
				// What about if the body has got a TM too?
				ConstraintSettings.ConnectorTransforms[1] = Hierarchy->GetLocalTransform(ChildBoneKey, true);
			}
			ConstraintSettings.ConnectorTransforms[1] =
				Articulation.ExtraParentOffset * ConstraintSettings.ConnectorTransforms[1];

			// Danny TODO The linear limit is likely implemented as a box limit (check) - it's just
			// not exposed as one. We should change this.
			ConstraintSettings.LinearLimit = Articulation.LinearLimit.Length(); 
			Chaos::EJointMotionType LinearMotionType = GetMotionTypeFromLimitValue(ConstraintSettings.LinearLimit);
			ConstraintSettings.LinearMotionTypes = { LinearMotionType, LinearMotionType, LinearMotionType };

			ConstraintSettings.AngularLimits = FMath::DegreesToRadians(Articulation.AngularLimit);
			ConstraintSettings.AngularMotionTypes = {
				GetMotionTypeFromLimitValue(Articulation.AngularLimit[0]),
				GetMotionTypeFromLimitValue(Articulation.AngularLimit[1]),
				GetMotionTypeFromLimitValue(Articulation.AngularLimit[2])
			};

			ConstraintSettings.bCollisionEnabled = false;
			ConstraintSettings.bUseLinearSolver = SolverSettings.bUseLinearJointSolver;

			ChildBodyRecord.ArticulationJointHandle = Simulation->CreateJoint(
				ConstraintSettings, ChildActorHandle, ParentActorHandle);
		}
	}

	bNeedToInstantiate = false;
}

//======================================================================================================================
void FRigPhysicsSolver::SetBodySparseData(
	FRigComponentKey                         RigComponentKey,
	const FPhysicsControlModifierSparseData& SparseData)
{
	if (FRigBodyRecord* Record = BodyRecords.Find(RigComponentKey))
	{
		Record->BodyData.UpdateFromSparseData(SparseData);
	}
}

//======================================================================================================================
void FRigPhysicsSolver::UpdatePrePhysics(const FSimulationSpaceData& SimulationSpaceData)
{
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	for (ImmediatePhysics::FActorHandle* ActorHandle : AdditionalActorHandles)
	{
		FTransform BodyRelSimSpaceTM = ConvertCollisionSpaceTransformToSimSpace(FTransform());
		ActorHandle->SetKinematicTarget(BodyRelSimSpaceTM);
	}

	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		const FRigComponentKey& ComponentKey = BodyRecordPair.Key;
		const FRigBodyRecord& Record = BodyRecordPair.Value;

		if (const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			if (Record.ActorHandle)
			{
				UpdateBodyFromModifierData(
					Record.ActorHandle, Simulation.Get(), Record.BodyData, SimulationSpaceData.Gravity);

				if (Record.ActorHandle->GetIsKinematic())
				{
					FRigElementKey SourceKey = PhysicsComponent->BodySolverSettings.SourceBone;
					if (!SourceKey.IsValid())
					{
						SourceKey = ComponentKey.ElementKey;
					}
					if (SourceKey.IsValid())
					{
						FTransform SourceComponentSpaceTM = Hierarchy->GetGlobalTransform(SourceKey);

						// Danny TODO apply explicit targets here
						FTransform SourceSimSpaceTM = ConvertComponentSpaceTransformToSimSpace(SourceComponentSpaceTM);
						Record.ActorHandle->SetKinematicTarget(SourceSimSpaceTM);
					}
				}
			}
		}
	}
}

//======================================================================================================================
// Note that we read back into a target bone, which may have been specified explicitly, or will
// otherwise default to the physics element parent.
void FRigPhysicsSolver::UpdatePostPhysics()
{
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();
	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		const FRigComponentKey& ComponentKey = BodyRecordPair.Key;
		const FRigBodyRecord& Record = BodyRecordPair.Value;

		if (Record.ActorHandle)
		{
			if (const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
				Hierarchy->FindComponent(ComponentKey)))
			{
				// We will only have created this body record if it's associated with our solver, so
				// we don't need to check again that our solver is in its list.
				FRigElementKey TargetElementKey = PhysicsComponent->BodySolverSettings.TargetBone;
				if (!TargetElementKey.IsValid())
				{
					TargetElementKey = ComponentKey.ElementKey;
				}

				if (TargetElementKey.IsValid())
				{
					FTransform TargetSimSpaceTM = Record.ActorHandle->GetWorldTransform();
					FTransform TargetComponentSpaceTM = ConvertSimSpaceTransformToComponentSpace(TargetSimSpaceTM);
					Hierarchy->SetGlobalTransform(TargetElementKey, TargetComponentSpaceTM);
				}
			}
		}
	}
}

//======================================================================================================================
void FRigPhysicsSolver::StepSimulation(
	double DeltaTime, const UWorld* DebugWorld)
{
	// We need to know about the simulation space etc before we can instantiate anything into the right place
	FSimulationSpaceData SimulationSpaceData = UpdateSimulationSpaceStateAndCalculateData(DeltaTime);

	// We instantiate when we do the first simulation - this makes sure any changes applied by
	// the user have been made. It also means there is no overhead if physics is never stepped.
	// However, there may be a hitch due to the creation, so it may also happen during construction.
	Instantiate(); // There is an early out if it's already been done

	if (!Simulation)
	{
		return;
	}

	Simulation->SetSolverSettings(
		SolverSettings.FixedTimeStep,
		999999999.0, // Danny TODO cull distance - expose this? Yuck
		SolverSettings.MaxDepenetrationVelocity,
		SolverSettings.bUseLinearJointSolver,
		SolverSettings.PositionIterations,
		SolverSettings.VelocityIterations,
		SolverSettings.ProjectionIterations,
		SolverSettings.bUseManifolds);

	ChaosJointSolverSettings.bSolvePositionLast = SolverSettings.bSolveJointPositionsLast;

	Simulation->SetSimulationSpaceSettings(
		SimulationSpaceSettings.SpaceMovementAmount,
		SimulationSpaceSettings.ExternalLinearDragV);

	Simulation->UpdateSimulationSpace(
		SimulationSpaceData.Transform,
		SimulationSpaceData.LinearVelocity,
		SimulationSpaceData.AngularVelocity,
		SimulationSpaceData.LinearAcceleration,
		SimulationSpaceData.AngularAcceleration);

	UpdatePrePhysics(SimulationSpaceData);

	Simulation->Simulate(
		DeltaTime, SolverSettings.MaxDeltaTime, SolverSettings.MaxTimeSteps, 
		SimulationSpaceData.Gravity, &ChaosJointSolverSettings);

#if CHAOS_DEBUG_DRAW
	// Danny TODO enable/disable chaos debug draw with a cvar or flag
	if (DebugWorld && DebugWorld->GetPhysicsScene() && DebugWorld->GetPhysicsScene()->GetDebugDrawScene())
	{
		Simulation->SetDebugDrawScene(FString("ControlRig"), DebugWorld->GetPhysicsScene()->GetDebugDrawScene());
		Simulation->DebugDraw();
	}
#endif
	UpdatePostPhysics();
}
