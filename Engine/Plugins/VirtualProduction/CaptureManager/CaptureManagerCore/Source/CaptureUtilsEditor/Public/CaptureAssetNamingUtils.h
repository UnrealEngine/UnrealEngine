// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

namespace UE::CaptureManager
{

/**
 * Checks whether an asset name passes the project's registered IAssetTools naming rules
 * (e.g. UEFN requires Verse identifiers). Must be called on the game thread.
 */
CAPTUREUTILSEDITOR_API bool IsAllowedProjectAssetName(const FString& InAssetName, FText* OutErrorMessage = nullptr);

/**
 * Checks whether every folder segment after the mount point in a long package path passes the
 * project's registered IAssetTools naming rules. The mount point itself (e.g. a UEFN project GUID)
 * is skipped, matching UValkyrieValidator_AssetName. Must be called on the game thread.
 */
CAPTUREUTILSEDITOR_API bool IsAllowedProjectPackagePath(const FString& InPackagePath, FString* OutInvalidSegment = nullptr, FText* OutErrorMessage = nullptr);

/**
 * Sanitizes an asset name against both Unreal's invalid object-name characters and the project's
 * registered IAssetTools naming rules (only running IAssetTools::SanitizeName when disallowed so
 * already-valid names keep their formatting). Must be called on the game thread.
 */
CAPTUREUTILSEDITOR_API void SanitizeAssetNameForProject(FString& InOutName, FString::ElementType InReplaceWith = TEXT('_'));

/**
 * Sanitizes a long package path against Unreal's invalid package-path characters and sanitizes each
 * folder segment after the mount point against the project's registered IAssetTools naming rules.
 * The mount point itself (e.g. a UEFN project GUID) is preserved. Must be called on the game thread.
 */
CAPTUREUTILSEDITOR_API void SanitizePackagePathForProject(FString& InOutPath, FString::ElementType InReplaceWith = TEXT('_'));

} // namespace UE::CaptureManager
