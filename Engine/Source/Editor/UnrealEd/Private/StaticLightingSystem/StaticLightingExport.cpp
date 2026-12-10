// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	StaticLightingExport.cpp: Static lighting export implementations.
=============================================================================*/

#include "CoreMinimal.h"

#include "ILandscapeStaticLightingProvider.h"
#include "LandscapeLight.h"
#include "LandscapeComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Lightmass/Lightmass.h"

// UnrealEd-side implementation of the Landscape-owned static-lighting export interface.
// FLightmassExporter lives natively in UnrealEd (Lightmass/Lightmass.h) and grants this class
// friend access to its private AddMaterial/AddLight members (see Lightmass.h).
class FLandscapeStaticLightingProvider final : public ILandscapeStaticLightingProvider
{
public:
	virtual void ExportMeshInstance(const FLandscapeStaticLightingMesh* Mesh, ULandscapeComponent* LandscapeComponent, FLightmassExporter* Exporter) const override
	{
		Exporter->LandscapeLightingMeshes.AddUnique(Mesh);

		if (LandscapeComponent)
		{
			UMaterialInstance* MaterialInstance = LandscapeComponent->GetMaterialInstance(0, false);
			if (MaterialInstance)
			{
				Exporter->AddMaterial(MaterialInstance, Mesh);
			}
		}

		for (int32 LightIdx = 0; LightIdx < Mesh->RelevantLights.Num(); LightIdx++)
		{
			ULightComponent* Light = Mesh->RelevantLights[LightIdx];
			if (Light)
			{
				Exporter->AddLight(Light);
			}
		}
	}

	virtual void ExportMapping(FLandscapeStaticLightingTextureMapping* Mapping, FLightmassExporter* Exporter) const override
	{
		Exporter->LandscapeTextureMappings.AddUnique(Mapping);
	}

	virtual void ExportGlobalVolumeMapping(FLandscapeStaticLightingGlobalVolumeMapping* Mapping, FLightmassExporter* Exporter) const override
	{
		Exporter->LandscapeVolumeMappings.AddUnique(Mapping);
	}
};

static FLandscapeStaticLightingProvider GLandscapeStaticLightingProviderImpl;

// Registered explicitly from RegisterUnrealEdEditorProviders() rather than via a file-scope static:
// this translation unit has no other externally-referenced symbol to anchor it against linker
// dead-stripping, which would otherwise leave the provider unregistered.
void RegisterLandscapeStaticLightingProvider()
{
	ILandscapeStaticLightingProvider::Set(&GLandscapeStaticLightingProviderImpl);
}

void UnregisterLandscapeStaticLightingProvider()
{
	ILandscapeStaticLightingProvider::Set(nullptr);
}
