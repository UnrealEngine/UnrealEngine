// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	FVolumetricCloudSceneProxy implementation.
=============================================================================*/

#include "VolumetricCloudProxy.h"
#include "Components/VolumetricCloudComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxyDependencies.h"



FVolumetricCloudSceneProxy::FVolumetricCloudSceneProxy(const UVolumetricCloudComponent* InComponent)
	: LayerBottomAltitudeKm(InComponent->LayerBottomAltitude)
	, LayerHeightKm(InComponent->LayerHeight)
	, TracingStartMaxDistance(InComponent->TracingStartMaxDistance)
	, TracingStartDistanceFromCamera(InComponent->TracingStartDistanceFromCamera)
	, TracingMaxDistanceMode(uint8(InComponent->TracingMaxDistanceMode))
	, TracingMaxDistance(InComponent->TracingMaxDistance)
	, PlanetRadiusKm(InComponent->PlanetRadius)
	, GroundAlbedo(InComponent->GroundAlbedo)
	, bUsePerSampleAtmosphericLightTransmittance(InComponent->bUsePerSampleAtmosphericLightTransmittance)
	, bHoldout(InComponent->bHoldout)
	, bRenderInMainPass(InComponent->bRenderInMainPass)
	, bVisibleInRealTimeSkyCaptures(InComponent->bVisibleInRealTimeSkyCaptures)
	, SkyLightCloudBottomOcclusion(InComponent->SkyLightCloudBottomOcclusion)
	, ViewSampleCountScale(InComponent->ViewSampleCountScale)
	, ReflectionViewSampleCountScale(InComponent->ReflectionViewSampleCountScaleValue)
	, ShadowViewSampleCountScale(InComponent->ShadowViewSampleCountScale)
	, ShadowReflectionViewSampleCountScale(InComponent->ShadowReflectionViewSampleCountScaleValue)
	, ShadowTracingDistance(InComponent->ShadowTracingDistance)
	, StopTracingTransmittanceThreshold(InComponent->StopTracingTransmittanceThreshold)
	, AerialPespectiveMieScatteringStartDistance(InComponent->AerialPespectiveMieScatteringStartDistance) 
	, AerialPespectiveMieScatteringFadeDistance(InComponent->AerialPespectiveMieScatteringFadeDistance) 
	, AerialPespectiveRayleighScatteringStartDistance(InComponent->AerialPespectiveRayleighScatteringStartDistance)
	, AerialPespectiveRayleighScatteringFadeDistance(InComponent->AerialPespectiveRayleighScatteringFadeDistance)
{
	if (UMaterialInterface* CloudVolumeMaterial = InComponent->GetMaterial())
	{
		// Force materialize material interface render proxies to be fetched for the renderer.
		UE::MaterialInstance::FScopedRenderProxyDependent ForceMaterialize(UE::MaterialInstance::ForceMaterializeRenderProxies);
		CloudVolumeMaterialRenderProxy = CloudVolumeMaterial->GetRenderProxy();
	}
}

FVolumetricCloudSceneProxy::~FVolumetricCloudSceneProxy()
{
}


