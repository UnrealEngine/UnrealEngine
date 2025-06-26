// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraAssetBrowserConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraAssetBrowserConfig)

TObjectPtr<UNiagaraAssetBrowserConfig> UNiagaraAssetBrowserConfig::Instance = nullptr;

void UNiagaraAssetBrowserConfig::Initialize()
{
	if(!Instance)
	{
		Instance = NewObject<UNiagaraAssetBrowserConfig>(); 
		Instance->AddToRoot();
	}
}

void UNiagaraAssetBrowserConfig::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	OnPropertyChangedDelegate.Broadcast(PropertyChangedEvent);
	SaveEditorConfig();
}
