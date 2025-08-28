// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorConfigBase.h"
#include "NiagaraAssetBrowserConfig.generated.h"

#define UE_API NIAGARAEDITOR_API

USTRUCT()
struct FNiagaraAssetBrowserConfiguration
{
	GENERATED_BODY()
	
	UPROPERTY()
	TArray<FName> MainFilterSelection;

	UPROPERTY()
	bool bShouldDisplayViewport = false;
};

UCLASS(MinimalAPI, EditorConfig="NiagaraAssetBrowser")
class UNiagaraAssetBrowserConfig : public UEditorConfigBase
{
	GENERATED_BODY()
public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPropertyChanged, const FPropertyChangedEvent&);
	
	static UE_API void Initialize();
	static UNiagaraAssetBrowserConfig* Get() { return Instance; }
	FOnPropertyChanged& OnPropertyChanged() { return OnPropertyChangedDelegate; }
	
	UPROPERTY(meta=(EditorConfig))
	TMap<FName, FNiagaraAssetBrowserConfiguration> MainFilterSelection;

	UPROPERTY(meta=(EditorConfig))
    bool bShowHiddenAssets = false;
    	
	UPROPERTY(meta=(EditorConfig))
	bool bShowDeprecatedAssets = false;

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;	
private:
	static UE_API TObjectPtr<UNiagaraAssetBrowserConfig> Instance;

	FOnPropertyChanged OnPropertyChangedDelegate;
};

#undef UE_API
