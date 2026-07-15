// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/SoftObjectPtr.h"
#include "Materials/Material.h"
#include "WebBrowserAssetManager.generated.h"

#define UE_API WEBBROWSERWIDGET_API

class UMaterial;
/**
 * 
 */

UCLASS(MinimalAPI)
class UWebBrowserAssetManager : public UObject
{
	GENERATED_UCLASS_BODY()

public:
	UE_DEPRECATED(5.8, "UWebBrowserAssetManager is deprecated. LoadDefaultMaterials is no longer necessary for the GetDefaultMaterial functions in IWebBrowserSingleton.")
	UE_API void LoadDefaultMaterials();

	UE_DEPRECATED(5.8, "UWebBrowserAssetManager is deprecated. Please use the GetDefaultMaterial functions in IWebBrowserSingleton instead.")
	UE_API UMaterial* GetDefaultMaterial(); 
	UE_DEPRECATED(5.8, "UWebBrowserAssetManager is deprecated. Please use the GetDefaultMaterial functions in IWebBrowserSingleton instead.")
	UE_API UMaterial* GetDefaultTranslucentMaterial(); 

protected:
	UPROPERTY()
	TSoftObjectPtr<UMaterial> DefaultMaterial;
	TSoftObjectPtr<UMaterial> DefaultTranslucentMaterial;
};

#undef UE_API
