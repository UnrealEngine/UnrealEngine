// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	FVector4f Data4; // xyz light rotation quaternion without W
	FVector4f Data5; // xy packed max and min clip amounts
};

struct FMobileInstancedLightBucketSet
{
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> MediumPoint;
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> FarPoint;
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> MediumSpotCone;
	TArray<FMobileLocalLightInstanceData, SceneRenderingAllocator> FarSpotCone;

	// Number of unclipped instances at the start of each partitioned bucket.
	int32 NumUnclippedMediumPoint = 0;
	int32 NumUnclippedFarPoint = 0;
	int32 NumUnclippedMediumSpotCone = 0;
	int32 NumUnclippedFarSpotCone = 0;

	/** Reorders every bucket so the lights that do not clip come first, and records how many that is. */
	void PartitionClippedLights();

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
	bool bShadowed = false;		// has a projected shadow: stays on the per-light path
};

// Tier for an eligible local light. Non-point/spot, lighting-channel and ortho lights stay Near
// Shadow-casting lights stay on the per-light draw path, Medium quality simplifies their shading there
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

void RenderInstancedLocalLights(FRHICommandList& RHICmdList, const FViewInfo& View, FMobileInstancedLightBuckets& Buckets);

void VisualizeMobileLightShapes(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	const FMobileInstancedLightBuckets& Buckets,
	const TArray<const FLightSceneInfo*, SceneRenderingAllocator>& NearLights);

