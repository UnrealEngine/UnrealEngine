// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "NiagaraAIAssistantToolsCommon.h"
#include "NiagaraAIAssistantTools_Info.h"

#include "NiagaraAIAssistantToolsSettings.generated.h"

UCLASS(config = NiagaraAIAssistantTools, defaultconfig, meta=(DisplayName="Niagara AI Assistant Tools"), MinimalAPI)
class UNiagaraAIAssistantToolsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	// Begin UDeveloperSettings Interface
	virtual FName GetCategoryName() const override;
	virtual FText GetSectionText() const override;
	// END UDeveloperSettings Interface

	/** Information given to the AI about where it should look for assets when working with Niagara. */
	UPROPERTY(config, EditAnywhere, Category="Niagara Assistant")
	TArray<FNiagaraAIAssistantAssetDiscoveryGroup> AssetDiscoveryGroups;
};
