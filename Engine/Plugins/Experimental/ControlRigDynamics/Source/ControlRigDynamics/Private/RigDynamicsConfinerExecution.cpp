// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsConfinerExecution.h"

#include "RigDynamicsHelpers.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigDynamicsConfinerExecution)

//======================================================================================================================
FRigUnit_SpawnDynamicsConfiner_Execute()
{
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (ExecuteContext.GetEventName() != FRigUnit_PrepareForExecution::EventName)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("SpawnDynamicsConfiner can only be used during Setup"));
		return;
	}

	if (URigHierarchyController* Controller = ExecuteContext.Hierarchy->GetController())
	{
		FRigHierarchyControllerInstructionBracket InstructionBracket(
			Controller, ExecuteContext.GetInstructionIndex());
		DynamicsConfinerComponentKey = Controller->AddComponent(
			FRigDynamicsConfinerComponent::StaticStruct(), FRigDynamicsConfinerComponent::GetDefaultName(), Owner);
		if (DynamicsConfinerComponentKey.IsValid())
		{
			if (FRigDynamicsConfinerComponent* Component =
				GetConfiner(*ExecuteContext.Hierarchy, DynamicsConfinerComponentKey))
			{
				Component->Shapes.Boxes = Shapes.Boxes;
				Component->Shapes.Capsules = Shapes.Capsules;
				Component->Shapes.Planes = Shapes.Planes;
				Component->Strength = Strength;
			}

			if (FRigDynamicsSolverComponent* Solver = GetSolver(*ExecuteContext.Hierarchy, DynamicsSolverComponentKey))
			{
				Solver->Confiners.Add(DynamicsConfinerComponentKey);
			}

			// Opt the listed particles in to confinement by this new confiner. Equivalent to
			// calling HierarchyEnableDynamicsConfinementWithConfiner once per particle.
			for (const FRigComponentKey& ParticleKey : ConfinedParticles)
			{
				if (FRigDynamicsParticleComponent* ParticleComponent =
					GetParticle(*ExecuteContext.Hierarchy, ParticleKey))
				{
					ParticleComponent->ParticleProperties.Confiners.AddUnique(DynamicsConfinerComponentKey);
				}
				else
				{
					UE_CONTROLRIG_RIGUNIT_REPORT_WARNING(
						TEXT("SpawnDynamicsConfiner: Unable to find confined particle"));
				}
			}
		}
	}
}

//======================================================================================================================
// Macros to reduce boilerplate for the Set confiner shape property nodes. Note that these can't
// be used in the header because UHT scans raw source before C++ preprocessing, so it would
// never see the USTRUCT/UPROPERTY/RIGVM_METHOD markers inside a macro expansion.
//======================================================================================================================

// Sets a whole shape by matching on Name (e.g. ShapeType=Box, ShapeArray=Boxes)
#define IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE(ShapeType, ShapeArray)                \
FRigUnit_HierarchySetDynamicsConfiner##ShapeType##_Execute()                        \
{                                                                                   \
	if (!ExecuteContext.Hierarchy) { return; }                                      \
	if (FRigDynamicsConfinerComponent* Component =                                  \
		GetConfiner(*ExecuteContext.Hierarchy, DynamicsConfinerComponentKey))       \
	{                                                                               \
		for (auto& Existing : Component->Shapes.ShapeArray)                         \
		{                                                                           \
			if (Existing.Name == ShapeType.Name) { Existing = ShapeType; }          \
		}                                                                           \
	}                                                                               \
}

// Sets an individual property on a shape found by Name
#define IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(ShapeType, ShapeArray, PropName) \
FRigUnit_HierarchySetDynamicsConfiner##ShapeType##PropName##_Execute()              \
{                                                                                   \
	if (!ExecuteContext.Hierarchy) { return; }                                      \
	if (FRigDynamicsConfinerComponent* Component =                                  \
		GetConfiner(*ExecuteContext.Hierarchy, DynamicsConfinerComponentKey))       \
	{                                                                               \
		for (auto& Shape : Component->Shapes.ShapeArray)                            \
		{                                                                           \
			if (Shape.Name == Name) { Shape.PropName = PropName; }                  \
		}                                                                           \
	}                                                                               \
}

//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE(Box, Boxes)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE(Capsule, Capsules)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE(Plane, Planes)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Box, Boxes, TM)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Box, Boxes, Extents)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Capsule, Capsules, TM)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Capsule, Capsules, Radius)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Capsule, Capsules, Length)
//======================================================================================================================
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Plane, Planes, TM)
IMPLEMENT_SET_DYNAMICS_CONFINER_SHAPE_PROP(Plane, Planes, Extents)

//======================================================================================================================
FRigUnit_HierarchySetDynamicsConfinerStrength_Execute()
{
	if (!ExecuteContext.Hierarchy) 
	{
		return; 
	}
	if (FRigDynamicsConfinerComponent* Component = GetConfiner(*ExecuteContext.Hierarchy, DynamicsConfinerComponentKey))
	{
		Component->Strength = Strength;
	}
}

//======================================================================================================================
FRigUnit_HierarchyGetDynamicsConfinerStrength_Execute()
{
	if (!ExecuteContext.Hierarchy) { 
		return; 
	}
	if (const FRigDynamicsConfinerComponent* Component = 
		GetConfiner(*ExecuteContext.Hierarchy, DynamicsConfinerComponentKey))
	{
		Strength = Component->Strength;
	}
}
