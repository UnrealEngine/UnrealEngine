// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsControlExecution.h"
#include "RigPhysicsSolver.h"
#include "RigPhysicsControlComponent.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsControlExecution)

//======================================================================================================================
FRigUnit_AddPhysicsControl_Execute()
{
	Result.Reset();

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
					Result = Controller->AddComponent(FRigPhysicsControlComponent::StaticStruct(), Name, Owner);
					if (Result.IsValid())
					{
						if (FRigPhysicsControlComponent* Component = Cast<FRigPhysicsControlComponent>(
							Hierarchy->FindComponent(Result)))
						{
							Component->ParentBody = ParentBody;
							Component->ControlData = ControlData;
							Component->ControlTarget = ControlTarget;

							if (FRigPhysicsSolver* PhysicsSolver = Cast<FRigPhysicsSolver>(
								ControlRig->GetPhysicsSolver(SolverID)))
							{
								// Danny TODO
								//PhysicsSolver->AddControl(Result, Set);
							}
						}
					}
				}
			}
		}
	}
	else
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("AddPhysicsControl can only be used during Setup"));
	}


}


