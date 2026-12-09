// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#include "UObject/SoftObjectPath.h"

struct FManagedArrayCollection;
struct FPVLODData;

struct FPVFoliageGenerator
{
	static FString MakeMeshPackageName(const FString& InNodePath, const FString& InExecutionSourcePath, int32 InEntryIndex);

	static FSoftObjectPath GenerateMesh(const FManagedArrayCollection& InCollection, const TArray<FPVLODData>& InLODs, const FString& InPackageName);
};

#endif // WITH_EDITOR
