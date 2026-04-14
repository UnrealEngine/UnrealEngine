// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsExecutionHelpers.h"

#include "RigDynamicsHelpers.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigDynamicsExecutionHelpers)

//======================================================================================================================
FRigUnit_SpawnDynamicsChains_Execute()
{
	if (ExecuteContext.GetEventName() != FRigUnit_PrepareForExecution::EventName)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("SpawnDynamicsChains can only be used during Setup"));
		return;
	}

	if (!ExecuteContext.Hierarchy)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("SpawnDynamicsChains: No Hierarchy"));
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;

	URigHierarchyController* Controller = ExecuteContext.Hierarchy->GetController();
	if (!Controller)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("SpawnDynamicsChains: No Controller"));
		return;
	}

	FRigHierarchyControllerInstructionBracket InstructionBracket(Controller, ExecuteContext.GetInstructionIndex());

	// Get or create the solver
	FRigDynamicsSolverComponent* SolverComponent = GetSolver(Hierarchy, FRigComponentKey(SolverElementKey, SolverComponentName));
	if (SolverComponent)
	{
		SolverComponentKey = SolverComponent->GetKey();
	}
	else
	{
		SolverComponentKey = Controller->AddComponent(
			FRigDynamicsSolverComponent::StaticStruct(), SolverComponentName, SolverElementKey);
		if (SolverComponentKey.IsValid())
		{
			SolverComponent = GetSolver(*ExecuteContext.Hierarchy, SolverComponentKey);
			if (SolverComponent)
			{
				SolverComponent->Settings = SolverSettings;
				SolverComponent->SimulationSpaceSettings = SimulationSpaceSettings;
			}
		}
	}

	// Note that the key here may not be valid - but that's OK (the user may be going to assign them later)

	// The array of elements for which we want to create particles 
	TArray<FRigElementKey> ParticleElementKeys;

	TSet<FRigElementKey> ExcludeElementKeys;
	for (const FRigElementKey& ElementKey : ChainTerminatorBones)
	{
		TArray<FRigElementKey> Children = Hierarchy.GetChildren(ElementKey, true);
		ExcludeElementKeys.Append(Children);
	}

	// In the end, the solver will sort constraints and particles. 
	for (const FRigElementKey& ElementKey : RootBones)
	{
		ParticleElementKeys.Add(ElementKey);

		TArray<FRigElementKey> Children = Hierarchy.GetChildren(ElementKey, true);

		for (const FRigElementKey& Child : Children)
		{
			if (!ExcludeElementKeys.Contains(Child))
			{
				ParticleElementKeys.AddUnique(Child);
			}
		}
	}

	for (const FRigElementKey& ElementKey : ExtraBones)
	{
		ParticleElementKeys.AddUnique(ElementKey);
	}

	// Now we have ParticleElementKeys

	for (const FRigElementKey& ElementKey : ParticleElementKeys)
	{
		FRigComponentKey DynamicsParticleComponentKey = Controller->AddComponent(
			FRigDynamicsParticleComponent::StaticStruct(), FRigDynamicsParticleComponent::GetDefaultName(), ElementKey);
		if (DynamicsParticleComponentKey.IsValid())
		{
			if (FRigDynamicsParticleComponent* Component =
				GetParticle(*ExecuteContext.Hierarchy, DynamicsParticleComponentKey))
			{
				Component->ParticleProperties = ParticleProperties;
			}

			if (SolverComponent)
			{
				SolverComponent->Particles.Add(DynamicsParticleComponentKey);
			}
			ParticleComponentKeys.Add(DynamicsParticleComponentKey);
		}
	}

	for (const FRigDynamicsColliderCollectionWithKey& ColliderCollectionWithKey : Colliders)
	{
		const FRigElementKey& OwnerKey = ColliderCollectionWithKey.Owner;
		const FRigDynamicsColliderCollection& ColliderCollection = ColliderCollectionWithKey.ColliderCollection;

		FRigComponentKey ColliderComponentKey = Controller->AddComponent(
			FRigDynamicsColliderComponent::StaticStruct(), FRigDynamicsColliderComponent::GetDefaultName(), OwnerKey);
		if (ColliderComponentKey.IsValid())
		{
			if (FRigDynamicsColliderComponent* Component = GetCollider(*ExecuteContext.Hierarchy, ColliderComponentKey))
			{
				Component->Colliders.Boxes = ColliderCollection.Boxes;
				Component->Colliders.Capsules = ColliderCollection.Capsules;
				Component->Colliders.Planes = ColliderCollection.Planes;
			}

			if (SolverComponent)
			{
				SolverComponent->Colliders.Add(ColliderComponentKey);
			}

			ColliderComponentKeys.Add(ColliderComponentKey);
		}
	}

}

//======================================================================================================================
FRigUnit_HierarchyImportDynamicsCollidersFromPhysicsAsset_Execute()
{
	if (ExecuteContext.GetEventName() != FRigUnit_PrepareForExecution::EventName)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("ImportDynamicsCollidersFromPhysicsAsset can only be used during Setup"));
		return;
	}

	if (!ExecuteContext.Hierarchy)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("ImportDynamicsCollidersFromPhysicsAsset: No Hierarchy"));
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;

	if (!PhysicsAsset)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("ImportDynamicsCollidersFromPhysicsAsset needs a valid physics asset"));
		return;
	}

	URigHierarchyController* Controller = Hierarchy.GetController();
	if (!Controller)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("ImportDynamicsCollidersFromPhysicsAsset: No Controller"));
		return;
	}

	FRigDynamicsSolverComponent* Solver = GetSolver(*ExecuteContext.Hierarchy, DynamicsSolverComponentKey);

	FRigHierarchyControllerInstructionBracket InstructionBracket(Controller, ExecuteContext.GetInstructionIndex());

	for (TObjectPtr<USkeletalBodySetup> SkeletalBodySetup : PhysicsAsset->SkeletalBodySetups)
	{
		if (!SkeletalBodySetup)
		{
			continue;
		}

		// Check we can use this based on the bone name
		FName BoneName = SkeletalBodySetup->BoneName;
		const FRigElementKey OwnerElementKey(BoneName, ERigElementType::Bone);
		if (!ExecuteContext.Hierarchy->Find(OwnerElementKey))
		{
			continue;
		}
		if (!BoneMask.IsEmpty() && BoneMask.Find(BoneName) == INDEX_NONE)
		{
			continue;
		}

		FRigComponentKey DynamicsColliderComponentKey = Controller->AddComponent(
			FRigDynamicsColliderComponent::StaticStruct(),
			FRigDynamicsColliderComponent::GetDefaultName(),
			OwnerElementKey);

		if (DynamicsColliderComponentKey.IsValid())
		{
			if (FRigDynamicsColliderComponent* Component =
				GetCollider(*ExecuteContext.Hierarchy, DynamicsColliderComponentKey))
			{
				DynamicsColliderComponentKeys.Add(DynamicsColliderComponentKey);

				FRigDynamicsColliderCollection& ColliderCollection = Component->Colliders;

				const FKAggregateGeom& AggGeom = SkeletalBodySetup->AggGeom;
				for (const FKBoxElem& BoxElem : AggGeom.BoxElems)
				{
					FTransform TM(BoxElem.Rotation, BoxElem.Center);
					FRigDynamicsColliderBox Box(
						FName(SkeletalBodySetup->GetName()), TM, FVector(BoxElem.X, BoxElem.Y, BoxElem.Z));
					ColliderCollection.Boxes.Add(Box);
				}
				for (const FKSphereElem& SphereElem : AggGeom.SphereElems)
				{
					FTransform TM(SphereElem.Center);
					FRigDynamicsColliderCapsule Capsule(
						FName(SkeletalBodySetup->GetName()), TM, SphereElem.Radius, 0.0f);
					ColliderCollection.Capsules.Add(Capsule);
				}
				for (const FKSphylElem& SphylElem : AggGeom.SphylElems)
				{
					FTransform TM(SphylElem.Rotation, SphylElem.Center);
					FRigDynamicsColliderCapsule Capsule(
						FName(SkeletalBodySetup->GetName()), TM, SphylElem.Radius, SphylElem.Length);
					ColliderCollection.Capsules.Add(Capsule);
				}

				if (Solver)
				{
					Solver->Colliders.Add(DynamicsColliderComponentKey);
				}
			}
		}

	}
}
