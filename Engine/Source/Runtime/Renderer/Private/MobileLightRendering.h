// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"

class FViewInfo;
class FLightSceneInfo;
class FRHICommandList;
struct FSortedLightSceneInfo;
struct FSortedLightSetSceneInfo;
class FLightShaderParameters;

enum class EMobileLocalLightTier : uint8
{
	Near,
	Medium,
	Far,
};

struct FMobileLocalLightInstanceData
{
	FVector4f Data0; // xyz TranslatedWorldPosition, w InvRadius
	FVector4f Data1; // xyz Color, w FalloffExponent
	FVector4f Data2; // xyz Direction, w SpecularScale
	FVector4f Data3; // xy SpotAngles, z DiffuseScale, w VolumeRadiusScale
};

// Spot instances: transform rows are a UNIT orientation basis + apex. VS generates the cone from the light radius + outer angle and places it with this basis
struct FMobileLocalLightConeInstanceData
{
	FVector4f Transform0; // row 0 (world X): xyz basis, w apex
	FVector4f Transform1; // row 1 (world Y)
	FVector4f Transform2; // row 2 (world Z)
	FMobileLocalLightInstanceData Light;
};

struct FMobileInstancedLightBuckets
{
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> MediumPoint;
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> FarPoint;
	TArray<FMobileLocalLightConeInstanceData, SceneRenderingAllocator> MediumSpotCone;
	TArray<FMobileLocalLightConeInstanceData, SceneRenderingAllocator> FarSpotCone;

	bool IsEmpty() const
	{
		return MediumPoint.Num() == 0
			&& FarPoint.Num() == 0
			&& MediumSpotCone.Num() == 0
			&& FarSpotCone.Num() == 0;
	}
};

bool IsMobileScalableLocalLightsEnabled();
bool IsMobileVisualizeLightShapeEnabled();

struct FMobileLocalLightClassification
{
	EMobileLocalLightTier Tier = EMobileLocalLightTier::Near;
	float SpecularScale = 1.0f; // tier-transition specular weight: 1 in near/medium, ramps to 0 into the specular-less far tier
};

// Tier for an eligible local light. Rect/IES/light channels/ortho stay Near
FMobileLocalLightClassification ClassifyMobileLocalLight(const FViewInfo& View, const FSortedLightSceneInfo& SortedLight);

// Simple (particle) point lights never go Near
FMobileLocalLightClassification ClassifyMobileSimpleLight(const FViewInfo& View, const FVector& BoundsCenter, float BoundsRadius);

// Returns false if the light must fall back to the Near tier
bool AddMobileLocalLightInstance(
	EMobileLocalLightTier Tier,
	const FLightSceneInfo& LightSceneInfo,
	const FLightShaderParameters& LightParameters,
	bool bAllowCapsuleLights,
	float SpecularFade,
	float ViewPreExposure,
	FMobileInstancedLightBuckets& Buckets);

void AddMobileSimpleLightInstance(
	EMobileLocalLightTier Tier,
	const FLightShaderParameters& LightParameters,
	float SpecularFade,
	float ViewPreExposure,
	FMobileInstancedLightBuckets& Buckets);

void RenderInstancedLocalLights(FRHICommandList& RHICmdList, const FViewInfo& View, const FMobileInstancedLightBuckets& Buckets);

void VisualizeMobileLightShapes(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	const FMobileInstancedLightBuckets& Buckets,
	const TArray<const FLightSceneInfo*, SceneRenderingAllocator>& NearLights);

