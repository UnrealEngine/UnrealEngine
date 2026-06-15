// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "Backends/ChaosMoverSubsystem.h"
#include "Behaviors/ChaosMoverSimulationBehaviors.h"

class FChaosMoverModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UChaosMoverSubsystem::OnPopulateBehaviors.AddLambda(
			[](UChaosMoverSubsystem& Subsystem)
			{
				Subsystem.RegisterBehavior(FName("CharacterDefaultInput"),    MakeShared<FChaosCharacterDefaultInputBehavior>());
				Subsystem.RegisterBehavior(FName("MovementSettingsOverride"), MakeShared<FChaosMovementSettingsOverrideBehavior>());
				Subsystem.RegisterBehavior(FName("CharacterFloor"),           MakeShared<FChaosCharacterFloorBehavior>());
				Subsystem.RegisterBehavior(FName("CharacterConstraint"),      MakeShared<FChaosCharacterConstraintBehavior>());
				Subsystem.RegisterBehavior(FName("KinematicActuation"),       MakeShared<FChaosKinematicActuationBehavior>());
			});
	}
};

IMPLEMENT_MODULE(FChaosMoverModule, ChaosMover)
