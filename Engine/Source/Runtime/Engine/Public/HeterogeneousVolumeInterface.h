// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "Stats/Stats.h"
#include "CoreMinimal.h"
#include "SceneManagement.h"
#include "PrimitiveSceneProxy.h"

class IHeterogeneousVolumeInterface
{
public:
	virtual ~IHeterogeneousVolumeInterface() = default;
	virtual const FPrimitiveSceneProxy* GetPrimitiveSceneProxy() const = 0;
	
	// Local-Space
	virtual const FBoxSphereBounds& GetBounds() const = 0;
	virtual const FBoxSphereBounds& GetLocalBounds() const = 0;
	virtual const FMatrix& GetLocalToWorld() const = 0;

	// Instance-Space
	virtual const FMatrix& GetInstanceToLocal() const = 0;
	virtual const FMatrix GetInstanceToWorld() const = 0;
	virtual FBoxSphereBounds GetInstanceBounds() const = 0;

	// Volume
	virtual FIntVector GetVoxelResolution() const = 0;
	virtual float GetMinimumVoxelSize() const = 0;
	virtual bool IsPivotAtCentroid() const = 0;

	// Lighting
	virtual float GetStepFactor() const = 0;
	virtual float GetShadowStepFactor() const = 0;
	virtual float GetShadowBiasFactor() const = 0;
	virtual float GetLightingDownsampleFactor() const = 0;
	virtual float GetMipBias() const = 0;

	// Rendering
	virtual bool IsHoldout() const = 0;
	virtual int32 GetSortPriority() const = 0;

	// Debug
	virtual FString GetReadableName() const = 0;
};

class FPrimitiveSceneProxy;

class FHeterogeneousVolumeData : public IHeterogeneousVolumeInterface, FOneFrameResource
{
public:
	explicit FHeterogeneousVolumeData(const FPrimitiveSceneProxy* SceneProxy)
		: PrimitiveSceneProxy(SceneProxy)
		, InstanceToLocal(FMatrix::Identity)
		, VoxelResolution(FIntVector::ZeroValue)
		, MinimumVoxelSize(0.1f)
		, StepFactor(1.0f)
		, ShadowStepFactor(8.0f)
		, ShadowBiasFactor(0.0f)
		, LightingDownsampleFactor(1.0f)
		, MipBias(0.0f)
		, bPivotAtCentroid(false)
		, bHoldout(false)
		, SortPriority(0)
	{}

	FHeterogeneousVolumeData(const FPrimitiveSceneProxy* SceneProxy, FString Name)
		: PrimitiveSceneProxy(SceneProxy)
		, InstanceToLocal(FMatrix::Identity)
		, VoxelResolution(FIntVector::ZeroValue)
		, MinimumVoxelSize(0.1f)
		, StepFactor(1.0f)
		, ShadowStepFactor(8.0f)
		, ShadowBiasFactor(0.0f)
		, LightingDownsampleFactor(1.0f)
		, MipBias(0.0f)
		, bPivotAtCentroid(false)
		, bHoldout(false)
		, SortPriority(0)
#if ACTOR_HAS_LABELS
		, ReadableName(Name)
#endif // ACTOR_HAS_LABELS
	{}
	virtual ~FHeterogeneousVolumeData() = default;

	void SetInstanceBounds(const FMatrix& InInstanceToLocal, const FBoxSphereBounds& InInstanceBounds)
	{
		InstanceToLocal = InInstanceToLocal;
		InstanceBounds = InInstanceBounds;
		InstanceLocalBounds = InInstanceBounds.TransformBy(InInstanceToLocal);
		InstanceWorldBounds = InstanceLocalBounds.TransformBy(PrimitiveSceneProxy->GetLocalToWorld());
		bHasInstanceBounds = true;
	}

	virtual const FPrimitiveSceneProxy* GetPrimitiveSceneProxy() const override { return PrimitiveSceneProxy; }

	// Local-space
	virtual const FBoxSphereBounds& GetBounds() const override { return bHasInstanceBounds ? InstanceWorldBounds : PrimitiveSceneProxy->GetBounds(); }
	virtual const FBoxSphereBounds& GetLocalBounds() const override { return bHasInstanceBounds ? InstanceLocalBounds : PrimitiveSceneProxy->GetLocalBounds(); }
	virtual const FMatrix& GetLocalToWorld() const override { return PrimitiveSceneProxy->GetLocalToWorld(); }
	virtual const FMatrix& GetInstanceToLocal() const override { return InstanceToLocal; }
	virtual const FMatrix GetInstanceToWorld() const override { return InstanceToLocal * PrimitiveSceneProxy->GetLocalToWorld(); }
	virtual FBoxSphereBounds GetInstanceBounds() const override { return bHasInstanceBounds ? InstanceBounds : GetLocalBounds().TransformBy(InstanceToLocal.Inverse()); }

	// Volume
	virtual FIntVector GetVoxelResolution() const override { return VoxelResolution; }
	virtual float GetMinimumVoxelSize() const override { return MinimumVoxelSize; }
	virtual bool IsPivotAtCentroid() const override { return bPivotAtCentroid; }

	// Lighting
	virtual float GetStepFactor() const override { return StepFactor; }
	virtual float GetShadowStepFactor() const override { return ShadowStepFactor; }
	virtual float GetShadowBiasFactor() const override { return ShadowBiasFactor; }
	virtual float GetLightingDownsampleFactor() const override { return LightingDownsampleFactor; }
	virtual float GetMipBias() const override { return MipBias; }

	// Rendering
	virtual bool IsHoldout() const override { return bHoldout; }
	virtual int32 GetSortPriority() const override { return SortPriority; }

	const FPrimitiveSceneProxy* PrimitiveSceneProxy;
	FMatrix InstanceToLocal;
	FBoxSphereBounds InstanceBounds = FBoxSphereBounds(ForceInit);
	FBoxSphereBounds InstanceLocalBounds = FBoxSphereBounds(ForceInit);
	FBoxSphereBounds InstanceWorldBounds = FBoxSphereBounds(ForceInit);
	bool bHasInstanceBounds = false;
	FIntVector VoxelResolution;
	float MinimumVoxelSize;
	float StepFactor;
	float ShadowStepFactor;
	float ShadowBiasFactor;
	float LightingDownsampleFactor;
	float MipBias;
	bool bPivotAtCentroid;
	bool bHoldout;
	int32 SortPriority;

#if ACTOR_HAS_LABELS
	FString ReadableName;
	virtual FString GetReadableName() const override { return ReadableName; }
#else
	virtual FString GetReadableName() const override { return PrimitiveSceneProxy->GetResourceName().ToString(); }
#endif // ACTOR_HAS_LABELS
};

DECLARE_STATS_GROUP(TEXT("Heterogeneous Volumes RT"), STATGROUP_HeterogeneousVolumesRT, STATCAT_HeterogeneousVolumes);
DECLARE_STATS_GROUP(TEXT("Heterogeneous Volumes GT"), STATGROUP_HeterogeneousVolumesGT, STATCAT_HeterogeneousVolumes);
