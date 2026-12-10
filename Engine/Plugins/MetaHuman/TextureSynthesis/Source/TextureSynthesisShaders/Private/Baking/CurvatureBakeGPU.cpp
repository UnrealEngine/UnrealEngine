// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/CurvatureBakeGPU.h"

#include "Baking/CurvatureBakeGPUPrivate.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "BakeMeshData.h"
#include "BakePasses.h"
#include "TextureSynthesisShaderUtils.h"

BEGIN_SHADER_PARAMETER_STRUCT(FCurvatureBakeParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHNodes)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SurfaceTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, GridCells)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, GridTriangles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TreeOrder)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, RingOffsets)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, OutCurvature)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutInfo)
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER(FIntPoint, GridSize)
	SHADER_PARAMETER(int32, RowOffset)
	SHADER_PARAMETER(uint32, SamplesPerAxis)
	SHADER_PARAMETER(uint32, NumSecondaryRays)
	SHADER_PARAMETER(float, RingRadius)
	SHADER_PARAMETER(float, RayOffset)
	SHADER_PARAMETER(float, RayLength)
	SHADER_PARAMETER(float, InteriorDistancePixels)
	SHADER_PARAMETER(float, GutterDistancePixels)
	SHADER_PARAMETER(float, CellsPerPixel)
END_SHADER_PARAMETER_STRUCT()

namespace UE::TextureSynthesis::Baking::Private
{
constexpr uint32 CurvatureThreadGroupSize = 8;
// Rows per dispatch. Short dispatches keep each GPU submission well below the Windows timeout.
constexpr int32 CurvatureRowsPerDispatch = 64;
}

class FTextureSynthesisCurvatureBakeCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisCurvatureBakeCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisCurvatureBakeCS, FGlobalShader);
	using FParameters = FCurvatureBakeParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Baking::Private::CurvatureThreadGroupSize);
		UE::TextureSynthesis::Baking::Private::SetBakeCommonDefines(OutEnvironment);
	}
};

class FTextureSynthesisCurvatureGutterCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisCurvatureGutterCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisCurvatureGutterCS, FGlobalShader);
	using FParameters = FCurvatureBakeParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Baking::Private::CurvatureThreadGroupSize);
		UE::TextureSynthesis::Baking::Private::SetBakeCommonDefines(OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisCurvatureBakeCS, "/Plugin/TextureSynthesis/Private/CurvatureBake.usf", "BakeCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisCurvatureGutterCS, "/Plugin/TextureSynthesis/Private/CurvatureBake.usf", "GutterCS", SF_Compute);

namespace UE::TextureSynthesis::Baking
{
double ComputeSurfaceArea(const FAOBakeMesh& Mesh)
{
	double Area = 0.0;
	for (int32 Corner = 0; Corner + 2 < Mesh.Positions.Num(); Corner += 3)
	{
		const FVector3d P0(Mesh.Positions[Corner]);
		const FVector3d Cross = (FVector3d(Mesh.Positions[Corner + 1]) - P0).Cross(FVector3d(Mesh.Positions[Corner + 2]) - P0);
		Area += 0.5 * Cross.Length();
	}
	return Area;
}

float PainterCurvatureValue(float Curvature, float ConvexBound, float ConcaveBound)
{
	const double C = Curvature;
	const double Bound = C >= 0.0 ? ConvexBound : ConcaveBound;
	const double Magnitude = FMath::Loge(1.0 + 20.0 * FMath::Abs(C) / Bound) / FMath::Loge(21.0);
	return static_cast<float>(FMath::Clamp(0.5 + 0.5 * (C > 0.0 ? 1.0 : (C < 0.0 ? -1.0 : 0.0)) * Magnitude, 0.0, 1.0));
}

double ComputeBoundingBoxDiagonal(const FAOBakeMesh& Mesh)
{
	FVector3f Min(TNumericLimits<float>::Max());
	FVector3f Max(-TNumericLimits<float>::Max());
	for (const FVector3f& Position : Mesh.Positions)
	{
		Min = Min.ComponentMin(Position);
		Max = Max.ComponentMax(Position);
	}
	return FVector3d(Max - Min).Length();
}

namespace Private
{
void BuildRingOffsets(int32 NumSecondaryRays, TArray<FVector2f>& OutOffsets)
{
	OutOffsets.Reset();
	for (int32 Ray = 0; Ray < NumSecondaryRays; ++Ray)
	{
		const double Angle = UE_DOUBLE_TWO_PI * (Ray + 0.5) / NumSecondaryRays;
		OutOffsets.Add(FVector2f(static_cast<float>(FMath::Cos(Angle)), static_cast<float>(FMath::Sin(Angle))));
	}
}

FCurvatureBakeBuffers AddCurvatureBakePasses(FRDGBuilder& GraphBuilder, const FBakeMeshBuffers& Mesh, FRDGBufferRef RingOffsets, const FCurvatureBakeSettings& Settings)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisCurvatureBakeCS> BakeShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisCurvatureGutterCS> GutterShader(ShaderMap);
	checkf(Mesh.TreeOrder, TEXT("The texture synthesis curvature bake has no tree order."));
	const int32 NumTexels = Settings.Width * Settings.Height;

	FCurvatureBakeBuffers Outputs;
	FCurvatureBakeParameters Shared;
	Shared.BVHNodes = GraphBuilder.CreateSRV(Mesh.Nodes);
	Shared.BVHTriangles = GraphBuilder.CreateSRV(Mesh.BVHTriangles);
	Shared.SurfaceTriangles = GraphBuilder.CreateSRV(Mesh.Surface);
	Shared.GridCells = GraphBuilder.CreateSRV(Mesh.GridCells);
	Shared.GridTriangles = GraphBuilder.CreateSRV(Mesh.GridTriangles);
	Shared.TreeOrder = GraphBuilder.CreateSRV(Mesh.TreeOrder);
	Shared.RingOffsets = GraphBuilder.CreateSRV(RingOffsets);
	Outputs.Curvature = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumTexels), TEXT("TextureSynthesis.CurvatureBake.Curvature"));
	Outputs.TexelInfo = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumTexels), TEXT("TextureSynthesis.CurvatureBake.TexelInfo"));
	Shared.OutCurvature = GraphBuilder.CreateUAV(Outputs.Curvature);
	Shared.OutInfo = GraphBuilder.CreateUAV(Outputs.TexelInfo);
	Shared.TextureSize = FIntPoint(Settings.Width, Settings.Height);
	Shared.GridSize = Mesh.GridSize;
	Shared.RowOffset = 0;
	Shared.SamplesPerAxis = Settings.SamplesPerAxis;
	Shared.NumSecondaryRays = Settings.NumSecondaryRays;
	// Absolute lengths in mesh units, converted once to float.
	Shared.RingRadius = static_cast<float>(Settings.RingRadius);
	Shared.RayOffset = static_cast<float>(Settings.RayOffset);
	Shared.RayLength = static_cast<float>(Settings.RayLength);
	Shared.InteriorDistancePixels = UE_SQRT_2;
	Shared.GutterDistancePixels = static_cast<float>(Settings.GutterSize) * UE_SQRT_2;
	Shared.CellsPerPixel = 1.0f / static_cast<float>(GridCellPixels);

	for (int32 Row = 0; Row < Settings.Height; Row += CurvatureRowsPerDispatch)
	{
		FCurvatureBakeParameters* Parameters = GraphBuilder.AllocParameters<FCurvatureBakeParameters>();
		*Parameters = Shared;
		Parameters->RowOffset = Row;
		const int32 Rows = FMath::Min(CurvatureRowsPerDispatch, Settings.Height - Row);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.CurvatureBake.Bake rows %d", Row), ERDGPassFlags::Compute,
			BakeShader, Parameters, FComputeShaderUtils::GetGroupCount(FIntPoint(Settings.Width, Rows), CurvatureThreadGroupSize));
		GraphBuilder.AddDispatchHint();
	}
	FCurvatureBakeParameters* GutterParameters = GraphBuilder.AllocParameters<FCurvatureBakeParameters>();
	*GutterParameters = Shared;
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.CurvatureBake.Gutter"), ERDGPassFlags::Compute,
		GutterShader, GutterParameters, FComputeShaderUtils::GetGroupCount(FIntPoint(Settings.Width, Settings.Height), CurvatureThreadGroupSize));
	return Outputs;
}

void ToneMapCurvature(const FCurvatureBakeSettings& Settings, FCurvatureBakeResult& InOutResult)
{
	const int32 NumTexels = InOutResult.Curvature.Num();
	InOutResult.Value.SetNumUninitialized(NumTexels);
	int32 CoveredTexels = 0;
	float Smallest = TNumericLimits<float>::Max();
	float Largest = -TNumericLimits<float>::Max();
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		const uint32 Info = InOutResult.TexelInfo[Index];
		const uint32 Count = Info & SampleCountMask;
		if (Count > 0)
		{
			++CoveredTexels;
			Smallest = FMath::Min(Smallest, InOutResult.Curvature[Index]);
			Largest = FMath::Max(Largest, InOutResult.Curvature[Index]);
		}
		InOutResult.Value[Index] = Info != 0 ? PainterCurvatureValue(InOutResult.Curvature[Index], Settings.ConvexBound, Settings.ConcaveBound) : 0.5f;
	}
	InOutResult.RawRange = CoveredTexels > 0 ? FVector2f(Smallest, Largest) : FVector2f::ZeroVector;
}
}
}
