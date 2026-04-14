// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolverExecution.h"

#include "RigPhysicsSolver.h"
#include "ControlRigPhysicsModule.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"
#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsSolverExecution)

TAutoConsoleVariable<int> CVarControlRigPhysicsVisualizationOverride(
	TEXT("ControlRig.Physics.VisualizationOverride"), -1,
	TEXT("-1 uses the visualization settings from Step Physics Solver, 0 forces visualization to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigPhysicsEnableStepSolver(
	TEXT("ControlRig.Physics.EnableStepSolver"), 1,
	TEXT("Setting to zero disables stepping the solver"));


//======================================================================================================================
FRigUnit_AddPhysicsSolver_Execute()
{
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}

	if (ExecuteContext.GetEventName() != FRigUnit_PrepareForExecution::EventName)
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("AddPhysicsSolver can only be used during Setup"));
		return;
	}

	if (URigHierarchyController* Controller = ExecuteContext.Hierarchy->GetController())
	{
		FRigHierarchyControllerInstructionBracket InstructionBracket(
			Controller, ExecuteContext.GetInstructionIndex());
		PhysicsSolverComponentKey = Controller->AddComponent(
			FRigPhysicsSolverComponent::StaticStruct(), TEXT("PhysicsSolver"), Owner);
		if (PhysicsSolverComponentKey.IsValid())
		{
			if (FRigPhysicsSolverComponent* Component = Cast<FRigPhysicsSolverComponent>(
				ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)))
			{
				Component->SolverSettings = SolverSettings;
				Component->SimulationSpaceSettings = SimulationSpaceSettings;
			}
		}
	}
}

//======================================================================================================================
FRigUnit_InstantiatePhysics_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;
	if (UControlRig* ControlRig = Cast<UControlRig>(Hierarchy.GetOuter()))
	{
		if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
			ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)))
		{
			if (FRigPhysicsSolver* PhysicsSolver = SolverComponent->GetPhysicsSolver())
			{
				PhysicsSolver->Instantiate(ExecuteContext, Hierarchy, *SolverComponent);
			}
		}
	}
}

//======================================================================================================================
FRigUnit_TrackInputPose_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)))
	{
		if (bForceNumberOfFrames)
		{
			SolverComponent->TrackInputCounter = NumberOfFrames;
		}
		else
		{
			SolverComponent->TrackInputCounter = FMath::Max(SolverComponent->TrackInputCounter, NumberOfFrames);
		}
	}
}

//======================================================================================================================
FRigUnit_StepPhysicsSolver_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	SCOPED_NAMED_EVENT(RigPhysicsSolver_StepSimulation, FColor::Yellow);

	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (CVarControlRigPhysicsEnableStepSolver.GetValueOnAnyThread() <= 0)
	{
		return;
	}

	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;

	FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		Hierarchy.FindComponent(PhysicsSolverComponentKey));

	if (SolverComponent)
	{
		if (UControlRig* ControlRig = Cast<UControlRig>(Hierarchy.GetOuter()))
		{
			// We only set this flag once we start executing, because that's when it matters.
			// Control rig is responsible for clearing it when the rig is constructed.
			ControlRig->SetContainsSimulation();

			if (FRigPhysicsSolver* PhysicsSolver = SolverComponent->GetPhysicsSolver())
			{
				const USceneComponent* OwningSceneComponent = ControlRig->GetOwningSceneComponent();
				const AActor* OwningActorPtr = OwningSceneComponent ? OwningSceneComponent->GetOwner() : nullptr;

				PhysicsSolver->StepSimulation(
					ControlRig->GetWorld(), OwningActorPtr, ExecuteContext, Hierarchy, *SolverComponent, 
					DeltaTimeOverride, SimulationSpaceDeltaTimeOverride, Alpha);
				int32 VisualizationOverride = CVarControlRigPhysicsVisualizationOverride.GetValueOnAnyThread();
				if (VisualizationOverride == 1 || 
					(VisualizationOverride < 0 && VisualizationSettings.bEnableVisualization))
				{
					PhysicsSolver->Draw(
						ExecuteContext.GetDrawInterface(), SolverComponent->SolverSettings,
						VisualizationSettings, ExecuteContext.GetWorld());
				}
			}
		}
	}
}

//======================================================================================================================
FRigUnit_SetPhysicsSolverSimulationSpaceSettings_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;
	if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		Hierarchy.FindComponent(PhysicsSolverComponentKey)))
	{
		SolverComponent->SimulationSpaceSettings = SimulationSpaceSettings;
	}
}

//======================================================================================================================
FRigUnit_GetPhysicsSolverSimulationSpaceSettings_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;
	if (const FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		Hierarchy.FindComponent(PhysicsSolverComponentKey)))
	{
		SimulationSpaceSettings = SolverComponent->SimulationSpaceSettings;
	}
}

//======================================================================================================================
FRigUnit_SetPhysicsSolverExternalVelocity_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	URigHierarchy& Hierarchy = *ExecuteContext.Hierarchy;
	if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		Hierarchy.FindComponent(PhysicsSolverComponentKey)))
	{
		SolverComponent->SimulationSpaceSettings.ExternalLinearVelocity = ExternalLinearVelocity;
		SolverComponent->SimulationSpaceSettings.ExternalAngularVelocity = ExternalAngularVelocity;
		SolverComponent->SimulationSpaceSettings.ExternalTurbulenceVelocity = ExternalTurbulenceVelocity;
	}
}

//======================================================================================================================
FRigUnit_GetPhysicsSolverSpaceData_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT();
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)))
	{
		if (FRigPhysicsSolver* PhysicsSolver = SolverComponent->GetPhysicsSolver())
		{
			const FRigPhysicsSolver::FSimulationSpaceData& SimulationSpaceData = 
				PhysicsSolver->GetSimulationSpaceData();

			LinearVelocity = SimulationSpaceData.LinearVelocity;
			AngularVelocity = SimulationSpaceData.AngularVelocity;
			LinearAcceleration = SimulationSpaceData.LinearAcceleration;
			AngularAcceleration = SimulationSpaceData.AngularAcceleration;
			Gravity = SimulationSpaceData.Gravity;
		}
	}
}

//======================================================================================================================
FRigUnit_HierarchySetPhysicsSolverAllowCCD_Execute()
{
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	if (FRigPhysicsSolverComponent* SolverComponent = Cast<FRigPhysicsSolverComponent>(
		ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)))
	{
		SolverComponent->SolverSettings.bAllowCCD = bAllowCCD;
	}
}
