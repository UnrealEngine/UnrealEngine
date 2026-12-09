// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"

// Core
#include "Algo/Find.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterLightingEnvironmentConfig)


const FCharacterLightingScenario* UCharacterLightingEnvironmentConfig::FindScenarioByName(FName InName) const
{
	return Algo::FindBy(Scenarios, InName, &FCharacterLightingScenario::Name);
}

TArray<FName> UCharacterLightingEnvironmentConfig::GetScenarioNames() const
{
	TArray<FName> Names;
	Names.Reserve(Scenarios.Num());
	for (const FCharacterLightingScenario& Scenario : Scenarios)
	{
		Names.Add(Scenario.Name);
	}
	return Names;
}
