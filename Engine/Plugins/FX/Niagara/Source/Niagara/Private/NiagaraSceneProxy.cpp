// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSceneProxy.h"
#include "ShowFlags/DebugShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "Misc/Crc.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "NiagaraCommon.h"
#include "NiagaraComponent.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraStats.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraSystemRenderData.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"

DECLARE_CYCLE_STAT(TEXT("Get Dynamic Mesh Elements (RT)"), STAT_NiagaraComponentGetDynamicMeshElements, STATGROUP_Niagara);

#define NIAGARA_SHOW_FLAGS(Flag, FixedFlag) \
	FixedFlag(1, Enabled, NSLOCTEXT("UnrealEd", "NiagaraSF", "Niagara Renderers"))

UE_DEFINE_MODULAR_SHOW_FLAGS(FNiagaraShowFlags, Niagara, SFG_Advanced, NIAGARA_SHOW_FLAGS)
#undef NIAGARA_SHOW_FLAGS

namespace NiagaraSceneProxyPrivate
{
	static bool GParallelGDMEEnabled = true;
	static FAutoConsoleVariableRef CVarNiagaraParallelGDME(
		TEXT("fx.Niagara.ParallelGDME"),
		GParallelGDMEEnabled,
		TEXT("Allow Niagara to run parallel in GDME."),
		ECVF_Default
	);
}

FNiagaraSceneProxyDesc::FNiagaraSceneProxyDesc()
{
	SystemAsset = nullptr;
	OcclusionQueryMode = ENiagaraOcclusionQueryMode::Default;
}

FNiagaraSceneProxyDesc::FNiagaraSceneProxyDesc(UNiagaraComponent& InComponent)
:	FPrimitiveSceneProxyDesc(&InComponent)
{
	SystemAsset = InComponent.GetAsset();
	OcclusionQueryMode = InComponent.GetOcclusionQueryMode();
	SystemInstanceController = InComponent.GetSystemInstanceController();
}

FNiagaraSceneProxyDesc::~FNiagaraSceneProxyDesc() = default;

void FNiagaraSceneProxyDesc::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	// if we are component based, just let the Super implementation take care of things, otherwise we'll just go directly
	// to the SystemInstanceController
	if (Cast<UPrimitiveComponent>(Component))
	{
		FPrimitiveSceneProxyDesc::GetUsedMaterials(OutMaterials, bGetDebugMaterials);
		return;
	}

	if (SystemInstanceController)
	{
		SystemInstanceController->GetUsedMaterials(OutMaterials);
	}
}

FNiagaraSceneProxy::FNiagaraSceneProxy(const FNiagaraSceneProxyDesc& Desc)
	: FPrimitiveSceneProxy(Desc, Desc.SystemAsset ? Desc.SystemAsset->GetFName() : NAME_None)
	, OcclusionQueryMode(Desc.OcclusionQueryMode)
{
	SetWireframeColor(FLinearColor(3.0f, 0.0f, 0.0f));

	// Prevent continuous VSM invalidation from the bounds of the primitive.
	bHasDeformableMesh = false;

	// Optionally enable GDME for Niagara, any caveats are covered below
	bSupportsParallelGDME = NiagaraSceneProxyPrivate::GParallelGDMEEnabled;

	// Both GDME and GDRTI call methods such as InitializeVertexBuffersResources(...)
	// which means GDME and GDRTI can't be called in parallel.
	// Disable bSupportsParallelGDRTI so that bSupportsParallelGDME can run in parallel
	bSupportsParallelGDRTI = false;

	FNiagaraSystemInstanceControllerConstPtr SystemInstanceController = Desc.SystemInstanceController;
	UNiagaraSystem* NiagaraSystem = Desc.SystemAsset;
	if (SystemInstanceController && NiagaraSystem)
	{
		LLM_SCOPE(ELLMTag::Niagara);

		RenderData = SystemInstanceController->CreateSystemRenderData(GetScene().GetFeatureLevel());
		ComputeDispatchInterface = SystemInstanceController->GetComputeDispatchInterface();

		bAlwaysHasVelocity = RenderData->HasAnyMotionBlurEnabled();
		bIsHeterogeneousVolume = RenderData->HasAnyHeterogeneousVolumesEnabled();

		SystemStatID = NiagaraSystem->GetStatID(false, false);
#if NIAGARAPROXY_EVENTS_ENABLED
		SystemStatString = NiagaraSystem->GetFName().ToString();
#endif

		// Any GPU simulations that tick in PostInitView can not run parallel in GDME as GDME runs async over the top of this call
		//-OPT: Would it be better to run these simulations in PreRender which is after we join from parallel GDME?
		const ENiagaraGpuComputeTickStage::Type GpuComputeTickStage = SystemInstanceController->GetGpuComputeTickStage();
		if (GpuComputeTickStage == ENiagaraGpuComputeTickStage::PostInitViews )
		{
			bSupportsParallelGDME = false;
		}
	}

	// Set even when empty, so FSimpleStreamableAssetManager registers the primitive instead of dropping it as ungatherable.
	if (Desc.StreamableRenderAssets.IsSet())
	{
		StreamableRenderAssets = Desc.StreamableRenderAssets.GetValue();
		bImplementsStreamableAssetGathering = true;
	}
}

SIZE_T FNiagaraSceneProxy::GetTypeHash() const
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

void FNiagaraSceneProxy::DestroyRenderState_Concurrent()
{
	if (RenderData)
	{
		RenderData->DestroyRenderState_Concurrent();
	}
}

FNiagaraSceneProxy::~FNiagaraSceneProxy()
{
	if (RenderData)
	{
		delete RenderData;
		RenderData = nullptr;
	}

	ReleaseUniformBuffers(true);
}

void FNiagaraSceneProxy::ReleaseRenderThreadResources()
{
	if (RenderData)
	{
		RenderData->ReleaseRenderThreadResources();
	}

	ReleaseUniformBuffers(true);
}

// FPrimitiveSceneProxy interface.
void FNiagaraSceneProxy::CreateRenderThreadResources(FRHICommandListBase& RHICmdList)
{
	if (RenderData)
	{
		LLM_SCOPE(ELLMTag::Niagara);
		RenderData->CreateRenderThreadResources(RHICmdList);
	}
}

void FNiagaraSceneProxy::OnTransformChanged(FRHICommandListBase& RHICmdList)
{
	FPrimitiveSceneProxy::OnTransformChanged(RHICmdList);

	LocalToWorldInverse = GetLocalToWorld().Inverse();

	ReleaseUniformBuffers(false);
}

FPrimitiveViewRelevance FNiagaraSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Relevance;

	if (!RenderData || !RenderData->IsRenderingEnabled_RT() || !FNiagaraUtilities::SupportsNiagaraRendering(View->GetFeatureLevel()))
	{
		return Relevance;
	}

	// Read Relevance from the material / renderer first as FPrimitiveViewRelevance() will turn on certain flags which we want to control (i.e. bRenderInMainPass)
	Relevance							= RenderData->GetViewRelevance(*View, *this);
	Relevance.bDynamicRelevance			= true;
	Relevance.bDrawRelevance			= IsShown(View) && View->Family->EngineShowFlags.As<FPrimitiveShowFlags>().Particles && View->Family->EngineShowFlags.As<FNiagaraShowFlags>().Enabled;
	Relevance.bRenderCustomDepth		= ShouldRenderCustomDepth();
	Relevance.bShadowRelevance			= IsShadowCast(View);
	Relevance.bRenderInMainPass			= ShouldRenderInMainPass();
	Relevance.bUsesLightingChannels		= GetLightingChannelMask() != GetDefaultLightingChannelMask();
	Relevance.bTranslucentSelfShadow	= bCastVolumetricTranslucentShadow;
	Relevance.bVelocityRelevance		= DrawsVelocity() && Relevance.bOpaque && Relevance.bRenderInMainPass;

	return Relevance;
}

void FNiagaraSceneProxy::ReleaseUniformBuffers(bool bEmpty)
{
	for (auto& CustomUB : CustomUniformBuffers)
	{
		if (CustomUB.Value != nullptr)
		{
			CustomUB.Value->ReleaseResource();
			delete CustomUB.Value;
			CustomUB.Value = nullptr;
		}
	}

	const int32 ExpectedRendererCount = RenderData ? RenderData->GetNumRenderers() : 0;
	const int32 CurrentUBCount = CustomUniformBuffers.Num();
	CustomUniformBuffers.Empty(bEmpty ? 0 : FMath::Min(ExpectedRendererCount, CurrentUBCount));
}

TUniformBuffer<FPrimitiveUniformShaderParameters>* FNiagaraSceneProxy::GetCustomUniformBufferResource(FRHICommandListBase& RHICmdList, bool bHasVelocity, const FBox& InstanceBounds) const
{
	// Use a hash to determine if we can re-use any uniform buffer
	uint32 KeyHash = HashCombine(bHasVelocity, InstanceBounds.IsValid);

	bool bHasPrecomputedVolumetricLightmap;
	FMatrix PreviousLocalToWorld;
	int32 SingleCaptureIndex;
	bool bOutputVelocity;
	FPrimitiveSceneInfo* LocalPrimitiveSceneInfo = GetPrimitiveSceneInfo();
	GetScene().GetPrimitiveUniformShaderParameters_RenderThread(LocalPrimitiveSceneInfo, bHasPrecomputedVolumetricLightmap, PreviousLocalToWorld, SingleCaptureIndex, bOutputVelocity);
	bOutputVelocity |= AlwaysHasVelocity();

	// we need to incorporate the transform of the PreviousLocalToWorld because it stopping moving is relevant
	// and we need to be able to generate a new UB for that case
	KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(PreviousLocalToWorld.GetScaledAxis(EAxis::X)));
	KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(PreviousLocalToWorld.GetScaledAxis(EAxis::Y)));
	KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(PreviousLocalToWorld.GetScaledAxis(EAxis::Z)));
	KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(PreviousLocalToWorld.GetOrigin()));

	if ( InstanceBounds.IsValid )
	{
		KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(InstanceBounds.Min));
		KeyHash = HashCombine(KeyHash, UE::Math::GetTypeHash(InstanceBounds.Max));
	}

	const FCustomPrimitiveData* LocalCustomPrimitiveData = GetCustomPrimitiveData();
	if (LocalCustomPrimitiveData && LocalCustomPrimitiveData->Data.Num())
	{
		const uint32 CustomFloatHash = FCrc::MemCrc32(LocalCustomPrimitiveData->Data.GetData(), LocalCustomPrimitiveData->Data.Num() * LocalCustomPrimitiveData->Data.GetTypeSize());
		KeyHash = HashCombine(KeyHash, CustomFloatHash);
	}

	UE::TScopeLock LockGuard(CustomUniformBuffersGuard);
	TUniformBuffer<FPrimitiveUniformShaderParameters>*& CustomUBRef = CustomUniformBuffers.FindOrAdd(KeyHash);
	if (CustomUBRef == nullptr)
	{
		const EShaderPlatform ShaderPlatform = GetScene().GetShaderPlatform();

#if RHI_RAYTRACING
		const bool bHasRayTracingRepresentation = IsRayTracingEnabled(ShaderPlatform)
			? HasRayTracingRepresentation() && IsVisibleInRayTracing()  
			: HasDistanceFieldRepresentation();
#else
		const bool bHasRayTracingRepresentation = HasDistanceFieldRepresentation();
#endif

		FPrimitiveUniformShaderParametersBuilder UBBuilder = FPrimitiveUniformShaderParametersBuilder()
			.Defaults()
				.LocalToWorld(GetLocalToWorld())
				.PreviousLocalToWorld(PreviousLocalToWorld)
				.ActorWorldPosition(GetActorPosition())
				.WorldBounds(GetBounds())
				.LocalBounds(GetLocalBounds())
				.CustomPrimitiveData(LocalCustomPrimitiveData ? TConstArrayView<float>(LocalCustomPrimitiveData->Data) : TConstArrayView<float>())
				.LightingChannelMask(GetLightingChannelMask())
				.LightmapDataIndex(LocalPrimitiveSceneInfo ? LocalPrimitiveSceneInfo->GetLightmapDataOffset() : 0)
				.LightmapUVIndex(GetLightMapCoordinateIndex())
				.SingleCaptureIndex(SingleCaptureIndex)
				.InstanceSceneDataOffset(LocalPrimitiveSceneInfo ? LocalPrimitiveSceneInfo->GetInstanceSceneDataOffset() : INDEX_NONE)
				.NumInstanceSceneDataEntries(LocalPrimitiveSceneInfo ? LocalPrimitiveSceneInfo->GetNumInstanceSceneDataEntries() : 0)
				.InstancePayloadDataOffset(LocalPrimitiveSceneInfo ? LocalPrimitiveSceneInfo->GetInstancePayloadDataOffset() : INDEX_NONE)
				.InstancePayloadDataStride(LocalPrimitiveSceneInfo ? LocalPrimitiveSceneInfo->GetInstancePayloadDataStride() : 0)
				.ReceivesDecals(ReceivesDecals())
				.OutputVelocity(bOutputVelocity)
				.CastContactShadow(CastsContactShadow())
				.CastShadow(CastsDynamicShadow())
				.Holdout(Holdout())
				.HasRayTracingRepresentation(bHasRayTracingRepresentation)
				.HasCapsuleRepresentation(HasDynamicIndirectShadowCasterRepresentation())
				.UseVolumetricLightmap(bHasPrecomputedVolumetricLightmap)
				.UseSingleSampleShadowFromStationaryLights(UseSingleSampleShadowFromStationaryLights())
				.HasPixelAnimation(AnyMaterialHasPixelAnimation())
				.IsFirstPerson(IsFirstPerson());
		if ( InstanceBounds.IsValid )
		{
			UBBuilder.InstanceLocalBounds(InstanceBounds);

			// TODO: Is this correct anymore? With instance bounds, seems not. Left in for legacy
			UBBuilder.PreSkinnedLocalBounds(InstanceBounds);
		}

		CustomUBRef = new TUniformBuffer<FPrimitiveUniformShaderParameters>();
		CustomUBRef->SetContents(RHICmdList, UBBuilder.Build());
		CustomUBRef->InitResource(RHICmdList);
	}

	return CustomUBRef;
}

FRHIUniformBuffer* FNiagaraSceneProxy::GetCustomUniformBuffer(FRHICommandListBase& RHICmdList, bool bHasVelocity, const FBox& InstanceBounds) const
{
	// Default UB we create for the primitive
	if (bHasVelocity && !InstanceBounds.IsValid)
	{
		return GetUniformBuffer();
	}

	return GetCustomUniformBufferResource(RHICmdList, bHasVelocity, InstanceBounds)->GetUniformBufferRHI();
}

uint32 FNiagaraSceneProxy::GetMemoryFootprint() const
{ 
	return (sizeof(*this) + GetAllocatedSize()); 
}

uint32 FNiagaraSceneProxy::GetAllocatedSize() const
{ 
	uint32 Size = uint32(FPrimitiveSceneProxy::GetAllocatedSize());
	if (RenderData)
	{
		Size += RenderData->GetDynamicDataSize();
	}
	Size += uint32(StreamableRenderAssets.GetAllocatedSize());
	return Size;
}

void FNiagaraSceneProxy::GetStreamableRenderAssetInfo(const FBoxSphereBounds& PrimitiveBounds, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const
{
	// The texel factors were sized from the host's streaming bounds when it gathered them. They are not rescaled to PrimitiveBounds here.
	OutStreamableRenderAssets.Append(StreamableRenderAssets);
}

void FNiagaraSceneProxy::SetRenderingEnabled_GT(bool bInRenderingEnabled)
{
	if (RenderData)
	{
		RenderData->SetRenderingEnabled_GT(bInRenderingEnabled);
	}
}

bool FNiagaraSceneProxy::CanBeOccluded() const
{
	switch (OcclusionQueryMode)
	{
		case ENiagaraOcclusionQueryMode::AlwaysEnabled:		return true;
		case ENiagaraOcclusionQueryMode::AlwaysDisabled:	return false;

		// TODO account for MaterialRelevance.bDisableDepthTest and MaterialRelevance.bPostMotionBlurTranslucency as well
		//case ENiagaraOcclusionQueryMode::Default:
		default:											return !ShouldRenderCustomDepth();
	}
}

void FNiagaraSceneProxy::GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const
{
	SCOPE_CYCLE_COUNTER(STAT_NiagaraOverview_RT);
	SCOPE_CYCLE_COUNTER(STAT_NiagaraComponentGetDynamicMeshElements);

	FScopeCycleCounter SystemStatCounter(SystemStatID);

#if NIAGARAPROXY_EVENTS_ENABLED
	bool bEndPlatformEvent = false;
#if CPUPROFILERTRACE_ENABLED
	bool bEndTraceEvent = false;
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(CpuChannel))
	{
		bEndTraceEvent = true;
		FCpuProfilerTrace::OutputBeginDynamicEvent(GetResourceName());
	}
#endif //CPUPROFILERTRACE_ENABLED
#if ENABLE_STATNAMEDEVENTS
#if CPUPROFILERTRACE_ENABLED
	else
#endif
	{
		bEndPlatformEvent = true;
		FPlatformMisc::BeginNamedEvent(FColor(0), *SystemStatString);
	}
#endif //ENABLE_STATNAMEDEVENTS
	ON_SCOPE_EXIT
	{
#if CPUPROFILERTRACE_ENABLED
		if (bEndTraceEvent)
		{
			FCpuProfilerTrace::OutputEndEvent();
		}
#endif //CPUPROFILERTRACE_ENABLED
#if ENABLE_STATNAMEDEVENTS
		if (bEndPlatformEvent)
		{
			FPlatformMisc::EndNamedEvent();
		}
#endif //ENABLE_STATNAMEDEVENTS
	};
#endif

	if (RenderData)
	{
		// Renderers often rely upon executing GPU code, such as sorting / culling, if the FX system is invalid then the count manager, etc,
		// will not run but the mesh batch building will assume they do.  We will early out here for consistency across all Niagara renderers.
		if (ViewFamily.Scene->GetFXSystem() != nullptr)
		{
			RenderData->GetDynamicMeshElements(Views, ViewFamily, VisibilityMap, Collector, *this);
		}
	}

	if (ViewFamily.EngineShowFlags.As<FDebugShowFlags>().Bounds && ViewFamily.EngineShowFlags.As<FPrimitiveShowFlags>().Particles && ViewFamily.EngineShowFlags.As<FNiagaraShowFlags>().Enabled)
	{
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (VisibilityMap & (1 << ViewIndex))
			{
				RenderBounds(Collector.GetPDI(ViewIndex), ViewFamily.EngineShowFlags, GetBounds(), IsSelected());
				if (HasCustomOcclusionBounds())
				{
					RenderBounds(Collector.GetPDI(ViewIndex), ViewFamily.EngineShowFlags, GetCustomOcclusionBounds(), IsSelected());
				}
			}
		}
	}
}

#if RHI_RAYTRACING
void FNiagaraSceneProxy::GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector)
{
	if (RenderData)
	{
		RenderData->GetDynamicRayTracingInstances(Collector, *this);
	}
}
#endif

void FNiagaraSceneProxy::GatherSimpleLights(const FSceneViewFamily& ViewFamily, FSimpleLightArray& OutParticleLights) const
{
	if (RenderData)
	{
		RenderData->GatherSimpleLights(OutParticleLights);
	}
}
