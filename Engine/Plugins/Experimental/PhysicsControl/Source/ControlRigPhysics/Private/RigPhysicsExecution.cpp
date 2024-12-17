// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsExecution.h"
#include "RigPhysicsSolver.h"
#include "RigPhysicsControlComponent.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsExecution)

//======================================================================================================================
FRigUnit_AddPhysicsSolver_Execute()
{
	FString ErrorMessage;
	if(!FRigUnit_DynamicHierarchyBase::IsValidToRunInContext(ExecuteContext, true, &ErrorMessage))
	{
		if(!ErrorMessage.IsEmpty())
		{
			UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("%s"), *ErrorMessage);
		}
		return;
	}

	SolverID = FRigPhysicsSolverID();

	if (!ExecuteContext.Hierarchy)
	{
		return;
	}

	if(UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
	{
		TSharedPtr<FRigPhysicsSolver> PhysicsSolver = MakeShared<FRigPhysicsSolver>(
			ControlRig, SolverSettings, SimulationSpaceSettings);
		SolverID = ControlRig->RegisterPhysicsSolver(PhysicsSolver, Name);
	}
}

//======================================================================================================================
FRigUnit_StepPhysicsSolver_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
		{
			if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(ControlRig->GetPhysicsSolver(SolverID)))
			{
				double DeltaTime = DeltaTimeOverride > 0 ? DeltaTimeOverride : ExecuteContext.GetDeltaTime();
				PhysicsSolver->StepSimulation(ExecuteContext, DeltaTime);
				if (VisualizationSettings.bEnableVisualization)
				{
					PhysicsSolver->Draw(
						ExecuteContext.GetDrawInterface(), VisualizationSettings, ExecuteContext.GetWorld());
				}
			}
		}
	}
}

//======================================================================================================================
FRigUnit_InstantiatePhysics_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
		{
			if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(ControlRig->GetPhysicsSolver(SolverID)))
			{
				PhysicsSolver->Instantiate();
			}
		}
	}
}

//======================================================================================================================
FRigUnit_AddPhysicsBody_Execute()
{
	Result.Reset();

	if (!SolverID.IsValid())
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("Physics Solver Guid is not valid"));
		return;
	}

	if (ExecuteContext.GetEventName() == FRigUnit_PrepareForExecution::EventName)
	{
		if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(Hierarchy->GetOuter()))
			{
				if (ControlRig->GetPhysicsSolver(SolverID) == nullptr)
				{
					UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(
						TEXT("Physics Solver with guid '%s' cannot be found."), *SolverID.ToString());
					return;
				}

				if (URigHierarchyController* Controller = Hierarchy->GetController())
				{
					FRigHierarchyControllerInstructionBracket InstructionBracket(
						Controller, ExecuteContext.GetInstructionIndex());
					Result = Controller->AddComponent(FRigPhysicsComponent::StaticStruct(), TEXT("PhysicsBody"), Owner);
					if (Result.IsValid())
					{
						if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
							Hierarchy->FindComponent(Result)))
						{
							Component->BodySolverSettings.SolverID = SolverID;
							Component->Dynamics = Dynamics;
							Component->Collision = Collision;
							Component->Joint = Joint;
							Component->BodyData = BodyData;

							if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
								ControlRig->GetPhysicsSolver(SolverID)))
							{
								PhysicsSolver->AddBody(Result);
							}
						}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyKinematicTarget(PhysicsBody, KinematicTargetSpace, KinematicTarget);
				}
			}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodySparseData(PhysicsBody, Data);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyMovementType(PhysicsBody, MovementType);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyCollisionType(PhysicsBody, CollisionType);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyGravityMultiplier(PhysicsBody, GravityMultiplier);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyPhysicsBlendWeight(PhysicsBody, PhysicsBlendWeight);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyUseSkeletalAnimation(PhysicsBody, bUseSkeletalAnimation);
				}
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
			ExecuteContext.Hierarchy->FindComponent(PhysicsBody)))
		{
			if (UControlRig* ControlRig = Cast<UControlRig>(ExecuteContext.Hierarchy->GetOuter()))
			{
				if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
					ControlRig->GetPhysicsSolver((PhysicsComponent->BodySolverSettings.SolverID))))
				{
					PhysicsSolver->SetBodyUpdateKinematicFromSimulation(PhysicsBody, bUpdateKinematicFromSimulation);
				}
			}
		}
	}
}

