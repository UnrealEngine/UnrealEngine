// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSimulation.h"
#include "RigPhysicsComponent.h"
#include "RigPhysicsControlComponent.h"
#include "RigPhysicsSolverComponent.h"

#include "AnimNode_RigidBodyWithControl.h"
#include "PhysicsControlPoseData.h"
#include "PhysicsControlHelpers.h"

#include "ControlRig.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "RigVMCore/RigVMExecuteContext.h"

#include "Engine/World.h"

#include "Physics/ImmediatePhysics/ImmediatePhysicsActorHandle.h"
#include "Physics/ImmediatePhysics/ImmediatePhysicsAdapters.h"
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
#include "Chaos/Evolution/SimulationSpace.h"

#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/BodySetup.h"

#if WITH_CHAOS_VISUAL_DEBUGGER
#include "ChaosVDRuntimeModule.h"
#endif

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY(LogRigPhysics);

constexpr int32 ConstraintChildIndex = 0;
constexpr int32 ConstraintParentIndex = 1;

//======================================================================================================================
// Danny TODO remove duplication with RigidBodyWithControl
static void SetConstraintEnabled(ImmediatePhysics::FJointHandle* const JointHandle, const bool bIsEnabled)
{
	if (JointHandle)
	{
		if (ImmediatePhysics::FJointHandle::FChaosConstraintHandle* ConstraintHandle = JointHandle->GetConstraint())
		{
			ConstraintHandle->SetConstraintEnabled(bIsEnabled);

			if (!bIsEnabled)
			{
				// The call above disables the constraint, but if any actor in the simulation is
				// flagged as dirty, it gets re-enabled! See UE-204006 TODO remove this workaround
				// when the bug has been fixed.
				ConstraintHandle->SetDriveParams(
					Chaos::FVec3::ZeroVector, Chaos::FVec3::ZeroVector, Chaos::FVec3::ZeroVector,
					Chaos::FVec3::ZeroVector, Chaos::FVec3::ZeroVector, Chaos::FVec3::ZeroVector);
			}
		}
	}
}

//======================================================================================================================
FRigPhysicsSimulation::FRigPhysicsSimulation(TObjectPtr<UControlRig> InOwningControlRig)
	: FRigPhysicsSimulationBase(FRigPhysicsSimulation::StaticStruct()), OwningControlRig(InOwningControlRig)
{
	// Danny TODO temporary hackery to allow creation in worker thread
	Chaos::CVars::bEnableAsyncInitBody = true;
}

//======================================================================================================================
bool FRigPhysicsSimulation::ShouldComponentBeInSimulation(
	FRigComponentKey SolverComponentKey, FRigComponentKey ComponentKey) const
{
	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
		Hierarchy->FindComponent(ComponentKey));

	const FRigPhysicsSolverComponent* PhysicsSolverComponent = Cast<FRigPhysicsSolverComponent>(
		Hierarchy->FindComponent(SolverComponentKey));

	if (!PhysicsComponent || !PhysicsSolverComponent)
	{
		return false;
	}

	if (PhysicsComponent->BodySolverSettings.PhysicsSolverComponentKey == SolverComponentKey)
	{
		return true;
	}

	if (!PhysicsSolverComponent->SolverSettings.bAutomaticallyAddPhysicsComponents)
	{
		return false;
	}

	if (PhysicsComponent->BodySolverSettings.bUseAutomaticSolver)
	{
		FRigElementKey ElementKey = PhysicsComponent->GetElementKey();
		while (ElementKey.IsValid())
		{
			for (FRigComponentKey CK : Hierarchy->GetComponentKeys(ElementKey))
			{
				if (CK == SolverComponentKey)
				{
					return true;
				}
			}
			// Note that getting the parent of an element at the root doesn't return the top-level element
			ElementKey = Hierarchy->GetFirstParent(ElementKey);
		}

		for (FRigComponentKey CK : Hierarchy->GetTopLevelComponentKeys())
		{
			if (CK == SolverComponentKey)
			{
				return true;
			}
		}
	}
	return false;
}


//======================================================================================================================
void FRigPhysicsSimulation::InitialiseSimulation(const FRigPhysicsSolverComponent* SolverComponent)
{
	DestroyPhysicsSimulation();

	Simulation = MakeShared<ImmediatePhysics::FSimulation>();

#if WITH_CHAOS_VISUAL_DEBUGGER
	Simulation->GetChaosVDContextData().Id = FChaosVDRuntimeModule::Get().GenerateUniqueID();
	Simulation->GetChaosVDContextData().Type = static_cast<int32>(EChaosVDContextType::Solver);
#endif

	// This is needed so that when using a fixed timestep, velocities are rewound as well as
	// positions. This is not only more accurate, but it's needed in order to get soft constraint
	// behavior (in particular, for controls) that behave fairly independently of the control-rig
	// tick rate.
	Simulation->SetRewindVelocities(true);
}

//======================================================================================================================
void FRigPhysicsSimulation::InitialiseControlRecords(const FRigPhysicsSolverComponent* SolverComponent)
{
	ensure(ControlRecords.IsEmpty());

	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();
	if (!Hierarchy || !SolverComponent)
	{
		return;
	}

	FRigComponentKey SolverComponentKey = SolverComponent->GetKey();

	TArray<FRigComponentKey> AllComponentKeys = Hierarchy->GetAllComponentKeys();

	// All the components in this simulation
	TArray<FRigComponentKey> UnsortedBodyComponentKeys;

	for (FRigComponentKey ComponentKey : AllComponentKeys)
	{
		if (const FRigPhysicsControlComponent* ControlComponent = Cast<FRigPhysicsControlComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			if (ShouldComponentBeInSimulation(SolverComponentKey, ControlComponent->ChildBodyComponentKey))
			{
				if (!ControlComponent->ParentBodyComponentKey.IsValid() || 
					ShouldComponentBeInSimulation(SolverComponentKey, ControlComponent->ParentBodyComponentKey))
				{
					// Just make the record for now - it will be instantiated later
					ControlRecords.Add(ComponentKey);
				}
			}
		}
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::InitialiseBodyRecords(const FRigPhysicsSolverComponent* SolverComponent)
{
	ensure(BodyRecords.IsEmpty());

	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();
	if (!Hierarchy || !SolverComponent)
	{
		return;
	}

	FRigComponentKey SolverComponentKey = SolverComponent->GetKey();

	TArray<FRigComponentKey> AllComponentKeys = Hierarchy->GetAllComponentKeys();

	// All the components in this simulation
	TArray<FRigComponentKey> UnsortedBodyComponentKeys;

	for (FRigComponentKey ComponentKey : AllComponentKeys)
	{
		if (ShouldComponentBeInSimulation(SolverComponentKey, ComponentKey))
		{
			// Just make the record for now - it will be instantiated later
			BodyRecords.Add(ComponentKey);
			UnsortedBodyComponentKeys.Add(ComponentKey);
		}
	}

	// Sort the component keys according to the traversal of their element (i.e. from root to leaf)
	SortedBodyComponentKeys.Empty(UnsortedBodyComponentKeys.Num());
	Hierarchy->Traverse([this, &UnsortedBodyComponentKeys](FRigBaseElement* Element, bool& bContinue)
		{
			const FRigElementKey& Key = Element->GetKey();
			for (const FRigComponentKey& ComponentKey : UnsortedBodyComponentKeys)
			{
				if (ComponentKey.ElementKey == Key)
				{
					SortedBodyComponentKeys.Push(ComponentKey);
				}
			}
		});
}

//======================================================================================================================
void FRigPhysicsSimulation::DestroyPhysicsSimulation()
{
	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		FRigBodyRecord& Record = BodyRecordPair.Value;
		if (Record.JointHandle)
		{
			Simulation->DestroyJoint(Record.JointHandle);
		}
		if (Record.ActorHandle)
		{
			Simulation->DestroyActor(Record.ActorHandle);
		}
	}
	BodyRecords.Empty();

	for (TPair<FRigComponentKey, FRigControlRecord>& ControlRecordPair : ControlRecords)
	{
		FRigControlRecord& Record = ControlRecordPair.Value;
		if (Record.JointHandle)
		{
			Simulation->DestroyJoint(Record.JointHandle);
		}
	}
	ControlRecords.Empty();

	if (CollisionActorHandle)
	{
		Simulation->DestroyActor(CollisionActorHandle);
	}
	CollisionActorHandle = nullptr;

	if (SimulationActorHandle)
	{
		Simulation->DestroyActor(SimulationActorHandle);
	}
	SimulationActorHandle = nullptr;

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
static Chaos::EJointMotionType GetMotionTypeFromLimitValue(const float Value)
{
	// Danny TODO This +ve/-ve thing isn't nice for users - use an enum
	if (Value > 0.0f)
	{
		return Chaos::EJointMotionType::Limited;
	}
	else if (Value < 0.0f)
	{
		return Chaos::EJointMotionType::Free;
	}
	else
	{
		return Chaos::EJointMotionType::Locked;
	}
}

//======================================================================================================================
ImmediatePhysics::FActorHandle* FRigPhysicsSimulation::CreateBody(
	const FName                 BodyName,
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
	// have to create a high-level temporary one. Danny TODO avoid using BodyInstance and BodySetup.
	//
	// See USkeletalMeshComponent::InstantiatePhysicsAsset_Internal for how it's done in RBAN (which
	// makes body instances, converts to immediate physics actors, and then discards the body instances).
	FBodyInstance BodyInstance;
	if (Dynamics)
	{
		BodyInstance.bSimulatePhysics = true;
		BodyInstance.bEnableGravity = true;
		BodyInstance.SetMassOverride(Dynamics->Mass);
		BodyInstance.LinearDamping = 0;
		BodyInstance.AngularDamping = 0;
	}
	else
	{
		BodyInstance.bSimulatePhysics = false;
	}
	BodyInstance.InitBody(BodySetup, BodyRelSimSpaceTM, nullptr, nullptr);

	ImmediatePhysics::EActorType ActorType = Dynamics ? ImmediatePhysics::EActorType::DynamicActor : ImmediatePhysics::EActorType::KinematicActor;
	ImmediatePhysics::FActorHandle* ActorHandle = Simulation->CreateActor(ImmediatePhysics::MakeActorSetup(ActorType, &BodyInstance, BodyRelSimSpaceTM));

	// Creation is guaranteed to return something
	check(ActorHandle);

	ActorHandle->SetName(BodyName);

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
void FRigPhysicsSimulation::Instantiate(const FRigPhysicsSolverComponent* SolverComponent)
{
	if (!bNeedToInstantiate || !OwningControlRig)
	{
		return;
	}

	// We need the simulation space in order to instantiate properly. This is not ideal, as we may
	// end up updating the simulation space data twice (thus inserting data into the history). This
	// shouldn't really matter as it will only be on the first step.
	UpdateSimulationSpaceStateAndCalculateData(SolverComponent, 0.0f);

	InitialiseSimulation(SolverComponent);

	InitialiseBodyRecords(SolverComponent);

	InitialiseControlRecords(SolverComponent);

	InstantiateSolverCollision(SolverComponent);

	InstantiatePhysicsBodies(SolverComponent);

	InstantiatePhysicsJoints(SolverComponent);

	InstantiateControls(SolverComponent);

	bNeedToInstantiate = false;
}

//======================================================================================================================
void FRigPhysicsSimulation::InstantiateSolverCollision(const FRigPhysicsSolverComponent* SolverComponent)
{
	// Always create a world actor at the origin, for attaching controls to. 
	SimulationActorHandle = CreateBody(
		FName(TEXT("Simulation")), FRigPhysicsCollision(), nullptr, FTransform());

	// Optionally create an object to contain environment collision
	if (!SolverComponent->SolverSettings.Collision.IsEmpty())
	{
		// When we make these additional collision shapes, their actors are all considered to be at
		// the origin, with the offsets being contained in the collision shapes.
		FTransform BodyRelSimSpaceTM = ConvertCollisionSpaceTransformToSimSpace(
			SolverComponent->SolverSettings, FTransform());

		CollisionActorHandle = CreateBody(
			FName(TEXT("Environment")), SolverComponent->SolverSettings.Collision, nullptr, BodyRelSimSpaceTM);
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::InstantiatePhysicsBodies(const FRigPhysicsSolverComponent* SolverComponent)
{
	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	const FRigPhysicsSolverSettings& SolverSettings = SolverComponent->SolverSettings;
	const FRigPhysicsSimulationSpaceSettings& SimulationSpaceSettings = SolverComponent->SimulationSpaceSettings;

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

			// What should we do if the key is not valid? 
			if (SourceKey.IsValid())
			{
				FTransform SourceComponentSpaceTM = Hierarchy->GetGlobalTransform(SourceKey);
				const FTransform SourceSimulationSpaceTM =
					ConvertComponentSpaceTransformToSimSpace(SolverComponent->SolverSettings, SourceComponentSpaceTM);
				Record.ActorHandle = CreateBody(ComponentKey.ElementKey.Name, Collision, &Dynamics, SourceSimulationSpaceTM);
			}
		}
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::InstantiatePhysicsJoints(const FRigPhysicsSolverComponent* SolverComponent)
{
	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	const FRigPhysicsSolverSettings& SolverSettings = SolverComponent->SolverSettings;
	const FRigPhysicsSimulationSpaceSettings& SimulationSpaceSettings = SolverComponent->SimulationSpaceSettings;

	TArray<ImmediatePhysics::FSimulation::FIgnorePair> IgnorePairs;

	// Once all the bodies are created, we can make their physics joints
	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		const FRigComponentKey& ChildBodyComponentKey = BodyRecordPair.Key;
		FRigBodyRecord& ChildBodyRecord = BodyRecordPair.Value;

		ImmediatePhysics::FActorHandle* ChildActorHandle = ChildBodyRecord.ActorHandle;
		if (!ChildActorHandle)
		{
			continue;
		}

		if (const FRigPhysicsComponent* ChildPhysicsComponent = Cast<FRigPhysicsComponent>(
			Hierarchy->FindComponent(ChildBodyComponentKey)))
		{
			const FRigPhysicsJoint& PhysicsJoint = ChildPhysicsComponent->Joint;
			if (!PhysicsJoint.bEnable)
			{
				continue;
			}

			// Now we need to find the parent body (etc) for the physics joint
			FRigComponentKey ParentBodyComponentKey = PhysicsJoint.ParentBody;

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
					for (const FRigComponentKey& ComponentKey : ComponentKeys)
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

			ChildBodyRecord.ParentBodyComponentKey = ParentBodyComponentKey;

			const FRigBodyRecord* ParentRecord = nullptr;
			ImmediatePhysics::FActorHandle* ParentActorHandle = nullptr;

			// Find the record that corresponds to the parent, so we can see if there is a parent actor
			for (const TPair<FRigComponentKey, FRigBodyRecord>& OtherBodyRecordPair : BodyRecords)
			{
				const FRigComponentKey& OtherBodyComponentKey = OtherBodyRecordPair.Key;
				const FRigBodyRecord& OtherBodyRecord = OtherBodyRecordPair.Value;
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

			// Make the physics joint (joint constraint). 
			// UE likes to treat Body1 (index 0) as the child, and Body2 (index 1) as the parent

			const FTransform ParentCoMTransform = ParentActorHandle->GetLocalCoMTransform();
			const FTransform ChildCoMTransform = ChildActorHandle->GetLocalCoMTransform();

			Chaos::FPBDJointSettings ConstraintSettings;
			if (PhysicsJoint.bAutoCalculateChildOffset)
			{
				// Danny TODO - is the "non-override" actually always simply the identity TM?
				ConstraintSettings.ConnectorTransforms[0] = FTransform();
			}
			ConstraintSettings.ConnectorTransforms[0] =
				PhysicsJoint.ExtraChildOffset * ConstraintSettings.ConnectorTransforms[0];

			if (PhysicsJoint.bAutoCalculateParentOffset)
			{
				// Danny TODO is it right to use the TM of the child bone relative to parent bone?
				// What about if the body has got a TM too?
				ConstraintSettings.ConnectorTransforms[1] = Hierarchy->GetLocalTransform(ChildBoneKey, true);
			}
			ConstraintSettings.ConnectorTransforms[1] =
				PhysicsJoint.ExtraParentOffset * ConstraintSettings.ConnectorTransforms[1];

			// Danny TODO The linear limit is likely implemented as a box limit (check) - it's just
			// not exposed as one. We should change this.
			ConstraintSettings.LinearLimit = PhysicsJoint.LinearLimit;
			Chaos::EJointMotionType LinearMotionType = GetMotionTypeFromLimitValue(ConstraintSettings.LinearLimit);
			ConstraintSettings.LinearMotionTypes = { LinearMotionType, LinearMotionType, LinearMotionType };

			ConstraintSettings.AngularLimits = FMath::DegreesToRadians(PhysicsJoint.AngularLimit);
			ConstraintSettings.AngularMotionTypes = {
				GetMotionTypeFromLimitValue(PhysicsJoint.AngularLimit[0]),
				GetMotionTypeFromLimitValue(PhysicsJoint.AngularLimit[1]),
				GetMotionTypeFromLimitValue(PhysicsJoint.AngularLimit[2])
			};

			// The physics setting is backwards, because we can't enable collision on bodies that
			// are set to not collide for other reasons.
			ConstraintSettings.bCollisionEnabled = !PhysicsJoint.bDisableCollision;
			ConstraintSettings.bProjectionEnabled = 
				PhysicsJoint.LinearProjectionAmount > 0.0f || PhysicsJoint.AngularProjectionAmount > 0.0f;
			ConstraintSettings.AngularProjection = PhysicsJoint.AngularProjectionAmount;
			ConstraintSettings.LinearProjection = PhysicsJoint.LinearProjectionAmount;
			ConstraintSettings.ParentInvMassScale = PhysicsJoint.ParentInverseMassScale;

			ConstraintSettings.bUseLinearSolver = SolverSettings.bUseLinearJointSolver;

			ChildBodyRecord.JointHandle = Simulation->CreateJoint(
				ImmediatePhysics::FJointSetup(ConstraintSettings, ChildActorHandle, ParentActorHandle));

			// Now set up the drive, if requested
			const FRigPhysicsDrive& Drive = PhysicsJoint.Drive;
			if (ChildBodyRecord.JointHandle && Drive.bEnable)
			{
				if (Chaos::FPBDJointConstraintHandle* Constraint = ChildBodyRecord.JointHandle->GetConstraint())
				{
					Chaos::FPBDJointSettings Settings = Constraint->GetSettings();
					if (!Settings.bCollisionEnabled)
					{
						// Immediate physics doesn't actually honor the flag in settings, so do it manually
						ImmediatePhysics::FSimulation::FIgnorePair Pair;
						Pair.A = ParentActorHandle;
						Pair.B = ChildActorHandle;
						IgnorePairs.Add(Pair);
					}

					// The target and properties will be set in the pre-physics update
				}
			}
		}
	}
	Simulation->SetIgnoreCollisionPairTable(IgnorePairs);
}

//======================================================================================================================
void FRigPhysicsSimulation::InstantiateControls(const FRigPhysicsSolverComponent* SolverComponent)
{
	const URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	for (TPair<FRigComponentKey, FRigControlRecord>& ControlRecordPair : ControlRecords)
	{
		const FRigComponentKey& ComponentKey = ControlRecordPair.Key;
		FRigControlRecord& ControlRecord = ControlRecordPair.Value;

		if (const FRigPhysicsControlComponent* ControlComponent = Cast<FRigPhysicsControlComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			if (FRigBodyRecord* ChildBodyRecord = BodyRecords.Find(ControlComponent->ChildBodyComponentKey))
			{
				// this can be nullptr - just means a global control
				FRigBodyRecord* ParentBodyRecord = BodyRecords.Find(ControlComponent->ParentBodyComponentKey);

				ImmediatePhysics::FActorHandle* const ChildBodyHandle = ChildBodyRecord->ActorHandle;
				ImmediatePhysics::FActorHandle* const ParentBodyHandle = 
					ParentBodyRecord ? ParentBodyRecord->ActorHandle : SimulationActorHandle;

				// This handles nullptrs. The constraint is created disabled - it will be updated in pre-physics
				ControlRecord.JointHandle = CreatePhysicsJoint(Simulation.Get(), ChildBodyHandle, ParentBodyHandle);

				if (!ControlRecord.JointHandle)
				{
					UE_LOG(LogRigPhysics, Warning,
						TEXT("Unable to create control constraint for %s"), *ControlComponent->GetKey().ToString());
				}
			}
		}
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::UpdateBodyPrePhysics(
	const FRigVMExecuteContext& ExecuteContext,
	const FRigPhysicsSolverComponent* SolverComponent,
	const FRigBodyRecord& Record, 
	const FRigPhysicsComponent* PhysicsComponent,
	const FSimulationSpaceData& SimulationSpaceData)
{
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();
	const FRigComponentKey ComponentKey = PhysicsComponent->GetKey();

	UpdateBodyFromModifierData(
		Record.ActorHandle, Simulation.Get(), PhysicsComponent->BodyData, SimulationSpaceData.Gravity);

	if (Record.ActorHandle->GetIsKinematic())
	{
		// Get the target in component space, and then convert it into sim space if necessary.

		// If the target is already in component space, then that's all we need
		FTransform KinematicTargetCS;
		switch (PhysicsComponent->KinematicTargetSpace)
		{
		case ERigPhysicsKinematicTargetSpace::Component:
		{
			KinematicTargetCS = PhysicsComponent->KinematicTarget;
			break;
		}
		case ERigPhysicsKinematicTargetSpace::World:
		{
			// Record.KinematicTarget * SimulationSpaceState.ComponentTM.Inverse();
			KinematicTargetCS = PhysicsComponent->KinematicTarget.GetRelativeTransform(
				SimulationSpaceState.ComponentTM);
			break;
		}
		default:
		{
			// All the other options are relative to a bone, so the first task is to get
			// that, which will be in component space
			FRigElementKey SourceKey = PhysicsComponent->BodySolverSettings.SourceBone;
			if (!SourceKey.IsValid())
			{
				SourceKey = ComponentKey.ElementKey;
			}
			if (SourceKey.IsValid())
			{
				FTransform SourceComponentSpaceTM = Hierarchy->GetGlobalTransform(SourceKey);

				switch (PhysicsComponent->KinematicTargetSpace)
				{
				case ERigPhysicsKinematicTargetSpace::OffsetInBoneSpace:
				{
					KinematicTargetCS = PhysicsComponent->KinematicTarget * SourceComponentSpaceTM;
					break;
				}
				case ERigPhysicsKinematicTargetSpace::OffsetInWorldSpace:
				{
					// Convert the bone to WS, apply the target, and convert back
					FTransform BoneWS = SourceComponentSpaceTM * SimulationSpaceState.ComponentTM;
					FTransform KinematicTargetWS = BoneWS * PhysicsComponent->KinematicTarget;
					// Danny TODO figure out which of the GetRelativeTransform versions this is
					KinematicTargetCS = SimulationSpaceState.ComponentTM.Inverse() * KinematicTargetWS;
					break;
				}
				case ERigPhysicsKinematicTargetSpace::OffsetInComponentSpace:
				{
					KinematicTargetCS = SourceComponentSpaceTM * PhysicsComponent->KinematicTarget;
					break;
				}
				default:
				{
					UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("Kinematic target space is not valid"));
				}
				}
			}
		}
		}
		FTransform KinematicTargetTM = ConvertComponentSpaceTransformToSimSpace(
			SolverComponent->SolverSettings, KinematicTargetCS);
		Record.ActorHandle->SetKinematicTarget(KinematicTargetTM);
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::UpdateJointPrePhysics(
	FRigBodyRecord&             Record, 
	const FRigPhysicsComponent* PhysicsComponent, 
	const URigHierarchy*        Hierarchy, 
	const float                 DeltaTime)
{
	const FRigComponentKey ComponentKey = PhysicsComponent->GetKey();

	// Now update the joint targets
	if (Record.JointHandle)
	{
		if (Chaos::FPBDJointConstraintHandle* Constraint = Record.JointHandle->GetConstraint())
		{
			// Set the drive strength etc
			const FRigPhysicsDrive& Drive = PhysicsComponent->Joint.Drive;
			if (Drive.bEnable)
			{
				float AngularSpring;
				float AngularDamping;
				const float MaxTorque = Drive.MaxTorque;

				float LinearSpring;
				float LinearDamping;
				const float MaxForce = Drive.MaxForce;

				UE::PhysicsControl::ConvertStrengthToSpringParams(
					AngularSpring, AngularDamping,
					Drive.AngularStrength, Drive.AngularDampingRatio, Drive.AngularExtraDamping);
				UE::PhysicsControl::ConvertStrengthToSpringParams(
					LinearSpring, LinearDamping,
					Drive.LinearStrength, Drive.LinearDampingRatio, Drive.LinearExtraDamping);

				Chaos::FPBDJointSettings Settings = Constraint->GetSettings();

				// Linear
				Settings.LinearDriveForceMode = Chaos::EJointForceMode::Acceleration;
				const bool bLinearPositionDriveEnabled = LinearSpring > 0.0f;
				const bool bLinearVelocityDriveEnabled = LinearDamping > 0.0f;
				Settings.bLinearPositionDriveEnabled = {
					bLinearPositionDriveEnabled, bLinearPositionDriveEnabled, bLinearPositionDriveEnabled };
				Settings.bLinearVelocityDriveEnabled = {
					bLinearVelocityDriveEnabled, bLinearVelocityDriveEnabled, bLinearVelocityDriveEnabled };

				// Angular
				Settings.AngularDriveForceMode = Chaos::EJointForceMode::Acceleration;
				// SLERP is generally better, but doesn't work if anything is locked
				if (Settings.AngularMotionTypes[0] == Chaos::EJointMotionType::Locked ||
					Settings.AngularMotionTypes[1] == Chaos::EJointMotionType::Locked ||
					Settings.AngularMotionTypes[2] == Chaos::EJointMotionType::Locked)
				{
					Settings.bAngularSwingPositionDriveEnabled = AngularSpring > 0.0f;
					Settings.bAngularTwistPositionDriveEnabled = AngularSpring > 0.0f;
					Settings.bAngularSwingVelocityDriveEnabled = AngularDamping > 0.0f;
					Settings.bAngularTwistVelocityDriveEnabled = AngularDamping > 0.0f;
				}
				else
				{
					Settings.bAngularSLerpPositionDriveEnabled = AngularSpring > 0.0f;
					Settings.bAngularSLerpVelocityDriveEnabled = AngularDamping > 0.0f;
				}

				Constraint->SetSettings(Settings);
				Constraint->SetDriveParams(
					Chaos::FVec3(LinearSpring), Chaos::FVec3(LinearDamping), Chaos::FVec3(MaxForce),
					Chaos::FVec3(AngularSpring), Chaos::FVec3(AngularDamping), Chaos::FVec3(MaxTorque));
			}
			else
			{
				Constraint->SetDriveParams(
					Chaos::FVec3(0), Chaos::FVec3(0), Chaos::FVec3(0),
					Chaos::FVec3(0), Chaos::FVec3(0), Chaos::FVec3(0));
			}

			// Now set the actual target
			const Chaos::FPBDJointSettings& Settings = Constraint->GetSettings();

			if (Settings.AngularDriveStiffness.SquaredLength() > 0.0f ||
				Settings.AngularDriveDamping.SquaredLength() > 0.0f ||
				Settings.LinearDriveStiffness.SquaredLength() > 0.0f ||
				Settings.LinearDriveDamping.SquaredLength() > 0.0f)
			{
				// Multiplier on the velocity calculated from the current and previous target
				float TargetVelocityMultiplier = 1.0f;

				FRigElementKey ChildSourceKey;
				if (const FRigPhysicsComponent* ChildPhysicsComponent = Cast<FRigPhysicsComponent>(
					Hierarchy->FindComponent(ComponentKey)))
				{
					ChildSourceKey = ChildPhysicsComponent->BodySolverSettings.SourceBone;
					if (!ChildSourceKey.IsValid())
					{
						ChildSourceKey = ComponentKey.ElementKey;
					}
					TargetVelocityMultiplier =
						ChildPhysicsComponent->Joint.Drive.SkeletalAnimationVelocityMultiplier;
				}

				FRigElementKey ParentSourceKey;
				if (const FRigPhysicsComponent* ParentPhysicsComponent = Cast<FRigPhysicsComponent>(
					Hierarchy->FindComponent(Record.ParentBodyComponentKey)))
				{
					ParentSourceKey = ParentPhysicsComponent->BodySolverSettings.SourceBone;
					if (!ParentSourceKey.IsValid())
					{
						ParentSourceKey = Record.ParentBodyComponentKey.ElementKey;
					}
				}

				if (!ChildSourceKey.IsValid() || !ParentSourceKey.IsValid())
				{
					return;
				}

				// Note that the drive operates between a parent and child part, so we
				// don't need to worry about global/component (etc) space.
				const FTransform ChildTM = Hierarchy->GetGlobalTransform(ChildSourceKey);
				const FTransform ParentTM = Hierarchy->GetGlobalTransform(ParentSourceKey);

				const UE::PhysicsControl::FPosQuat ComponentSpaceParentFrameTM = 
					Settings.ConnectorTransforms[1] * ParentTM;
				const UE::PhysicsControl::FPosQuat ComponentSpaceChildFrameTM = 
					Settings.ConnectorTransforms[0] * ChildTM;

				const UE::PhysicsControl::FPosQuat DriveTargetTM =
					ComponentSpaceParentFrameTM.Inverse() * ComponentSpaceChildFrameTM;

				Constraint->SetLinearDrivePositionTarget(DriveTargetTM.GetTranslation());
				Constraint->SetAngularDrivePositionTarget(DriveTargetTM.GetRotation());

				if (Record.PreviousDriveTargetUpdateCounter + 1 == UpdateCounter &&
					TargetVelocityMultiplier > 0.0f)
				{
					if (DeltaTime > SMALL_NUMBER)
					{
						const UE::PhysicsControl::FPosQuat DriveTargetTMDelta =
							DriveTargetTM * Record.PreviousDriveTargetTM.Inverse();
						const FVector Velocity = DriveTargetTMDelta.GetTranslation() / DeltaTime;
						const FVector AngularVelocity =
							DriveTargetTMDelta.GetRotation().GetShortestArcWith(
								FQuat::Identity).ToRotationVector() / DeltaTime;
						if (!Velocity.ContainsNaN() && !AngularVelocity.ContainsNaN())
						{
							Constraint->SetLinearDriveVelocityTarget(Velocity * TargetVelocityMultiplier);
							Constraint->SetAngularDriveVelocityTarget(AngularVelocity * TargetVelocityMultiplier);
						}
					}
				}
				else
				{
					Constraint->SetLinearDriveVelocityTarget(Chaos::FVec3(0));
					Constraint->SetAngularDriveVelocityTarget(Chaos::FVec3(0));
				}
				Record.PreviousDriveTargetUpdateCounter = UpdateCounter;
				Record.PreviousDriveTargetTM = DriveTargetTM;
			}
		}
	}
}

//======================================================================================================================
static UE::PhysicsControl::FPosQuat CalculateTargetTM(
	const URigHierarchy* Hierarchy,
	const Chaos::FPBDJointSettings& JointSettings,
	const FRigPhysicsControlComponent* ControlComponent)
{
	const FTransform ChildTM = ControlComponent->ChildBodyComponentKey.IsValid() ?
		Hierarchy->GetGlobalTransform(ControlComponent->ChildBodyComponentKey.ElementKey) :
		FTransform();

	const UE::PhysicsControl::FPosQuat ChildTargetTM =
		UE::PhysicsControl::FPosQuat(ChildTM) * 
		UE::PhysicsControl::FPosQuat(JointSettings.ConnectorTransforms[ConstraintChildIndex]);

	if (ControlComponent->ParentBodyComponentKey.IsValid())
	{
		const FTransform ParentTM = Hierarchy->GetGlobalTransform(ControlComponent->ParentBodyComponentKey.ElementKey);
		const UE::PhysicsControl::FPosQuat ParentTargetTM =
			UE::PhysicsControl::FPosQuat(ParentTM) *
			UE::PhysicsControl::FPosQuat(JointSettings.ConnectorTransforms[ConstraintParentIndex]);
		return ParentTargetTM.Inverse() * ChildTargetTM;
	}
	return ChildTargetTM;
}

//======================================================================================================================
void FRigPhysicsSimulation::UpdatePrePhysics(
	const FRigVMExecuteContext&       ExecuteContext, 
	const FRigPhysicsSolverComponent* SolverComponent, 
	const float                       DeltaTime, 
	const FSimulationSpaceData&       SimulationSpaceData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RigPhysics_UpdatePrePhysics);

	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	if (CollisionActorHandle)
	{
		FTransform BodyRelSimSpaceTM = ConvertCollisionSpaceTransformToSimSpace(
			SolverComponent->SolverSettings, FTransform());
		CollisionActorHandle->SetKinematicTarget(BodyRelSimSpaceTM);
	}

	for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
	{
		const FRigComponentKey& ComponentKey = BodyRecordPair.Key;
		FRigBodyRecord& Record = BodyRecordPair.Value;

		if (const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			if (Record.ActorHandle)
			{
				UpdateBodyPrePhysics(ExecuteContext, SolverComponent, Record, PhysicsComponent, SimulationSpaceData);

				UpdateJointPrePhysics(Record, PhysicsComponent, Hierarchy, DeltaTime);
			}
		}
	}

	for (TPair<FRigComponentKey, FRigControlRecord>& ControlRecordPair : ControlRecords)
	{
		const FRigComponentKey& ComponentKey = ControlRecordPair.Key;
		FRigControlRecord& Record = ControlRecordPair.Value;

		if (const FRigPhysicsControlComponent* ControlComponent = Cast<FRigPhysicsControlComponent>(
			Hierarchy->FindComponent(ComponentKey)))
		{
			if (ImmediatePhysics::FJointHandle * JointHandle = Record.JointHandle)
			{
				Chaos::FPBDJointConstraintHandle* Constraint = JointHandle->GetConstraint();
				if (Constraint)
				{
					float ThisDeltaTime = DeltaTime;

					if (Record.PreviousTargetUpdateCounter + 1 != UpdateCounter)
					{
						// If we missed some intermediate updates, then we don't want to use the previous
						// positions etc to calculate velocities. This will mean velocity/damping will be
						// incorrect for one frame, but that's probably OK.
						ThisDeltaTime = 0.0f;
					}

					Constraint->SetCollisionEnabled(!ControlComponent->ControlData.bDisableCollision);
					Constraint->SetParentInvMassScale(ControlComponent->ControlData.bOnlyControlChildObject ? 0 : 1);

					const Chaos::FPBDJointSettings& JointSettings = Constraint->GetSettings();
					if (UpdateDriveSpringDamperSettings(
						JointHandle, JointSettings, ControlComponent->ControlData, ControlComponent->ControlMultiplier))
					{
						const ImmediatePhysics::FActorHandle* ChildActorHandle = 
							JointHandle->GetActorHandles()[ConstraintChildIndex];
						const ImmediatePhysics::FActorHandle* ParentActorHandle = 
							JointHandle->GetActorHandles()[ConstraintParentIndex];

						if (ChildActorHandle && ParentActorHandle)
						{
							// TODO
							// - cache settings / previous input parameters to avoid unnecessary repeating
							//   calculations and making physics API calls every update.

							// Update the target point on the child
							Constraint->SetChildConnectorLocation(
								ControlComponent->ControlData.GetControlPoint(ChildActorHandle));

							UE::PhysicsControl::FPosQuat TargetTM(
								ControlComponent->ControlTarget.TargetOrientation,
								ControlComponent->ControlTarget.TargetPosition);

							if (ControlComponent->ControlData.bUseSkeletalAnimation)
							{
								UE::PhysicsControl::FPosQuat AnimTargetTM = CalculateTargetTM(
									Hierarchy, JointSettings, ControlComponent);
								TargetTM = AnimTargetTM * TargetTM;
							}

							Constraint->SetLinearDrivePositionTarget(TargetTM.GetTranslation());
							Constraint->SetAngularDrivePositionTarget(TargetTM.GetRotation());

							if ((ThisDeltaTime * ControlComponent->ControlData.LinearTargetVelocityMultiplier) != 0)
							{
								FVector Velocity =
									(TargetTM.GetTranslation() - Record.PreviousTargetTM.GetTranslation()) / ThisDeltaTime;
								Constraint->SetLinearDriveVelocityTarget(
									Velocity * ControlComponent->ControlData.LinearTargetVelocityMultiplier);
							}
							else
							{
								Constraint->SetLinearDriveVelocityTarget(Chaos::FVec3(0));
							}

							if ((ThisDeltaTime * ControlComponent->ControlData.AngularTargetVelocityMultiplier) != 0)
							{
								// Note that quats multiply in the opposite order to TMs, and must be in the same hemisphere.
								const FQuat Q = TargetTM.GetRotation();
								FQuat PrevQ = Record.PreviousTargetTM.GetRotation();
								PrevQ.EnforceShortestArcWith(Q);
								const FQuat DeltaQ = Q * PrevQ.Inverse();
								const FVector AngularVelocity = DeltaQ.ToRotationVector() / ThisDeltaTime;

								Constraint->SetAngularDriveVelocityTarget(
									AngularVelocity * ControlComponent->ControlData.AngularTargetVelocityMultiplier);
							}
							else
							{
								Constraint->SetAngularDriveVelocityTarget(Chaos::FVec3(0));
							}


							Record.PreviousTargetTM = TargetTM;
							Record.PreviousTargetUpdateCounter = UpdateCounter;
						}
						else
						{
							// Note that if we don't have any strength, then we don't calculate the targets.
							// However, make sure that we don't apply velocities using the wrong calculation
							// when the strength/damping is increased in the future
						}
					}
				}
			}
		}
	}

}

//======================================================================================================================
// Note that we read back into a target bone, which may have been specified explicitly, or will
// otherwise default to the physics element parent.
void FRigPhysicsSimulation::UpdatePostPhysics(const FRigPhysicsSolverComponent* SolverComponent, float Alpha)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RigPhysics_UpdatePostPhysics);

	if (Alpha == 0.0f)
	{
		return;
	}
	const FRigPhysicsSolverSettings& SolverSettings = SolverComponent->SolverSettings;
	bool bGotInvalidSimulationData = false;
	URigHierarchy* Hierarchy = OwningControlRig->GetHierarchy();

	// Traverse using the sorted keys
	for (const FRigComponentKey& ComponentKey : SortedBodyComponentKeys)
	{
		const FRigBodyRecord& Record = *BodyRecords.Find(ComponentKey);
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
					double DistSq = TargetSimSpaceTM.GetTranslation().SquaredLength();
					if (!TargetSimSpaceTM.IsValid() || (SolverSettings.DistanceThresholdForReset > 0.0f &&
						DistSq > FMath::Square(SolverSettings.DistanceThresholdForReset)))
					{
						bGotInvalidSimulationData = true;
					}
					else
					{
						FTransform TargetComponentSpaceTM = ConvertSimSpaceTransformToComponentSpace(
							SolverSettings, TargetSimSpaceTM);
						if (Alpha < 0.999f)
						{
							// Danny TODO Note that this uses Alpha to blend in component space.
							// This can cause joint separation. We probably want an option to blend
							// in local (joint) space, perhaps splitting the alpha into orientation
							// and position.
							FTransform CurrentTM = Hierarchy->GetGlobalTransform(TargetElementKey);
							FQuat TargetQ = FQuat::Slerp(
								CurrentTM.GetRotation(), TargetComponentSpaceTM.GetRotation(), Alpha);
							FVector TargetT = FMath::Lerp(
								CurrentTM.GetTranslation(), TargetComponentSpaceTM.GetTranslation(), Alpha);
							TargetComponentSpaceTM.SetRotation(TargetQ);
							TargetComponentSpaceTM.SetTranslation(TargetT);
						}
						// Note that we set bAffectChildren = true (i.e. don't counter-animate
						// children), so that attached animation bones will follow physics, but we
						// rely on our bodies being sorted so we work out from the leaf nodes so as
						// not to disturb previously set bodies.
						Hierarchy->SetGlobalTransform(TargetElementKey, TargetComponentSpaceTM, false, true);
					}
				}
			}
		}
	}

	if (bGotInvalidSimulationData)
	{
		for (TPair<FRigComponentKey, FRigBodyRecord>& BodyRecordPair : BodyRecords)
		{
			const FRigComponentKey& ComponentKey = BodyRecordPair.Key;
			const FRigBodyRecord& Record = BodyRecordPair.Value;

			if (const FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
				Hierarchy->FindComponent(ComponentKey)))
			{
				if (Record.ActorHandle && !Record.ActorHandle->GetIsKinematic())
				{
					// Get the TM in component space, and then convert it into sim space.
					FRigElementKey SourceKey = PhysicsComponent->BodySolverSettings.SourceBone;
					if (!SourceKey.IsValid())
					{
						SourceKey = ComponentKey.ElementKey;
					}
					if (SourceKey.IsValid())
					{
						FTransform SourceComponentSpaceTM = Hierarchy->GetGlobalTransform(SourceKey);
						const FTransform SourceSimulationSpaceTM =
							ConvertComponentSpaceTransformToSimSpace(SolverSettings, SourceComponentSpaceTM);
						Record.ActorHandle->SetWorldTransform(SourceSimulationSpaceTM);
						Record.ActorHandle->SetLinearVelocity(FVector::ZeroVector);
						Record.ActorHandle->SetAngularVelocity(FVector::ZeroVector);
					}
				}
			}
		}
	}
}

//======================================================================================================================
void FRigPhysicsSimulation::StepSimulation(
	const FRigVMExecuteContext&       ExecuteContext, 
	const FRigPhysicsSolverComponent* SolverComponent, 
	const float                       DeltaTimeOverride, 
	const float                       Alpha)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RigPhysics_StepSimulation);

	float PhysicsDeltaTime = ExecuteContext.GetDeltaTime();
	if (DeltaTimeOverride > 0.0f)
	{
		PhysicsDeltaTime = DeltaTimeOverride;
	}
	else if (DeltaTimeOverride < 0.0f)
	{
		PhysicsDeltaTime = 0.0f;
	}

	// We need to know about the simulation space etc before we can instantiate anything into the right place
	FSimulationSpaceData SimulationSpaceData = UpdateSimulationSpaceStateAndCalculateData(
		SolverComponent, PhysicsDeltaTime);

	// We instantiate when we do the first simulation - this makes sure any changes applied by
	// the user have been made. It also means there is no overhead if physics is never stepped.
	// However, there may be a hitch due to the creation, so it may also happen during construction.
	Instantiate(SolverComponent); // There is an early out if it's already been done

	if (!Simulation)
	{
		return;
	}

	const FRigPhysicsSolverSettings& SolverSettings = SolverComponent->SolverSettings;
	const FRigPhysicsSimulationSpaceSettings& SimulationSpaceSettings = SolverComponent->SimulationSpaceSettings;

	// Set settings that might change
	Simulation->SetSolverSettings(
		SolverSettings.FixedTimeStep,
		999999999.0, // Danny TODO cull distance - expose this? Yuck
		SolverSettings.MaxDepenetrationVelocity,
		SolverSettings.bUseLinearJointSolver,
		SolverSettings.PositionIterations,
		SolverSettings.VelocityIterations,
		SolverSettings.ProjectionIterations,
		SolverSettings.bUseManifolds);
	// This gets reset to 100 after every simulation step!
	Simulation->SetMaxNumRollingAverageStepTimes(SolverSettings.MaxNumRollingAverageStepTimes);

	// Other settings - would normally be static (so Danny TODO move this)
	ChaosJointSolverSettings.bSolvePositionLast = SolverSettings.bSolveJointPositionsLast;
	ChaosJointSolverSettings.bSortEnabled = true;

	// Simulation space
	Chaos::FSimulationSpaceSettings ChaosSimulationSpaceSettings;
	ChaosSimulationSpaceSettings.bEnabled = (SimulationSpaceSettings.SpaceMovementAmount > 0.0f);
	ChaosSimulationSpaceSettings.ExternalLinearEtherDrag = SimulationSpaceSettings.ExternalLinearDragV;
	Simulation->SetSimulationSpaceSettings(ChaosSimulationSpaceSettings);
	Simulation->UpdateSimulationSpace(
		SimulationSpaceState.SimulationSpaceTM,
		SimulationSpaceSettings.SpaceMovementAmount * SimulationSpaceData.LinearVelocity,
		SimulationSpaceSettings.SpaceMovementAmount * SimulationSpaceData.AngularVelocity,
		SimulationSpaceSettings.SpaceMovementAmount * SimulationSpaceData.LinearAcceleration,
		SimulationSpaceSettings.SpaceMovementAmount * SimulationSpaceData.AngularAcceleration);

	// Only update if there is a delta time:
	// * We don't want to update our previous TMs and store the dt - because that would end up
	//   implying infinite velocities
	// * We don't to update kinematic bodies with the new TMs because, since the simulated ones
	//   won't move, that would break the pose.
	// * We can't actually simulate with dt = 0
	if (PhysicsDeltaTime > 0.0f)
	{
		UpdatePrePhysics(ExecuteContext, SolverComponent, PhysicsDeltaTime, SimulationSpaceData);

		Simulation->Simulate(
			PhysicsDeltaTime, SolverSettings.MaxDeltaTime, SolverSettings.MaxTimeSteps,
			SimulationSpaceData.Gravity, &ChaosJointSolverSettings);
	}

	// Always do a read-back, even for zero Dt
	UpdatePostPhysics(SolverComponent, Alpha);

	++UpdateCounter;
}
