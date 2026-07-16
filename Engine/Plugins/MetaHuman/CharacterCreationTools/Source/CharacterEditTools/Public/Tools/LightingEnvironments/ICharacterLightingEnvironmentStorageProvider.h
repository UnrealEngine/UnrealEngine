// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/ArrayView.h"

// CoreUObject
#include "UObject/Interface.h"

// CharacterEditTools
#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"

#include "ICharacterLightingEnvironmentStorageProvider.generated.h"

UINTERFACE()
class CHARACTEREDITTOOLS_API UCharacterLightingEnvironmentStorageProvider : public UInterface
{
	GENERATED_BODY()
};

/** Stores and retrieves the user-authored custom lighting environments for the lighting tool. */
class CHARACTEREDITTOOLS_API ICharacterLightingEnvironmentStorageProvider
{
	GENERATED_BODY()

public:
	/** All stored custom lighting environments (name + level). The view must remain valid until the next call. */
	virtual TConstArrayView<FCharacterLightingScenario> GetCustomLightingEnvironments() const = 0;

	/** Adds a custom lighting environment. Ignored if an entry with the same Name already exists. */
	virtual void AddCustomLightingEnvironment(const FCharacterLightingScenario& InEnvironment) = 0;

	/** Removes the custom lighting environment with the given Name (no-op if not found). */
	virtual void RemoveCustomLightingEnvironment(FName InName) = 0;
};
