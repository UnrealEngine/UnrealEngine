// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialTracing.h"

#if UE_RENDER_TRACING_ENABLED

#include "Trace/Trace.inl"
#include "Components/ComponentInterfaces.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "PrimitiveSceneProxy.h"
#include "ProfilingDebugging/CallstackTrace.h"
#include "UObject/UObjectArray.h"
#include <atomic>

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateBegin)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint32, CallstackId)
	UE_TRACE_EVENT_FIELD(uint32, Options)
	UE_TRACE_EVENT_FIELD(uint8, Source)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateEnd)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint8, RefreshMode)
	UE_TRACE_EVENT_FIELD(bool, bProcessed)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateMaterial)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialInterfaceID)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateComponentDirtied)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentInterfaceID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentObjectID)
	UE_TRACE_EVENT_FIELD(uint64, SceneProxyID)
	UE_TRACE_EVENT_FIELD(uint32, PrimitiveComponentId)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateComponentMaterial)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, ComponentInterfaceID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialInterfaceID)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateShaderMapsApplied)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint32, NumMaterials)
	UE_TRACE_EVENT_FIELD(uint8, FeatureLevelMask)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUpdateInstanceRecached)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialInstanceID)
	UE_TRACE_EVENT_FIELD(uint64, ParentID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint32, NameID)
	UE_TRACE_EVENT_FIELD(bool, bHasStaticPermutationResource)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(SceneUpdateEnqueued)
	UE_TRACE_EVENT_FIELD(uint64, SceneUpdateID)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint32, NumScenes)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(SceneUpdateExecuted)
	UE_TRACE_EVENT_FIELD(uint64, SceneUpdateID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialRenderProxyCreated)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint32, MaterialNameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialRenderProxyDestroyed)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformExpressionCacheInvalidated)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint32, CallstackId)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformBufferReleased)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint8, FeatureLevel)
	UE_TRACE_EVENT_FIELD(bool, bIsVS)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformExpressionsEvaluated)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialID)
	UE_TRACE_EVENT_FIELD(uint64, PreviousUniformBufferID)
	UE_TRACE_EVENT_FIELD(uint64, PreviousUniformBufferVSID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferVSID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferLayoutID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferVSLayoutID)
	UE_TRACE_EVENT_FIELD(uint64, ShaderMapID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint8, FeatureLevel)
	UE_TRACE_EVENT_FIELD(uint32, CallstackId)
UE_TRACE_EVENT_END()

namespace RenderTracing
{

static uint32 InternObjectName(const UObject* Object)
{
	if (!Object)
	{
		return InvalidStringID;
	}

	// Object pointers are reused after garbage collection, but the index and serial number pair is unique for the lifetime of the process.
	const int32 ObjectIndex = GUObjectArray.ObjectToIndex(Object);
	const int32 SerialNumber = GUObjectArray.AllocateSerialNumber(ObjectIndex);

	// Serial numbers are allocated sequentially and rarely reach 2^24. Fold their top bits into the index rather than discarding them when
	// making room for the namespace.
	const uint64 PackedKey = (static_cast<uint64>(static_cast<uint32>(SerialNumber)) << 32) | static_cast<uint32>(ObjectIndex);
	const uint64 Key = StringKeyUObject | ((PackedKey ^ (PackedKey >> StringKeyBits)) & StringKeyPayloadMask);

	// Building the full name allocates, so only do it the first time the object is seen.
	const uint32 ExistingID = FindInternedString(Key);
	return ExistingID != InvalidStringID ? ExistingID : InternString(Key, Object->GetFullName());
}

static std::atomic<uint64> GNextMaterialUpdateID{1};

// Traced update contexts which are alive, in creation order. The last one is the active one. A list rather than a chain of saved previous IDs,
// because contexts held in TUniquePtr or TOptional aren't necessarily destroyed in reverse creation order. Only accessed on the game thread, so
// contexts created on other threads never become active.
static TArray<uint64> GActiveMaterialUpdateContextIDs;

// UpdateAllPrimitiveSceneInfosForScenes() is only called on the game thread.
static uint64 GNextSceneUpdateID = 1;

uint64 BeginMaterialUpdate(EMaterialUpdateSource Source, uint32 Options)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return 0;
	}

	const uint64 UpdateID = GNextMaterialUpdateID.fetch_add(1, std::memory_order_relaxed);
	// Capturing a new callstack emits a trace event, so do it before reserving this event's space.
	const uint32 CallstackId = CallstackTrace_GetCurrentId();

	RENDER_TRACE_LOG(MaterialUpdateBegin)
		<< RENDER_TRACE_VALUE(MaterialUpdateBegin, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateBegin, CallstackId, CallstackId)
		<< RENDER_TRACE_VALUE(MaterialUpdateBegin, Options, Options)
		<< RENDER_TRACE_VALUE(MaterialUpdateBegin, Source, static_cast<uint8>(Source));

	return UpdateID;
}

void MaterialUpdateEnd(uint64 UpdateID, EMaterialUpdateRefreshMode RefreshMode, bool bProcessed)
{
	// A valid ID means the begin event was emitted, so emit the end even if the channel has been disabled since.
	if (UpdateID == 0)
	{
		return;
	}

	RENDER_TRACE_LOG(MaterialUpdateEnd)
		<< RENDER_TRACE_VALUE(MaterialUpdateEnd, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateEnd, RefreshMode, static_cast<uint8>(RefreshMode))
		<< RENDER_TRACE_VALUE(MaterialUpdateEnd, bProcessed, bProcessed);
}

void MaterialUpdateMaterial(uint64 UpdateID, const FMaterial& Material)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const UMaterialInterface* MaterialInterface = Material.GetMaterialInterface();
	const uint32 NameID = InternObjectName(MaterialInterface);

	RENDER_TRACE_LOG(MaterialUpdateMaterial)
		<< RENDER_TRACE_VALUE(MaterialUpdateMaterial, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateMaterial, MaterialID, ToTraceID(&Material))
		<< RENDER_TRACE_VALUE(MaterialUpdateMaterial, MaterialInterfaceID, ToTraceID(MaterialInterface))
		<< RENDER_TRACE_VALUE(MaterialUpdateMaterial, NameID, NameID);
}

void MaterialUpdateComponentDirtied(uint64 UpdateID, const IPrimitiveComponent& Component, TArray<UMaterialInterface*>& ScratchMaterials)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	// Components which aren't UObjects (e.g. FastGeo) have no stable key, so their names are interned by content.
	const UObject* ComponentObject = Component.GetUObject();
	const uint32 ComponentNameID = ComponentObject ? InternObjectName(ComponentObject) : InternString(Component.GetFullName());

	const FPrimitiveSceneProxy* SceneProxy = Component.GetSceneProxy();
	const uint32 PrimitiveComponentId = SceneProxy ? SceneProxy->GetPrimitiveComponentId().PrimIDValue : 0;

	RENDER_TRACE_LOG(MaterialUpdateComponentDirtied)
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, ComponentInterfaceID, ToTraceID(&Component))
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, ComponentObjectID, ToTraceID(ComponentObject))
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, SceneProxyID, ToTraceID(SceneProxy))
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, PrimitiveComponentId, PrimitiveComponentId)
		<< RENDER_TRACE_VALUE(MaterialUpdateComponentDirtied, NameID, ComponentNameID);

	ScratchMaterials.Reset();
	Component.GetUsedMaterials(ScratchMaterials);

	for (const UMaterialInterface* MaterialInterface : ScratchMaterials)
	{
		const uint32 NameID = InternObjectName(MaterialInterface);

		RENDER_TRACE_LOG(MaterialUpdateComponentMaterial)
			<< RENDER_TRACE_VALUE(MaterialUpdateComponentMaterial, UpdateID, UpdateID)
			<< RENDER_TRACE_VALUE(MaterialUpdateComponentMaterial, ComponentInterfaceID, ToTraceID(&Component))
			<< RENDER_TRACE_VALUE(MaterialUpdateComponentMaterial, MaterialInterfaceID, ToTraceID(MaterialInterface))
			<< RENDER_TRACE_VALUE(MaterialUpdateComponentMaterial, NameID, NameID);
	}
}

void MaterialUpdateShaderMapsApplied(uint64 UpdateID, int32 NumMaterials, TConstArrayView<bool> UpdatedFeatureLevels)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	static_assert(ERHIFeatureLevel::Num <= 8, "FeatureLevelMask is too small to hold all the feature levels.");

	uint8 FeatureLevelMask = 0;
	for (int32 FeatureLevel = 0; FeatureLevel < UpdatedFeatureLevels.Num(); ++FeatureLevel)
	{
		if (UpdatedFeatureLevels[FeatureLevel])
		{
			FeatureLevelMask |= static_cast<uint8>(1u << FeatureLevel);
		}
	}

	RENDER_TRACE_LOG(MaterialUpdateShaderMapsApplied)
		<< RENDER_TRACE_VALUE(MaterialUpdateShaderMapsApplied, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateShaderMapsApplied, NumMaterials, static_cast<uint32>(NumMaterials))
		<< RENDER_TRACE_VALUE(MaterialUpdateShaderMapsApplied, FeatureLevelMask, FeatureLevelMask);
}

void MaterialUpdateInstanceRecached(uint64 UpdateID, const UMaterialInstance& MaterialInstance)
{
	if (UpdateID == 0 || !IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const uint32 NameID = InternObjectName(&MaterialInstance);

	RENDER_TRACE_LOG(MaterialUpdateInstanceRecached)
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, MaterialInstanceID, ToTraceID(&MaterialInstance))
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, ParentID, ToTraceID(MaterialInstance.Parent.Get()))
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, MaterialRenderProxyID, ToTraceID(MaterialInstance.GetRenderProxy()))
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, NameID, NameID)
		<< RENDER_TRACE_VALUE(MaterialUpdateInstanceRecached, bHasStaticPermutationResource, MaterialInstance.bHasStaticPermutationResource != 0);
}

uint64 SceneUpdateEnqueued(int32 NumScenes)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return 0;
	}

	const uint64 SceneUpdateID = GNextSceneUpdateID++;

	RENDER_TRACE_LOG(SceneUpdateEnqueued)
		<< RENDER_TRACE_VALUE(SceneUpdateEnqueued, SceneUpdateID, SceneUpdateID)
		<< RENDER_TRACE_VALUE(SceneUpdateEnqueued, UpdateID, FMaterialUpdateContext::GetActiveTraceUpdateID())
		<< RENDER_TRACE_VALUE(SceneUpdateEnqueued, NumScenes, static_cast<uint32>(NumScenes));

	return SceneUpdateID;
}

void SceneUpdateExecuted(uint64 SceneUpdateID)
{
	// A valid ID means the enqueue event was emitted, so emit this one even if the channel has been disabled since.
	if (SceneUpdateID == 0)
	{
		return;
	}

	RENDER_TRACE_LOG(SceneUpdateExecuted)
		<< RENDER_TRACE_VALUE(SceneUpdateExecuted, SceneUpdateID, SceneUpdateID);
}

void MaterialRenderProxyCreated(const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const uint32 MaterialNameID = InternString(Proxy.GetMaterialName());

	RENDER_TRACE_LOG(MaterialRenderProxyCreated)
		<< RENDER_TRACE_VALUE(MaterialRenderProxyCreated, MaterialRenderProxyID, ToTraceID(&Proxy))
		<< RENDER_TRACE_VALUE(MaterialRenderProxyCreated, MaterialNameID, MaterialNameID);
}

void MaterialRenderProxyDestroyed(const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	RENDER_TRACE_LOG(MaterialRenderProxyDestroyed)
		<< RENDER_TRACE_VALUE(MaterialRenderProxyDestroyed, MaterialRenderProxyID, ToTraceID(&Proxy));
}

void MaterialUniformExpressionCacheInvalidated(uint64 UpdateID, const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const uint64 ProxyID = ToTraceID(&Proxy);
	const int32 SerialNumber = Proxy.GetExpressionCacheSerialNumber();
	// Capturing a new callstack emits a trace event, so do it before reserving this event's space.
	const uint32 CallstackId = CallstackTrace_GetCurrentId();

	RENDER_TRACE_LOG(MaterialUniformExpressionCacheInvalidated)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, MaterialRenderProxyID, ProxyID)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, SerialNumber, SerialNumber)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, CallstackId, CallstackId);

	// Outside the editor every feature level aliases a single cache, so the same buffers are seen repeatedly.
	TArray<const FRHIUniformBuffer*, TInlineAllocator<2 * ERHIFeatureLevel::Num>> ReleasedUniformBuffers;

	auto EmitReleasedUniformBuffer = [&](const FRHIUniformBuffer* UniformBuffer, int32 FeatureLevel, bool bIsVS)
	{
		if (!UniformBuffer || ReleasedUniformBuffers.Contains(UniformBuffer))
		{
			return;
		}

		ReleasedUniformBuffers.Add(UniformBuffer);

		RENDER_TRACE_LOG(MaterialUniformBufferReleased)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, MaterialRenderProxyID, ProxyID)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, UniformBufferID, ToTraceID(UniformBuffer))
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, SerialNumber, SerialNumber)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, FeatureLevel, static_cast<uint8>(FeatureLevel))
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, bIsVS, bIsVS);
	};

	for (int32 FeatureLevel = 0; FeatureLevel < ERHIFeatureLevel::Num; ++FeatureLevel)
	{
		const FUniformExpressionCache& Cache = Proxy.UniformExpressionCache[FeatureLevel];
		EmitReleasedUniformBuffer(Cache.UniformBuffer.GetReference(), FeatureLevel, false);
		EmitReleasedUniformBuffer(Cache.UniformBufferVS.GetReference(), FeatureLevel, true);
	}
}

void MaterialUniformExpressionsEvaluated(
	const FMaterialRenderProxy& Proxy,
	const FMaterial& Material,
	const FMaterialShaderMap& ShaderMap,
	const FRHIUniformBuffer* PreviousUniformBuffer,
	const FRHIUniformBuffer* PreviousUniformBufferVS,
	const FUniformExpressionCache& Cache)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	// Evaluations are frequent, so only capture the callstack when a previous buffer was released, to show why it was replaced.
	const bool bReleasedUniformBuffer =
		(PreviousUniformBuffer && PreviousUniformBuffer != Cache.UniformBuffer.GetReference()) ||
		(PreviousUniformBufferVS && PreviousUniformBufferVS != Cache.UniformBufferVS.GetReference());
	const uint32 CallstackId = bReleasedUniformBuffer ? CallstackTrace_GetCurrentId() : 0;

	RENDER_TRACE_LOG(MaterialUniformExpressionsEvaluated)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, MaterialRenderProxyID, ToTraceID(&Proxy))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, MaterialID, ToTraceID(&Material))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, PreviousUniformBufferID, ToTraceID(PreviousUniformBuffer))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, PreviousUniformBufferVSID, ToTraceID(PreviousUniformBufferVS))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferID, ToTraceID(Cache.UniformBuffer.GetReference()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferVSID, ToTraceID(Cache.UniformBufferVS.GetReference()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferLayoutID, ToTraceID(ShaderMap.GetUniformBufferLayout()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferVSLayoutID, ToTraceID(ShaderMap.GetUniformBufferLayoutVS()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, ShaderMapID, ToTraceID(&ShaderMap))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, SerialNumber, Proxy.GetExpressionCacheSerialNumber())
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, FeatureLevel, static_cast<uint8>(Material.GetFeatureLevel()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, CallstackId, CallstackId);
}

}

FMaterialUpdateContext::FTraceScope::FTraceScope(uint32 Options)
	: UpdateID(RenderTracing::BeginMaterialUpdate(RenderTracing::EMaterialUpdateSource::UpdateContext, Options))
{
	// The active ID is only tracked on the game thread, see GetActiveTraceUpdateID().
	if (UpdateID != 0 && IsInGameThread())
	{
		RenderTracing::GActiveMaterialUpdateContextIDs.Add(UpdateID);
	}
}

FMaterialUpdateContext::FTraceScope::~FTraceScope()
{
	RenderTracing::MaterialUpdateEnd(UpdateID, static_cast<RenderTracing::EMaterialUpdateRefreshMode>(RefreshMode), bProcessed);

	// The ID isn't in the list if the constructor ran on another thread.
	if (UpdateID != 0 && IsInGameThread())
	{
		const int32 Index = RenderTracing::GActiveMaterialUpdateContextIDs.FindLast(UpdateID);
		if (Index != INDEX_NONE)
		{
			RenderTracing::GActiveMaterialUpdateContextIDs.RemoveAt(Index);
		}
	}
}

uint64 FMaterialUpdateContext::GetActiveTraceUpdateID()
{
	if (!IsInGameThread() || RenderTracing::GActiveMaterialUpdateContextIDs.IsEmpty())
	{
		return 0;
	}

	return RenderTracing::GActiveMaterialUpdateContextIDs.Last();
}

#endif
