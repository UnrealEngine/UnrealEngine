// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"

#include "CompositeWorldSubsystem.generated.h"

/**
 * World subsystem for composite actors.
 */
UCLASS(MinimalAPI)
class UCompositeWorldSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Called once all UWorldSubsystems have been initialized */
	virtual void PostInitialize() override;

	/** Called once all UWorldSubsystems are about to be deinitialized */
	virtual void PreDeinitialize() override;

private:
	/** Event delegate for a device VP role change. */
	FDelegateHandle RolesChangedDelegateHandle;
};
