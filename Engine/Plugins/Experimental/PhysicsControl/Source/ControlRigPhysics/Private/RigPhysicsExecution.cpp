// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsExecution.h"
#include "RigPhysicsSimulation.h"
#include "RigPhysicsSolverComponent.h"
#include "RigPhysicsControlComponent.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsExecution)

//======================================================================================================================
FRigUnit_AddPhysicsSolver_Execute()
{
	PhysicsSolverComponentKey.Reset();

	if (ExecuteContext.GetEventName() == FRigUnit_PrepareForExecution::EventName)
	{
		if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
		{
			if (URigHierarchyController* Controller = Hierarchy->GetController())
			{
				FRigHierarchyControllerInstructionBracket InstructionBracket(
					Controller, ExecuteContext.GetInstructionIndex());
				PhysicsSolverComponentKey = Controller->AddComponent(
					FRigPhysicsSolverComponent::StaticStruct(), TEXT("PhysicsSolver"), Owner);
				if (PhysicsSolverComponentKey.IsValid())
				{
					if (FRigPhysicsSolverComponent* Component = Cast<FRigPhysicsSolverComponent>(
						Hierarchy->FindComponent(PhysicsSolverComponentKey)))
					{
						Component->SolverSettings = SolverSettings;
						Component->SimulationSpaceSettings = SimulationSpaceSettings;
					}
				}
			}
		}
	}
	else
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("AddPhysicsSolver can only be used during Setup"));
	}
}

//======================================================================================================================
FRigUnit_StepPhysicsSolver_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		if (UControlRig* ControlRig = Cast<UControlRig>(Hierarchy->GetOuter()))
		{
			if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
				Hierarchy->FindComponent(PhysicsSolverComponentKey)))
			{
				FRigPhysicsSimulation* PhysicsSimulation = Cast<FRigPhysicsSimulation>(
					ControlRig->GetPhysicsSimulation(PhysicsSolverComponentKey));

				// Make the solver and instantiate if necessary
				if (!PhysicsSimulation)
				{
					TSharedPtr<FRigPhysicsSimulation> NewPhysicsSimulation = MakeShared<FRigPhysicsSimulation>(ControlRig);

					if (ControlRig->RegisterPhysicsSimulation(NewPhysicsSimulation, PhysicsSolverComponentKey))
					{
						NewPhysicsSimulation->Instantiate(SolverComponent);
					}
					PhysicsSimulation = NewPhysicsSimulation.Get();
				}

				if (PhysicsSimulation)
				{
					PhysicsSimulation->StepSimulation(ExecuteContext, SolverComponent, DeltaTimeOverride, Alpha);
					if (VisualizationSettings.bEnableVisualization)
					{
						PhysicsSimulation->Draw(
							ExecuteContext.GetDrawInterface(), SolverComponent->SolverSettings, 
							VisualizationSettings, ExecuteContext.GetWorld());
					}
				}
			}
		}
	}
}

//======================================================================================================================
FRigUnit_InstantiatePhysics_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		if (UControlRig* ControlRig = Cast<UControlRig>(Hierarchy->GetOuter()))
		{
			if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
				Hierarchy->FindComponent(PhysicsSolverComponentKey)))
			{
				TSharedPtr<FRigPhysicsSimulation> PhysicsSimulation = MakeShared<FRigPhysicsSimulation>(ControlRig);

				if (ControlRig->RegisterPhysicsSimulation(PhysicsSimulation, PhysicsSolverComponentKey))
				{
					PhysicsSimulation->Instantiate(SolverComponent);
				}
			}
		}
	}
}

//======================================================================================================================
FRigUnit_AddPhysicsBody_Execute()
{
	PhysicsBodyComponentKey.Reset();

	if (ExecuteContext.GetEventName() == FRigUnit_PrepareForExecution::EventName)
	{
		if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
		{
			if (URigHierarchyController* Controller = Hierarchy->GetController())
			{
				FRigHierarchyControllerInstructionBracket InstructionBracket(
					Controller, ExecuteContext.GetInstructionIndex());
				PhysicsBodyComponentKey = Controller->AddComponent(
					FRigPhysicsComponent::StaticStruct(), TEXT("PhysicsBody"), Owner);
				if (PhysicsBodyComponentKey.IsValid())
				{
					if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
						Hierarchy->FindComponent(PhysicsBodyComponentKey)))
					{
						Component->BodySolverSettings.PhysicsSolverComponentKey = PhysicsSolverComponentKey;
						Component->Dynamics = Dynamics;
						Component->Collision = Collision;
						Component->Joint = Joint;
						Component->BodyData = BodyData;
						Component->CurrentBodyData = BodyData;
					}
				}
			}
		}
	}
	else
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("AddPhysicsBody can only be used during Setup"));
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodySourceBone_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			PhysicsComponent->BodySolverSettings.SourceBone = SourceBone;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyTargetBone_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			PhysicsComponent->BodySolverSettings.TargetBone = TargetBone;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyKinematicTarget_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			PhysicsComponent->CurrentKinematicTarget = KinematicTarget;
			PhysicsComponent->CurrentKinematicTargetSpace = KinematicTargetSpace;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodySparseData_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.UpdateFromSparseData(Data);
			}
			else
			{
				PhysicsComponent->CurrentBodyData.UpdateFromSparseData(Data);
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyMovementType_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.MovementType = MovementType;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.MovementType = MovementType;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyCollisionType_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.CollisionType = CollisionType;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.CollisionType = CollisionType;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyGravityMultiplier_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.GravityMultiplier = GravityMultiplier;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.GravityMultiplier = GravityMultiplier;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyPhysicsBlendWeight_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.PhysicsBlendWeight = PhysicsBlendWeight;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.PhysicsBlendWeight = PhysicsBlendWeight;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyUseSkeletalAnimation_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.bUseSkeletalAnimation = bUseSkeletalAnimation;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.bUseSkeletalAnimation = bUseSkeletalAnimation;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyUpdateKinematicFromSimulation_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* PhysicsComponent = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			if (bInitial)
			{
				PhysicsComponent->BodyData.bUpdateKinematicFromSimulation = bUpdateKinematicFromSimulation;
			}
			else
			{
				PhysicsComponent->CurrentBodyData.bUpdateKinematicFromSimulation = bUpdateKinematicFromSimulation;
			}
		}
	}
}

