// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	StaticLightingExport.cpp: Static lighting export implementations.
=============================================================================*/

#include "CoreMinimal.h"
#include "Lightmass/LightmappedSurfaceCollection.h"

#include "StaticMeshLight.h"
#include "Components/LightComponent.h"
#include "ModelLight.h"
#include "StaticMeshResources.h"
#include "Engine/StaticMesh.h"

#include "LandscapeLight.h"
#include "LandscapeComponent.h"

#include "Lightmass/Lightmass.h"

#include "Materials/MaterialInstanceConstant.h"


// Doxygen cannot parse these definitions correctly since the declaration is in a header from a different module
#if !UE_BUILD_DOCS
//
//	Landscape
//
/** 
* Export static lighting mesh instance data to an exporter 
* @param Exporter - export interface to process static lighting data
**/
void FLandscapeStaticLightingMesh::ExportMeshInstance(class FLightmassExporter* Exporter) const
{
	Exporter->LandscapeLightingMeshes.AddUnique(this);

	if (LandscapeComponent)
	{
		UMaterialInstance* MaterialInstance = LandscapeComponent->GetMaterialInstance(0, false);

		if (MaterialInstance)
		{
			Exporter->AddMaterial(MaterialInstance, this);
		}
	}

	for( int32 LightIdx=0; LightIdx < RelevantLights.Num(); LightIdx++ )
	{
		ULightComponent* Light = RelevantLights[LightIdx];
		if( Light )
		{
			Exporter->AddLight(Light);
		}
	}
}

/** 
* Export static lighting mapping instance data to an exporter 
* @param Exporter - export interface to process static lighting data
**/
void FLandscapeStaticLightingTextureMapping::ExportMapping(class FLightmassExporter* Exporter)
{
	Exporter->LandscapeTextureMappings.AddUnique(this);
}

/** 
* Export static lighting mapping instance data to an exporter 
* @param Exporter - export interface to process static lighting data
**/
void FLandscapeStaticLightingGlobalVolumeMapping::ExportMapping(class FLightmassExporter* Exporter)
{
	Exporter->LandscapeVolumeMappings.AddUnique(this);
}


#endif
