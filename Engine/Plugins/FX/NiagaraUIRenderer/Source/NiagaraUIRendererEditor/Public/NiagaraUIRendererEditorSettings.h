// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/DeveloperSettings.h"
#include "NiagaraUIRendererEditorSettings.generated.h"

/** Editor-only settings for the NiagaraUIRenderer plugin. */
UCLASS(config = NiagaraUIRenderer, defaultconfig, meta = (DisplayName = "Niagara UI Renderer"))
class UNiagaraUIRendererEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Default material assigned to a UI sprite renderer when it is added to an emitter. */
	UPROPERTY(config, EditAnywhere, Category = "Niagara UI Renderer", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	FSoftObjectPath DefaultSpriteRendererMaterial;

	/** Default material assigned to a UI ribbon renderer when it is added to an emitter. */
	UPROPERTY(config, EditAnywhere, Category = "Niagara UI Renderer", meta = (AllowedClasses = "/Script/Engine.MaterialInterface"))
	FSoftObjectPath DefaultRibbonRendererMaterial;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
