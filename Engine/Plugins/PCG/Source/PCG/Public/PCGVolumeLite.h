// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGVolume.h"

#include "PCGVolumeLite.generated.h"

/** A PCG volume using the Lite component for editor-only generation. */
UCLASS(MinimalAPI, BlueprintType, DisplayName = "PCG Volume Lite")
class APCGVolumeLite : public APCGVolume
{
	GENERATED_BODY()

public:
	PCG_API APCGVolumeLite(const FObjectInitializer& ObjectInitializer);
};

