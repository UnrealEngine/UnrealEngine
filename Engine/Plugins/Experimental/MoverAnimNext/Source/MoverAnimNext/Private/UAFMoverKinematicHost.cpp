// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFMoverKinematicHost.h"

#include "KinematicActorSimulation.h"
#include "MoverComponent.h"
#include "UAFMoverUtils.h"

namespace UE::UAF::Mover
{
	FUAFMoverKinematicHost::FUAFMoverKinematicHost(UMoverComponent& InMoverComp)
		: MoverComp(&InMoverComp)
	{
	}

	FMoverDataCollection& FUAFMoverKinematicHost::GetStepState()
	{
		return StepState;
	}

	const FMoverDataCollection& FUAFMoverKinematicHost::GetPreviousStepState() const
	{
		return PreviousStepState;
	}

	FTransform FUAFMoverKinematicHost::GetVisualRelativeTransform() const
	{
		check(IsInGameThread());
		const UMoverComponent* Mover = MoverComp.Get();
		const USceneComponent* Visual = Mover ? Mover->GetPrimaryVisualComponent() : nullptr;
		return Visual ? Visual->GetRelativeTransform() : FTransform::Identity;
	}

	bool FUAFMoverKinematicHost::PredictTrajectory(
		const FMoverTimeStep& TimeStep,
		const FMoverTickStartData& StartState,
		int32 NumSteps,
		float SecondsPerStep,
		FUAFMoverPredictedTrajectory& Out)
	{
		UMoverComponent* Mover = MoverComp.Get();
		if (!Mover)
		{
			Out = FUAFMoverPredictedTrajectory();
			return false;
		}
		return PredictTrajectoryWithMoverComponent(*Mover, TimeStep, StartState, NumSteps, SecondsPerStep, Out);
	}

	const UBaseMovementMode* FUAFMoverKinematicHost::FindMovementModeByName(FName ModeName) const
	{
		const UMoverComponent* Mover = MoverComp.Get();
		return Mover ? Mover->FindMovementModeByName(ModeName) : nullptr;
	}

	bool FUAFMoverKinematicHost::IsAuthority() const
	{
		const UMoverComponent* Mover = MoverComp.Get();
		return Mover && Mover->GetOwnerRole() == ROLE_Authority;
	}

	void RegisterKinematicHostFactory()
	{
		RegisterHostFactory(
			UKinematicActorSimulation::StaticClass(),
			[](UMoverSimulation& Simulation) -> TSharedPtr<IUAFMoverSimulationHost>
			{
				// The backends create the simulation with the mover component as its outer
				UMoverComponent* Mover = Simulation.GetTypedOuter<UMoverComponent>();
				if (!Mover)
				{
					return nullptr;
				}
				return MakeShared<FUAFMoverKinematicHost>(*Mover);
			});
	}

	void UnregisterKinematicHostFactory()
	{
		UnregisterHostFactory(UKinematicActorSimulation::StaticClass());
	}
}
