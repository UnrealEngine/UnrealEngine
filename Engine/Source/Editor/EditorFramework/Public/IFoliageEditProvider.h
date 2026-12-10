// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UFoliageType;

/**
 * Narrow interface that lets editor code use FoliageEdit utilities without taking a hard
 * dependency on the FoliageEdit module (which depends back on UnrealEd, forming a cycle).
 * The FoliageEdit module registers an implementation on startup via SetFoliageEditProvider.
 */
class IFoliageEditProvider
{
public:
	virtual ~IFoliageEditProvider() = default;

	/** Duplicates a foliage type into a new package (asset). Returns the new foliage type, or nullptr. */
	virtual UFoliageType* DuplicateFoliageTypeToNewPackage(const FString& InPackageName, UFoliageType* InFoliageType) = 0;
};

/** Registers (or clears, with nullptr) the active foliage edit provider. Called by the FoliageEdit module. */
EDITORFRAMEWORK_API void SetFoliageEditProvider(IFoliageEditProvider* InProvider);

/** Returns the registered foliage edit provider, or nullptr if the FoliageEdit module is not loaded. */
EDITORFRAMEWORK_API IFoliageEditProvider* GetFoliageEditProvider();
