// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_Physics.h"
#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"
#include "RigPhysicsSolver.h"
#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_Physics)

//======================================================================================================================
FRigUnit_HierarchyAddPhysicsSolver_Execute()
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
					FRigHierarchyControllerInstructionBracket InstructionBracket(Controller, ExecuteContext.GetInstructionIndex());
					Result = Controller->AddComponent(FRigPhysicsComponent::StaticStruct(), TEXT("PhysicsBody"), Item);
					if (Result.IsValid())
					{
						if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(Hierarchy->FindComponent(Result)))
						{
							Component->BodySolverSettings.SolverID = SolverID;
							Component->Dynamics = Dynamics;
							Component->Collision = Collision;
							Component->Articulation = Articulation;
							Component->BodyData = BodyData;

							if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(ControlRig->GetPhysicsSolver(SolverID)))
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
				PhysicsSolver->StepSimulation(DeltaTime, ExecuteContext.GetWorld());
				PhysicsSolver->Draw(ExecuteContext.GetDrawInterface());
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


