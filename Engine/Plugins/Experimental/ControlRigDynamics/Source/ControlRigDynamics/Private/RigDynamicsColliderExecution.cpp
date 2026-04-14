// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsColliderExecution.h"

#include "RigDynamicsHelpers.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigDynamicsColliderExecution)

//======================================================================================================================
FRigUnit_SpawnDynamicsCollider_Execute()
{
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (ExecuteContext.GetEventName() != FRigUnit_PrepareForExecution::EventName)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("SpawnDynamicsCollider can only be used during Setup"));
		return;
	}

	if (URigHierarchyController* Controller = ExecuteContext.Hierarchy->GetController())
	{
		FRigHierarchyControllerInstructionBracket InstructionBracket(
			Controller, ExecuteContext.GetInstructionIndex());
		DynamicsColliderComponentKey = Controller->AddComponent(
			FRigDynamicsColliderComponent::StaticStruct(), FRigDynamicsColliderComponent::GetDefaultName(), Owner);
		if (DynamicsColliderComponentKey.IsValid())
		{
			if (FRigDynamicsColliderComponent* Component =
				GetCollider(*ExecuteContext.Hierarchy, DynamicsColliderComponentKey))
			{
				Component->Colliders.Boxes = Colliders.Boxes;
				Component->Colliders.Capsules = Colliders.Capsules;
				Component->Colliders.Planes = Colliders.Planes;
			}

			if (FRigDynamicsSolverComponent* Solver = GetSolver(*ExecuteContext.Hierarchy, DynamicsSolverComponentKey))
			{
				Solver->Colliders.Add(DynamicsColliderComponentKey);
			}
		}
	}
}

//======================================================================================================================
// Macros to reduce boilerplate for the Set collider shape property nodes. Note that these can't
// be used in the header because UHT scans raw source before C++ preprocessing, so it would
// never see the USTRUCT/UPROPERTY/RIGVM_METHOD markers inside a macro expansion.
//======================================================================================================================

// Sets a whole shape by matching on Name (e.g. ShapeType=Box, ShapeArray=Boxes)
#define IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE(ShapeType, ShapeArray)           \
FRigUnit_HierarchySetDynamicsCollider##ShapeType##_Execute()                   \
{                                                                              \
	if (!ExecuteContext.Hierarchy) { return; }                                 \
	if (FRigDynamicsColliderComponent* Component =                            \
		GetCollider(*ExecuteContext.Hierarchy, DynamicsColliderComponentKey))  \
	{                                                                         \
		for (auto& Existing : Component->Colliders.ShapeArray)                \
		{                                                                     \
			if (Existing.Name == ShapeType.Name) { Existing = ShapeType; }    \
		}                                                                     \
	}                                                                         \
}

// Sets an individual property on a shape found by Name
#define IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(ShapeType, ShapeArray, PropName) \
FRigUnit_HierarchySetDynamicsCollider##ShapeType##PropName##_Execute()              \
{                                                                                   \
	if (!ExecuteContext.Hierarchy) { return; }                                      \
	if (FRigDynamicsColliderComponent* Component =                                 \
		GetCollider(*ExecuteContext.Hierarchy, DynamicsColliderComponentKey))       \
	{                                                                              \
		for (auto& Shape : Component->Colliders.ShapeArray)                        \
		{                                                                          \
			if (Shape.Name == Name) { Shape.PropName = PropName; }                 \
		}                                                                          \
	}                                                                              \
}

//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE(Box, Boxes)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE(Capsule, Capsules)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE(Plane, Planes)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Box, Boxes, TM)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Box, Boxes, Extents)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Capsule, Capsules, TM)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Capsule, Capsules, Radius)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Capsule, Capsules, Length)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Plane, Planes, TM)
IMPLEMENT_SET_DYNAMICS_COLLIDER_SHAPE_PROP(Plane, Planes, Extents)
