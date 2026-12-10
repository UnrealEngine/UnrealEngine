// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class FLightmassExporter;
class FLandscapeStaticLightingMesh;
class FLandscapeStaticLightingTextureMapping;
class FLandscapeStaticLightingGlobalVolumeMapping;
class ULandscapeComponent;

// Landscape static-lighting (Lightmass) export. Implemented in UnrealEd (next to FLightmassExporter) and
// registered at editor startup; runtime Landscape calls it via Get() without depending on UnrealEd.
class ILandscapeStaticLightingProvider
{
public:
	virtual ~ILandscapeStaticLightingProvider() = default;

	virtual void ExportMeshInstance(const FLandscapeStaticLightingMesh* Mesh, ULandscapeComponent* LandscapeComponent, FLightmassExporter* Exporter) const = 0;
	virtual void ExportMapping(FLandscapeStaticLightingTextureMapping* Mapping, FLightmassExporter* Exporter) const = 0;
	virtual void ExportGlobalVolumeMapping(FLandscapeStaticLightingGlobalVolumeMapping* Mapping, FLightmassExporter* Exporter) const = 0;

	static LANDSCAPE_API void Set(ILandscapeStaticLightingProvider* InProvider);
	static LANDSCAPE_API ILandscapeStaticLightingProvider* Get();
};
