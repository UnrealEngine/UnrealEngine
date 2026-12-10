// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterInputOccupancyTileCull.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "HAL/IConsoleManager.h"
#include "Inputs/WaterInputTileCull.h"

static TAutoConsoleVariable<int32> CVarWaterOccupancyCulling(
	TEXT("r.Water.OccupancyCulling"),
	1,
	TEXT("Enable occupancy-mask tile culling for water inputs. 0 uses AABB culling only; 1 enables occupancy culling."),
	ECVF_RenderThreadSafe);

/** Mask and transform used to test tile footprints in the baked mesh's local grid. */
BEGIN_SHADER_PARAMETER_STRUCT(FWaterInputOccupancyParameters, )
	/** Immutable mask with conservative occupancy mips. */
	SHADER_PARAMETER_TEXTURE(Texture2D, OccupancyTexture)
	/** Mask X coordinate: dot(xy, translated tile position) + z. */
	SHADER_PARAMETER(FVector4f, CullToOccupancyX)
	/** Mask Y coordinate: dot(xy, translated tile position) + z. */
	SHADER_PARAMETER(FVector4f, CullToOccupancyY)
	/** Base-mip dimensions, used to clip footprints to the mask. */
	SHADER_PARAMETER(FIntPoint, OccupancyResolution)
	/** Last available mip, containing the whole footprint in one texel. */
	SHADER_PARAMETER(uint32, OccupancyLastMip)
END_SHADER_PARAMETER_STRUCT()

/** Applies occupancy culling to the implicit tile grid of a dense render target. */
class FWaterOccupancyDenseTileCullCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterOccupancyDenseTileCullCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterOccupancyDenseTileCullCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterInputRenderTargetTileCullParameters, Tiles)
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterInputOccupancyParameters, Occupancy)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("WATER_INPUT_TILE_ATLAS"), 0);
	}
};

/** Applies occupancy culling to resident atlas pages for the selected zone and view. */
class FWaterOccupancyAtlasTileCullCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterOccupancyAtlasTileCullCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterOccupancyAtlasTileCullCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterInputAtlasTileCullParameters, Tiles)
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterInputOccupancyParameters, Occupancy)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("WATER_INPUT_TILE_ATLAS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWaterOccupancyDenseTileCullCS, "/Plugin/Water/Private/Inputs/WaterInputOccupancyTileCull.usf", "MainCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FWaterOccupancyAtlasTileCullCS, "/Plugin/Water/Private/Inputs/WaterInputOccupancyTileCull.usf", "MainCS", SF_Compute);

FWaterInputOccupancyTileCuller::FWaterInputOccupancyTileCuller(FTextureReferenceRHIRef InTexture, const FTransform& InTransform, FVector2D InOrigin, double InCellSize, FIntPoint InResolution)
	: Texture(MoveTemp(InTexture))
	, Transform(InTransform)
	, Origin(InOrigin)
	, CellSize(InCellSize)
	, Resolution(InResolution)
{
}

bool FWaterInputOccupancyTileCuller::TryCullTiles_RenderThread(FRDGBuilder& GraphBuilder, const FWaterInputTileCullData& CullData) const
{
	check(IsInRenderingThread());

	if (CVarWaterOccupancyCulling.GetValueOnRenderThread() == 0)
	{
		return false;
	}

	FRHITexture* Mask = Texture ? Texture->GetReferencedTexture() : nullptr;
	const FVector Scale = Transform.GetScale3D();
	const FVector Up = Transform.GetRotation().GetAxisZ();
	const uint32 LastMip = FMath::CeilLogTwo(uint32(FMath::Max(Resolution.X, Resolution.Y)));

	// A tilted, nonplanar river cannot be inverted in XY alone. Retain AABB culling in that case, and while the texture is unavailable.
	if (!Mask || Mask->GetDesc().Extent != Resolution || Mask->GetDesc().NumMips != LastMip + 1
		|| CellSize <= 0.0 || FMath::Abs(Scale.X) <= UE_SMALL_NUMBER || FMath::Abs(Scale.Y) <= UE_SMALL_NUMBER
		|| FMath::Abs(Up.X) > UE_SMALL_NUMBER || FMath::Abs(Up.Y) > UE_SMALL_NUMBER)
	{
		return false;
	}

	// Subtract the large world translation in double precision before passing the local grid transform to the shader.
	const FVector LocalOrigin = Transform.InverseTransformPosition(FVector(CullData.WorldOrigin, Transform.GetTranslation().Z));
	const FVector AxisX = Transform.InverseTransformVector(FVector(CullData.WorldUnitsPerCullUnit, 0.0, 0.0)) / CellSize;
	const FVector AxisY = Transform.InverseTransformVector(FVector(0.0, CullData.WorldUnitsPerCullUnit, 0.0)) / CellSize;

	FWaterInputOccupancyParameters Occupancy;
	Occupancy.OccupancyTexture = Mask;
	Occupancy.CullToOccupancyX = FVector4f(AxisX.X, AxisY.X, (LocalOrigin.X - Origin.X) / CellSize, 0.0f);
	Occupancy.CullToOccupancyY = FVector4f(AxisX.Y, AxisY.Y, (LocalOrigin.Y - Origin.Y) / CellSize, 0.0f);
	Occupancy.OccupancyResolution = Resolution;
	Occupancy.OccupancyLastMip = LastMip;

	if (CullData.Parameters.IsType<FWaterInputAtlasTileCullParameters>())
	{
		FWaterOccupancyAtlasTileCullCS::FParameters* Parameters = GraphBuilder.AllocParameters<FWaterOccupancyAtlasTileCullCS::FParameters>();
		Parameters->Tiles = CullData.Parameters.Get<FWaterInputAtlasTileCullParameters>();
		Parameters->Occupancy = Occupancy;

		TShaderMapRef<FWaterOccupancyAtlasTileCullCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WaterOccupancyAtlasTileCull"), Shader, Parameters, Parameters->Tiles.CandidateArgs, CullData.CandidateArgsOffset);
	}
	else
	{
		FWaterOccupancyDenseTileCullCS::FParameters* Parameters = GraphBuilder.AllocParameters<FWaterOccupancyDenseTileCullCS::FParameters>();
		Parameters->Tiles = CullData.Parameters.Get<FWaterInputRenderTargetTileCullParameters>();
		Parameters->Occupancy = Occupancy;

		TShaderMapRef<FWaterOccupancyDenseTileCullCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		const uint32 NumCandidates = Parameters->Tiles.CandidateTileCount.X * Parameters->Tiles.CandidateTileCount.Y;

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WaterOccupancyDenseTileCull"), Shader, Parameters, FComputeShaderUtils::GetGroupCountWrapped(NumCandidates, 64));
	}

	return true;
}
