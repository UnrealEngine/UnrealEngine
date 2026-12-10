// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassRepresentationSubsystem.h"
#include "MassSystem.h"
#include "InstancedActorsRepresentationSubsystem.generated.h"


UCLASS()
class UInstancedActorsRepresentationSubsystem : public UMassRepresentationSubsystem
{
	GENERATED_BODY()

protected:
	//~ Begin USubsystem Overrides
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Overrides

	void OnSettingsChanged();

	FDelegateHandle OnSettingsChangedHandle;
};

USTRUCT()
struct FMassSystem_InstancedActorsRepresentationSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UInstancedActorsRepresentationSubsystem, FMassSystem_InstancedActorsRepresentationSubsystem, /*GameThreadOnly=*/true, /*ThreadSafeWrite=*/false);
