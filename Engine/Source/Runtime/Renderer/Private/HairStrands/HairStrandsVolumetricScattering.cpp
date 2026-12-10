// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HairStrandsVolumetricScattering.h"
#include "HairStrandsData.h"
#include "HairStrandsLUT.h"
#include "HairStrandsVisibility.h"
#include "HairStrandsVoxelization.h"

#include "BlueNoise.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"

DECLARE_GPU_STAT(HairStrandsVoxelResolveDirection);
DECLARE_GPU_STAT(HairStrandsVolumetricCollision);
DECLARE_GPU_STAT(HairStrandsVolumetricScatteringFilter);

///////////////////////////////////////////////////////////////////////////////////////////////////

static int32 GHairStrandsMultipleScattering_Octaves = 5;
static float GHairStrandsMultipleScattering_Attenuation = 0.5f;
static float GHairStrandsMultipleScattering_Isotropy = 0.5f;
static float GHairStrandsMultipleScattering_Gain = 1.0f;
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_Octaves(TEXT("r.HairStrands.MultipleScattering.Octaves"), GHairStrandsMultipleScattering_Octaves, TEXT("Number of scattering orders summed by the volumetric hair multiple scattering, in 1..8 (Chiang shading model only, default = 5)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_Attenuation(TEXT("r.HairStrands.MultipleScattering.Attenuation"), GHairStrandsMultipleScattering_Attenuation, TEXT("Per-order scale of the optical depth seen by higher scattering orders, in 0..1 (Chiang shading model only, default = 0.5)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_Isotropy(TEXT("r.HairStrands.MultipleScattering.Isotropy"), GHairStrandsMultipleScattering_Isotropy, TEXT("Per-order rate at which the hair phase function blends towards isotropic, in 0..1 (Chiang shading model only, default = 0.5)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_Gain(TEXT("r.HairStrands.MultipleScattering.Gain"), GHairStrandsMultipleScattering_Gain, TEXT("Scale applied to the albedo of each additional scattering order, in 0..2 (Chiang shading model only, default = 1)"), ECVF_RenderThreadSafe);

static int32 GHairStrandsMultipleScattering_Filter = 1;
static float GHairStrandsMultipleScattering_FilterRadius = 8.f;
static int32 GHairStrandsMultipleScattering_FilterSamples = 8;
static float GHairStrandsMultipleScattering_FilterDepthScale = 200.f;
static float GHairStrandsMultipleScattering_FilterColorScale = 10.f;
static int32 GHairStrandsMultipleScattering_SkySamples = 0;
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_Filter(TEXT("r.HairStrands.MultipleScattering.Filter"), GHairStrandsMultipleScattering_Filter, TEXT("Spatially filter the per-pixel volumetric hair multiple scattering before composition. Set to 0 when a ray reconstruction denoiser consumes the raw signal, since the filter correlates neighbouring pixels (volumetric multiple scattering only, no effect on the reference walk, default = 1)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_FilterRadius(TEXT("r.HairStrands.MultipleScattering.FilterRadius"), GHairStrandsMultipleScattering_FilterRadius, TEXT("Radius in pixels of the volumetric hair multiple scattering filter (default = 8)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_FilterSamples(TEXT("r.HairStrands.MultipleScattering.FilterSamples"), GHairStrandsMultipleScattering_FilterSamples, TEXT("Number of taps of the volumetric hair multiple scattering filter (default = 8)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_FilterDepthScale(TEXT("r.HairStrands.MultipleScattering.FilterDepthScale"), GHairStrandsMultipleScattering_FilterDepthScale, TEXT("Falloff of the volumetric hair multiple scattering filter weight with the squared relative hair depth difference (default = 200)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_FilterColorScale(TEXT("r.HairStrands.MultipleScattering.FilterColorScale"), GHairStrandsMultipleScattering_FilterColorScale, TEXT("Falloff of the volumetric hair multiple scattering filter weight with the squared base color difference (default = 10)"), ECVF_RenderThreadSafe);
static FAutoConsoleVariableRef CVarHairStrandsMultipleScattering_SkySamples(TEXT("r.HairStrands.MultipleScattering.SkySamples"), GHairStrandsMultipleScattering_SkySamples, TEXT("Number of sky directions the volumetric hair multiple scattering is connected to per pixel, 0 = all r.HairStrands.SkyLighting.SampleCount directions (default = 0)"), ECVF_RenderThreadSafe);

FHairStrandsVolumetricScatteringParameters GetHairStrandsVolumetricScatteringParameters()
{
	FHairStrandsVolumetricScatteringParameters Out;
	Out.MultipleScattering_OctaveCount = FMath::Clamp(GHairStrandsMultipleScattering_Octaves, 1, 8);
	Out.MultipleScattering_Attenuation = FMath::Clamp(GHairStrandsMultipleScattering_Attenuation, 0.f, 1.f);
	Out.MultipleScattering_Isotropy    = FMath::Clamp(GHairStrandsMultipleScattering_Isotropy, 0.f, 1.f);
	Out.MultipleScattering_Gain        = FMath::Clamp(GHairStrandsMultipleScattering_Gain, 0.f, 2.f);
	return Out;
}

FHairStrandsVolumetricScatteringParameters GetDefaultHairStrandsVolumetricScatteringParameters()
{
	FHairStrandsVolumetricScatteringParameters Out;
	Out.MultipleScattering_OctaveCount = 1;
	Out.MultipleScattering_Attenuation = 0;
	Out.MultipleScattering_Isotropy    = 0;
	Out.MultipleScattering_Gain        = 0;
	return Out;
}

uint32 GetHairStrandsVolumetricScatteringSkySampleCount()
{
	return uint32(FMath::Max(0, GHairStrandsMultipleScattering_SkySamples));
}

FRDGTextureRef GetHairStrandsVolumetricScatteringAlbedoLUT(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	return IsHairStrandsVolumetricMultipleScatteringEnabled() ? GetHairLUT(GraphBuilder, View, HairLUTType_MeanEnergy) : GSystemTextures.GetVolumetricBlackDummy(GraphBuilder);
}

FRDGTextureRef GetHairStrandsVolumetricCollisionTexture(FRDGBuilder& GraphBuilder, const FHairStrandsVisibilityData* VisibilityData)
{
	return VisibilityData && VisibilityData->VolumetricCollisionTexture ? VisibilityData->VolumetricCollisionTexture : GSystemTextures.GetDefaultTexture2D(GraphBuilder, PF_R32G32B32A32_UINT, 0u);
}

///////////////////////////////////////////////////////////////////////////////////////////////////

class FHairStrandsVolumetricCollisionCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHairStrandsVolumetricCollisionCS);
	SHADER_USE_PARAMETER_STRUCT(FHairStrandsVolumetricCollisionCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FVirtualVoxelParameters, VirtualVoxel)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, NodeIndex)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FPackedHairSample>, NodeData)
		SHADER_PARAMETER(FIntPoint, TileCountXY)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, TileCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint2>, TileDataBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, HairAlbedoLUTTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint4>, OutCollisionTexture)
		RDG_BUFFER_ACCESS(TileIndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

public:
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsHairStrandsVolumetricMultipleScatteringEnabled() && IsHairStrandsSupported(EHairStrandsShaderType::Strands, Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_COLLISION"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_Wave32);
	}
};

IMPLEMENT_GLOBAL_SHADER(FHairStrandsVolumetricCollisionCS, "/Engine/Private/HairStrands/HairStrandsVolumetricScattering.usf", "MainCS", SF_Compute);

class FHairStrandsVolumetricScatteringFilterCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHairStrandsVolumetricScatteringFilterCS);
	SHADER_USE_PARAMETER_STRUCT(FHairStrandsVolumetricScatteringFilterCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FHairStrandsViewUniformParameters, HairStrands)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, InVolumetricScatteringTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, OutVolumetricScatteringTexture)
		SHADER_PARAMETER(uint32, FilterSampleCount)
		SHADER_PARAMETER(float, FilterRadius)
		SHADER_PARAMETER(float, FilterDepthScale)
		SHADER_PARAMETER(float, FilterColorScale)
		RDG_BUFFER_ACCESS(TileIndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

public:
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsHairStrandsVolumetricMultipleScatteringEnabled() && IsHairStrandsSupported(EHairStrandsShaderType::Strands, Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_FILTER"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FHairStrandsVolumetricScatteringFilterCS, "/Engine/Private/HairStrands/HairStrandsVolumetricScattering.usf", "MainCS", SF_Compute);

///////////////////////////////////////////////////////////////////////////////////////////////////

// R11G11B10F packed in R32_UINT (AccumulateHairVolumetricScattering)
static FRDGTextureRef CreateHairVolumetricScatteringTexture(FRDGBuilder& GraphBuilder, const FIntPoint& Extent, const TCHAR* Name)
{
	return GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_R32_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV), Name);
}

void AddHairStrandsVolumetricCollisionPass(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	FHairStrandsVisibilityData& VisibilityData = View.HairStrandsViewData.VisibilityData;
	if (!IsHairStrandsVolumetricMultipleScatteringEnabled() || !VisibilityData.CoverageTexture)
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, HairStrandsVolumetricCollision, "HairStrandsVolumetricCollision");

	const FIntPoint Extent = VisibilityData.CoverageTexture->Desc.Extent;
	VisibilityData.VolumetricScatteringTexture = CreateHairVolumetricScatteringTexture(GraphBuilder, Extent, TEXT("Hair.VolumetricScattering"));
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(VisibilityData.VolumetricScatteringTexture), 0u);

	const bool bHasNodes = VisibilityData.NodeIndex && VisibilityData.NodeData && VisibilityData.TileData.IsValid();
	if (!View.HairStrandsViewData.VirtualVoxelResources.IsValid() || !bHasNodes)
	{
		return;
	}

	VisibilityData.VolumetricCollisionTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_R32G32B32A32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Hair.VolumetricCollision"));

	FHairStrandsVolumetricCollisionCS::FParameters* Parameters = GraphBuilder.AllocParameters<FHairStrandsVolumetricCollisionCS::FParameters>();
	Parameters->View = View.ViewUniformBuffer;
	Parameters->VirtualVoxel = View.HairStrandsViewData.VirtualVoxelResources.UniformBuffer;
	Parameters->BlueNoise = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleDraw);
	Parameters->NodeIndex = VisibilityData.NodeIndex;
	Parameters->NodeData = GraphBuilder.CreateSRV(VisibilityData.NodeData);
	Parameters->HairAlbedoLUTTexture = GetHairStrandsVolumetricScatteringAlbedoLUT(GraphBuilder, View);
	Parameters->OutCollisionTexture = GraphBuilder.CreateUAV(VisibilityData.VolumetricCollisionTexture);

	const FHairStrandsTiles::ETileType TileType = FHairStrandsTiles::ETileType::HairAll;
	Parameters->TileCountXY = VisibilityData.TileData.TileCountXY;
	Parameters->TileCountBuffer = VisibilityData.TileData.TileCountSRV;
	Parameters->TileDataBuffer = VisibilityData.TileData.GetTileBufferSRV(TileType);
	Parameters->TileIndirectArgs = VisibilityData.TileData.TileIndirectDispatchBuffer;

	TShaderMapRef<FHairStrandsVolumetricCollisionCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("HairStrands::VolumetricCollision"),
		ComputeShader,
		Parameters,
		Parameters->TileIndirectArgs,
		FHairStrandsTiles::GetIndirectDispatchArgOffset(TileType));
}

void RenderHairStrandsVolumetricScatteringFilter(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views)
{
	if (!IsHairStrandsVolumetricMultipleScatteringEnabled() || GHairStrandsMultipleScattering_Filter <= 0)
	{
		return;
	}

	for (FViewInfo& View : Views)
	{
		FHairStrandsVisibilityData& VisibilityData = View.HairStrandsViewData.VisibilityData;
		if (!HairStrands::HasViewHairStrandsData(View) || !VisibilityData.VolumetricScatteringTexture || !VisibilityData.TileData.IsValid())
		{
			continue;
		}
		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
		RDG_EVENT_SCOPE_STAT(GraphBuilder, HairStrandsVolumetricScatteringFilter, "HairStrandsVolumetricScatteringFilter");

		VisibilityData.VolumetricScatteringFilteredTexture = CreateHairVolumetricScatteringTexture(GraphBuilder, VisibilityData.VolumetricScatteringTexture->Desc.Extent, TEXT("Hair.VolumetricScatteringFiltered"));

		const FHairStrandsTiles::ETileType TileType = FHairStrandsTiles::ETileType::HairAll;
		FHairStrandsVolumetricScatteringFilterCS::FParameters* Parameters = GraphBuilder.AllocParameters<FHairStrandsVolumetricScatteringFilterCS::FParameters>();
		Parameters->View = View.ViewUniformBuffer;
		Parameters->HairStrands = View.HairStrandsViewData.UniformBuffer;
		Parameters->InVolumetricScatteringTexture = VisibilityData.VolumetricScatteringTexture;
		Parameters->OutVolumetricScatteringTexture = GraphBuilder.CreateUAV(VisibilityData.VolumetricScatteringFilteredTexture);
		Parameters->FilterSampleCount = uint32(FMath::Clamp(GHairStrandsMultipleScattering_FilterSamples, 0, 64));
		Parameters->FilterRadius = FMath::Max(0.f, GHairStrandsMultipleScattering_FilterRadius);
		Parameters->FilterDepthScale = FMath::Max(0.f, GHairStrandsMultipleScattering_FilterDepthScale);
		Parameters->FilterColorScale = FMath::Max(0.f, GHairStrandsMultipleScattering_FilterColorScale);
		Parameters->TileIndirectArgs = VisibilityData.TileData.TileIndirectDispatchBuffer;

		TShaderMapRef<FHairStrandsVolumetricScatteringFilterCS> ComputeShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("HairStrands::VolumetricScatteringFilter(Samples:%d)", Parameters->FilterSampleCount),
			ComputeShader,
			Parameters,
			VisibilityData.TileData.TileIndirectDispatchBuffer,
			FHairStrandsTiles::GetIndirectDispatchArgOffset(TileType));
	}
}

FRDGTextureUAVRef GetHairStrandsVolumetricScatteringUAV(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	if (!IsHairStrandsVolumetricMultipleScatteringEnabled())
	{
		return nullptr;
	}

	FRDGTextureRef Texture = View.HairStrandsViewData.VisibilityData.VolumetricScatteringTexture;
	if (!Texture)
	{
		Texture = CreateHairVolumetricScatteringTexture(GraphBuilder, FIntPoint(1, 1), TEXT("Hair.VolumetricScatteringDummy"));
	}
	return GraphBuilder.CreateUAV(Texture);
}

///////////////////////////////////////////////////////////////////////////////////////////////////

// Transient signed accumulator for the strand direction of every voxel of the page pool: 3 int32 per voxel.
// Addressed as 3 * (PageIndex * VoxelCountPerPage + LinearVoxelCoord).
FRDGBufferRef AllocateHairStrandsVoxelDirectionAccumulationBuffer(FRDGBuilder& GraphBuilder, const FHairStrandsVoxelResources& VoxelResources)
{
	if (!IsHairStrandsVolumetricMultipleScatteringEnabled())
	{
		return nullptr;
	}

	const uint32 PageResolution = VoxelResources.Parameters.Common.PageResolution;
	const uint32 VoxelCountPerPage = PageResolution * PageResolution * PageResolution;
	const uint32 VoxelCount = VoxelResources.Parameters.Common.PageCount * VoxelCountPerPage;
	return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(int32), 3 * VoxelCount), TEXT("Hair.VoxelDirectionAccumulationBuffer"));
}

class FVirtualVoxelResolveDirectionCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FVirtualVoxelResolveDirectionCS);
	SHADER_USE_PARAMETER_STRUCT(FVirtualVoxelResolveDirectionCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FHairStrandsVoxelCommonParameters, VirtualVoxelParams)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer, PageIndexGlobalCounter)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<int>, DirectionBuffer)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture3D<uint>, InPageTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D, OutPageAttributeTexture)
		RDG_BUFFER_ACCESS(IndirectDispatchBuffer, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

public:
	static FIntVector GetGroupSize() { return GetHairStrandsVoxelPageGroupSize(); }
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return IsHairStrandsVolumetricMultipleScatteringEnabled() && IsHairStrandsSupported(EHairStrandsShaderType::Strands, Parameters.Platform); }
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_RESOLVE_DIRECTION"), 1);
		OutEnvironment.SetDefine(TEXT("GROUP_SIZE_X"), GetGroupSize().X);
		OutEnvironment.SetDefine(TEXT("GROUP_SIZE_Y"), GetGroupSize().Y);
		OutEnvironment.SetDefine(TEXT("GROUP_SIZE_Z"), GetGroupSize().Z);
	}
};

IMPLEMENT_GLOBAL_SHADER(FVirtualVoxelResolveDirectionCS, "/Engine/Private/HairStrands/HairStrandsVoxelRasterCompute.usf", "ResolveDirectionCS", SF_Compute);

// Resolves the transient direction and coherence into the voxel attribute texture.
void AddHairStrandsVoxelResolveDirectionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FHairStrandsVoxelResources& VoxelResources,
	FRDGBufferRef DirectionAccumulationBuffer)
{
	if (DirectionAccumulationBuffer == nullptr)
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, HairStrandsVoxelResolveDirection, "HairStrandsVoxelResolveDirection");

	FVirtualVoxelResolveDirectionCS::FParameters* Parameters = GraphBuilder.AllocParameters<FVirtualVoxelResolveDirectionCS::FParameters>();
	Parameters->VirtualVoxelParams = VoxelResources.Parameters.Common;
	Parameters->PageIndexGlobalCounter = GraphBuilder.CreateSRV(VoxelResources.PageIndexGlobalCounter, PF_R32_UINT);
	Parameters->DirectionBuffer = GraphBuilder.CreateSRV(DirectionAccumulationBuffer, PF_R32_SINT);
	Parameters->InPageTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(VoxelResources.PageTexture, 0));
	Parameters->OutPageAttributeTexture = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(VoxelResources.PageAttributeTexture));
	Parameters->IndirectDispatchBuffer = VoxelResources.IndirectArgsBuffer;

	TShaderMapRef<FVirtualVoxelResolveDirectionCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("HairStrands::VoxelResolveDirection"),
		ComputeShader,
		Parameters,
		Parameters->IndirectDispatchBuffer,
		0);
}
