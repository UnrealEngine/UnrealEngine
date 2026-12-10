// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/HeadLightingCache.h"

#include "Baking/GraphStepsPrivate.h"
#include "Baking/HeadBakeSettingsPrivate.h"
#include "Baking/HeadLightingCachePrivate.h"
#include "Baking/LayerStackGPUPrivate.h"
#include "Baking/LightingBakeGPUPrivate.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/PlatformTime.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "BakeMeshData.h"
#include "BakePasses.h"

#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_LIGHTING_CACHE_SHADER_PATH "/Plugin/TextureSynthesis/Private/LightingCache.usf"

namespace
{
constexpr uint32 CacheThreadGroupSize = 8;

class FLightingCacheShaderBase : public FGlobalShader
{
public:
	FLightingCacheShaderBase() = default;
	FLightingCacheShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), CacheThreadGroupSize);
	}
};
}

BEGIN_SHADER_PARAMETER_STRUCT(FLightTermParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Normals)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, AmbientOcclusion)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LightTermOut)
	SHADER_PARAMETER_ARRAY(FVector4f, LightDirections, [3])
	SHADER_PARAMETER_ARRAY(FVector4f, LightColors, [3])
	SHADER_PARAMETER_ARRAY(FVector4f, SkyBands, [4])
	SHADER_PARAMETER(float, DiffuseAO)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisLightTermCS : public FLightingCacheShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisLightTermCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisLightTermCS, FLightingCacheShaderBase);
	using FParameters = FLightTermParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FComposeFilterParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Albedo)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LightTerm)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CompositeOut)
	SHADER_PARAMETER(float, FilterOpacity)
	SHADER_PARAMETER(uint32, FilterVisible)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisComposeFilterCS : public FLightingCacheShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisComposeFilterCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisComposeFilterCS, FLightingCacheShaderBase);
	using FParameters = FComposeFilterParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FEnlargeMapParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER(FIntPoint, ReducedSize)
	SHADER_PARAMETER(float, EmptyValue)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, ReducedMap)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ReducedTexelInfo)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TargetTexelInfo)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, EnlargedMapOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisEnlargeMapCS : public FLightingCacheShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisEnlargeMapCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisEnlargeMapCS, FLightingCacheShaderBase);
	using FParameters = FEnlargeMapParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisLightTermCS, TEXTURESYNTHESIS_LIGHTING_CACHE_SHADER_PATH, "LightTermCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisEnlargeMapCS, TEXTURESYNTHESIS_LIGHTING_CACHE_SHADER_PATH, "EnlargeMapCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisComposeFilterCS, TEXTURESYNTHESIS_LIGHTING_CACHE_SHADER_PATH, "ComposeFilterCS", SF_Compute);

namespace UE::TextureSynthesis::Baking
{
namespace CachePrivate
{
const FName NameMeshNodes(TEXT("MeshNodes"));
const FName NameMeshTriangles(TEXT("MeshBVHTriangles"));
const FName NameMeshSurface(TEXT("MeshSurface"));
const FName NameMeshGridCells(TEXT("MeshGridCells"));
const FName NameMeshGridTriangles(TEXT("MeshGridTriangles"));
const FName NameMeshTreeOrder(TEXT("MeshTreeOrder"));
const FName NameRays(TEXT("AORays"));
const FName NameRing(TEXT("RingOffsets"));
const FName NameAO(TEXT("AO"));
const FName NameNormals(TEXT("Normals"));
const FName NameTexelInfo(TEXT("TexelInfo"));
const FName NameCurvature(TEXT("Curvature"));
const FName NameCurvatureInfo(TEXT("CurvatureTexelInfo"));
const FName NameCurvatureValue(TEXT("CurvatureValue"));
const FName NameLightTerm(TEXT("LightTerm"));

FName MaskName(int32 Index)
{
	return FName(TEXT("Mask"), Index + 1);
}

/** Hashes the values that change a cached map, in a fixed order. */
class FSettingsHasher
{
public:
	void Int(int64 Value)
	{
		Sha.Update(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}
	void Double(double Value)
	{
		Sha.Update(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}
	void Float(float Value)
	{
		Sha.Update(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}
	void String(const FString& Value)
	{
		Int(Value.Len());
		Sha.UpdateWithString(*Value, Value.Len());
	}
	void Vector(const FVector3f& Value)
	{
		Float(Value.X);
		Float(Value.Y);
		Float(Value.Z);
	}
	FSHAHash Finish()
	{
		return Sha.Finalize();
	}

private:
	FSHA1 Sha;
};

FSHAHash HashSettings(const FHeadBakeSettings& Bake, const FAOBakeSettings& AO, const FCurvatureBakeSettings& Curvature, const FLayerStackSettings& Preset, FIntPoint AtlasSize,
	const FString& PresetIdentity)
{
	FSettingsHasher Hasher;
	Hasher.String(TEXT("ts-head-lighting-cache-1"));
	Hasher.Int(AtlasSize.X);
	Hasher.Int(AtlasSize.Y);
	Hasher.Double(Bake.HeadScale);
	Hasher.Int(AO.SamplesPerAxis);
	Hasher.Int(AO.NumRays);
	Hasher.Double(AO.BiasAngleDegrees);
	Hasher.Float(AO.MaxDistance);
	Hasher.Float(AO.AttenuationDistance);
	Hasher.Float(AO.OriginOffset);
	Hasher.Int(AO.GutterSize);
	Hasher.Int(AO.Seed);
	// A separate AO bake changes the AO map; the two values enter the hash only then, so that the hash of a bake at
	// the atlas size keeps its value.
	if (Bake.HasSeparateAOBake())
	{
		Hasher.Int(Bake.AOResolutionDivisor);
		Hasher.Int(Bake.GetAOSamplesPerAxis());
	}
	Hasher.Int(Curvature.NumSecondaryRays);
	Hasher.Double(Curvature.RingRadius);
	Hasher.Double(Curvature.RayOffset);
	Hasher.Double(Curvature.RayLength);
	Hasher.Float(Curvature.ConvexBound);
	Hasher.Float(Curvature.ConcaveBound);
	// As for the AO: the two values enter the hash only for a separate curvature bake.
	if (Bake.HasSeparateCurvatureBake())
	{
		Hasher.Int(Bake.CurvatureResolutionDivisor);
		Hasher.Int(Bake.GetCurvatureSamplesPerAxis());
	}
	// As for the AO: the value enters the hash only when the mask blurs run reduced.
	if (Bake.MaskBlurResolutionDivisor != 1)
	{
		Hasher.Int(Bake.MaskBlurResolutionDivisor);
	}
	const FLightingBakeSettings& Filter = Preset.Filter;
	const auto Light = [&Hasher](const FBakedLight& Value)
	{
		Hasher.Float(Value.Intensity);
		Hasher.Float(Value.HorizontalAngle);
		Hasher.Float(Value.VerticalAngle);
		Hasher.Vector(Value.Color);
	};
	Light(Filter.Sun);
	Light(Filter.Lights[0]);
	Light(Filter.Lights[1]);
	Hasher.Float(Filter.SkyIntensity);
	Hasher.Vector(Filter.SkyColor);
	Hasher.Vector(Filter.HorizonColor);
	Hasher.Vector(Filter.GroundColor);
	Hasher.Float(Filter.DiffuseAO);
	Hasher.Int(Filter.bFilterVisible ? 1 : 0);
	Hasher.Float(Filter.FilterOpacity);
	for (const FPainterLayer& Layer : Preset.Layers)
	{
		Hasher.String(Layer.Name);
		Hasher.Int(Layer.bVisible ? 1 : 0);
		Hasher.Int(static_cast<int64>(Layer.Blend));
		Hasher.Float(Layer.Opacity);
		Hasher.Vector(Layer.Color);
		for (const FMaskOperation& Op : Layer.Mask)
		{
			Hasher.Int(static_cast<int64>(Op.Type));
			Hasher.Float(Op.AOBalance);
			Hasher.Float(Op.AOContrast);
			Hasher.Int(Op.bAOInvert ? 1 : 0);
			Hasher.Float(Op.GlobalBalance);
			Hasher.Float(Op.GlobalContrast);
			Hasher.Int(Op.bGlobalInvert ? 1 : 0);
			Hasher.Int(Op.KernelSize.X);
			Hasher.Int(Op.KernelSize.Y);
			Hasher.Int(Op.Kernel.Num());
			Hasher.Float(Op.InputMin);
			Hasher.Float(Op.InputMax);
			Hasher.Float(Op.Gamma);
			Hasher.Float(Op.OutputMin);
			Hasher.Float(Op.OutputMax);
			Hasher.Int(Op.Alpha.Num());
			Hasher.Int(Op.Premultiplied.Num());
			Hasher.Int(Op.Bitmap.Num());
			Hasher.Int(Op.CurvatureMode);
			for (const float Weight : Op.CurvatureWeights)
			{
				Hasher.Float(Weight);
			}
		}
	}
	Hasher.String(PresetIdentity);
	return Hasher.Finish();
}

FRDGBufferRef AddLightTermPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FRDGBufferRef Normals, FRDGBufferRef AO, const FLightingBakeSettings& Filter)
{
	const TShaderMapRef<FTextureSynthesisLightTermCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGBufferRef LightTerm = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Size.X * Size.Y), TEXT("TextureSynthesis.LightingCache.LightTerm"));
	FLightingFilterConstants Constants;
	ComputeLightingFilterConstants(Filter, Constants);
	FLightTermParameters* Parameters = GraphBuilder.AllocParameters<FLightTermParameters>();
	Parameters->TextureSize = Size;
	Parameters->Normals = GraphBuilder.CreateSRV(Normals);
	Parameters->AmbientOcclusion = GraphBuilder.CreateSRV(AO);
	Parameters->LightTermOut = GraphBuilder.CreateUAV(LightTerm);
	for (int32 Light = 0; Light < 3; ++Light)
	{
		Parameters->LightDirections[Light] = Constants.LightDirections[Light];
		Parameters->LightColors[Light] = Constants.LightColors[Light];
	}
	for (int32 Band = 0; Band < 4; ++Band)
	{
		Parameters->SkyBands[Band] = Constants.SkyBands[Band];
	}
	Parameters->DiffuseAO = Constants.DiffuseAO;
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LightingCache.LightTerm"), ERDGPassFlags::Compute, Shader, Parameters,
		FComputeShaderUtils::GetGroupCount(Size, CacheThreadGroupSize));
	return LightTerm;
}

/**
 * A scalar map of a reduced bake at the atlas size; the rule is in LightingCache.usf. TargetInfo is the texel info of
 * the normals bake. EmptyValue is the value of a texel that is empty there: 1 for the AO, 0.5 for the stored curvature.
 */
FRDGBufferRef AddEnlargeMapPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FIntPoint ReducedSize, FRDGBufferRef ReducedMap, FRDGBufferRef ReducedInfo, FRDGBufferRef TargetInfo,
	float EmptyValue, const TCHAR* Name)
{
	const TShaderMapRef<FTextureSynthesisEnlargeMapCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGBufferRef Enlarged = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Size.X * Size.Y), Name);
	FEnlargeMapParameters* Parameters = GraphBuilder.AllocParameters<FEnlargeMapParameters>();
	Parameters->TextureSize = Size;
	Parameters->ReducedSize = ReducedSize;
	Parameters->EmptyValue = EmptyValue;
	Parameters->ReducedMap = GraphBuilder.CreateSRV(ReducedMap);
	Parameters->ReducedTexelInfo = GraphBuilder.CreateSRV(ReducedInfo);
	Parameters->TargetTexelInfo = GraphBuilder.CreateSRV(TargetInfo);
	Parameters->EnlargedMapOut = GraphBuilder.CreateUAV(Enlarged);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LightingCache.EnlargeMap"), ERDGPassFlags::Compute, Shader, Parameters,
		FComputeShaderUtils::GetGroupCount(Size, CacheThreadGroupSize));
	return Enlarged;
}
}

FHeadLightingCache::~FHeadLightingCache()
{
	TArray<TRefCountPtr<FRDGPooledBuffer>> Buffers;
	for (TRefCountPtr<FRDGPooledBuffer>* Buffer : {&AO, &Normals, &TexelInfo, &Curvature, &CurvatureValue, &LightTerm})
	{
		if (Buffer->IsValid())
		{
			Buffers.Add(MoveTemp(*Buffer));
		}
	}
	for (FHeadLightingCachedLayer& Layer : Layers)
	{
		if (Layer.Mask.IsValid())
		{
			Buffers.Add(MoveTemp(Layer.Mask));
		}
	}
	ReleasePooledBuffersOnRenderThread(MoveTemp(Buffers));
}

bool BakeHeadLightingCache(const FAOBakeMesh& Mesh, const FHeadBakeSettings& BakeSettings, const FLayerStackSettings& Preset, FIntPoint AtlasSize,
	const FHeadLightingCacheOptions& Options, TSharedPtr<const FHeadLightingCache>& OutCache, FString& OutError)
{
	using namespace Private;
	using namespace CachePrivate;
	const double StartSeconds = FPlatformTime::Seconds();
	OutCache.Reset();
	const int32 NumCorners = Mesh.Positions.Num();
	if (NumCorners == 0 || NumCorners % 3 != 0 || Mesh.Normals.Num() != NumCorners || Mesh.UVs.Num() != NumCorners)
	{
		OutError = TEXT("The bake mesh needs three positions, normals and UVs per triangle.");
		return false;
	}
	if (!IsSupportedGPUImageSize(AtlasSize, OutError) || !CanRunComputeGraphs(OutError) || !Preset.Validate(AtlasSize, OutError))
	{
		return false;
	}
	const TSharedRef<FHeadLightingCache> Cache = MakeShared<FHeadLightingCache>();
	Cache->Size = AtlasSize;
	Cache->BakeSettings = BakeSettings;
	Cache->bPerStepDiagnostics = Options.bPerStepDiagnostics;
	if (!ResolveHeadBakeSettings(BakeSettings, AtlasSize, Cache->ResolvedAO, Cache->ResolvedCurvature, OutError))
	{
		return false;
	}
	Cache->SizeMeasures = MeasureHeadSize(Mesh, BakeSettings);
	if (Cache->SizeMeasures.Guard == ESizeGuardResult::Fail)
	{
		OutError = Cache->SizeMeasures.GuardMessage;
		return false;
	}
	const FAOBakeSettings& AOSettings = Cache->ResolvedAO;
	// The AO pass: at the atlas size with the normals, or as its own pass at a reduced size with its own sample count.
	const bool bSeparateAO = BakeSettings.HasSeparateAOBake();
	Cache->ResolvedAOPass = AOSettings;
	if (bSeparateAO)
	{
		const int32 Divisor = BakeSettings.AOResolutionDivisor;
		if (AtlasSize.X % Divisor != 0 || AtlasSize.Y % Divisor != 0 || AtlasSize.X / Divisor < 16 || AtlasSize.Y / Divisor < 16)
		{
			OutError = FString::Printf(TEXT("The atlas size %d x %d must be a multiple of the AO resolution divisor %d, and the reduced AO map needs at least 16 texels along each axis."),
				AtlasSize.X, AtlasSize.Y, Divisor);
			return false;
		}
		Cache->ResolvedAOPass.Width = AtlasSize.X / Divisor;
		Cache->ResolvedAOPass.Height = AtlasSize.Y / Divisor;
		Cache->ResolvedAOPass.SamplesPerAxis = BakeSettings.GetAOSamplesPerAxis();
	}
	const FAOBakeSettings& AOPassSettings = Cache->ResolvedAOPass;
	const FCurvatureBakeSettings& CurvatureSettings = Cache->ResolvedCurvature;
	// The curvature pass: at the atlas size, or at a reduced size, with its own sample count.
	Cache->ResolvedCurvaturePass = CurvatureSettings;
	Cache->ResolvedCurvaturePass.SamplesPerAxis = BakeSettings.GetCurvatureSamplesPerAxis();
	const bool bCurvature = Preset.UsesCurvature();
	const bool bReducedCurvature = BakeSettings.CurvatureResolutionDivisor != 1;
	// A preset without curvature never bakes the reduced map, so its divisor is not checked.
	if (bCurvature && bReducedCurvature)
	{
		const int32 Divisor = BakeSettings.CurvatureResolutionDivisor;
		if (AtlasSize.X % Divisor != 0 || AtlasSize.Y % Divisor != 0 || AtlasSize.X / Divisor < 16 || AtlasSize.Y / Divisor < 16)
		{
			OutError = FString::Printf(TEXT("The atlas size %d x %d must be a multiple of the curvature resolution divisor %d, and the reduced curvature map needs at least 16 texels along each axis."),
				AtlasSize.X, AtlasSize.Y, Divisor);
			return false;
		}
		Cache->ResolvedCurvaturePass.Width = AtlasSize.X / Divisor;
		Cache->ResolvedCurvaturePass.Height = AtlasSize.Y / Divisor;
	}
	const FCurvatureBakeSettings& CurvaturePassSettings = Cache->ResolvedCurvaturePass;
	const int32 MaskBlurDivisor = BakeSettings.MaskBlurResolutionDivisor;
	if (AtlasSize.X % MaskBlurDivisor != 0 || AtlasSize.Y % MaskBlurDivisor != 0 || AtlasSize.X / MaskBlurDivisor < 16 || AtlasSize.Y / MaskBlurDivisor < 16)
	{
		OutError = FString::Printf(TEXT("The atlas size %d x %d must be a multiple of the mask blur resolution divisor %d, and the reduced masks need at least 16 texels along each axis."),
			AtlasSize.X, AtlasSize.Y, MaskBlurDivisor);
		return false;
	}
	const int32 NumCurvatureTexels = CurvaturePassSettings.Width * CurvaturePassSettings.Height;
	TArray<FGPUStepTiming>& Steps = Cache->Steps;

	// CPU preparation, once for both bakes: the tree, the surface data, the UV grid, the AO rays and the ring.
	double StepStart = FPlatformTime::Seconds();
	FBakeMeshData MeshData;
	PrepareBakeMesh(Mesh, AtlasSize.X, AtlasSize.Y, AOSettings.GutterSize, MeshData);
	// The UV grid and the surface data are in texels of the image that is baked, so a reduced AO pass needs its own.
	// The tree does not depend on the size: the reduced passes share the tree of MeshData.
	FBakeMeshData ReducedMeshData;
	if (bSeparateAO)
	{
		PrepareBakeMeshSurface(Mesh, AOPassSettings.Width, AOPassSettings.Height, AOPassSettings.GutterSize, ReducedMeshData);
	}
	FBakeMeshData ReducedCurvatureMeshData;
	if (bCurvature && bReducedCurvature)
	{
		PrepareBakeMeshSurface(Mesh, CurvaturePassSettings.Width, CurvaturePassSettings.Height, CurvaturePassSettings.GutterSize, ReducedCurvatureMeshData);
	}
	TArray<FVector4f> Rays;
	float InverseTotalRayWeight = 0.0f;
	if (!BuildAORays(AOSettings, Rays, InverseTotalRayWeight, OutError))
	{
		return false;
	}
	TArray<FVector2f> RingOffsets;
	BuildRingOffsets(CurvatureSettings.NumSecondaryRays, RingOffsets);
	Cache->SettingsHash = HashSettings(BakeSettings, AOSettings, CurvatureSettings, Preset, AtlasSize, Options.PresetIdentity);
	Cache->BVHNodes = MeshData.Nodes.Num() / 2;
	Cache->BVHDepth = MeshData.Depth;
	Cache->GridEntries = MeshData.GridTriangles.Num();
	Cache->RHIName = GDynamicRHI->GetName();
	Cache->AdapterName = GRHIGlobals.GpuInfo.AdapterName;
	Steps.Add({TEXT("Mesh preparation on the CPU: tree, UV grid, ray sets, settings hash"), FPlatformTime::Seconds() - StepStart, 0.0, false});

	FPersistentBuffers Buffers;
	FCurvatureBakeResult CurvatureResult;
	if (bCurvature)
	{
		CurvatureResult.Curvature.SetNumUninitialized(NumCurvatureTexels);
		CurvatureResult.TexelInfo.SetNumUninitialized(NumCurvatureTexels);
	}

	// Step groups of the first part. Each adds its passes to the graph that runs it.
	const auto AddMeshUpload = [&](FRDGBuilder& GraphBuilder)
	{
		const FBakeMeshBuffers MeshBuffers = CreateBakeMeshBuffers(GraphBuilder, MeshData, bCurvature);
		Buffers.Set(NameMeshNodes, MeshBuffers.Nodes);
		Buffers.Set(NameMeshTriangles, MeshBuffers.BVHTriangles);
		Buffers.Set(NameMeshSurface, MeshBuffers.Surface);
		Buffers.Set(NameMeshGridCells, MeshBuffers.GridCells);
		Buffers.Set(NameMeshGridTriangles, MeshBuffers.GridTriangles);
		if (bCurvature)
		{
			Buffers.Set(NameMeshTreeOrder, MeshBuffers.TreeOrder);
			Buffers.Set(NameRing, CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.LightingCache.RingOffsets"), sizeof(FVector2f), RingOffsets.Num(), RingOffsets.GetData(),
				sizeof(FVector2f) * RingOffsets.Num(), ERDGInitialDataFlags::NoCopy));
		}
		Buffers.Set(NameRays, CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.LightingCache.RayDirections"), sizeof(FVector4f), Rays.Num(), Rays.GetData(),
			sizeof(FVector4f) * Rays.Num(), ERDGInitialDataFlags::NoCopy));
	};
	const auto GetMesh = [&](FRDGBuilder& GraphBuilder)
	{
		FBakeMeshBuffers MeshBuffers;
		MeshBuffers.Nodes = Buffers.Get(GraphBuilder, NameMeshNodes);
		MeshBuffers.BVHTriangles = Buffers.Get(GraphBuilder, NameMeshTriangles);
		MeshBuffers.Surface = Buffers.Get(GraphBuilder, NameMeshSurface);
		MeshBuffers.GridCells = Buffers.Get(GraphBuilder, NameMeshGridCells);
		MeshBuffers.GridTriangles = Buffers.Get(GraphBuilder, NameMeshGridTriangles);
		MeshBuffers.TreeOrder = bCurvature ? Buffers.Get(GraphBuilder, NameMeshTreeOrder) : nullptr;
		MeshBuffers.GridSize = MeshData.GridSize;
		return MeshBuffers;
	};
	const auto AddAOBake = [&](FRDGBuilder& GraphBuilder)
	{
		if (!bSeparateAO)
		{
			const FAOBakeBuffers Baked = AddAOBakePasses(GraphBuilder, GetMesh(GraphBuilder), Buffers.Get(GraphBuilder, NameRays), Rays.Num(), InverseTotalRayWeight, AOSettings);
			Buffers.Set(NameAO, Baked.AO);
			Buffers.Set(NameNormals, Baked.Normals);
			Buffers.Set(NameTexelInfo, Baked.TexelInfo);
			return;
		}
		// The normals and the texel info at the atlas size: the AO shader with no rays computes the same normals as with
		// rays, because the rays do not enter them. Its AO output is not used.
		const FRDGBufferRef RaysBuffer = Buffers.Get(GraphBuilder, NameRays);
		const FAOBakeBuffers NormalsBake = AddAOBakePasses(GraphBuilder, GetMesh(GraphBuilder), RaysBuffer, 0, 0.0f, AOSettings);
		// The AO at the reduced size, then enlarged to the atlas size.
		const FBakeMeshBuffers ReducedMesh = CreateBakeMeshSurfaceBuffers(GraphBuilder, ReducedMeshData, GetMesh(GraphBuilder));
		const FAOBakeBuffers ReducedBake = AddAOBakePasses(GraphBuilder, ReducedMesh, RaysBuffer, Rays.Num(), InverseTotalRayWeight, AOPassSettings);
		Buffers.Set(NameAO, AddEnlargeMapPass(GraphBuilder, AtlasSize, FIntPoint(AOPassSettings.Width, AOPassSettings.Height), ReducedBake.AO, ReducedBake.TexelInfo,
			NormalsBake.TexelInfo, 1.0f, TEXT("TextureSynthesis.LightingCache.EnlargedAO")));
		Buffers.Set(NameNormals, NormalsBake.Normals);
		Buffers.Set(NameTexelInfo, NormalsBake.TexelInfo);
	};
	const auto AddCurvatureBake = [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
	{
		if (!bCurvature)
		{
			return;
		}
		// The UV grid and the surface data are in texels of the image that is baked, so a reduced pass has its own.
		const FBakeMeshBuffers CurvatureMesh = bReducedCurvature ? CreateBakeMeshSurfaceBuffers(GraphBuilder, ReducedCurvatureMeshData, GetMesh(GraphBuilder)) : GetMesh(GraphBuilder);
		const FCurvatureBakeBuffers Baked = AddCurvatureBakePasses(GraphBuilder, CurvatureMesh, Buffers.Get(GraphBuilder, NameRing), CurvaturePassSettings);
		Buffers.Set(NameCurvature, Baked.Curvature);
		if (bReducedCurvature)
		{
			// The enlarge pass of the second part reads which reduced texels hold a value.
			Buffers.Set(NameCurvatureInfo, Baked.TexelInfo);
		}
		// The stored value is computed on the CPU (ToneMapCurvature), so the raw curvature comes back here.
		Readbacks.Add({Baked.Curvature, CurvatureResult.Curvature.GetData(), static_cast<uint32>(NumCurvatureTexels * sizeof(float))});
		Readbacks.Add({Baked.TexelInfo, CurvatureResult.TexelInfo.GetData(), static_cast<uint32>(NumCurvatureTexels * sizeof(uint32))});
	};

	double GraphSeconds = 0.0;
	const auto RunGraph = [&](const TCHAR* StepName, TFunctionRef<void(FRDGBuilder&, TArray<FBufferReadbackRequest>&)> Build)
	{
		const bool bOK = RunBlockingGraph([&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
		{
			Build(GraphBuilder, Readbacks);
			Buffers.ExtractAll(GraphBuilder);
			Buffers.EndGraph();
		}, GraphSeconds, OutError);
		Steps.Add({StepName, 0.0, GraphSeconds, false});
		return bOK;
	};

	bool bOK = true;
	if (Options.bPerStepDiagnostics)
	{
		bOK = RunGraph(TEXT("Mesh upload"), [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddMeshUpload(GraphBuilder); })
			&& RunGraph(TEXT("AO and normal bake"), [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddAOBake(GraphBuilder); })
			&& (!bCurvature || RunGraph(TEXT("Curvature bake and readback"), [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks) { AddCurvatureBake(GraphBuilder, Readbacks); }));
	}
	else
	{
		bOK = RunGraph(TEXT("Graph 1: mesh upload, AO and normal bake, curvature bake and readback"), [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
		{
			AddMeshUpload(GraphBuilder);
			AddAOBake(GraphBuilder);
			AddCurvatureBake(GraphBuilder, Readbacks);
		});
	}
	if (!bOK)
	{
		ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
		return false;
	}

	if (bCurvature)
	{
		StepStart = FPlatformTime::Seconds();
		ToneMapCurvature(CurvaturePassSettings, CurvatureResult);
		Cache->CurvatureRawRange = CurvatureResult.RawRange;
		Steps.Add({TEXT("Curvature value on the CPU"), FPlatformTime::Seconds() - StepStart, 0.0, false});
	}

	// Step groups of the second part: the stored curvature value, the mask chains and the light term.
	TArray<const FPainterLayer*> VisibleLayers;
	for (const FPainterLayer& Layer : Preset.Layers)
	{
		if (Layer.bVisible)
		{
			VisibleLayers.Add(&Layer);
		}
	}
	const auto StackInputs = [&](FRDGBuilder& GraphBuilder)
	{
		FLightingBakeRDGInputs Inputs;
		Inputs.Size = AtlasSize;
		Inputs.Normals = GraphBuilder.CreateSRV(Buffers.Get(GraphBuilder, NameNormals));
		Inputs.AmbientOcclusion = GraphBuilder.CreateSRV(Buffers.Get(GraphBuilder, NameAO));
		if (bCurvature)
		{
			Inputs.Curvature = GraphBuilder.CreateSRV(Buffers.Get(GraphBuilder, NameCurvatureValue));
		}
		return Inputs;
	};
	const auto AddValueUpload = [&](FRDGBuilder& GraphBuilder)
	{
		if (!bCurvature)
		{
			return;
		}
		FRDGBufferRef Value = CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.LightingCache.CurvatureValue"), sizeof(float), NumCurvatureTexels, CurvatureResult.Value.GetData(),
			NumCurvatureTexels * sizeof(float), ERDGInitialDataFlags::NoCopy);
		if (bReducedCurvature)
		{
			// The stored value at the atlas size: 0.5, the value of a flat surface, in the texels that the normals bake leaves empty.
			Value = AddEnlargeMapPass(GraphBuilder, AtlasSize, FIntPoint(CurvaturePassSettings.Width, CurvaturePassSettings.Height), Value,
				Buffers.Get(GraphBuilder, NameCurvatureInfo), Buffers.Get(GraphBuilder, NameTexelInfo), 0.5f, TEXT("TextureSynthesis.LightingCache.EnlargedCurvatureValue"));
		}
		Buffers.Set(NameCurvatureValue, Value);
	};
	const auto AddMask = [&](FRDGBuilder& GraphBuilder, int32 Index)
	{
		FLayerMaskChainOptions ChainOptions;
		ChainOptions.Images = Options.PresetImages.Get();
		ChainOptions.BlurResolutionDivisor = MaskBlurDivisor;
		Buffers.Set(MaskName(Index), AddLayerMaskPasses(GraphBuilder, StackInputs(GraphBuilder), Preset, *VisibleLayers[Index], ChainOptions));
	};
	const auto AddLightTerm = [&](FRDGBuilder& GraphBuilder)
	{
		Buffers.Set(NameLightTerm, AddLightTermPass(GraphBuilder, AtlasSize, Buffers.Get(GraphBuilder, NameNormals), Buffers.Get(GraphBuilder, NameAO), Preset.Filter));
	};
	if (Options.bPerStepDiagnostics)
	{
		if (bCurvature)
		{
			bOK = RunGraph(bReducedCurvature ? TEXT("Curvature value upload and enlargement") : TEXT("Curvature value upload"),
				[&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddValueUpload(GraphBuilder); });
		}
		for (int32 Index = 0; bOK && Index < VisibleLayers.Num(); ++Index)
		{
			const FString StepName = FString::Printf(TEXT("Mask chain: %s"), *VisibleLayers[Index]->Name);
			bOK = RunGraph(*StepName, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddMask(GraphBuilder, Index); });
		}
		bOK = bOK && RunGraph(TEXT("Light term"), [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddLightTerm(GraphBuilder); });
	}
	else
	{
		const FString StepName = FString::Printf(TEXT("Graph 2: curvature value upload%s, %d mask chains, light term"), bCurvature && bReducedCurvature ? TEXT(" and enlargement") : TEXT(""),
			VisibleLayers.Num());
		bOK = RunGraph(*StepName, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&)
		{
			AddValueUpload(GraphBuilder);
			for (int32 Index = 0; Index < VisibleLayers.Num(); ++Index)
			{
				AddMask(GraphBuilder, Index);
			}
			AddLightTerm(GraphBuilder);
		});
	}
	if (!bOK)
	{
		ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
		return false;
	}

	// The cache keeps the maps, the masks and the light term; the mesh buffers are released.
	Cache->AO = Buffers.GetPooled(NameAO);
	Cache->Normals = Buffers.GetPooled(NameNormals);
	Cache->TexelInfo = Buffers.GetPooled(NameTexelInfo);
	if (bCurvature)
	{
		Cache->Curvature = Buffers.GetPooled(NameCurvature);
		Cache->CurvatureValue = Buffers.GetPooled(NameCurvatureValue);
	}
	Cache->LightTerm = Buffers.GetPooled(NameLightTerm);
	for (int32 Index = 0; Index < VisibleLayers.Num(); ++Index)
	{
		const FPainterLayer& Layer = *VisibleLayers[Index];
		FHeadLightingCachedLayer& Cached = Cache->Layers.AddDefaulted_GetRef();
		Cached.Name = Layer.Name;
		Cached.Mask = Buffers.GetPooled(MaskName(Index));
		Cached.DisplayColor = Layer.Color;
		Cached.Opacity = Layer.Opacity;
		Cached.Blend = Layer.Blend;
	}
	Cache->FilterOpacity = Preset.Filter.FilterOpacity;
	Cache->bFilterVisible = Preset.Filter.bFilterVisible;
	ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
	int64 Bytes = 0;
	for (const TRefCountPtr<FRDGPooledBuffer>* Buffer : {&Cache->AO, &Cache->Normals, &Cache->TexelInfo, &Cache->Curvature, &Cache->CurvatureValue, &Cache->LightTerm})
	{
		Bytes += Buffer->IsValid() ? (*Buffer)->GetSize() : 0;
	}
	for (const FHeadLightingCachedLayer& Layer : Cache->Layers)
	{
		Bytes += Layer.Mask.IsValid() ? Layer.Mask->GetSize() : 0;
	}
	Cache->GPUBytes = Bytes;
	Cache->TotalSeconds = FPlatformTime::Seconds() - StartSeconds;
	OutCache = Cache;
	return true;
}

FRDGBufferRef AddHeadLightingComposePasses(FRDGBuilder& GraphBuilder, const FHeadLightingCache& Cache, FRDGBufferSRVRef AlbedoUnit)
{
	const FIntPoint Size = Cache.Size;
	const TShaderMapRef<FTextureSynthesisComposeFilterCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FRDGBufferRef Composite = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Size.X * Size.Y), TEXT("TextureSynthesis.LayerStack.Composite"));
	FComposeFilterParameters* Parameters = GraphBuilder.AllocParameters<FComposeFilterParameters>();
	Parameters->TextureSize = Size;
	Parameters->Albedo = AlbedoUnit;
	Parameters->LightTerm = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Cache.LightTerm));
	Parameters->CompositeOut = GraphBuilder.CreateUAV(Composite);
	Parameters->FilterOpacity = Cache.FilterOpacity;
	Parameters->FilterVisible = Cache.bFilterVisible ? 1 : 0;
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LightingCache.ComposeFilter"), ERDGPassFlags::Compute, Shader, Parameters,
		FComputeShaderUtils::GetGroupCount(Size, CacheThreadGroupSize));
	// The blends of the cached masks in layer order, then the display values.
	for (const FHeadLightingCachedLayer& Layer : Cache.Layers)
	{
		Composite = AddLayerBlendPass(GraphBuilder, Size, Composite, GraphBuilder.RegisterExternalBuffer(Layer.Mask), Layer.Name, Layer.DisplayColor, Layer.Opacity, Layer.Blend);
	}
	return AddLayerStackFinishPass(GraphBuilder, Size, Composite);
}
}
