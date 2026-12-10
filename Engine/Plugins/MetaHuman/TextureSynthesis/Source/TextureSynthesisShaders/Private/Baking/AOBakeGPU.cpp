// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/AOBakeGPU.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "BakeMeshData.h"
#include "BakePasses.h"
#include "TextureSynthesisShaderUtils.h"

BEGIN_SHADER_PARAMETER_STRUCT(FAOBakeParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHNodes)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SurfaceTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, GridCells)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, GridTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RayDirections)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, OutAO)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutNormal)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutInfo)
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER(FIntPoint, GridSize)
	SHADER_PARAMETER(int32, RowOffset)
	SHADER_PARAMETER(uint32, SamplesPerAxis)
	SHADER_PARAMETER(uint32, NumRays)
	SHADER_PARAMETER(uint32, Seed)
	SHADER_PARAMETER(float, InverseTotalRayWeight)
	SHADER_PARAMETER(float, MaxDistance)
	SHADER_PARAMETER(float, AttenuationDistance)
	SHADER_PARAMETER(float, OriginOffset)
	SHADER_PARAMETER(float, InteriorDistancePixels)
	SHADER_PARAMETER(float, GutterDistancePixels)
	SHADER_PARAMETER(float, CellsPerPixel)
END_SHADER_PARAMETER_STRUCT()

namespace UE::TextureSynthesis::Baking::Private
{
constexpr uint32 ThreadGroupSize = 8;
}

class FTextureSynthesisAOBakeCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisAOBakeCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisAOBakeCS, FGlobalShader);
	using FParameters = FAOBakeParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Baking::Private::ThreadGroupSize);
		UE::TextureSynthesis::Baking::Private::SetBakeCommonDefines(OutEnvironment);
	}
};

class FTextureSynthesisAOGutterCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisAOGutterCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisAOGutterCS, FGlobalShader);
	using FParameters = FAOBakeParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Baking::Private::ThreadGroupSize);
		UE::TextureSynthesis::Baking::Private::SetBakeCommonDefines(OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisAOBakeCS, "/Plugin/TextureSynthesis/Private/AOBake.usf", "BakeCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisAOGutterCS, "/Plugin/TextureSynthesis/Private/AOBake.usf", "GutterCS", SF_Compute);

namespace UE::TextureSynthesis::Baking::Private
{
// Rows per dispatch. Short dispatches keep each GPU submission well below the Windows timeout.
constexpr int32 RowsPerDispatch = 64;

bool BuildAORays(const FAOBakeSettings& Settings, TArray<FVector4f>& OutRays, float& OutInverseTotalRayWeight, FString& OutError)
{
	// The stock cosine distribution: a Fibonacci disc lattice lifted to the hemisphere, 1-based indices.
	OutRays.Reset();
	const double BiasThreshold = FMath::Cos(FMath::Clamp(90.0 - Settings.BiasAngleDegrees, 0.0, 90.0) * UE_DOUBLE_PI / 180.0);
	double TotalWeight = 0.0;
	for (int32 Index = 0; Index < Settings.NumRays; ++Index)
	{
		const double Fraction = (Index + 1) / UE_DOUBLE_GOLDEN_RATIO;
		const double Theta = UE_DOUBLE_TWO_PI * (Fraction - FMath::Floor(Fraction));
		const double Radius = FMath::Sqrt(static_cast<double>(Index + 1) / static_cast<double>(Settings.NumRays + 1));
		FVector3d Direction(Radius * FMath::Cos(Theta), Radius * FMath::Sin(Theta), 0.0);
		Direction.Z = FMath::Sqrt(FMath::Max(0.0, 1.0 - Direction.X * Direction.X - Direction.Y * Direction.Y));
		if (Direction.Z <= 0.0)
		{
			continue;
		}
		Direction.Normalize();
		double Weight = 1.0;
		if (Direction.Z < BiasThreshold)
		{
			Weight = FMath::Square(FMath::Clamp(Direction.Z / BiasThreshold, 0.0, 1.0));
		}
		TotalWeight += Weight;
		OutRays.Add(FVector4f(static_cast<float>(Direction.X), static_cast<float>(Direction.Y), static_cast<float>(Direction.Z), static_cast<float>(Weight)));
	}
	if (OutRays.IsEmpty() || TotalWeight <= 0.0001)
	{
		OutError = TEXT("The ray settings produce no weighted rays.");
		return false;
	}
	OutInverseTotalRayWeight = static_cast<float>(1.0 / TotalWeight);
	return true;
}

FRDGBufferRef UploadMeshArray(FRDGBuilder& GraphBuilder, const TCHAR* Name, uint32 BytesPerElement, uint32 NumElements, const void* Bytes)
{
	return CreateStructuredBuffer(GraphBuilder, Name, BytesPerElement, NumElements, Bytes, BytesPerElement * NumElements, ERDGInitialDataFlags::NoCopy);
}

FBakeMeshBuffers CreateBakeMeshBuffers(FRDGBuilder& GraphBuilder, const FBakeMeshData& Data, bool bWithTreeOrder)
{
	FBakeMeshBuffers Tree;
	Tree.Nodes = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.BVHNodes"), sizeof(FVector4f), Data.Nodes.Num(), Data.Nodes.GetData());
	Tree.BVHTriangles = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.BVHTriangles"), sizeof(FVector4f), Data.BVHTriangles.Num(), Data.BVHTriangles.GetData());
	if (bWithTreeOrder)
	{
		Tree.TreeOrder = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.TreeOrder"), sizeof(uint32), Data.TreeOrder.Num(), Data.TreeOrder.GetData());
	}
	return CreateBakeMeshSurfaceBuffers(GraphBuilder, Data, Tree);
}

FBakeMeshBuffers CreateBakeMeshSurfaceBuffers(FRDGBuilder& GraphBuilder, const FBakeMeshData& Data, const FBakeMeshBuffers& Tree)
{
	FBakeMeshBuffers Buffers;
	Buffers.Nodes = Tree.Nodes;
	Buffers.BVHTriangles = Tree.BVHTriangles;
	Buffers.TreeOrder = Tree.TreeOrder;
	Buffers.Surface = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.SurfaceTriangles"), sizeof(FVector4f), Data.Surface.Num(), Data.Surface.GetData());
	Buffers.GridCells = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.GridCells"), sizeof(FGridCell), Data.GridCells.Num(), Data.GridCells.GetData());
	Buffers.GridTriangles = UploadMeshArray(GraphBuilder, TEXT("TextureSynthesis.BakeMesh.GridTriangles"), sizeof(uint32), Data.GridTriangles.Num(), Data.GridTriangles.GetData());
	Buffers.GridSize = Data.GridSize;
	return Buffers;
}

FAOBakeBuffers AddAOBakePasses(FRDGBuilder& GraphBuilder, const FBakeMeshBuffers& Mesh, FRDGBufferRef Rays, int32 NumRays, float InverseTotalRayWeight,
	const FAOBakeSettings& Settings)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisAOBakeCS> BakeShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisAOGutterCS> GutterShader(ShaderMap);
	const int32 NumTexels = Settings.Width * Settings.Height;

	FAOBakeBuffers Outputs;
	FAOBakeParameters Shared;
	Shared.BVHNodes = GraphBuilder.CreateSRV(Mesh.Nodes);
	Shared.BVHTriangles = GraphBuilder.CreateSRV(Mesh.BVHTriangles);
	Shared.SurfaceTriangles = GraphBuilder.CreateSRV(Mesh.Surface);
	Shared.GridCells = GraphBuilder.CreateSRV(Mesh.GridCells);
	Shared.GridTriangles = GraphBuilder.CreateSRV(Mesh.GridTriangles);
	Shared.RayDirections = GraphBuilder.CreateSRV(Rays);
	Outputs.AO = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumTexels), TEXT("TextureSynthesis.AOBake.AO"));
	Outputs.TexelInfo = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumTexels), TEXT("TextureSynthesis.AOBake.TexelInfo"));
	Outputs.Normals = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), NumTexels), TEXT("TextureSynthesis.AOBake.Normal"));
	Shared.OutAO = GraphBuilder.CreateUAV(Outputs.AO);
	Shared.OutNormal = GraphBuilder.CreateUAV(Outputs.Normals);
	Shared.OutInfo = GraphBuilder.CreateUAV(Outputs.TexelInfo);
	Shared.TextureSize = FIntPoint(Settings.Width, Settings.Height);
	Shared.GridSize = Mesh.GridSize;
	Shared.RowOffset = 0;
	Shared.SamplesPerAxis = Settings.SamplesPerAxis;
	Shared.NumRays = NumRays;
	Shared.Seed = Settings.Seed;
	Shared.InverseTotalRayWeight = InverseTotalRayWeight;
	Shared.MaxDistance = Settings.MaxDistance > 0.0f ? Settings.MaxDistance : TNumericLimits<float>::Max();
	Shared.AttenuationDistance = Settings.AttenuationDistance;
	Shared.OriginOffset = Settings.OriginOffset;
	Shared.InteriorDistancePixels = UE_SQRT_2;
	Shared.GutterDistancePixels = static_cast<float>(Settings.GutterSize) * UE_SQRT_2;
	Shared.CellsPerPixel = 1.0f / static_cast<float>(GridCellPixels);

	for (int32 Row = 0; Row < Settings.Height; Row += RowsPerDispatch)
	{
		FAOBakeParameters* Parameters = GraphBuilder.AllocParameters<FAOBakeParameters>();
		*Parameters = Shared;
		Parameters->RowOffset = Row;
		const int32 Rows = FMath::Min(RowsPerDispatch, Settings.Height - Row);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.AOBake.Bake rows %d", Row), ERDGPassFlags::Compute,
			BakeShader, Parameters, FComputeShaderUtils::GetGroupCount(FIntPoint(Settings.Width, Rows), ThreadGroupSize));
		GraphBuilder.AddDispatchHint();
	}
	FAOBakeParameters* GutterParameters = GraphBuilder.AllocParameters<FAOBakeParameters>();
	*GutterParameters = Shared;
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.AOBake.Gutter"), ERDGPassFlags::Compute,
		GutterShader, GutterParameters, FComputeShaderUtils::GetGroupCount(FIntPoint(Settings.Width, Settings.Height), ThreadGroupSize));
	return Outputs;
}
}
