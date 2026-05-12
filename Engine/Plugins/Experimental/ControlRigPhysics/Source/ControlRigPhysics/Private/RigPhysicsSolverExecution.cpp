// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolverExecution.h"

#include "RigPhysicsSolver.h"
#include "ControlRigPhysicsModule.h"

#include "Rigs/RigHierarchyController.h"
#include "Units/RigUnitContext.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"
#include "ControlRig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigPhysicsSolverExecution)

TAutoConsoleVariable<int32> CVarControlRigPhysicsAllowVisualization(
	TEXT("ControlRig.Physics.AllowVisualization"),
#if WITH_EDITOR
	1,
#elif UE_BUILD_SHIPPING || UE_BUILD_TEST
	0,
#else
	1,
#endif
	TEXT("Master allow-switch for control rig physics visualization. Set to 0 to suppress all debug drawing globally (e.g. for profiling). Defaults to 1 in editor and dev builds, 0 in shipping/test."));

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
FRigUnit_GetPhysicsSolverExists_Execute()
{
	if (!ExecuteContext.Hierarchy)
	{
		return;
	}
	bExists = Cast<FRigPhysicsSolverComponent>(
		ExecuteContext.Hierarchy->FindComponent(PhysicsSolverComponentKey)) != nullptr;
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

				FRigPhysicsVisualizationSettings1 VisualizationSettings1 = VisualizationSettings;

				if (CVarControlRigPhysicsAllowVisualization.GetValueOnAnyThread() != 0
					&& RigPhysicsShouldVisualize(VisualizationSettings1))
				{
					PhysicsSolver->Draw(
						ExecuteContext.GetDrawInterface(), SolverComponent->SolverSettings,
						VisualizationSettings1, ExecuteContext.GetWorld());
				}
			}
		}
	}
}

//======================================================================================================================
FRigVMStructUpgradeInfo FRigUnit_StepPhysicsSolver::GetUpgradeInfo() const
{
	FRigUnit_StepPhysicsSolver1 NewNode;
	NewNode.PhysicsSolverComponentKey = PhysicsSolverComponentKey;
	NewNode.DeltaTimeOverride = DeltaTimeOverride;
	NewNode.SimulationSpaceDeltaTimeOverride = SimulationSpaceDeltaTimeOverride;
	NewNode.Alpha = Alpha;
	NewNode.VisualizationSettings = VisualizationSettings;
	return FRigVMStructUpgradeInfo(*this, NewNode);
}

//======================================================================================================================
FRigUnit_StepPhysicsSolver1_Execute()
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

				if (CVarControlRigPhysicsAllowVisualization.GetValueOnAnyThread() != 0
					&& RigPhysicsShouldVisualize(VisualizationSettings))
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
