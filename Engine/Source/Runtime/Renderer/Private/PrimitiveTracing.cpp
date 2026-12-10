// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrimitiveTracing.h"

#if UE_RENDER_TRACING_ENABLED

#include "Trace/Trace.inl"
#include "Components/ComponentInterfaces.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshPassProcessor.h"
#include "Nanite/NaniteShared.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrivate.h"
#include "StaticMeshBatch.h"

RENDER_TRACE_EVENT_BEGIN(PrimitiveAddedToScene)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint64, SceneProxyID)
	UE_TRACE_EVENT_FIELD(uint64, SceneID)
	UE_TRACE_EVENT_FIELD(uint32, PrimitiveComponentId)
	UE_TRACE_EVENT_FIELD(uint32, OwnerNameID)
	UE_TRACE_EVENT_FIELD(uint32, ResourceNameID)
	UE_TRACE_EVENT_FIELD(bool, bIsNanite)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(PrimitiveRemovedFromScene)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint64, SceneProxyID)
	UE_TRACE_EVENT_FIELD(uint32, PrimitiveComponentId)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(NaniteShadingBinRegistered)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, BinId)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint32, RefCount)
	UE_TRACE_EVENT_FIELD(uint16, BinIndex)
	UE_TRACE_EVENT_FIELD(uint8, MeshPass)
	UE_TRACE_EVENT_FIELD(uint8, MaterialSectionIndex)
	UE_TRACE_EVENT_FIELD(uint8, PipelineKind)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(NaniteShadingBinUnregistered)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, BinId)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint32, RefCount)
	UE_TRACE_EVENT_FIELD(uint16, BinIndex)
	UE_TRACE_EVENT_FIELD(uint8, MeshPass)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MeshDrawCommandsCached)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint32, NumStaticMeshes)
	UE_TRACE_EVENT_FIELD(uint32, NumCommands)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MeshDrawCommandsMaterial)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MeshDrawCommandsRemoved)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint32, NumCommands)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateStaticMeshComponentSelected)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentInterfaceID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentObjectID)
	UE_TRACE_EVENT_FIELD(uint64, SceneProxyID)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(uint32, PrimitiveComponentId)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateStaticMeshComponentMaterial)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentInterfaceID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialInterfaceID)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateStaticMeshesQueued)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint32, NumPrimitives)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(NaniteStaleBinScan)
	UE_TRACE_EVENT_FIELD(uint64, ScanID)
	UE_TRACE_EVENT_FIELD(uint32, ReleasedSerialNumber)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(NaniteStaleShadingBin)
	UE_TRACE_EVENT_FIELD(uint64, ScanID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(uint64, CurrentUniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, BinId)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint32, RefCount)
	UE_TRACE_EVENT_FIELD(uint16, BinIndex)
	UE_TRACE_EVENT_FIELD(uint8, MeshPass)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(NaniteStaleBinPrimitiveMarked)
	UE_TRACE_EVENT_FIELD(uint64, ScanID)
	UE_TRACE_EVENT_FIELD(uint64, PrimitiveSceneInfoID)
	UE_TRACE_EVENT_FIELD(int32, BinId)
	UE_TRACE_EVENT_FIELD(uint8, MeshPass)
UE_TRACE_EVENT_END()

namespace RenderTracing
{

struct FTracedShadingEntry
{
	uint64 MaterialRenderProxyID = 0;
	uint64 UniformBufferID = 0;
	int32 SerialNumber = -1;
	uint32 RefCount = 0;
};

static FTracedShadingEntry GetTracedShadingEntry(const FNaniteShadingEntry& ShadingEntry)
{
	FTracedShadingEntry TracedEntry;
	TracedEntry.RefCount = ShadingEntry.ReferenceCount;

	if (const FNaniteShadingPipeline* ShadingPipeline = ShadingEntry.ShadingPipeline.Get())
	{
		TracedEntry.MaterialRenderProxyID = ToTraceID(ShadingPipeline->MaterialProxy);
		TracedEntry.UniformBufferID = ToTraceID(ShadingPipeline->MaterialUB);
		TracedEntry.SerialNumber = ShadingPipeline->MaterialUBSerialNumber;
	}

	return TracedEntry;
}

// Reads the registered pipeline rather than the one passed to Register(), since that's what gets dispatched.
static FTracedShadingEntry GetTracedShadingEntry(const FNaniteShadingPipelines& ShadingPipelines, const FNaniteShadingBin& ShadingBin)
{
	return GetTracedShadingEntry(ShadingPipelines.GetShadingPipelineMap().GetByElementId(FNaniteShadingPipelines::FShadingId(ShadingBin.BinId)).Value);
}

void PrimitivesAddedToScene(const FScene& Scene, TConstArrayView<FPrimitiveSceneInfo*> SceneInfos)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	for (const FPrimitiveSceneInfo* SceneInfo : SceneInfos)
	{
		const FPrimitiveSceneProxy* SceneProxy = SceneInfo->Proxy;
		const uint32 OwnerNameID = InternName(SceneProxy->GetOwnerName());
		const uint32 ResourceNameID = InternName(SceneProxy->GetResourceName());

		RENDER_TRACE_LOG(PrimitiveAddedToScene)
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, PrimitiveSceneInfoID, ToTraceID(SceneInfo))
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, SceneProxyID, ToTraceID(SceneProxy))
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, SceneID, ToTraceID(&Scene))
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, PrimitiveComponentId, SceneProxy->GetPrimitiveComponentId().PrimIDValue)
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, OwnerNameID, OwnerNameID)
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, ResourceNameID, ResourceNameID)
			<< RENDER_TRACE_VALUE(PrimitiveAddedToScene, bIsNanite, SceneProxy->IsNaniteMesh());
	}
}

void PrimitivesRemovedFromScene(TConstArrayView<FPrimitiveSceneInfo*> SceneInfos)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	for (const FPrimitiveSceneInfo* SceneInfo : SceneInfos)
	{
		const FPrimitiveSceneProxy* SceneProxy = SceneInfo->Proxy;

		RENDER_TRACE_LOG(PrimitiveRemovedFromScene)
			<< RENDER_TRACE_VALUE(PrimitiveRemovedFromScene, PrimitiveSceneInfoID, ToTraceID(SceneInfo))
			<< RENDER_TRACE_VALUE(PrimitiveRemovedFromScene, SceneProxyID, ToTraceID(SceneProxy))
			<< RENDER_TRACE_VALUE(PrimitiveRemovedFromScene, PrimitiveComponentId, SceneProxy->GetPrimitiveComponentId().PrimIDValue);
	}
}

void NaniteShadingBinRegistered(
	const FPrimitiveSceneInfo& SceneInfo,
	const FNaniteShadingPipelines& ShadingPipelines,
	const FNaniteShadingBin& ShadingBin,
	int32 MeshPass,
	int32 MaterialSectionIndex,
	ENaniteShadingPipelineKind PipelineKind)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const FTracedShadingEntry TracedEntry = GetTracedShadingEntry(ShadingPipelines, ShadingBin);

	RENDER_TRACE_LOG(NaniteShadingBinRegistered)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, PrimitiveSceneInfoID, ToTraceID(&SceneInfo))
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, MaterialRenderProxyID, TracedEntry.MaterialRenderProxyID)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, UniformBufferID, TracedEntry.UniformBufferID)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, BinId, ShadingBin.BinId)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, SerialNumber, TracedEntry.SerialNumber)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, RefCount, TracedEntry.RefCount)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, BinIndex, ShadingBin.BinIndex)
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, MeshPass, static_cast<uint8>(MeshPass))
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, MaterialSectionIndex, static_cast<uint8>(MaterialSectionIndex))
		<< RENDER_TRACE_VALUE(NaniteShadingBinRegistered, PipelineKind, static_cast<uint8>(PipelineKind));
}

void NaniteShadingBinUnregistered(
	const FPrimitiveSceneInfo& SceneInfo,
	const FNaniteShadingPipelines& ShadingPipelines,
	const FNaniteShadingBin& ShadingBin,
	int32 MeshPass)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const FTracedShadingEntry TracedEntry = GetTracedShadingEntry(ShadingPipelines, ShadingBin);

	RENDER_TRACE_LOG(NaniteShadingBinUnregistered)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, PrimitiveSceneInfoID, ToTraceID(&SceneInfo))
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, MaterialRenderProxyID, TracedEntry.MaterialRenderProxyID)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, UniformBufferID, TracedEntry.UniformBufferID)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, BinId, ShadingBin.BinId)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, SerialNumber, TracedEntry.SerialNumber)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, RefCount, TracedEntry.RefCount)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, BinIndex, ShadingBin.BinIndex)
		<< RENDER_TRACE_VALUE(NaniteShadingBinUnregistered, MeshPass, static_cast<uint8>(MeshPass));
}

void MeshDrawCommandsCached(const FScene& Scene, const FPrimitiveSceneInfo& SceneInfo, TConstArrayView<FStaticMeshBatch> Meshes, int32 NumCommands)
{
	if (NumCommands == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const ERHIFeatureLevel::Type FeatureLevel = Scene.GetFeatureLevel();
	const uint64 SceneInfoID = ToTraceID(&SceneInfo);

	RENDER_TRACE_LOG(MeshDrawCommandsCached)
		<< RENDER_TRACE_VALUE(MeshDrawCommandsCached, PrimitiveSceneInfoID, SceneInfoID)
		<< RENDER_TRACE_VALUE(MeshDrawCommandsCached, NumStaticMeshes, static_cast<uint32>(Meshes.Num()))
		<< RENDER_TRACE_VALUE(MeshDrawCommandsCached, NumCommands, static_cast<uint32>(NumCommands));

	// The uniform buffer is read from the proxy rather than from the cached commands, which is the same buffer as long as the proxy's
	// uniform expression cache was up to date when the commands were built. Commands built with a fallback material, because the proxy's
	// material has no shader map for the feature level or a mesh pass is missing shaders, bind the fallback's buffer, which isn't traced.
	TArray<const FMaterialRenderProxy*, TInlineAllocator<8>> TracedMaterialProxies;
	for (const FStaticMeshBatch& Mesh : Meshes)
	{
		const FMaterialRenderProxy* MaterialProxy = Mesh.MaterialRenderProxy;
		if (!MaterialProxy || TracedMaterialProxies.Contains(MaterialProxy))
		{
			continue;
		}

		TracedMaterialProxies.Add(MaterialProxy);

		RENDER_TRACE_LOG(MeshDrawCommandsMaterial)
			<< RENDER_TRACE_VALUE(MeshDrawCommandsMaterial, PrimitiveSceneInfoID, SceneInfoID)
			<< RENDER_TRACE_VALUE(MeshDrawCommandsMaterial, MaterialRenderProxyID, ToTraceID(MaterialProxy))
			<< RENDER_TRACE_VALUE(MeshDrawCommandsMaterial, UniformBufferID, ToTraceID(MaterialProxy->UniformExpressionCache[FeatureLevel].UniformBuffer.GetReference()))
			<< RENDER_TRACE_VALUE(MeshDrawCommandsMaterial, SerialNumber, MaterialProxy->GetExpressionCacheSerialNumber());
	}
}

void MeshDrawCommandsRemoved(const FPrimitiveSceneInfo& SceneInfo, int32 NumCommands)
{
	if (NumCommands == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	RENDER_TRACE_LOG(MeshDrawCommandsRemoved)
		<< RENDER_TRACE_VALUE(MeshDrawCommandsRemoved, PrimitiveSceneInfoID, ToTraceID(&SceneInfo))
		<< RENDER_TRACE_VALUE(MeshDrawCommandsRemoved, NumCommands, static_cast<uint32>(NumCommands));
}

struct FTracedComponent
{
	uint64 ComponentObjectID = 0;
	uint64 SceneProxyID = 0;
	uint64 PrimitiveSceneInfoID = 0;
	uint32 PrimitiveComponentId = 0;
	uint32 NameID = InvalidStringID;
};

static FTracedComponent GetTracedComponent(const IPrimitiveComponent& Component)
{
	FTracedComponent TracedComponent;
	TracedComponent.ComponentObjectID = ToTraceID(Component.GetUObject());

	// The object name interning used by the Engine module isn't available here, so names are interned by content. Only components using the
	// updated materials are traced, which keeps the number of names built small.
	TracedComponent.NameID = InternString(Component.GetFullName());

	if (const FPrimitiveSceneProxy* SceneProxy = Component.GetSceneProxy())
	{
		TracedComponent.SceneProxyID = ToTraceID(SceneProxy);
		TracedComponent.PrimitiveSceneInfoID = ToTraceID(SceneProxy->GetPrimitiveSceneInfo());
		TracedComponent.PrimitiveComponentId = SceneProxy->GetPrimitiveComponentId().PrimIDValue;
	}

	return TracedComponent;
}

void MaterialUpdateStaticMeshComponentSelected(uint64 UpdateID, const IPrimitiveComponent& Component, TConstArrayView<UMaterialInterface*> UsedMaterials)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const FTracedComponent TracedComponent = GetTracedComponent(Component);
	const uint64 ComponentInterfaceID = ToTraceID(&Component);

	RENDER_TRACE_LOG(MaterialUpdateStaticMeshComponentSelected)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, ComponentInterfaceID, ComponentInterfaceID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, ComponentObjectID, TracedComponent.ComponentObjectID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, SceneProxyID, TracedComponent.SceneProxyID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, PrimitiveSceneInfoID, TracedComponent.PrimitiveSceneInfoID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, PrimitiveComponentId, TracedComponent.PrimitiveComponentId)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentSelected, NameID, TracedComponent.NameID);

	for (const UMaterialInterface* MaterialInterface : UsedMaterials)
	{
		if (!MaterialInterface)
		{
			continue;
		}

		const uint32 NameID = InternString(MaterialInterface->GetFullName());

		RENDER_TRACE_LOG(MaterialUpdateStaticMeshComponentMaterial)
			<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentMaterial, UpdateID, UpdateID)
			<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentMaterial, ComponentInterfaceID, ComponentInterfaceID)
			<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentMaterial, MaterialInterfaceID, ToTraceID(MaterialInterface))
			<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshComponentMaterial, NameID, NameID);
	}
}

void MaterialUpdateStaticMeshesQueued(uint64 UpdateID, int32 NumPrimitives)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	RENDER_TRACE_LOG(MaterialUpdateStaticMeshesQueued)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshesQueued, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateStaticMeshesQueued, NumPrimitives, static_cast<uint32>(NumPrimitives));
}

uint64 NaniteStaleBinScan(uint32 ReleasedSerialNumber)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return 0;
	}

	// Scans only run on the rendering thread.
	static uint64 NextScanID = 1;
	const uint64 ScanID = NextScanID++;

	RENDER_TRACE_LOG(NaniteStaleBinScan)
		<< RENDER_TRACE_VALUE(NaniteStaleBinScan, ScanID, ScanID)
		<< RENDER_TRACE_VALUE(NaniteStaleBinScan, ReleasedSerialNumber, ReleasedSerialNumber);

	return ScanID;
}

void NaniteStaleShadingBin(uint64 ScanID, int32 MeshPass, int32 BinId, const FNaniteShadingEntry& ShadingEntry, const FRHIUniformBuffer* CurrentUniformBuffer)
{
	if (ScanID == 0)
	{
		return;
	}

	const FTracedShadingEntry TracedEntry = GetTracedShadingEntry(ShadingEntry);

	RENDER_TRACE_LOG(NaniteStaleShadingBin)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, ScanID, ScanID)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, MaterialRenderProxyID, TracedEntry.MaterialRenderProxyID)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, UniformBufferID, TracedEntry.UniformBufferID)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, CurrentUniformBufferID, ToTraceID(CurrentUniformBuffer))
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, BinId, BinId)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, SerialNumber, TracedEntry.SerialNumber)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, RefCount, TracedEntry.RefCount)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, BinIndex, ShadingEntry.BinIndex)
		<< RENDER_TRACE_VALUE(NaniteStaleShadingBin, MeshPass, static_cast<uint8>(MeshPass));
}

void NaniteStaleBinPrimitiveMarked(uint64 ScanID, const FPrimitiveSceneInfo& SceneInfo, int32 MeshPass, int32 BinId)
{
	if (ScanID == 0)
	{
		return;
	}

	RENDER_TRACE_LOG(NaniteStaleBinPrimitiveMarked)
		<< RENDER_TRACE_VALUE(NaniteStaleBinPrimitiveMarked, ScanID, ScanID)
		<< RENDER_TRACE_VALUE(NaniteStaleBinPrimitiveMarked, PrimitiveSceneInfoID, ToTraceID(&SceneInfo))
		<< RENDER_TRACE_VALUE(NaniteStaleBinPrimitiveMarked, BinId, BinId)
		<< RENDER_TRACE_VALUE(NaniteStaleBinPrimitiveMarked, MeshPass, static_cast<uint8>(MeshPass));
}

}

#endif
