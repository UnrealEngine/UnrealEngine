// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/AudioEngineSubsystem.h"

#include "AudioModulationSubsystem.generated.h"

/**
*  UAudioModulationSubsystem
*/
UCLASS(MinimalAPI)
class UAudioModulationSubsystem : public UAudioEngineSubsystem
{
	GENERATED_BODY()

public:
	UAudioModulationSubsystem() = default;
	virtual ~UAudioModulationSubsystem() override = default;

	//~ Begin USubsystem interface
	AUDIOMODULATION_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	AUDIOMODULATION_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	// Modulation Parameter Overrides
	void SetModulationParameterClampOverride(const FString& ParameterName, bool bClamp) const;
	void ClearModulationParameterClampOverride(const FString& ParameterName) const;
	void ClearAllModulationParameterClampOverrides() const;

private:
	TMap<FString, bool> ModulationParameterClampOverrides;
};
