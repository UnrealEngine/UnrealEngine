// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

/**
 * Closes all asset editors (except for objects in a world) for its lifetime and reopens them when destroyed. Meant for reloading many
 * packages at once (eg, a source control sync), as UAssetEditorSubsystem::HandlePackageReloaded otherwise closes, garbage collects and
 * reopens editors for every package.
 */
class FAssetEditorReloadScoped
{
public:
	UNREALED_API FAssetEditorReloadScoped();
	UNREALED_API ~FAssetEditorReloadScoped();

private:
	TArray<FSoftObjectPath> AssetsToReopen;
};
