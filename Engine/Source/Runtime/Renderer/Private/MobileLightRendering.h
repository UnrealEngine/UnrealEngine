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

struct FMobileInstancedLightBucketSet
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

// The two sets are drawn with different pipeline state, camera-relative draw mode
struct FMobileInstancedLightBuckets
{
	FMobileInstancedLightBucketSet Outside;
	FMobileInstancedLightBucketSet Inside;

	bool IsEmpty() const
	{
		return Outside.IsEmpty() && Inside.IsEmpty();
	}
};

bool IsMobileScalableLocalLightsEnabled();
bool IsMobileVisualizeLightShapeEnabled();

struct FMobileLocalLightClassification
{
	EMobileLocalLightTier Tier = EMobileLocalLightTier::Near;
	// Weight for the features the next cheaper tier lacks, ramping to 0 as the light approaches it.
	float FeatureFade = 1.0f;
	bool bCameraInside = false; // camera is inside the light volume: use the depth-always inside draw
};

// Tier for an eligible local light. Non-point/spot, lighting-channel, ortho and shadow-casting lights stay Near.
FMobileLocalLightClassification ClassifyMobileLocalLight(const FViewInfo& View, const FSortedLightSceneInfo& SortedLight);

// Simple (particle) point lights never go Near
FMobileLocalLightClassification ClassifyMobileSimpleLight(const FViewInfo& View, const FVector& BoundsCenter, float BoundsRadius);

void AddMobileLocalLightInstance(
	EMobileLocalLightTier Tier,
	const FLightSceneInfo& LightSceneInfo,
	const FLightShaderParameters& LightParameters,
	float FeatureFade,
	float ViewPreExposure,
	bool bCameraInside,
	FMobileInstancedLightBuckets& Buckets);

void AddMobileSimpleLightInstance(
	EMobileLocalLightTier Tier,
	const FLightShaderParameters& LightParameters,
	float FeatureFade,
	float ViewPreExposure,
	FMobileInstancedLightBuckets& Buckets);

void RenderInstancedLocalLights(FRHICommandList& RHICmdList, const FViewInfo& View, const FMobileInstancedLightBuckets& Buckets);

void VisualizeMobileLightShapes(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	const FMobileInstancedLightBuckets& Buckets,
	const TArray<const FLightSceneInfo*, SceneRenderingAllocator>& NearLights);

