// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "FFTOceanPatchActor.h"
#include "FFTOceanPatchSubsystem.generated.h"

UCLASS(Blueprintable, Transient)
class WATERADVANCED_API UFFTOceanPatchSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	UFFTOceanPatchSubsystem();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;	
	virtual TStatId GetStatId() const override;

	TObjectPtr<AFFTOceanPatchActor> GetFFTOceanPatchActor(UWorld *InWorld);	
private:
	TObjectPtr<AFFTOceanPatchActor> FFTOceanPatchActor;	
};
