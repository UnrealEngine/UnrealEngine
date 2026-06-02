// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatViewExtension.h"
#include "GaussianSplatRenderResource.h"

#include "SceneView.h"
#include "SceneInterface.h"
#include "PrimitiveSceneInfo.h"

#include "GPUSort.h"
#include "ScreenPass.h"
#include "ShaderCompilerCore.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "GaussianSplatComponent.h"
#include "GaussianSplatInverseToneCurveLUT.h"
#include "GaussianSplatSceneViewExtensionModule.h"
#include "PixelShaderUtils.h"
#include "RHIStaticStates.h"
#include "Containers/SortedMap.h"

#define INVALID_ID 0xFFFFFFFF

static TAutoConsoleVariable<int32> CVarGaussianSplatDebug(
	TEXT("r.GaussianSplat.Debug"),
	0,
	TEXT("Enables debugging environment (default = 0)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatTileSize(
	TEXT("r.GaussianSplat.TileSize"),
	8,
	TEXT("The dimension for tiled rasterization (default = 8)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatNumSplats(
	TEXT("r.GaussianSplat.NumSplats"),
	-1,
	TEXT("The maximum number of splats to support (default = -1 is unbounded)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatMaxSplatOverlap(
	TEXT("r.GaussianSplat.MaxSplatOverlap"),
	16,
	TEXT("The maximum number of splat overlap to support (default = 16)\n")
	TEXT("Presented as the high-water mark for splat budget allocation: NumSplats * MaxSplatOverlap"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatHardwareRasterization(
	TEXT("r.GaussianSplat.HardwareRasterization"),
	1,
	TEXT("Use hardware rasterization (VS+PS) instead of tiled compute (default = 1)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatGPUDrivenPipeline(
	TEXT("r.GaussianSplat.GPUDrivenPipeline"),
	0,
	TEXT("Enables GPU-Driven Pipeline (default = 0)"),
	ECVF_RenderThreadSafe);

DECLARE_GPU_STAT(GaussianSplat);

namespace
{
	static uint32 GetUniqueID(const UGaussianSplatComponent* Component)
	{
		return IsValid(Component->Asset) ? Component->GetUniqueID() : INVALID_ID;
	}

	int32 GetTileSize()
	{
		return FMath::Max(CVarGaussianSplatTileSize.GetValueOnRenderThread(), 1);
	}

	int32 GetMaxSplatOverlap()
	{
		return FMath::Max(CVarGaussianSplatMaxSplatOverlap.GetValueOnRenderThread(), 1);
	}

	bool IsDebug()
	{
		return CVarGaussianSplatDebug.GetValueOnRenderThread() != 0;
	}

	bool IsHardwareRasterization()
	{
		return CVarGaussianSplatHardwareRasterization.GetValueOnRenderThread() != 0;
	}

	bool IsGPUDrivenPipeline()
	{
		return CVarGaussianSplatHardwareRasterization.GetValueOnRenderThread() != 0 &&
			CVarGaussianSplatGPUDrivenPipeline.GetValueOnRenderThread() != 0;
	}
}

FGaussianSplatViewExtension::FGaussianSplatViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld)
	: FWorldSceneViewExtension(AutoRegister, InWorld)
{
}

FGaussianSplatViewExtension::~FGaussianSplatViewExtension()
{
	RenderProxy_RenderThread.Reset();
}

class FGaussianSplatRenderProxy
{
public:
	FGaussianSplatRenderProxy() = default;

	FGaussianSplatRenderProxy(const UGaussianSplatComponent* Component)
	{
		SplatID = Component->GetUniqueID();
		UGaussianSplat* GaussianSplat = Component->Asset;
		TSharedPtr<FGaussianSplatRenderResource> Resource = GaussianSplat->GetResource();

		NumSplats = GaussianSplat->GetNumSplats();
		SHDegree = Resource->GetSHDegree();
		SHCoordinateSpace = GaussianSplat->GetSHCoordinateSpace();

		int32 NumSplatsCVar = CVarGaussianSplatNumSplats.GetValueOnGameThread();
		if (NumSplatsCVar > 0)
		{
			NumSplats = FMath::Min(uint32(NumSplatsCVar), NumSplats);
		}

		// Extract compression values
		const FSharedStruct& CpuData = Resource->GetCpuData();
		const FGaussianSplatFormatQuantized* QuantizedFormat = CpuData.GetPtr<FGaussianSplatFormatQuantized>();
		BufferFormat = QuantizedFormat != nullptr ? 1u : 0u;
		if (QuantizedFormat)
		{
			PositionScale = QuantizedFormat->PositionScaleBias[0];
			PositionBias  = QuantizedFormat->PositionScaleBias[1];
			ScaleScale    = QuantizedFormat->ScaleScaleBias[0];
			ScaleBias     = QuantizedFormat->ScaleScaleBias[1];
			ColorScale    = QuantizedFormat->ColorScaleBias[0];
			ColorBias     = QuantizedFormat->ColorScaleBias[1];
			SHScale       = QuantizedFormat->SHScaleBias[0];
			SHBias        = QuantizedFormat->SHScaleBias[1];
		}

		LocalToWorld = FMatrix44f(Component->GetComponentTransform().ToMatrixWithScale());
		WorldToLocal = LocalToWorld.Inverse();

		PointScaleFactor = Component->PointScaleFactor;
		OpacityScale     = Component->OpacityScale;

		InverseToneCurveStrength = Component->bInvertToneCurve ? Component->InverseToneCurveStrength : 0.0f;
		bInvertExpandGamutLUT = Component->bInvertExpandGamut;
	}

	int32 SplatID;
	uint32 NumSplats;
	int32  SHDegree;
	EGaussianSplatCoordinateSpace SHCoordinateSpace;

	TRefCountPtr<FRDGPooledBuffer> GpuBuffer; // set on render thread in RegisterComponent
	uint32 GpuDataStride;
	uint32 BufferFormat;

	FVector3f PositionScale = FVector3f::One();
	FVector3f PositionBias  = FVector3f::Zero();
	FVector3f ScaleScale	= FVector3f::One();
	FVector3f ScaleBias		= FVector3f::Zero();
	FVector3f SHScale		= FVector3f::One();
	FVector3f SHBias		= FVector3f::Zero();
	FVector4f ColorScale	= FVector4f::One();
	FVector4f ColorBias		= FVector4f::Zero();

	FMatrix44f LocalToWorld;
	FMatrix44f WorldToLocal;

	float PointScaleFactor = 1.0f;
	float OpacityScale = 1.0f;

	bool bVisible = true;
	float InverseToneCurveStrength = 0.0f;
	bool bInvertExpandGamutLUT = true;
};

FGaussianSplatRenderProxy* CreateRenderProxy(const UGaussianSplatComponent* Component)
{
	return new FGaussianSplatRenderProxy(Component);
}

void FGaussianSplatViewExtension::SetupViewFamily(FSceneViewFamily& InViewFamily)
{
	// Update render-thread transform data
	for (const UGaussianSplatComponent* Component : RegisteredComponents)
	{
		const uint32 UniqueID = GetUniqueID(Component);
		if (UniqueID != INVALID_ID)
		{
			FMatrix44f LocalToWorld = FMatrix44f(Component->GetComponentTransform().ToMatrixWithScale());
			FMatrix44f WorldToLocal = FMatrix44f(Component->GetComponentTransform().ToMatrixWithScale().Inverse());
			bool bVisible = Component->ShouldRender();
			const float PointScaleFactor = Component->PointScaleFactor;
			const float OpacityScale = Component->OpacityScale;
			float InverseToneCurveStrength = Component->bInvertToneCurve ? Component->InverseToneCurveStrength : 0.0f;
			bool bInvertExpandGamutLUT = Component->bInvertExpandGamut;

			ENQUEUE_RENDER_COMMAND(FCreateGaussianSplatRenderProxy)(
				[
					WeakThis = AsWeak(),
					UniqueID,
					LocalToWorld,
					WorldToLocal,
					bVisible,
					PointScaleFactor,
					OpacityScale,
					InverseToneCurveStrength,
					bInvertExpandGamutLUT
				](FRHICommandList& RHICmdList)
				{
					TSharedPtr<FGaussianSplatViewExtension> This = StaticCastWeakPtr<FGaussianSplatViewExtension>(WeakThis).Pin();
					if (This.IsValid())
					{
						if (TUniquePtr<FGaussianSplatRenderProxy>* Proxy = This->RenderProxy_RenderThread.Find(UniqueID))
						{
							(*Proxy)->LocalToWorld = LocalToWorld;
							(*Proxy)->WorldToLocal = WorldToLocal;
							(*Proxy)->bVisible = bVisible;
							(*Proxy)->PointScaleFactor = PointScaleFactor;
							(*Proxy)->OpacityScale = OpacityScale;
							(*Proxy)->InverseToneCurveStrength = InverseToneCurveStrength;
							(*Proxy)->bInvertExpandGamutLUT = bInvertExpandGamutLUT;
						}
					}
				}
			);
		}
	}
}

void FGaussianSplatViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	//if (PassId == EPostProcessingPass::VisualizeDepthOfField)
	if (PassId == EPostProcessingPass::BeforeDOF)
	{
		if (GaussianSplat::IsEnabled() && View.Family && View.Family->Scene && View.Family->Scene->GetShadingPath() == EShadingPath::Deferred)
		{
			InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FGaussianSplatViewExtension::PostProcessPass_RenderThread));
		}
	}
}

bool FGaussianSplatViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	if (!FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context))
	{
		return false;
	}

	if (Context.Scene && Context.Scene->GetShadingPath() != EShadingPath::Deferred)
	{
		return false;
	}

	return true;
}

FScreenPassTexture FGaussianSplatViewExtension::PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& InOutInputs)
{
	FScreenPassTextureSlice SceneColorSlice = InOutInputs.GetInput(EPostProcessMaterialInput::SceneColor);
	check(SceneColorSlice.IsValid());

	FScreenPassTexture SceneColor(SceneColorSlice);

	FScreenPassRenderTarget Output = InOutInputs.OverrideOutput;

	if (IsHardwareRasterization())
	{
		if (!Output.IsValid())
		{
			Output = FScreenPassRenderTarget(SceneColor.Texture, SceneColor.ViewRect, View.GetOverwriteLoadAction());
		}
		else
		{
			AddDrawTexturePass(GraphBuilder, View, SceneColorSlice, Output);
		}

		FRDGTextureRef SceneDepthTexture = InOutInputs.SceneTextures.SceneTextures->GetContents()->SceneDepthTexture;
		Render(GraphBuilder, View, Output, SceneDepthTexture);
	}
	else
	{
		// Always render into our own intermediate that has TexCreate_UAV (required by the tiled
		// compute path). OverrideOutput is typically ViewFamilyTexture which lacks UAV support,
		// so we never bind it directly to Render(). If it is provided we blit into it afterward.
		FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
			SceneColor.Texture->Desc.Extent,
			SceneColor.Texture->Desc.Format,
			//FClearValueBinding::Black,
			FClearValueBinding::Transparent,
			TexCreate_ShaderResource | TexCreate_RenderTargetable | TexCreate_UAV);
		FRDGTextureRef ColorTexture = GraphBuilder.CreateTexture(ColorDesc, TEXT("GaussianSplat.Color"));
		// Copy SceneColor into the intermediate so splats composite on top of the scene.
		AddCopyTexturePass(GraphBuilder, SceneColor.Texture, ColorTexture);

		FScreenPassRenderTarget ColorRT(ColorTexture, SceneColor.ViewRect, ERenderTargetLoadAction::ELoad);

		FRDGTextureRef SceneDepthTexture = InOutInputs.SceneTextures.SceneTextures->GetContents()->SceneDepthTexture;
		Render(GraphBuilder, View, ColorRT, SceneDepthTexture);

		// Write the composited result to the engine's expected output.
		if (Output.IsValid())
		{
			AddDrawTexturePass(GraphBuilder, View, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(ColorTexture, SceneColor.ViewRect)), Output);
		}
		else
		{
			Output = ColorRT;
		}
	}

	return MoveTemp(Output);
}

struct FShadedGaussianSplatData
{
	FVector4f Position;
	FVector4f Axes;
	FVector4f Color;
};

class FShadeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FShadeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FShadeGaussianSplatCS, FGlobalShader);

	// Permutations
	class FCoordinateSpace : SHADER_PERMUTATION_INT ("COORDINATE_SPACE", 3);
	class FGpuDrivenPipeline : SHADER_PERMUTATION_BOOL("GAUSSIAN_SPLAT_GPU_DRIVEN_PIPELINE");
	using FPermutationDomain = TShaderPermutationDomain<FCoordinateSpace, FGpuDrivenPipeline>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Transform data
		SHADER_PARAMETER(FMatrix44f, LocalToWorld)
		SHADER_PARAMETER(FMatrix44f, WorldToLocal)

		// Buffer data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, GaussianSplatBuffer)

		// Compression
		SHADER_PARAMETER(uint32, BufferFormat)
		SHADER_PARAMETER(uint32, BufferStride)
		SHADER_PARAMETER(FVector3f, PositionScale)
		SHADER_PARAMETER(FVector3f, PositionBias)
		SHADER_PARAMETER(FVector3f, ScaleScale)
		SHADER_PARAMETER(FVector3f, ScaleBias)
		SHADER_PARAMETER(FVector3f, SHScale)
		SHADER_PARAMETER(FVector3f, SHBias)
		SHADER_PARAMETER(FVector4f, ColorScale)
		SHADER_PARAMETER(FVector4f, ColorBias)

		// Per-component overrides
		SHADER_PARAMETER(float, PointScaleFactor)
		SHADER_PARAMETER(float, OpacityScale)

		// Lighting
		SHADER_PARAMETER(uint32, SHDegree)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FShadedGaussianSplatData>, RWShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSplatCount)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FGpuDrivenPipeline>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
		}
	}
};

IMPLEMENT_GLOBAL_SHADER(FShadeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatShading.usf", "MainCS", SF_Compute);

// Applies the inverse tone curve to the splat scratch, then composites onto SceneColor
// via ROP premultiplied alpha-over with transmittance carried in .a to match UE
// SceneColor convention.
class FInverseToneCurvePostBlendPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FInverseToneCurvePostBlendPS);
	SHADER_USE_PARAMETER_STRUCT(FInverseToneCurvePostBlendPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, SplatColor)
		SHADER_PARAMETER_TEXTURE(Texture3D, InverseToneCurveLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, InverseToneCurveLUTSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(float, Strength)
		SHADER_PARAMETER(float, InverseToneCurveLUTEdge)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FInverseToneCurvePostBlendPS, "/Plugin/GaussianSplat/Private/GaussianSplatInverseToneCurvePostBlend.usf", "MainPS", SF_Pixel);

struct FTileCountDebugData
{
	FIntPoint Tile0;
	FIntPoint Tile1;
};

class FTileCountGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FTileCountGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FTileCountGaussianSplatCS, FGlobalShader);

	// Permutations
	class FShaderDebug : SHADER_PERMUTATION_BOOL("SHADER_DEBUG");
	using FPermutationDomain = TShaderPermutationDomain<FShaderDebug>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWTileCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWMinDepthPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWMaxDepthPerTileBuffer)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FTileCountDebugData>, RWTileDebugBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FTileCountGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatTileCount.usf", "MainCS", SF_Compute);

class FPrefixSumGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPrefixSumGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FPrefixSumGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, NumItems)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, ItemBuffer)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWPrefixSumBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 1024; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
		OutEnvironment.SetDefine(TEXT("NUM_THREADS_PER_GROUP"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FPrefixSumGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatPrefixSum.usf", "MainCS", SF_Compute);

class FFillSplatIndexListGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FFillSplatIndexListGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FFillSplatIndexListGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatOffsetPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MinDepthPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MaxDepthPerTileBuffer)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWNumSplatsPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortKeyBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSplatIndexBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FFillSplatIndexListGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatFillSplatIndexBuffer.usf", "MainCS", SF_Compute);

class FPresortGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPresortGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FPresortGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortKeys)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortValues)

		// Optional GPU-Driven Pipeline binding
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FPresortGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatPresorting.usf", "MainCS", SF_Compute);

class FGaussianSplatPresortIndirectArgsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGaussianSplatPresortIndirectArgsCS);
	SHADER_USE_PARAMETER_STRUCT(FGaussianSplatPresortIndirectArgsCS, FGlobalShader);

	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWPresortIndirectArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWDrawIndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), FPresortGaussianSplatCS::GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FGaussianSplatPresortIndirectArgsCS, "/Plugin/GaussianSplat/Private/GaussianSplatPresortIndirectArgs.usf", "MainCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FGPUSortPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteKeySRVs0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteKeySRVs1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteKeyUAVs0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteKeyUAVs1)

	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteValueSRVs0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteValueSRVs1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteValueUAVs0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteValueUAVs1)

	// Bound only on the indirect path (SortGPUBuffersIndirect); left null for the direct path.
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatCountSRV)
END_SHADER_PARAMETER_STRUCT()

class FRasterizeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRasterizeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FRasterizeGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint32>, SortedIndexBuffer)

		// Output
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColorTexture)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize2D() { return 8; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_2D"), GetThreadGroupSize2D());
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRasterizeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatRasterization.usf", "MainCS", SF_Compute);

class FTileRasterizeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FTileRasterizeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FTileRasterizeGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, NumSplatsPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatOffsetPerTileBuffer)

		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatIndexBuffer)

		// Output
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColorTexture)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize2D() { return 8; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_2D"), GetThreadGroupSize2D());
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTileRasterizeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatTileRasterize.usf", "MainCS", SF_Compute);

class FHardwareRasterizeGaussianSplatVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatVS);
	SHADER_USE_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SortedIndexBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

class FHardwareRasterizeGaussianSplatPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatPS);
	SHADER_USE_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeGaussianSplatVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeGaussianSplatPS::FParameters, PS)
	RDG_BUFFER_ACCESS(DrawIndirectArgs, ERHIAccess::IndirectArgs)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatVS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS", SF_Pixel);

FIntPoint CalcTileDimension(const FSceneView& View)
{
	FIntRect ViewRect = View.UnscaledViewRect;
	FIntPoint TileDimension = FIntPoint(
		FMath::DivideAndRoundUp(ViewRect.Width(), GetTileSize()),
		FMath::DivideAndRoundUp(ViewRect.Height(), GetTileSize())
	);
	return TileDimension;
}

uint32 CalcTiles(const FSceneView& View)
{
	FIntRect ViewRect = View.UnscaledViewRect;
	const int32 TilesX = FMath::DivideAndRoundUp(ViewRect.Width(), GetTileSize());
	const int32 TilesY = FMath::DivideAndRoundUp(ViewRect.Height(), GetTileSize());
	const uint32 NumTiles = TilesX * TilesY;
	return NumTiles;
}

void RasterizeHardware(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FRDGTextureRef SceneDepthTexture,
	uint32 NumSplats,
	FRDGBufferRef ShadedGaussianSplatBuffer,
	const FScreenPassRenderTarget& Output,
	FRDGBufferRef SplatCountBuffer,
	ERenderTargetLoadAction ColorLoadAction = ERenderTargetLoadAction::ELoad
)
{
	const bool bGpuDrivenPipeline = IsGPUDrivenPipeline();
	checkf(!bGpuDrivenPipeline || SplatCountBuffer, TEXT("GaussianSplat GPU-driven pipeline requires SplatCountBuffer"));

	// Build sort key-value structures
	FRDGBufferRef SortKeyBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats),
		TEXT("GaussianSplat.SortKeyBuffer")
	);
	FRDGBufferRef SplatIndexBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats),
		TEXT("GaussianSplat.SplatIndexBuffer")
	);
	const uint32 SortElementCount = NumSplats;
	FRDGBufferRef DrawIndirectArgs = nullptr;

	{
		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());

		FRDGBufferRef PresortIndirectArgs = nullptr;
		if (bGpuDrivenPipeline)
		{
			PresortIndirectArgs = GraphBuilder.CreateBuffer(
				FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(1),
				TEXT("GaussianSplat.PresortIndirectArgs")
			);
			DrawIndirectArgs = GraphBuilder.CreateBuffer(
				FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(1),
				TEXT("GaussianSplat.DrawIndirectArgs")
			);

			FGaussianSplatPresortIndirectArgsCS::FParameters* Parameters =
				GraphBuilder.AllocParameters<FGaussianSplatPresortIndirectArgsCS::FParameters>();
			Parameters->SplatCountBuffer = GraphBuilder.CreateSRV(SplatCountBuffer, PF_R32_UINT);
			Parameters->RWPresortIndirectArgs = GraphBuilder.CreateUAV(PresortIndirectArgs, PF_R32_UINT);
			Parameters->RWDrawIndirectArgs = GraphBuilder.CreateUAV(DrawIndirectArgs, PF_R32_UINT);

			TShaderMapRef<FGaussianSplatPresortIndirectArgsCS> SetupCS(ShaderMap);
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GaussianSplat.IndirectArgsSetup"),
				SetupCS,
				Parameters,
				FIntVector(1, 1, 1));
		}

		TShaderMapRef<FPresortGaussianSplatCS> ComputeShader(ShaderMap);
		FPresortGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPresortGaussianSplatCS::FParameters>();
		{
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->RWSortKeys = GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT);
			PassParameters->RWSortValues = GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT);
			PassParameters->IndirectArgs = PresortIndirectArgs;
		}

		if (PresortIndirectArgs != nullptr)
		{
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GaussianSplat.Presort (Indirect)"),
				ComputeShader,
				PassParameters,
				PresortIndirectArgs,
				0);
		}
		else
		{
			FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FPresortGaussianSplatCS::GetThreadGroupSize1D());
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.Presort"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
		}
	}

	// Back-to-front sort
	FRDGBufferRef GPUSortKeysBuffer[] = {
		SortKeyBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortKeys1")),
	};
	FRDGBufferRef GPUSortValuesBuffer[] = {
		SplatIndexBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortValues1")),
	};
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT), 0);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT), 0);

	const uint32 KeyMask = 0xFFFFFFFF;
	const int32 SortedBufferIndex = GetGPUSortPassCount(KeyMask) % 2;

	{
		FGPUSortPassParameters* PassParameters = GraphBuilder.AllocParameters<FGPUSortPassParameters>();
		PassParameters->RemoteKeySRVs0 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[0], PF_R32_UINT);
		PassParameters->RemoteKeySRVs1 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[1], PF_R32_UINT);
		PassParameters->RemoteKeyUAVs0 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[0], PF_R32_UINT);
		PassParameters->RemoteKeyUAVs1 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT);
		PassParameters->RemoteValueSRVs0 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[0], PF_R32_UINT);
		PassParameters->RemoteValueSRVs1 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[1], PF_R32_UINT);
		PassParameters->RemoteValueUAVs0 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[0], PF_R32_UINT);
		PassParameters->RemoteValueUAVs1 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT);
		PassParameters->SplatCountSRV = SplatCountBuffer ? GraphBuilder.CreateSRV(SplatCountBuffer, PF_R32_UINT) : nullptr;

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.SortGPU%s", SplatCountBuffer ? TEXT(".Indirect") : TEXT("")),
			PassParameters,
			ERDGPassFlags::Compute,
			[PassParameters, bGpuDrivenPipeline, SortElementCount, KeyMask, SortedBufferIndex, FeatureLevel = View.FeatureLevel]
			(FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGPUSortBuffers SortBuffers;
				SortBuffers.RemoteKeySRVs[0] = PassParameters->RemoteKeySRVs0->GetRHI();
				SortBuffers.RemoteKeySRVs[1] = PassParameters->RemoteKeySRVs1->GetRHI();
				SortBuffers.RemoteKeyUAVs[0] = PassParameters->RemoteKeyUAVs0->GetRHI();
				SortBuffers.RemoteKeyUAVs[1] = PassParameters->RemoteKeyUAVs1->GetRHI();
				SortBuffers.RemoteValueSRVs[0] = PassParameters->RemoteValueSRVs0->GetRHI();
				SortBuffers.RemoteValueSRVs[1] = PassParameters->RemoteValueSRVs1->GetRHI();
				SortBuffers.RemoteValueUAVs[0] = PassParameters->RemoteValueUAVs0->GetRHI();
				SortBuffers.RemoteValueUAVs[1] = PassParameters->RemoteValueUAVs1->GetRHI();

				const int32 ResultIndex = bGpuDrivenPipeline
					? SortGPUBuffersIndirect(RHICmdList, SortBuffers, 0, KeyMask, PassParameters->SplatCountSRV->GetRHI(), FeatureLevel)
					: SortGPUBuffers(RHICmdList, SortBuffers, 0, KeyMask, SortElementCount, FeatureLevel);
				check(ResultIndex == SortedBufferIndex);
			});
	}

	// Rasterization
	{
		TShaderMapRef<FHardwareRasterizeGaussianSplatVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		TShaderMapRef<FHardwareRasterizeGaussianSplatPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));

		FHardwareRasterizeGaussianSplatPassParameters* PassParameters = GraphBuilder.AllocParameters<FHardwareRasterizeGaussianSplatPassParameters>();
		{
			PassParameters->VS.View = View.ViewUniformBuffer;
			PassParameters->VS.ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->VS.SortedIndexBuffer = GraphBuilder.CreateSRV(GPUSortValuesBuffer[SortedBufferIndex], PF_R32_UINT);
			PassParameters->PS.View = View.ViewUniformBuffer;
			PassParameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ColorLoadAction);
			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthRead_StencilNop);

			// Optional GPU-Driven Pipeline binding
			PassParameters->DrawIndirectArgs = DrawIndirectArgs;
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.HardwareRasterize"),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, bGpuDrivenPipeline, NumSplats, VertexShader, PixelShader, ViewRect = Output.ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

				// Color uses standard premultiplied alpha-over; alpha multiplies transmittances
				// (Dst.a = Dst.a * (1 - Src.a)) to match UE SceneColor convention.
				GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_InverseSourceAlpha>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

				RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

				if (PassParameters->DrawIndirectArgs != nullptr)
				{
					PassParameters->DrawIndirectArgs->MarkResourceAsUsed();
					RHICmdList.DrawPrimitiveIndirect(PassParameters->DrawIndirectArgs->GetIndirectRHICallBuffer(), 0);
				}
				else
				{
					// 2 triangles (triangle strip, 4 vertices) per splat instance
					RHICmdList.DrawPrimitive(0, 2, NumSplats);
				}
			}
		);
	}
}

void RasterizeTiledCompute(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	uint32 NumSplats,
	FRDGBufferRef ShadedGaussianSplatBuffer,
	const FScreenPassRenderTarget& Output
)
{
	FIntPoint TileDimension = CalcTileDimension(View);
	uint32 NumTiles = TileDimension.X * TileDimension.Y;

	FRDGBufferRef TileCountBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.TileCount")
	);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(TileCountBuffer, PF_R32_UINT), 0);

	FRDGBufferRef MinDepthPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.MinDepthPerTile")
	);
	const uint32 asuint_FLOAT_MAX = 0x7F7FFFFF;
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(MinDepthPerTileBuffer, PF_R32_UINT), asuint_FLOAT_MAX);

	FRDGBufferRef MaxDepthPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.MaxDepthPerTile")
	);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(MaxDepthPerTileBuffer, PF_R32_UINT), 0);

	FRDGBufferRef TileDebugBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(FShadedGaussianSplatData), NumSplats),
		TEXT("GaussianSplat.TileDebugBuffer")
	);

	{
		FTileCountGaussianSplatCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FTileCountGaussianSplatCS::FShaderDebug>(IsDebug());
		TShaderMapRef<FTileCountGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

		FTileCountGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTileCountGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->RWTileCountBuffer = GraphBuilder.CreateUAV(TileCountBuffer, PF_R32_UINT);
			PassParameters->RWMinDepthPerTileBuffer = GraphBuilder.CreateUAV(MinDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWMaxDepthPerTileBuffer = GraphBuilder.CreateUAV(MaxDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWTileDebugBuffer = GraphBuilder.CreateUAV(TileDebugBuffer);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FTileCountGaussianSplatCS::GetThreadGroupSize1D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.TileCount"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}

	// Prefix sum
	FRDGBufferRef SplatOffsetPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.SplatOffsetPerTileBuffer")
	);

	{
		TShaderMapRef<FPrefixSumGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FPrefixSumGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPrefixSumGaussianSplatCS::FParameters>();
		{
			PassParameters->NumItems = NumTiles;
			PassParameters->ItemBuffer = GraphBuilder.CreateSRV(TileCountBuffer, PF_R32_UINT);
			PassParameters->RWPrefixSumBuffer = GraphBuilder.CreateUAV(SplatOffsetPerTileBuffer, PF_R32_UINT);
		}

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.PrefixSum"), ERDGPassFlags::Compute, ComputeShader, PassParameters, FIntVector(1, 1, 1));
	}

	// Allocate and fill sort buffers
	int32 MaxSplatOverlap = GetMaxSplatOverlap();
	FRDGBufferRef SortKeyBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats * MaxSplatOverlap),
		TEXT("GaussianSplat.SortKeyBuffer")
	);
	FRDGBufferRef SplatIndexBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats * MaxSplatOverlap),
		TEXT("GaussianSplat.SplatIndexBuffer")
	);
	FRDGBufferRef NumSplatsPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.SplatIndexAllocBuffer")
	);
	const uint32 SortElementCount = NumSplats * MaxSplatOverlap;

	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT), 0xffffffff);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(NumSplatsPerTileBuffer, PF_R32_UINT), 0);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT), 0xffffffff);

		TShaderMapRef<FFillSplatIndexListGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FFillSplatIndexListGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFillSplatIndexListGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->SplatOffsetPerTileBuffer = GraphBuilder.CreateSRV(SplatOffsetPerTileBuffer, PF_R32_UINT);
			PassParameters->MinDepthPerTileBuffer = GraphBuilder.CreateSRV(MinDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->MaxDepthPerTileBuffer = GraphBuilder.CreateSRV(MaxDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWNumSplatsPerTileBuffer = GraphBuilder.CreateUAV(NumSplatsPerTileBuffer, PF_R32_UINT);
			PassParameters->RWSortKeyBuffer = GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT);
			PassParameters->RWSplatIndexBuffer = GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(NumSplats, FFillSplatIndexListGaussianSplatCS::GetThreadGroupSize1D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.FillSplatIndexList"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}

	// GPU Radix sort
	FRDGBufferRef GPUSortKeysBuffer[] = {
		SortKeyBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortKeys1")),
	};
	FRDGBufferRef GPUSortValuesBuffer[] = {
		SplatIndexBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortValues1")),
	};
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT), 0);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT), 0);

	const uint32 KeyMask = 0xFFFFFFFF;
	const int32 SortedBufferIndex = GetGPUSortPassCount(KeyMask) % 2;
	{
		FGPUSortPassParameters* PassParameters = GraphBuilder.AllocParameters<FGPUSortPassParameters>();
		{
			PassParameters->RemoteKeySRVs0 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[0], PF_R32_UINT);
			PassParameters->RemoteKeySRVs1 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[1], PF_R32_UINT);
			PassParameters->RemoteKeyUAVs0 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[0], PF_R32_UINT);
			PassParameters->RemoteKeyUAVs1 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT);
			PassParameters->RemoteValueSRVs0 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[0], PF_R32_UINT);
			PassParameters->RemoteValueSRVs1 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[1], PF_R32_UINT);
			PassParameters->RemoteValueUAVs0 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[0], PF_R32_UINT);
			PassParameters->RemoteValueUAVs1 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT);
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.SortGPU"),
			PassParameters,
			ERDGPassFlags::Compute,
			[PassParameters, SortElementCount, KeyMask, SortedBufferIndex, FeatureLevel = View.FeatureLevel](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGPUSortBuffers SortBuffers;
				SortBuffers.RemoteKeySRVs[0] = PassParameters->RemoteKeySRVs0->GetRHI();
				SortBuffers.RemoteKeySRVs[1] = PassParameters->RemoteKeySRVs1->GetRHI();
				SortBuffers.RemoteKeyUAVs[0] = PassParameters->RemoteKeyUAVs0->GetRHI();
				SortBuffers.RemoteKeyUAVs[1] = PassParameters->RemoteKeyUAVs1->GetRHI();
				SortBuffers.RemoteValueSRVs[0] = PassParameters->RemoteValueSRVs0->GetRHI();
				SortBuffers.RemoteValueSRVs[1] = PassParameters->RemoteValueSRVs1->GetRHI();
				SortBuffers.RemoteValueUAVs[0] = PassParameters->RemoteValueUAVs0->GetRHI();
				SortBuffers.RemoteValueUAVs[1] = PassParameters->RemoteValueUAVs1->GetRHI();

				int RetVal = SortGPUBuffers(RHICmdList, SortBuffers, 0, KeyMask, SortElementCount, FeatureLevel);
				check(RetVal == SortedBufferIndex);
			}
		);
	}

	// Tile rasterize
	{
		TShaderMapRef<FTileRasterizeGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FTileRasterizeGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTileRasterizeGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->NumSplatsPerTileBuffer = GraphBuilder.CreateSRV(NumSplatsPerTileBuffer, PF_R32_UINT);
			PassParameters->SplatOffsetPerTileBuffer = GraphBuilder.CreateSRV(SplatOffsetPerTileBuffer, PF_R32_UINT);
			PassParameters->SplatIndexBuffer = GraphBuilder.CreateSRV(GPUSortValuesBuffer[SortedBufferIndex], PF_R32_UINT);
			PassParameters->RWColorTexture = GraphBuilder.CreateUAV(Output.Texture);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(Output.ViewRect.Size(), FTileRasterizeGaussianSplatCS::GetThreadGroupSize2D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.TileRasterize"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}
}

void FGaussianSplatViewExtension::Render(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassRenderTarget& Output, FRDGTextureRef SceneDepthTexture)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, GaussianSplat, "GaussianSplat");

	if (View.Family == nullptr || View.Family->Scene == nullptr)
	{
		return;
	}

	// Cached per-variant LUT RHI within this Render() call; doubles as the readiness
	// gate for the per-proxy post-blend pass.
	const bool bHWRaster = IsHardwareRasterization();
	TSortedMap<GaussianSplat::EInverseToneCurveLUTVariant, FRHITexture*> LUTRHI;
	FGaussianSplatSceneViewExtensionModule& Module = FModuleManager::GetModuleChecked<FGaussianSplatSceneViewExtensionModule>("GaussianSplatSceneViewExtension");

	for (auto Itr = RenderProxy_RenderThread.CreateIterator(); Itr; ++Itr)
	{
		FGaussianSplatRenderProxy* RenderProxy = Itr.Value().Get();
		if (!RenderProxy->bVisible || !RenderProxy->GpuBuffer.IsValid())
		{
			continue;
		}

		FRHITexture* ProxyLUTRHI = nullptr;
		if (RenderProxy->InverseToneCurveStrength > 0.0f)
		{
			const GaussianSplat::EInverseToneCurveLUTVariant Variant = static_cast<GaussianSplat::EInverseToneCurveLUTVariant>(RenderProxy->bInvertExpandGamutLUT);
			FRHITexture*& CachedLUTRHI = LUTRHI.FindOrAdd(Variant);
			if (CachedLUTRHI == nullptr)
			{
				CachedLUTRHI = Module.GetInverseToneCurveLUTRHI_RenderThread(RenderProxy->bInvertExpandGamutLUT);
			}
			ProxyLUTRHI = CachedLUTRHI;
		}
		const bool bProxyUsesInverseTC = ProxyLUTRHI != nullptr;

		FScreenPassRenderTarget ProxyScratchRT;
		if (bProxyUsesInverseTC)
		{
			// TODO: scissor the scratch + post-blend to the proxy's screen-space bounds
			// rather than the full SceneColor extent. Currently this is one full-screen RT
			// and one full-screen pass per inverse-TC proxy.
			const FRDGTextureDesc ScratchDesc = FRDGTextureDesc::Create2D(
				Output.Texture->Desc.Extent,
				Output.Texture->Desc.Format,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable | TexCreate_UAV);
			FRDGTextureRef ScratchTexture = GraphBuilder.CreateTexture(ScratchDesc, TEXT("GaussianSplat.InverseScratch"));

			// HW raster consumes the desc's clear binding on first bind below (EClear).
			// Tiled-compute writes via UAV so we clear up-front via the binding here.
			if (!bHWRaster)
			{
				AddClearRenderTargetPass(GraphBuilder, ScratchTexture);
			}
			ProxyScratchRT = FScreenPassRenderTarget(ScratchTexture, Output.ViewRect, ERenderTargetLoadAction::ELoad);
		}

		const FScreenPassRenderTarget& RasterTarget = bProxyUsesInverseTC ? ProxyScratchRT : Output;

		FRDGBufferRef GaussianSplatBuffer = GraphBuilder.RegisterExternalBuffer(RenderProxy->GpuBuffer);
		uint32 NumSplats = RenderProxy->NumSplats;

		FRDGBufferRef ShadedGaussianSplatBuffer = GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateStructuredDesc(sizeof(FShadedGaussianSplatData), NumSplats),
			TEXT("GaussianSplat.ShadedBuffer")
		);

		const bool bGpuDrivenPipeline = IsGPUDrivenPipeline();
		FRDGBufferRef SplatCountBuffer = nullptr;

		// Shade splats
		{
			if (bGpuDrivenPipeline)
			{
				SplatCountBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("GaussianSplat.SplatCount"));
				const uint32 SplatCount = 0u;
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SplatCountBuffer, PF_R32_UINT), SplatCount);
			}

			FShadeGaussianSplatCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FShadeGaussianSplatCS::FCoordinateSpace>(static_cast<int>(RenderProxy->SHCoordinateSpace));
			PermutationVector.Set<FShadeGaussianSplatCS::FGpuDrivenPipeline>(bGpuDrivenPipeline);
			TShaderMapRef<FShadeGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
			FShadeGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FShadeGaussianSplatCS::FParameters>();
			{
				// Scene
				PassParameters->View = View.ViewUniformBuffer;

				// Transform
				PassParameters->LocalToWorld = RenderProxy->LocalToWorld;
				PassParameters->WorldToLocal = RenderProxy->WorldToLocal;

				// Splats
				PassParameters->NumSplats = NumSplats;
				PassParameters->GaussianSplatBuffer = GraphBuilder.CreateSRV(GaussianSplatBuffer);

				// Compression
				PassParameters->BufferFormat = RenderProxy->BufferFormat;
				PassParameters->BufferStride = RenderProxy->GpuDataStride;
				PassParameters->PositionScale = RenderProxy->PositionScale;
				PassParameters->PositionBias = RenderProxy->PositionBias;
				PassParameters->ScaleScale = RenderProxy->ScaleScale;
				PassParameters->ScaleBias = RenderProxy->ScaleBias;
				PassParameters->ColorScale = RenderProxy->ColorScale;
				PassParameters->ColorBias = RenderProxy->ColorBias;
				PassParameters->SHScale = RenderProxy->SHScale;
				PassParameters->SHBias = RenderProxy->SHBias;

				// Per-component overrides
				PassParameters->PointScaleFactor = RenderProxy->PointScaleFactor;
				PassParameters->OpacityScale     = RenderProxy->OpacityScale;

				// Lighting
				PassParameters->SHDegree = RenderProxy->SHDegree;

				// Output
				PassParameters->RWShadedGaussianSplatBuffer = GraphBuilder.CreateUAV(ShadedGaussianSplatBuffer);
				PassParameters->RWSplatCount = SplatCountBuffer ? GraphBuilder.CreateUAV(SplatCountBuffer, PF_R32_UINT) : nullptr;
			}

			FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FShadeGaussianSplatCS::GetThreadGroupSize1D());
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.Shade"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
		}

		if (bHWRaster)
		{
			const ERenderTargetLoadAction ColorLoadAction = bProxyUsesInverseTC ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad;
			RasterizeHardware(GraphBuilder, View, SceneDepthTexture, NumSplats, ShadedGaussianSplatBuffer, RasterTarget, SplatCountBuffer, ColorLoadAction);
		}
		else
		{
			RasterizeTiledCompute(GraphBuilder, View, NumSplats, ShadedGaussianSplatBuffer, RasterTarget);
		}

		if (bProxyUsesInverseTC)
		{
			FInverseToneCurvePostBlendPS::FParameters* Params = GraphBuilder.AllocParameters<FInverseToneCurvePostBlendPS::FParameters>();
			Params->RenderTargets[0]           = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ELoad);
			Params->View                       = View.ViewUniformBuffer;
			Params->SplatColor                 = GetScreenPassTextureInput(
				FScreenPassTexture(ProxyScratchRT.Texture, ProxyScratchRT.ViewRect),
				TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
			Params->InverseToneCurveLUT        = ProxyLUTRHI;
			Params->InverseToneCurveLUTSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Params->SvPositionToInputTextureUV =
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(ProxyScratchRT.Texture, ProxyScratchRT.ViewRect), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
			Params->Strength                   = RenderProxy->InverseToneCurveStrength;
			Params->InverseToneCurveLUTEdge    = static_cast<float>(ProxyLUTRHI->GetSizeX());

			TShaderMapRef<FInverseToneCurvePostBlendPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));
			FPixelShaderUtils::AddFullscreenPass(
				GraphBuilder,
				GetGlobalShaderMap(View.GetShaderPlatform()),
				RDG_EVENT_NAME("GaussianSplat.InverseToneCurvePostBlend.%s",
					RenderProxy->bInvertExpandGamutLUT ? TEXT("FilmicTC_Full") : TEXT("FilmicTC")),
				PixelShader,
				Params,
				Output.ViewRect,
				// PS outputs (Color, Transmittance): color uses premult alpha-over via
				// SrcAlpha (= transmittance); alpha multiplies transmittances to match UE
				// SceneColor convention.
				TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI());
		}
	}
}

void FGaussianSplatViewExtension::RegisterComponent(const UGaussianSplatComponent* Component)
{
	if (!IsValid(Component->Asset) || RegisteredComponents.Contains(Component))
	{
		return;
	}
	RegisteredComponents.Add(Component);

	// Create render proxy on render thread
	const uint32 UniqueID = GetUniqueID(Component);
	if (UniqueID != INVALID_ID)
	{
		TUniquePtr<FGaussianSplatRenderProxy> RenderProxy(CreateRenderProxy(Component));
		TSharedPtr<FGaussianSplatRenderResource> Resource = Component->Asset->GetResource();

		ENQUEUE_RENDER_COMMAND(FAddGaussianSplatRenderProxy)(
			[
				WeakThis = AsWeak(),
				UniqueID,
				RenderProxy = MoveTemp(RenderProxy),
				Resource
			](FRHICommandList& RHICmdList) mutable
			{
				RenderProxy->GpuBuffer = Resource->GetGpuBuffer();
				RenderProxy->GpuDataStride = Resource->GetGpuDataStride();

				TSharedPtr<FGaussianSplatViewExtension> This = StaticCastWeakPtr<FGaussianSplatViewExtension>(WeakThis).Pin();
				if (This.IsValid())
				{
					This->RenderProxy_RenderThread.Add(UniqueID, MoveTemp(RenderProxy));
				}
			}
		);
	}
}

void FGaussianSplatViewExtension::UnregisterComponent(const UGaussianSplatComponent* Component)
{
	RegisteredComponents.Remove(Component);

	// Remove render proxy on render thread
	const uint32 UniqueID = Component->GetUniqueID(); // bypass asset check
	ENQUEUE_RENDER_COMMAND(FRemoveGaussianSplatRenderProxy)(
		[
			WeakThis = AsWeak(),
			UniqueID
		](FRHICommandList& RHICmdList)
		{
			TSharedPtr<FGaussianSplatViewExtension> This = StaticCastWeakPtr<FGaussianSplatViewExtension>(WeakThis).Pin();
			if (This.IsValid())
			{
				This->RenderProxy_RenderThread.Remove(UniqueID); // auto-deletes via TUniquePtr
			}
		}
	);
}
