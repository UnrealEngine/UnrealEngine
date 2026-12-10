// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UPackage;
class FText;

/**
 * Editor-side package-tools operations callable from the runtime Engine module.
 *
 * ReloadPackages' interaction-mode overload takes the EReloadPackagesInteractionMode enum; the
 * sole caller passes AssumePositive, so a dedicated ReloadPackagesAssumePositive entry point is
 * exposed rather than crossing that enum.
 */
class IEditorPackageToolsProvider
{
public:
	virtual ~IEditorPackageToolsProvider() = default;

	virtual bool UnloadPackages(const TArray<UPackage*>& PackagesToUnload) = 0;
	virtual FString SanitizePackageName(const FString& InPackageName) = 0;

	/** UPackageTools::ReloadPackages(..., EReloadPackagesInteractionMode::AssumePositive). */
	virtual bool ReloadPackagesAssumePositive(const TArray<UPackage*>& PackagesToReload, FText& OutErrorMessage) = 0;
};

extern ENGINE_API IEditorPackageToolsProvider* GEditorPackageToolsProvider;

#endif // WITH_EDITOR
