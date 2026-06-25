// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/ArrayView.h"

// CoreUObject
#include "UObject/Interface.h"

// CharacterEditTools
#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"

#include "ICharacterLightingEnvironmentToolProvider.generated.h"

UINTERFACE()
class CHARACTEREDITTOOLS_API UCharacterLightingEnvironmentToolProvider : public UInterface
{
	GENERATED_BODY()
};

/** Supplies the lighting tool its scenario config plus the user-authored custom environments it stores/retrieves. */
class CHARACTEREDITTOOLS_API ICharacterLightingEnvironmentToolProvider
{
	GENERATED_BODY()

public:
	/** The scenario set the tool streams (post-process base + scenarios). May be null. */
	virtual UCharacterLightingEnvironmentConfig* GetLightingEnvironmentConfig() const = 0;

	/** All stored custom lighting environments (name + level). The view must remain valid until the next call. */
	virtual TConstArrayView<FCharacterLightingScenario> GetCustomLightingEnvironments() const = 0;

	/** Adds a custom lighting environment. Ignored if an entry with the same Name already exists. */
	virtual void AddCustomLightingEnvironment(const FCharacterLightingScenario& InEnvironment) = 0;

	/** Removes the custom lighting environment with the given Name (no-op if not found). */
	virtual void RemoveCustomLightingEnvironment(FName InName) = 0;
};
