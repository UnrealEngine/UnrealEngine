// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "ShallowWaterSettings.h"
#include "FFTOceanPatchSubsystem.generated.h"

class UNiagaraComponent;
class UTextureRenderTarget2D;

UCLASS(Blueprintable, Transient)
class WATERADVANCED_API UFFTOceanPatchSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	UFFTOceanPatchSubsystem();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void PostInitialize() override;
	virtual TStatId GetStatId() const override;
	
	TObjectPtr<UTextureRenderTarget2D> GetOceanNormalRT(UWorld* World);
protected:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category="Shallow Water")
	TObjectPtr<UShallowWaterSettings> Settings;
private:
	TObjectPtr<UNiagaraComponent> FFTOceanSystem;
	TObjectPtr<UTextureRenderTarget2D> OceanNormalRT;
};
