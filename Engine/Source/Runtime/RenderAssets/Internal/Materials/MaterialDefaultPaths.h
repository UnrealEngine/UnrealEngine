// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MaterialDomain.h"

#define UE_API RENDERASSETS_API

class FConfigFile;

namespace UE::Materials
{

/** The engine ini section that names the default materials. Keys missing here are read from [/Script/Engine.Engine]. */
inline constexpr const TCHAR* DefaultMaterialsConfigSection = TEXT("/Script/RenderAssets.MaterialInterface");

/**
 * The object path of a domain's default material, or empty when there is none. An empty DefaultMaterialName means no
 * defaults at all. Volume, UI and virtual texture use the surface default; decal, light function and post process
 * use their own key and never fall back to surface.
 */
UE_API FString ResolveDefaultMaterialPath(const FConfigFile& EngineConfig, EMaterialDomain Domain);

/** Same, reading GEngineIni. */
UE_API FString ResolveDefaultMaterialPath(EMaterialDomain Domain);

}

#undef UE_API
