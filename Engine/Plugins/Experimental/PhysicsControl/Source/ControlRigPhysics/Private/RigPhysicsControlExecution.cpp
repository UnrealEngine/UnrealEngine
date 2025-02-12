// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsControlExecution.h"
#include "RigPhysicsSimulation.h"
#include "RigPhysicsControlComponent.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsControlExecution)

//======================================================================================================================
FRigUnit_AddPhysicsControl_Execute()
{
	ControlComponentKey.Reset();

	if (ExecuteContext.GetEventName() == FRigUnit_PrepareForExecution::EventName)
	{
		if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
		{
			if (URigHierarchyController* Controller = Hierarchy->GetController())
			{
				FRigHierarchyControllerInstructionBracket InstructionBracket(
					Controller, ExecuteContext.GetInstructionIndex());
				ControlComponentKey = Controller->AddComponent(FRigPhysicsControlComponent::StaticStruct(), Name, Owner);
				if (ControlComponentKey.IsValid())
				{
					if (FRigPhysicsControlComponent* Component = Cast<FRigPhysicsControlComponent>(
						Hierarchy->FindComponent(ControlComponentKey)))
					{
						Component->ParentBodyComponentKey = ParentBodyComponentKey;
						Component->ControlData = ControlData;
						Component->ControlTarget = ControlTarget;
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
