// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "NiagaraGaussianSplatSettings.generated.h"

class UNiagaraSystem;

UCLASS(config = NiagaraGaussianSplat, defaultconfig, MinimalAPI, meta = (DisplayName = "Niagara Gaussian Splat"))
class UNiagaraGaussianSplatSettings : public UDeveloperSettings
{
public:
	GENERATED_BODY()

	virtual FName GetCategoryName() const override;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
#endif

	/** Niagara system used by the editor actor factory and by FNiagaraGaussianSplatRenderer to render splats. */
	UPROPERTY(config, EditAnywhere, Category = Niagara)
	TSoftObjectPtr<UNiagaraSystem> DefaultViewerSystem;

	/** Name of the UGaussianSplat user parameter on the viewer Niagara system that is bound to the splat asset. */
	UPROPERTY(config, EditAnywhere, Category = Niagara)
	FName DefaultViewerSplatParameterName;
};
