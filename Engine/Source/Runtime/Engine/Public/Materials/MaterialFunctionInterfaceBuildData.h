// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialFunctionInterface.h"

#include "MaterialFunctionInterfaceBuildData.generated.h"

class UThumbnailInfo;

#if WITH_EDITORONLY_DATA

/**
 * Editor-only build/thumbnail metadata for UMaterialFunctionInterface.
 */
UPARTIAL(UMaterialFunctionInterface)
struct FMaterialFunctionInterfaceBuildData
{
	GENERATED_BODY()

	/** Information for thumbnail rendering */
	UPROPERTY(VisibleAnywhere, Instanced, Category = Thumbnail)
	TObjectPtr<UThumbnailInfo> ThumbnailInfo;
};

#endif // WITH_EDITORONLY_DATA
