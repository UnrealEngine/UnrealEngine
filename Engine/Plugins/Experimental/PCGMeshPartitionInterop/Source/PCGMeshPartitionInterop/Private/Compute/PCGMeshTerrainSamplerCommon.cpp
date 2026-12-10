// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PCGMeshTerrainSamplerCommon.h"

#include "Elements/PCGMeshTerrainSampler.h"

#include "PCGContext.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGPin.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGKernelParamsCache.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Helpers/PCGHelpers.h"

#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"

#if WITH_EDITOR
#include "MeshPartition.h"
#include "MeshPartitionPreviewSection.h"
#endif

#include "RHIGlobals.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "GameFramework/Actor.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

#define LOCTEXT_NAMESPACE "PCGMeshTerrainSampler"

namespace UE::MeshPartition::PCGMeshTerrainSampler
{

namespace Private
{
	struct FLayoutParams
	{
		const UPCGDataBinding* Binding = nullptr;
		const UPCGComputeKernel* Kernel = nullptr;
		FBox GenerationBounds;
		float Density = 0.0f;
		bool bOverrideSurfaceTexelSize = false;
		float SurfaceTexelSizeOverride = 0.0f;
		bool bLogErrors = false;
	};

	void LogSkip(const FLayoutParams& InParams, const FText& InMessage, bool bIsError)
	{
#if PCG_KERNEL_LOGGING_ENABLED
		if (!InParams.bLogErrors)
		{
			return;
		}

		FPCGContext::FSharedContext<FPCGContext> SharedContext(InParams.Binding->GetContextHandle());
		if (bIsError)
		{
			PCG_KERNEL_VALIDATION_ERR(SharedContext.Get(), InParams.Kernel->GetSettings(), InMessage);
		}
		else
		{
			PCG_KERNEL_VALIDATION_WARN(SharedContext.Get(), InParams.Kernel->GetSettings(), InMessage);
		}
#endif
	}

	bool ComputeSectionLayout(const FLayoutParams& InParams, AActor* InSectionActor, FSectionLayout& OutLayout)
	{
		FVector2f UnitUVWorldSize = FVector2f::ZeroVector;
		const UMeshPartitionDefinition* Definition = nullptr;
		if (ACompiledSection* Compiled = Cast<ACompiledSection>(InSectionActor))
		{
			UnitUVWorldSize = Compiled->GetChannelTexcoordDesc();
			Definition = Compiled->GetBuildInfo().GetMegaMeshDefinition();
		}
#if WITH_EDITOR
		else if (APreviewSection* Preview = Cast<APreviewSection>(InSectionActor))
		{
			UnitUVWorldSize = Preview->GetChannelTexcoordDesc();
			const AMeshPartition* Parent = Preview->GetParent();
			Definition = Parent ? Parent->GetMeshPartitionDefinition() : nullptr;
		}
#endif

		if (!FMath::IsFinite(UnitUVWorldSize.X) || !FMath::IsFinite(UnitUVWorldSize.Y) || UnitUVWorldSize.X <= 0.0f || UnitUVWorldSize.Y <= 0.0f)
		{
			LogSkip(InParams, FText::Format(LOCTEXT("MissingTexcoordDesc", "Skipping section '{0}': channel texcoord metrics are unavailable."), FText::FromString(InSectionActor->GetName())), /*bIsError=*/false);
			return false;
		}

		const FVector Scale = InSectionActor->GetActorScale3D().GetAbs();
		if (Scale.ContainsNaN() || !FMath::IsNearlyEqual(Scale.X, Scale.Y) || !FMath::IsNearlyEqual(Scale.X, Scale.Z) || Scale.X <= UE_SMALL_NUMBER)
		{
			LogSkip(InParams, FText::Format(LOCTEXT("NonUniformScale", "Skipping section '{0}': Mesh Terrain Sampler requires a nonzero uniform section scale to preserve channel UV density."), FText::FromString(InSectionActor->GetName())), /*bIsError=*/false);
			return false;
		}

		// By default the bake matches the channel texture density the terrain was authored with, so it follows changes to the definition.
		float SurfaceTexelSize = InParams.SurfaceTexelSizeOverride;
		if (!InParams.bOverrideSurfaceTexelSize)
		{
			if (!Definition)
			{
				Definition = UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();
			}

			SurfaceTexelSize = Definition ? Definition->GetChannelTexelSize() : 0.0f;
		}

		// Matches the property's ClampMin, which overrides bypass.
		if (!FMath::IsFinite(SurfaceTexelSize) || SurfaceTexelSize < 1.0f)
		{
			LogSkip(InParams, LOCTEXT("InvalidSurfaceTexelSize", "Surface texel size must be finite and at least 1 cm."), /*bIsError=*/true);
			return false;
		}

		const double SamplesPerCentimeter = 1.0 / SurfaceTexelSize;
		const FVector2D RequestedResolution(UnitUVWorldSize.X * Scale.X * SamplesPerCentimeter, UnitUVWorldSize.Y * Scale.Y * SamplesPerCentimeter);
		const int32 MaxResolution = GMaxTextureDimensions / TileSize * TileSize;
		if (!FMath::IsFinite(RequestedResolution.X) || !FMath::IsFinite(RequestedResolution.Y) || RequestedResolution.X > MaxResolution || RequestedResolution.Y > MaxResolution)
		{
			LogSkip(InParams, LOCTEXT("SurfaceTexelSizeTooSmall", "The section size and surface texel size exceed the GPU texture dimension limit. Increase the channel texel size of the Mesh Partition Definition, or override Surface Texel Size."), /*bIsError=*/true);
			return false;
		}

		// Complete tiles let each analysis thread group own a whole tile.
		const FIntPoint Resolution(
			FMath::Max(1, FMath::CeilToInt(RequestedResolution.X / TileSize)) * TileSize,
			FMath::Max(1, FMath::CeilToInt(RequestedResolution.Y / TileSize)) * TileSize);

		const double TileWorldSizeU = UnitUVWorldSize.X * Scale.X * TileSize / Resolution.X;
		const double TileWorldSizeV = UnitUVWorldSize.Y * Scale.Y * TileSize / Resolution.Y;
		// Density is per square meter and tile sizes are in centimeters, so divide by 10000 cm^2 per m^2.
		const double PointsPerTile = InParams.Density * TileWorldSizeU * TileWorldSizeV / 10000.0;
		if (!FMath::IsFinite(PointsPerTile) || PointsPerTile > MAX_int32 || PointsPerTile <= 0.0)
		{
			LogSkip(InParams, LOCTEXT("InvalidTileDensity", "The requested density and section UV metrics produce an unsupported sample count."), /*bIsError=*/true);
			return false;
		}

		// Sections usually share their partition's transform, so section-local positions can be far from zero and lose precision when baked to 16 bits.
		// Baking relative to the generation bounds center keeps them small where points are sampled, whatever the section size.
		const FTransform& SectionTransform = InSectionActor->GetActorTransform();
		const FVector PositionOffset = SectionTransform.InverseTransformPosition(InParams.GenerationBounds.GetCenter());

		OutLayout.LocalToWorld = FMatrix44f(FTranslationMatrix(PositionOffset) * SectionTransform.ToMatrixWithScale());
		OutLayout.PositionOffset = FVector3f(PositionOffset);
		OutLayout.Resolution = Resolution;
		OutLayout.PointsPerTile = static_cast<float>(PointsPerTile);
		OutLayout.MaxPointsPerTile = FMath::CeilToInt(PointsPerTile);
		OutLayout.SectionSeed = PCGHelpers::ComputeSeedFromPosition(InSectionActor->GetActorLocation());
		OutLayout.MaskTolerance = static_cast<float>(FMath::Max(TileWorldSizeU, TileWorldSizeV) * 2.0 / TileSize);
		return true;
	}
}

FSamplerLayout ComputeSamplerLayout(const UPCGDataBinding* InBinding, const UPCGComputeKernel* InKernel, bool bLogErrors)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGMeshTerrainSampler::ComputeSamplerLayout);
	check(InBinding && InKernel);

	FSamplerLayout Layout;

	const FPCGKernelParams* KernelParams = InBinding->GetCachedKernelParams(InKernel);
	const IPCGGraphExecutionSource* ExecutionSource = InBinding->GetExecutionSource();
	const TArray<int32> InputIndices = InBinding->GetPinInputDataIndices(InKernel, PCGPinConstants::DefaultInputLabel);

	if (!KernelParams || !ExecutionSource || InputIndices.IsEmpty())
	{
		return Layout;
	}

	Private::FLayoutParams Params;
	Params.Binding = InBinding;
	Params.Kernel = InKernel;
	Params.bLogErrors = bLogErrors;
	Params.GenerationBounds = ExecutionSource->GetExecutionState().GetBounds();

	if (!Params.GenerationBounds.IsValid)
	{
		return Layout;
	}

	Params.Density = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, PointsPerSquareMeter));
	if (!FMath::IsFinite(Params.Density) || Params.Density < 0.0f)
	{
		Private::LogSkip(Params, LOCTEXT("InvalidDensity", "Points per square meter must be finite and nonnegative."), /*bIsError=*/true);
		return Layout;
	}

	if (Params.Density == 0.0f)
	{
		return Layout;
	}

	Params.bOverrideSurfaceTexelSize = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, bOverrideSurfaceTexelSize));
	Params.SurfaceTexelSizeOverride = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, SurfaceTexelSize));

	// Each section takes one slice of the positions array.
	const int32 MaxSections = FMath::Min<int32>(GMaxTextureArrayLayers, MAX_uint16);

	for (const int32 InputIndex : InputIndices)
	{
		const UPCGMeshTerrainSectionData* Section = Cast<UPCGMeshTerrainSectionData>(InBinding->GetInputDataCollection().TaggedData[InputIndex].Data);
		AActor* SectionActor = Section ? Section->GetSectionActor() : nullptr;

		if (!SectionActor)
		{
			continue;
		}

		if (Layout.Sections.Num() >= MaxSections)
		{
			Private::LogSkip(Params, FText::Format(LOCTEXT("TooManySections", "Too many mesh terrain sections overlap the generation bounds. Only the first {0} are sampled. Partition the graph onto a smaller grid size."), MaxSections), /*bIsError=*/false);
			break;
		}

		FSectionLayout SectionLayout;
		if (!Private::ComputeSectionLayout(Params, SectionActor, SectionLayout))
		{
			continue;
		}

		SectionLayout.InputDataIndex = InputIndex;
		SectionLayout.TileOffset = Layout.NumTiles;

		const FIntPoint NumTiles = SectionLayout.GetNumTiles();
		Layout.NumTiles += static_cast<uint32>(NumTiles.X * NumTiles.Y);
		Layout.SliceResolution = Layout.SliceResolution.ComponentMax(SectionLayout.Resolution);
		Layout.Sections.Add(MoveTemp(SectionLayout));
	}

	Layout.bFullPrecisionPositions = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, bFullPrecisionPositions));
	return Layout;
}

bool GetSampledSections(const FSamplerLayout& InLayout, TConstArrayView<uint32> InNumTilesPerSection, TArray<FSampledSection>& OutSections)
{
	OutSections.Reset();

	// The counts were written for the layout the analysis kernel computed. A section actor that became invalid since then shifts the sections after it, so the counts no longer describe this layout.
	if (InNumTilesPerSection.Num() != InLayout.Sections.Num())
	{
		return true;
	}

	int64 TotalPoints = 0;

	for (int32 SectionIndex = 0; SectionIndex < InLayout.Sections.Num(); ++SectionIndex)
	{
		const int64 NumPoints = static_cast<int64>(InNumTilesPerSection[SectionIndex]) * InLayout.Sections[SectionIndex].MaxPointsPerTile;

		if (NumPoints == 0)
		{
			continue;
		}

		// The sampler dispatches one thread per point of every section.
		TotalPoints += NumPoints;
		if (TotalPoints > MAX_int32)
		{
			OutSections.Reset();
			return false;
		}

		OutSections.Add({ SectionIndex, static_cast<int32>(NumPoints) });
	}

	return true;
}

TArray<uint32> PackSectionLayouts(const FSamplerLayout& InLayout)
{
	TArray<uint32> PackedSectionLayouts;
	PackedSectionLayouts.Reserve(InLayout.Sections.Num() * PackedSectionLayoutStride);

	for (const FSectionLayout& Section : InLayout.Sections)
	{
		const int32 SectionLayoutStart = PackedSectionLayouts.Num();

		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (int32 Column = 0; Column < 4; ++Column)
			{
				PackedSectionLayouts.Add(FMath::AsUInt(Section.LocalToWorld.M[Row][Column]));
			}
		}

		PackedSectionLayouts.Add(static_cast<uint32>(Section.Resolution.X));
		PackedSectionLayouts.Add(static_cast<uint32>(Section.Resolution.Y));
		PackedSectionLayouts.Add(Section.TileOffset);
		PackedSectionLayouts.Add(FMath::AsUInt(Section.MaskTolerance));
		PackedSectionLayouts.Add(FMath::AsUInt(Section.PointsPerTile));
		PackedSectionLayouts.Add(Section.MaxPointsPerTile);
		PackedSectionLayouts.Add(Section.SectionSeed);
		PackedSectionLayouts.SetNumZeroed(SectionLayoutStart + PackedSectionLayoutStride);
	}

	return PackedSectionLayouts;
}

void GetSectionLayoutFunctions(const TCHAR* InPrefix, TArray<FShaderFunctionDefinition>& OutFunctions)
{
	const FString Prefix(InPrefix);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetLocalToWorld"))
		.AddReturnType(EShaderFundamentalType::Float, 4, 4)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetResolution"))
		.AddReturnType(EShaderFundamentalType::Int, 2)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetTileOffset"))
		.AddReturnType(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetMaskTolerance"))
		.AddReturnType(EShaderFundamentalType::Float)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetPointsPerTile"))
		.AddReturnType(EShaderFundamentalType::Float)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetMaxPointsPerTile"))
		.AddReturnType(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Uint); // InSection

	OutFunctions.AddDefaulted_GetRef()
		.SetName(Prefix + TEXT("GetSectionSeed"))
		.AddReturnType(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Uint); // InSection
}

FString GetSectionLayoutHLSL(const TCHAR* InPrefix, const FString& InDataInterfaceName, const TCHAR* InBufferName)
{
	// Offsets in bytes within a packed section layout, matching PackSectionLayouts.
	FString Source = TEXT(
		"uint {Prefix}GetSectionLayoutAddress_{DataInterfaceName}(uint Section) { return Section * {SectionLayoutStride}u * 4u; }\n"
		"float4x4 {Prefix}GetLocalToWorld_{DataInterfaceName}(uint Section)\n"
		"{\n"
		"	const uint Address = {Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section);\n"
		"	return float4x4(\n"
		"		asfloat({DataInterfaceName}_{Buffer}.Load4(Address)),\n"
		"		asfloat({DataInterfaceName}_{Buffer}.Load4(Address + 16u)),\n"
		"		asfloat({DataInterfaceName}_{Buffer}.Load4(Address + 32u)),\n"
		"		asfloat({DataInterfaceName}_{Buffer}.Load4(Address + 48u)));\n"
		"}\n"
		"int2 {Prefix}GetResolution_{DataInterfaceName}(uint Section) { return int2({DataInterfaceName}_{Buffer}.Load2({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 64u)); }\n"
		"uint {Prefix}GetTileOffset_{DataInterfaceName}(uint Section) { return {DataInterfaceName}_{Buffer}.Load({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 72u); }\n"
		"float {Prefix}GetMaskTolerance_{DataInterfaceName}(uint Section) { return asfloat({DataInterfaceName}_{Buffer}.Load({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 76u)); }\n"
		"float {Prefix}GetPointsPerTile_{DataInterfaceName}(uint Section) { return asfloat({DataInterfaceName}_{Buffer}.Load({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 80u)); }\n"
		"uint {Prefix}GetMaxPointsPerTile_{DataInterfaceName}(uint Section) { return {DataInterfaceName}_{Buffer}.Load({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 84u); }\n"
		"uint {Prefix}GetSectionSeed_{DataInterfaceName}(uint Section) { return {DataInterfaceName}_{Buffer}.Load({Prefix}GetSectionLayoutAddress_{DataInterfaceName}(Section) + 88u); }\n");

	Source.ReplaceInline(TEXT("{Prefix}"), InPrefix);
	Source.ReplaceInline(TEXT("{Buffer}"), InBufferName);
	Source.ReplaceInline(TEXT("{SectionLayoutStride}"), *FString::FromInt(PackedSectionLayoutStride));
	Source.ReplaceInline(TEXT("{DataInterfaceName}"), *InDataInterfaceName);
	return Source;
}

}

#undef LOCTEXT_NAMESPACE
