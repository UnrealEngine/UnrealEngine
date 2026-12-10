// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENGINE_API

#if WITH_EDITOR

/**
 * Singleton for the material expression settings and permissions
 */
class FMaterialExpressionSettings
{
public:
	/** Gets singleton instance */
	static UE_API FMaterialExpressionSettings* Get();

	/** Delegate to filter class paths from permissions lists */
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnIsClassPathAllowed, const FTopLevelAssetPath& /*InClassPath*/);

	UE_API void RegisterIsClassPathAllowedDelegate(const FName OwnerName, FOnIsClassPathAllowed Delegate);
	UE_API void UnregisterIsClassPathAllowedDelegate(const FName OwnerName);
	bool IsClassPathAllowed(const FTopLevelAssetPath& InClassPath) const;
	bool HasClassPathFiltering() const;

private:
	FMaterialExpressionSettings() = default;
	~FMaterialExpressionSettings() = default;

	/** Delegates called to determine whether a class type is allowed to be processed in the material translator */
	TMap<FName, FOnIsClassPathAllowed> IsClassPathAllowedDelegates;
};

#endif // WITH_EDITOR

/**
 * Returns whether the specified class of material expression is permitted.
 * For instance, custom expressions are not permitted in certain UE editor configurations for client generated materials.
 */
bool IsExpressionClassPermitted(const UClass* const Class);

#undef UE_API
