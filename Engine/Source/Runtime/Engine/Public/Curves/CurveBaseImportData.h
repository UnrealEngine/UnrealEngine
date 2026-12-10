// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Curves/CurveBase.h"

#include "CurveBaseImportData.generated.h"

#define UE_API ENGINE_API

#if WITH_EDITORONLY_DATA

/** Engine part of UCurveBase: where the curve was imported from. */
UPARTIAL(UCurveBase)
struct FCurveBaseImportData
{
	GENERATED_BODY()

	UE_API void PostInitProperties();
	UE_API void PostLoad();

	UPROPERTY(VisibleAnywhere, Instanced, Category=ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;

	/** The filename imported to create this object. Relative to this object's package, BaseDir() or absolute */
	UPROPERTY()
	FString ImportPath_DEPRECATED;
};

#endif // WITH_EDITORONLY_DATA

#undef UE_API
