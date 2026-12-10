// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InstancedSkinnedMeshSceneProxyDesc.h"
#include "InstanceDataSceneProxy.h"
#include "NaniteSceneProxy.h"
#include "SkeletalMeshSceneProxy.h"

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
#include "PhysicsEngine/AggregateGeom.h"
#include "Engine/EngineTypes.h"      // ECollisionTraceFlag
#include "Engine/CollisionProfile.h" // FCollisionResponseContainer
#endif

struct FInstancedSkinnedMeshData
{
	FInstancedSkinnedMeshData(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc);

	bool GetInstanceDrawDistanceMinMax(FVector2f& OutCullRange) const;

	void SetInstanceCullDistance_RenderThread(float StartCullDistance, float EndCullDistance);

	FInstanceDataUpdateTaskInfo *GetInstanceDataUpdateTaskInfo() const
	{
		return InstanceDataSceneProxy ? InstanceDataSceneProxy->GetUpdateTaskInfo() : nullptr;
	}

	TSharedPtr<FInstanceDataSceneProxy, ESPMode::ThreadSafe> InstanceDataSceneProxy;
	float AnimationMinScreenSize = 0.0f;
	uint32 InstanceMinDrawDistance = 0;
	uint32 InstanceStartCullDistance = 0;
	uint32 InstanceEndCullDistance = 0;

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	TSharedPtr<const FKAggregateGeom, ESPMode::ThreadSafe> DebugDrawCollisionGeometry;
	ECollisionTraceFlag CollisionTraceFlag = CTF_UseDefault;
	FCollisionResponseContainer CollisionResponseToChannels;
#endif
};

class FNaniteInstancedSkinnedMeshSceneProxy : public Nanite::FSkinnedSceneProxy
{
public:
	using Super = Nanite::FSkinnedSceneProxy;

	FNaniteInstancedSkinnedMeshSceneProxy(const Nanite::FMaterialAudit& MaterialAudit, UInstancedSkinnedMeshComponent* InComponent, FSkeletalMeshRenderData* InRenderData)
		: FNaniteInstancedSkinnedMeshSceneProxy(MaterialAudit, FInstancedSkinnedMeshSceneProxyDesc(InComponent), InRenderData)
	{}

	FNaniteInstancedSkinnedMeshSceneProxy(const Nanite::FMaterialAudit& MaterialAudit, const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InRenderData);

#if RHI_RAYTRACING
	virtual ERayTracingPrimitiveFlags GetRayTracingPrimitiveFlags() override
	{
		static const auto RayTracingInstancedSkeletalMeshesCVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.InstancedSkeletalMeshes"));

		if (RayTracingInstancedSkeletalMeshesCVar && RayTracingInstancedSkeletalMeshesCVar->GetValueOnRenderThread() <= 0)
		{
			return ERayTracingPrimitiveFlags::Exclude;
		}

		return Super::GetRayTracingPrimitiveFlags();
	}
#endif

	virtual bool GetInstanceDrawDistanceMinMax(FVector2f& OutCullRange) const override
	{
		return Data.GetInstanceDrawDistanceMinMax(OutCullRange);
	}

	virtual void SetInstanceCullDistance_RenderThread(float StartCullDistance, float EndCullDistance) override
	{
		Data.SetInstanceCullDistance_RenderThread(StartCullDistance, EndCullDistance);
	}

	virtual FInstanceDataUpdateTaskInfo *GetInstanceDataUpdateTaskInfo() const override
	{
		return Data.GetInstanceDataUpdateTaskInfo();
	}

	// FPrimitiveSceneProxy interface.
	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	virtual float GetAnimationMinScreenSize() const  override
	{
		return Data.AnimationMinScreenSize;
	}

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
#endif

private:
	FInstancedSkinnedMeshData Data;
};

class FInstancedSkinnedMeshSceneProxy : public FSkeletalMeshSceneProxy
{
public:
	using Super = FSkeletalMeshSceneProxy;
	
	FInstancedSkinnedMeshSceneProxy(const FInstancedSkinnedMeshSceneProxyDesc& InMeshDesc, FSkeletalMeshRenderData* InRenderData);

#if RHI_RAYTRACING
	virtual ERayTracingPrimitiveFlags GetRayTracingPrimitiveFlags() override
	{
		static const auto RayTracingInstancedSkeletalMeshesCVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.InstancedSkeletalMeshes"));

		if (RayTracingInstancedSkeletalMeshesCVar && RayTracingInstancedSkeletalMeshesCVar->GetValueOnRenderThread() <= 0)
		{
			return ERayTracingPrimitiveFlags::Exclude;
		}

		return Super::GetRayTracingPrimitiveFlags();
	}

	virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override;
#endif

	virtual bool GetInstanceDrawDistanceMinMax(FVector2f& OutCullRange) const override
	{
		return Data.GetInstanceDrawDistanceMinMax(OutCullRange);
	}

	virtual void SetInstanceCullDistance_RenderThread(float StartCullDistance, float EndCullDistance) override
	{
		Data.SetInstanceCullDistance_RenderThread(StartCullDistance, EndCullDistance);
	}

	virtual FInstanceDataUpdateTaskInfo *GetInstanceDataUpdateTaskInfo() const override
	{
		return Data.GetInstanceDataUpdateTaskInfo();
	}

	// FPrimitiveSceneProxy interface.
	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	virtual float GetAnimationMinScreenSize() const  override
	{
		return Data.AnimationMinScreenSize;
	}

	virtual float GetGpuLodInstanceRadius() const override
	{
		// Kept on the box half-diagonal: instances with per-instance animation bounds skip the shared sphere on the GPU (see FBoxCull::ScreenSize),
		// and for shared bounds min(sphere, box half-diagonal) with this value reproduces the box result exactly.
		return (InstanceLODSelection != EInstanceLODSelection::None) ? PreSkinnedLocalBounds.BoxExtent.Length() : 0.0f;
	}

	virtual uint8 GetCurrentFirstLODIdx_RenderThread() const override
	{
		return GetCurrentFirstLODIdx_Internal();
	}

	virtual FDesiredLODLevel GetDesiredLODLevel_RenderThread(const FSceneView* View) const override
	{
		if (InstanceLODSelection != EInstanceLODSelection::None)
		{
			return FDesiredLODLevel::CreateFirst(GetCurrentFirstLODIdx_Internal());
		}
		else
		{
			return Super::GetDesiredLODLevel_RenderThread(View);
		}
	}

#if ENABLE_MESH_COMPONENT_DEBUG_RENDERING
	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
#endif

private:
	FInstancedSkinnedMeshData Data;
};