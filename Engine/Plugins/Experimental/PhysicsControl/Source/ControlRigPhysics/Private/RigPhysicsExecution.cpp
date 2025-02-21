// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsExecution.h"
#include "RigPhysicsSimulation.h"
#include "RigPhysicsSolverComponent.h"
#include "RigPhysicsControlComponent.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"
#include "ControlRigPhysicsModule.h"

#include "ControlRig.h"
#if WITH_EDITOR
#include "RigVMModel/RigVMController.h"
#include "ControlRigBlueprint.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsExecution)

//======================================================================================================================
#if WITH_EDITOR
void FRigUnit_PhysicsBaseMutable::OnUnitNodeCreated(FRigVMUnitNodeCreatedContext& InContext) const
{
	FRigUnitMutable::OnUnitNodeCreated(InContext);
	
	if(!CVarControlRigPhysicsAutomaticallySetSolver.GetValueOnAnyThread())
	{
		return;
	}

	// if the user has dropped the node manually
	if(InContext.GetReason() != ERigVMNodeCreatedReason::NodeSpawner)
	{
		return;
	}

	const UControlRigBlueprint* Blueprint = Cast<UControlRigBlueprint>(InContext.GetHost());
	if(Blueprint == nullptr)
	{
		return;
	}

	const URigHierarchy* Hierarchy = Blueprint->GetHierarchy();
	if(Hierarchy == nullptr)
	{
		return;
	}

	URigVMController* Controller = InContext.GetController();
	if(Controller == nullptr)
	{
		return;
	}

	const URigVMGraph* Graph = Controller->GetGraph();
	if(Graph == nullptr)
	{
		return;
	}

	const URigVMNode* MyNode = Graph->FindNodeByName(InContext.GetNodeName());
	if(MyNode == nullptr)
	{
		return;
	}

	const URigVMPin* SolverKeyPin = MyNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AddPhysicsSolver, PhysicsSolverComponentKey));
	if(SolverKeyPin == nullptr)
	{
		return;
	}

	if(SolverKeyPin->GetDirection() != ERigVMPinDirection::Input)
	{
		return;
	}
	
	TArray<const FRigPhysicsSolverComponent*> SolverComponents = Hierarchy->GetComponents<FRigPhysicsSolverComponent>();
	if(!SolverComponents.IsEmpty())
	{
		FString ContentAsString;
		FRigComponentKey::StaticStruct()->ExportText(ContentAsString, &SolverComponents[0]->GetKey(), nullptr, nullptr, PPF_ExternalEditor, nullptr);
		Controller->SetPinDefaultValue(SolverKeyPin->GetPinPath(), ContentAsString);
	}
}
#endif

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
						Component->BodySolverSettings = Solver;
						Component->Dynamics = Dynamics;
						Component->Joint = Joint;
						Component->BodyData = BodyData;
						Component->Collision = Collision;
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
FRigUnit_HierarchyAutoCalculateCollision_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->AutoCalculateCollision(ExecuteContext.Hierarchy, MinAspectRatio);
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetDynamics_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->Dynamics = Dynamics;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetCollision_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->Collision = Collision;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetJoint_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->Joint= Joint;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetJointDrive_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->Joint.Drive = Drive;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodySourceBone_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodySolverSettings.SourceBone = SourceBone;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyTargetBone_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodySolverSettings.TargetBone = TargetBone;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyKinematicTarget_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->KinematicTarget = KinematicTarget;
			Component->KinematicTargetSpace = KinematicTargetSpace;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodySparseData_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();

	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.UpdateFromSparseData(Data);
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyMovementType_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.MovementType = MovementType;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyCollisionType_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.CollisionType = CollisionType;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyGravityMultiplier_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.GravityMultiplier = GravityMultiplier;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyPhysicsBlendWeight_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.PhysicsBlendWeight = PhysicsBlendWeight;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyUseSkeletalAnimation_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.bUseSkeletalAnimation = bUseSkeletalAnimation;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsBodyUpdateKinematicFromSimulation_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (ExecuteContext.Hierarchy)
	{
		if (FRigPhysicsComponent* Component = Cast<FRigPhysicsComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsBodyComponentKey)))
		{
			Component->BodyData.bUpdateKinematicFromSimulation = bUpdateKinematicFromSimulation;
		}
	}
}
