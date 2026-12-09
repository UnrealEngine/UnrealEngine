// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "CascadeConvInspectModuleCommandlet.generated.h"

/**
 * Dumps the Module-namespace inputs (name + type), static switches and enum values for one or more Niagara script
 * assets (modules or dynamic inputs). Lets us discover exactly what a module accepts instead of guessing.
 *
 * Usage:
 *   UnrealEditor-Cmd <project> -run=CascadeConvInspectModule -Assets=/Niagara/Modules/Collision/Collision.Collision
 *   (comma- or '+'-separated asset paths; omit -Assets to dump the default converter module/DI set)
 */
UCLASS()
class UCascadeConvInspectModuleCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
