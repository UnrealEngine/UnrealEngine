// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"

class FOpenXRAssetDirectory
{
public:
#if WITH_EDITORONLY_DATA
	OPENXRHMD_API static void LoadForCook();
	OPENXRHMD_API static void ReleaseAll();
#endif

};
