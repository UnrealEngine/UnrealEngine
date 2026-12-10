// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NaniteRecomputeTangents.h"
#include "NaniteShared.h"
#include "NaniteCullRaster.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneUniformBuffer.h"
#include "SystemTextures.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "ShaderPrintParameters.h"
#include "LogRenderer.h"
#include "Rendering/NaniteStreamingManager.h"
#include "Skinning/SkinningSceneExtension.h"

static int32 GNaniteSkinningRecomputeTangents = 2;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangents(
	TEXT("r.Nanite.Skinning.RecomputeTangents"),
	GNaniteSkinningRecomputeTangents,
	TEXT("Recompute normals (and re-orthogonalize tangents) of deforming Nanite skinned meshes after skinning.\n")
	TEXT(" 0: off\n")
	TEXT(" 1: all Nanite skinned meshes\n")
	TEXT(" 2: only materials of LOD0 sections with 'Recompute Tangent' enabled (default)"),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsMode = 0;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsMode(
	TEXT("r.Nanite.Skinning.RecomputeTangents.Mode"),
	GNaniteSkinningRecomputeTangentsMode,
	TEXT("How the final normal is derived from the recomputed normals.\n")
	TEXT(" 0: relative (default) - rotate the imported normal by the rotation from the rest pose recomputed normal to the skinned one.\n")
	TEXT("    Preserves hard edges and is robust to neighboring clusters that were culled.\n")
	TEXT(" 1: absolute - use the skinned recomputed normal directly (matches r.SkinCache.RecomputeTangents)."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsAsyncCompute = 1;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsAsyncCompute(
	TEXT("r.Nanite.Skinning.RecomputeTangents.AsyncCompute"),
	GNaniteSkinningRecomputeTangentsAsyncCompute,
	TEXT("Run the recompute tangents passes on async compute when supported, overlapping with graphics work until material shading."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsMaxClusters = 32768;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsMaxClusters(
	TEXT("r.Nanite.Skinning.RecomputeTangents.MaxClusters"),
	GNaniteSkinningRecomputeTangentsMaxClusters,
	TEXT("Maximum number of visible clusters processed per view and frame. Additional clusters keep their skinned normals."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsMaxVertices = 1024 * 1024;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsMaxVertices(
	TEXT("r.Nanite.Skinning.RecomputeTangents.MaxVertices"),
	GNaniteSkinningRecomputeTangentsMaxVertices,
	TEXT("Maximum number of cluster vertices processed per view and frame (8 bytes each). Clusters beyond the budget keep their skinned normals."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsWeldHashSize = 512 * 1024;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsWeldHashSize(
	TEXT("r.Nanite.Skinning.RecomputeTangents.WeldHashSize"),
	GNaniteSkinningRecomputeTangentsWeldHashSize,
	TEXT("Number of entries (32 bytes each, rounded up to a power of two) of the hash used to weld normals of vertices shared across clusters and seams.\n")
	TEXT("Vertices that do not fit fall back to their cluster local one-ring."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsStats = 0;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsStats(
	TEXT("r.Nanite.Skinning.RecomputeTangents.Stats"),
	GNaniteSkinningRecomputeTangentsStats,
	TEXT("Print recompute tangents counters on screen (cluster rejection reasons, processed clusters/vertices, weld results). Enables ShaderPrint."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsPlacement = 2;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsPlacement(
	TEXT("r.Nanite.Skinning.RecomputeTangents.Placement"),
	GNaniteSkinningRecomputeTangentsPlacement,
	TEXT("Where the recompute passes are issued in the frame, which decides what they overlap with on async compute.\n")
	TEXT(" 0: right after the Nanite visibility buffer\n")
	TEXT(" 1: after the Nanite depth / velocity export\n")
	TEXT(" 2: just before the base pass (default; on async compute it overlaps the non-Nanite base pass draws)"),
	ECVF_RenderThreadSafe
);

static float GNaniteSkinningRecomputeTangentsMinScreenSize = 0.0f;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsMinScreenSize(
	TEXT("r.Nanite.Skinning.RecomputeTangents.MinScreenSize"),
	GNaniteSkinningRecomputeTangentsMinScreenSize,
	TEXT("Screen size at which recomputed normals have fully faded out to the skinned normals; smaller instances are skipped (0 = disabled, default).\n")
	TEXT("Same metric as r.Skinning.DefaultAnimationMinScreenSize: projected bounding sphere radius relative to half the screen height.\n")
	TEXT("Recompute fades in over r.Nanite.Skinning.RecomputeTangents.FadeRange above it, so there is no pop."),
	ECVF_RenderThreadSafe
);

static float GNaniteSkinningRecomputeTangentsFadeRange = 0.5f;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsFadeRange(
	TEXT("r.Nanite.Skinning.RecomputeTangents.FadeRange"),
	GNaniteSkinningRecomputeTangentsFadeRange,
	TEXT("Fade range above MinScreenSize, as a fraction of it: recompute is at full strength from MinScreenSize * (1 + FadeRange). 0 = hard cut. Default 0.5."),
	ECVF_RenderThreadSafe
);

static int32 GNaniteSkinningRecomputeTangentsVisualize = 0;
static FAutoConsoleVariableRef CVarNaniteSkinningRecomputeTangentsVisualize(
	TEXT("r.Nanite.Skinning.RecomputeTangents.Visualize"),
	GNaniteSkinningRecomputeTangentsVisualize,
	TEXT("What the 'RecomputedNormals' Nanite visualization mode (r.Nanite.Visualize RecomputedNormals) shows.\n")
	TEXT(" 0: state per vertex (default): green closed cluster local fan, blue welded across clusters/seams, yellow weld hash full,\n")
	TEXT("    red degenerate (kept skinned normal), light grey not a recompute material, dark red skinned cluster not processed, grey not skinned\n")
	TEXT(" 1: recomputed world space normal (skinned normal where not recomputed)\n")
	TEXT(" 2: skinned world space normal\n")
	TEXT(" 3: angle between recomputed and skinned normal (0 to 30 degrees)"),
	ECVF_RenderThreadSafe
);

DECLARE_GPU_STAT(NaniteRecomputeTangents);

namespace Nanite
{

// Must match NaniteRecomputeTangentsCommon.ush / NaniteRecomputeTangents.usf
static constexpr uint32 RecomputedNormalsVertexStride		= 8u;
static constexpr uint32 RecomputedNormalsClusterHashStride	= 8u;
static constexpr uint32 RecomputedNormalsWeldHashStride		= 32u;
static constexpr uint32 RecomputeTangentsStateNumElements	= 32u;

class FNaniteRecomputeTangentsShader : public FNaniteGlobalShader
{
public:
	FNaniteRecomputeTangentsShader() = default;
	FNaniteRecomputeTangentsShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FNaniteGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return NaniteSkinnedMeshesSupported() && FNaniteGlobalShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_SKINNING"), 1);
		OutEnvironment.SetDefine(TEXT("NANITE_MULTI_VIEW"), 1);
	}
};

class FNaniteRecomputeTangentsFinalizeArgsCS : public FNaniteRecomputeTangentsShader
{
	DECLARE_GLOBAL_SHADER(FNaniteRecomputeTangentsFinalizeArgsCS);
	SHADER_USE_PARAMETER_STRUCT(FNaniteRecomputeTangentsFinalizeArgsCS, FNaniteRecomputeTangentsShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, MaxClusters)
		SHADER_PARAMETER(uint32, MaxWeldHashMask)
		SHADER_PARAMETER(uint32, RenderFlags)
		SHADER_PARAMETER(uint32, bTwoPassOcclusion)
		SHADER_PARAMETER(uint32, bStats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MainPassRasterizeArgsSWHW)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, PostPassRasterizeArgsSWHW)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWState)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWRecomputeArgs)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteRecomputeTangentsShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_FINALIZE_ARGS"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FNaniteRecomputeTangentsFinalizeArgsCS, "/Engine/Private/Nanite/NaniteRecomputeTangents.usf", "FinalizeArgs", SF_Compute);

class FNaniteRecomputeTangentsClearWeldHashCS : public FNaniteRecomputeTangentsShader
{
	DECLARE_GLOBAL_SHADER(FNaniteRecomputeTangentsClearWeldHashCS);
	SHADER_USE_PARAMETER_STRUCT(FNaniteRecomputeTangentsClearWeldHashCS, FNaniteRecomputeTangentsShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, State)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWWeldHash)
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteRecomputeTangentsShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_CLEAR_WELD_HASH"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FNaniteRecomputeTangentsClearWeldHashCS, "/Engine/Private/Nanite/NaniteRecomputeTangents.usf", "ClearWeldHash", SF_Compute);

class FNaniteRecomputeTangentsRecomputeCS : public FNaniteRecomputeTangentsShader
{
	DECLARE_GLOBAL_SHADER(FNaniteRecomputeTangentsRecomputeCS);
	SHADER_USE_PARAMETER_STRUCT(FNaniteRecomputeTangentsRecomputeCS, FNaniteRecomputeTangentsShader);

	class FAbsoluteDim : SHADER_PERMUTATION_BOOL("RECOMPUTE_ABSOLUTE");
	using FPermutationDomain = TShaderPermutationDomain<FAbsoluteDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER(FIntVector4, PageConstants)
		SHADER_PARAMETER(uint32, MaxVisibleClusters)
		SHADER_PARAMETER(uint32, MaterialMode)
		SHADER_PARAMETER(uint32, bStats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, ClusterPageData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, HierarchyBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, VisibleClustersSWHW)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, AssemblyTransforms)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FPackedNaniteView>, InViews)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, RecomputeClusters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWState)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWWeldHash)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWRecomputedNormals)
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteRecomputeTangentsShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_RECOMPUTE"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FNaniteRecomputeTangentsRecomputeCS, "/Engine/Private/Nanite/NaniteRecomputeTangents.usf", "Recompute", SF_Compute);

class FNaniteRecomputeTangentsResolveCS : public FNaniteRecomputeTangentsShader
{
	DECLARE_GLOBAL_SHADER(FNaniteRecomputeTangentsResolveCS);
	SHADER_USE_PARAMETER_STRUCT(FNaniteRecomputeTangentsResolveCS, FNaniteRecomputeTangentsShader);

	using FPermutationDomain = TShaderPermutationDomain<FNaniteRecomputeTangentsRecomputeCS::FAbsoluteDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, bStats)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWState)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, WeldHash)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWRecomputedNormals)
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteRecomputeTangentsShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_RESOLVE"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FNaniteRecomputeTangentsResolveCS, "/Engine/Private/Nanite/NaniteRecomputeTangents.usf", "Resolve", SF_Compute);

class FNaniteRecomputeTangentsPrintStatsCS : public FNaniteRecomputeTangentsShader
{
	DECLARE_GLOBAL_SHADER(FNaniteRecomputeTangentsPrintStatsCS);
	SHADER_USE_PARAMETER_STRUCT(FNaniteRecomputeTangentsPrintStatsCS, FNaniteRecomputeTangentsShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintStruct)
		SHADER_PARAMETER(uint32, MaxClusters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, State)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShaderPrint::IsSupported(Parameters.Platform) && FNaniteRecomputeTangentsShader::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FNaniteRecomputeTangentsShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_PRINT_STATS"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FNaniteRecomputeTangentsPrintStatsCS, "/Engine/Private/Nanite/NaniteRecomputeTangents.usf", "PrintStats", SF_Compute);

ERecomputeTangentsPlacement GetRecomputeTangentsPlacement()
{
	return (ERecomputeTangentsPlacement)FMath::Clamp(GNaniteSkinningRecomputeTangentsPlacement, 0, 2);
}

FRecomputeTangentsAllocation CreateRecomputeTangentsAllocation(FRDGBuilder& GraphBuilder, const FScene& Scene)
{
	const uint32 MaterialMode = (uint32)FMath::Clamp(GNaniteSkinningRecomputeTangents, 0, 2);
	const FSkinningSceneExtension* SkinningExtension = Scene.GetExtensionPtr<FSkinningSceneExtension>();
	const int32 NumCandidatePrimitives = SkinningExtension == nullptr ? 0 :
		((MaterialMode == 1u) ? SkinningExtension->GetNumNaniteHeaders() : SkinningExtension->GetNumNaniteRecomputeTangentsHeaders());

	const TCHAR* SkipReason = nullptr;
	if (MaterialMode == 0u)
	{
		SkipReason = TEXT("disabled (r.Nanite.Skinning.RecomputeTangents 0)");
	}
	else if (!NaniteSkinnedMeshesSupported())
	{
		SkipReason = TEXT("Nanite skinned meshes not supported (r.Nanite.AllowSkinnedMeshes 0)");
	}
	else if (SkinningExtension == nullptr)
	{
		SkipReason = TEXT("no skinning scene extension");
	}
	else if (NumCandidatePrimitives <= 0)
	{
		// No GPU work, no transient allocations and the regular binning shader when no registered Nanite skinned primitive can use the feature
		SkipReason = (MaterialMode == 1u) ? TEXT("no Nanite skinned primitives") : TEXT("no Nanite skinned primitives with a 'Recompute Tangent' LOD0 section");
	}

	if (GNaniteSkinningRecomputeTangentsStats != 0)
	{
		static FString LastStatus;
		const FString Status = SkipReason ? FString::Printf(TEXT("skipped: %s"), SkipReason) : FString::Printf(TEXT("running for %d candidate primitive(s)"), NumCandidatePrimitives);
		if (Status != LastStatus)
		{
			UE_LOGF(LogRenderer, Display, "Nanite recompute tangents: %ls", *Status);
			LastStatus = Status;
		}
	}

	FRecomputeTangentsAllocation Allocation;
	if (SkipReason != nullptr)
	{
		return Allocation;
	}

	// Indirect dispatches are 1D, so keep group counts within the dispatch limit
	Allocation.MaterialMode		= MaterialMode;
	Allocation.MaxClusters		= (uint32)FMath::Clamp(GNaniteSkinningRecomputeTangentsMaxClusters, 1, 65535);
	Allocation.MaxVertices		= (uint32)FMath::Clamp(GNaniteSkinningRecomputeTangentsMaxVertices, 256, 65535 * 64);
	Allocation.ClusterHashSize	= FMath::RoundUpToPowerOfTwo(Allocation.MaxClusters * 2u);
	Allocation.bStats			= GNaniteSkinningRecomputeTangentsStats != 0;

	const float MinScreenSize	= FMath::Max(GNaniteSkinningRecomputeTangentsMinScreenSize, 0.0f);
	const float FadeRange		= MinScreenSize * FMath::Max(GNaniteSkinningRecomputeTangentsFadeRange, 0.0f);
	Allocation.MinScreenSize	= MinScreenSize;
	Allocation.FadeRcpRange		= FadeRange > 1e-6f ? 1.0f / FadeRange : 1e6f;

	RDG_EVENT_SCOPE_STAT(GraphBuilder, NaniteRecomputeTangents, "Nanite::RecomputeTangentsAllocation");

	Allocation.State		= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), RecomputeTangentsStateNumElements), TEXT("Nanite.RecomputeTangents.State"));
	Allocation.Clusters		= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), Allocation.MaxClusters), TEXT("Nanite.RecomputeTangents.Clusters"));
	Allocation.ClusterHash	= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(Allocation.ClusterHashSize * RecomputedNormalsClusterHashStride), TEXT("Nanite.RecomputeTangents.ClusterHash"));

	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Allocation.State), 0u);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Allocation.ClusterHash), 0u);

	return Allocation;
}

void SetRecomputeTangentsAllocateParameters(FRDGBuilder& GraphBuilder, const FRecomputeTangentsAllocation& Allocation, FRecomputeTangentsAllocateParameters& OutParameters)
{
	check(Allocation.IsValid());
	OutParameters.RecomputeMaterialMode		= Allocation.MaterialMode;
	OutParameters.RecomputeMaxClusters		= Allocation.MaxClusters;
	OutParameters.RecomputeMaxVertices		= Allocation.MaxVertices;
	OutParameters.RecomputeClusterHashMask	= Allocation.ClusterHashSize - 1u;
	OutParameters.bRecomputeStats			= Allocation.bStats ? 1u : 0u;
	OutParameters.RecomputeMinScreenSize	= Allocation.MinScreenSize;
	OutParameters.RecomputeFadeRcpRange		= Allocation.FadeRcpRange;
	OutParameters.RWRecomputeState			= GraphBuilder.CreateUAV(Allocation.State);
	OutParameters.RWRecomputeClusters		= GraphBuilder.CreateUAV(Allocation.Clusters);
	OutParameters.RWRecomputeClusterHash	= GraphBuilder.CreateUAV(Allocation.ClusterHash);
}

void RecomputeSkinnedTangents(
	FRDGBuilder& GraphBuilder,
	const FScene& Scene,
	const FViewInfo& View,
	FSceneUniformBuffer& SceneUniformBuffer,
	FRasterResults& RasterResults)
{
	RasterResults.RecomputedNormals = nullptr;
	RasterResults.RecomputedNormalsClusterHash = nullptr;
	RasterResults.RecomputedNormalsClusterHashMask = 0u;
	RasterResults.RecomputedNormalsAllMaterials = 0u;

	// Clusters were selected and allocated by the raster bin count pass (CreateRecomputeTangentsAllocation); nothing to do if the
	// feature was skipped for this frame
	const FRecomputeTangentsAllocation& Allocation = RasterResults.RecomputeTangentsAllocation;
	if (!Allocation.IsValid() || RasterResults.VisibleClustersSWHW == nullptr || RasterResults.MainRasterizeArgsSWHW == nullptr ||
		RasterResults.ViewsBuffer == nullptr || RasterResults.AssemblyTransforms == nullptr)
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, NaniteRecomputeTangents, "Nanite::RecomputeSkinnedTangents");

	const ERDGPassFlags ComputePassFlags = (GNaniteSkinningRecomputeTangentsAsyncCompute != 0 && GSupportsEfficientAsyncCompute) ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

	const uint32 MaterialMode		= Allocation.MaterialMode;
	const uint32 MaxClusters		= Allocation.MaxClusters;
	const uint32 MaxVertices		= Allocation.MaxVertices;
	// Weld hash capacity; FinalizeArgs uses (and clears) only a power of two part of it sized from the allocated vertex count
	const uint32 WeldHashSize		= FMath::RoundUpToPowerOfTwo((uint32)FMath::Clamp(GNaniteSkinningRecomputeTangentsWeldHashSize, 1024, 16 * 1024 * 1024));
	const uint32 RecomputeMode		= (uint32)FMath::Clamp(GNaniteSkinningRecomputeTangentsMode, 0, 1);
	const bool bTwoPassOcclusion	= RasterResults.PostRasterizeArgsSWHW != nullptr;
	const bool bStats				= Allocation.bStats;

	if (bStats)
	{
		// Takes effect from the next frame (the view's ShaderPrint data is set up at the start of the frame)
		ShaderPrint::SetEnabled(true);
		ShaderPrint::RequestSpaceForCharacters(2048);
	}

	FRDGBufferRef StateBuffer			= Allocation.State;
	FRDGBufferRef RecomputeClusters		= Allocation.Clusters;
	FRDGBufferRef ClusterHash			= Allocation.ClusterHash;
	FRDGBufferRef RecomputeArgs			= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(3), TEXT("Nanite.RecomputeTangents.RecomputeArgs"));	// Recompute, Resolve, ClearWeldHash
	FRDGBufferRef WeldHash				= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(WeldHashSize * RecomputedNormalsWeldHashStride), TEXT("Nanite.RecomputeTangents.WeldHash"));
	FRDGBufferRef RecomputedNormals		= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(MaxVertices * RecomputedNormalsVertexStride), TEXT("Nanite.RecomputeTangents.Normals"));

	FRDGBufferUAVRef StateUAV = GraphBuilder.CreateUAV(StateBuffer);

	FRDGBufferSRVRef ClusterPageDataSRV		= Nanite::GStreamingManager.GetClusterPageDataSRV(GraphBuilder);
	FRDGBufferSRVRef HierarchySRV			= Nanite::GStreamingManager.GetHierarchySRV(GraphBuilder);
	FRDGBufferSRVRef VisibleClustersSRV		= GraphBuilder.CreateSRV(RasterResults.VisibleClustersSWHW);
	FRDGBufferSRVRef AssemblyTransformsSRV	= GraphBuilder.CreateSRV(RasterResults.AssemblyTransforms);
	FRDGBufferSRVRef ViewsSRV				= GraphBuilder.CreateSRV(RasterResults.ViewsBuffer);
	TRDGUniformBufferRef<FSceneUniformParameters> SceneUB = SceneUniformBuffer.GetBuffer(GraphBuilder);
	const uint32 MaxVisibleClusters = Nanite::FGlobalResources::GetMaxVisibleClusters();

	// Indirect args for the per-cluster and per-vertex passes, weld hash size for this frame
	{
		FRDGBufferSRVRef MainArgsSRV = GraphBuilder.CreateSRV(RasterResults.MainRasterizeArgsSWHW, PF_R32_UINT);

		auto* PassParameters = GraphBuilder.AllocParameters<FNaniteRecomputeTangentsFinalizeArgsCS::FParameters>();
		PassParameters->MaxClusters					= MaxClusters;
		PassParameters->MaxWeldHashMask				= WeldHashSize - 1u;
		PassParameters->RenderFlags					= RasterResults.RenderFlags;
		PassParameters->bTwoPassOcclusion			= bTwoPassOcclusion ? 1u : 0u;
		PassParameters->bStats						= bStats ? 1u : 0u;
		PassParameters->MainPassRasterizeArgsSWHW	= MainArgsSRV;
		PassParameters->PostPassRasterizeArgsSWHW	= bTwoPassOcclusion ? GraphBuilder.CreateSRV(RasterResults.PostRasterizeArgsSWHW, PF_R32_UINT) : MainArgsSRV;
		PassParameters->RWState						= StateUAV;
		PassParameters->RWRecomputeArgs	= GraphBuilder.CreateUAV(RecomputeArgs, PF_R32_UINT);

		auto ComputeShader = View.ShaderMap->GetShader<FNaniteRecomputeTangentsFinalizeArgsCS>();
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("FinalizeArgs"), ComputePassFlags, ComputeShader, PassParameters, FIntVector(1, 1, 1));
	}

	// Clear the used part of the weld hash (indirect: zero groups when no eligible cluster is visible)
	{
		auto* PassParameters = GraphBuilder.AllocParameters<FNaniteRecomputeTangentsClearWeldHashCS::FParameters>();
		PassParameters->State			= GraphBuilder.CreateSRV(StateBuffer);
		PassParameters->RWWeldHash		= GraphBuilder.CreateUAV(WeldHash);
		PassParameters->IndirectArgs	= RecomputeArgs;

		auto ComputeShader = View.ShaderMap->GetShader<FNaniteRecomputeTangentsClearWeldHashCS>();
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("ClearWeldHash"), ComputePassFlags, ComputeShader, PassParameters, RecomputeArgs, 2u * sizeof(FRHIDispatchIndirectParameters));
	}

	FRDGBufferUAVRef RecomputedNormalsUAV = GraphBuilder.CreateUAV(RecomputedNormals);

	// Skin clusters and accumulate face normals; finalize closed fans, weld open fans
	{
		auto* PassParameters = GraphBuilder.AllocParameters<FNaniteRecomputeTangentsRecomputeCS::FParameters>();
		PassParameters->Scene					= SceneUB;
		PassParameters->PageConstants			= RasterResults.PageConstants;
		PassParameters->MaxVisibleClusters		= MaxVisibleClusters;
		PassParameters->MaterialMode			= MaterialMode;
		PassParameters->bStats					= bStats ? 1u : 0u;
		PassParameters->RWState					= StateUAV;
		PassParameters->ClusterPageData			= ClusterPageDataSRV;
		PassParameters->HierarchyBuffer			= HierarchySRV;
		PassParameters->VisibleClustersSWHW		= VisibleClustersSRV;
		PassParameters->AssemblyTransforms		= AssemblyTransformsSRV;
		PassParameters->InViews					= ViewsSRV;
		PassParameters->RecomputeClusters		= GraphBuilder.CreateSRV(RecomputeClusters);
		PassParameters->RWWeldHash				= GraphBuilder.CreateUAV(WeldHash);
		PassParameters->RWRecomputedNormals		= RecomputedNormalsUAV;
		PassParameters->IndirectArgs			= RecomputeArgs;

		FNaniteRecomputeTangentsRecomputeCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FNaniteRecomputeTangentsRecomputeCS::FAbsoluteDim>(RecomputeMode == 1u);
		auto ComputeShader = View.ShaderMap->GetShader<FNaniteRecomputeTangentsRecomputeCS>(PermutationVector);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Recompute"), ComputePassFlags, ComputeShader, PassParameters, RecomputeArgs, 0u);
	}

	// Resolve welded vertices
	{
		auto* PassParameters = GraphBuilder.AllocParameters<FNaniteRecomputeTangentsResolveCS::FParameters>();
		PassParameters->bStats				= bStats ? 1u : 0u;
		PassParameters->RWState				= StateUAV;
		PassParameters->WeldHash			= GraphBuilder.CreateSRV(WeldHash);
		PassParameters->RWRecomputedNormals	= RecomputedNormalsUAV;
		PassParameters->IndirectArgs		= RecomputeArgs;

		FNaniteRecomputeTangentsResolveCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FNaniteRecomputeTangentsRecomputeCS::FAbsoluteDim>(RecomputeMode == 1u);
		auto ComputeShader = View.ShaderMap->GetShader<FNaniteRecomputeTangentsResolveCS>(PermutationVector);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Resolve"), ComputePassFlags, ComputeShader, PassParameters, RecomputeArgs, sizeof(FRHIDispatchIndirectParameters));
	}

	// On screen counters (graphics queue; ShaderPrint buffers are not async compute safe)
	if (bStats && ShaderPrint::IsEnabled(View.ShaderPrintData))
	{
		auto* PassParameters = GraphBuilder.AllocParameters<FNaniteRecomputeTangentsPrintStatsCS::FParameters>();
		ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, PassParameters->ShaderPrintStruct);
		PassParameters->MaxClusters	= MaxClusters;
		PassParameters->State		= GraphBuilder.CreateSRV(StateBuffer);

		auto ComputeShader = View.ShaderMap->GetShader<FNaniteRecomputeTangentsPrintStatsCS>();
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PrintStats"), ERDGPassFlags::Compute, ComputeShader, PassParameters, FIntVector(1, 1, 1));
	}

	RasterResults.RecomputedNormals					= RecomputedNormals;
	RasterResults.RecomputedNormalsClusterHash		= ClusterHash;
	RasterResults.RecomputedNormalsClusterHashMask	= Allocation.ClusterHashSize - 1u;
	RasterResults.RecomputedNormalsAllMaterials		= (MaterialMode == 1u) ? 1u : 0u;
}

void GetRecomputedNormalsBuffers(
	FRDGBuilder& GraphBuilder,
	const FRasterResults* RasterResults,
	uint32& OutClusterHashMask,
	FRDGBufferSRVRef& OutClusterHash,
	FRDGBufferSRVRef& OutNormals,
	uint32& OutAllMaterials)
{
	if (RasterResults != nullptr && RasterResults->RecomputedNormals != nullptr && RasterResults->RecomputedNormalsClusterHash != nullptr)
	{
		OutClusterHashMask	= RasterResults->RecomputedNormalsClusterHashMask;
		OutClusterHash		= GraphBuilder.CreateSRV(RasterResults->RecomputedNormalsClusterHash);
		OutNormals			= GraphBuilder.CreateSRV(RasterResults->RecomputedNormals);
		OutAllMaterials		= RasterResults->RecomputedNormalsAllMaterials;
	}
	else
	{
		FRDGBufferSRVRef DummySRV = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, 16u));
		OutClusterHashMask	= 0u;
		OutClusterHash		= DummySRV;
		OutNormals			= DummySRV;
		OutAllMaterials		= 0u;
	}
}

void SetRecomputedNormalsShadingParameters(
	FRDGBuilder& GraphBuilder,
	FNaniteShadingUniformParameters& UniformParameters,
	const FRasterResults* RasterResults)
{
	GetRecomputedNormalsBuffers(GraphBuilder, RasterResults, UniformParameters.RecomputedNormalsClusterHashMask, UniformParameters.RecomputedNormalsClusterHash, UniformParameters.RecomputedNormals, UniformParameters.RecomputedNormalsAllMaterials);
}

uint32 GetRecomputedNormalsVisualizeMode()
{
	return (uint32)FMath::Clamp(GNaniteSkinningRecomputeTangentsVisualize, 0, 3);
}

} // namespace Nanite
