// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
