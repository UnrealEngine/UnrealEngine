// Copyright Epic Games, Inc. All Rights Reserved.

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

#include "Algo/Count.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "RHIGlobals.h"

#define LOCTEXT_NAMESPACE "PCGMeshTerrainSampler"

namespace UE::MeshPartition::PCGMeshTerrainSampler
{

TOptional<FSectionLayout> ComputeSectionLayout(const UPCGDataBinding* InBinding, const UPCGComputeKernel* InKernel, bool bLogErrors)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGMeshTerrainSampler::ComputeSectionLayout);
	check(InBinding && InKernel);

	const FPCGKernelParams* KernelParams = InBinding->GetCachedKernelParams(InKernel);
	const IPCGGraphExecutionSource* ExecutionSource = InBinding->GetExecutionSource();
	// Kernel validation rejects multiple sections. No section is not an error, it produces no points.
	const TArray<int32> InputIndices = InBinding->GetPinInputDataIndices(InKernel, PCGPinConstants::DefaultInputLabel);
	const UPCGMeshTerrainSectionData* Section = InputIndices.Num() == 1 ? Cast<UPCGMeshTerrainSectionData>(InBinding->GetInputDataCollection().TaggedData[InputIndices[0]].Data) : nullptr;
	AActor* SectionActor = Section ? Section->GetSectionActor() : nullptr;

	if (!KernelParams || !ExecutionSource || !SectionActor)
	{
		return {};
	}

	const FBox GenerationBounds = ExecutionSource->GetExecutionState().GetBounds();
	if (!GenerationBounds.IsValid)
	{
		return {};
	}

	const auto Skip = [InBinding, InKernel, bLogErrors](const FText& Message, bool bIsError) -> TOptional<FSectionLayout>
	{
		if (bLogErrors)
		{
			FPCGContext::FSharedContext<FPCGContext> SharedContext(InBinding->GetContextHandle());
			if (bIsError)
			{
				PCG_KERNEL_VALIDATION_ERR(SharedContext.Get(), InKernel->GetSettings(), Message);
			}
			else
			{
				PCG_KERNEL_VALIDATION_WARN(SharedContext.Get(), InKernel->GetSettings(), Message);
			}
		}
		return {};
	};

	const float Density = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, PointsPerSquareMeter));
	if (!FMath::IsFinite(Density) || Density < 0.0f)
	{
		return Skip(LOCTEXT("InvalidDensity", "Points per square meter must be finite and nonnegative."), /*bIsError=*/true);
	}

	if (Density == 0.0f)
	{
		return {};
	}

	FVector2f UnitUVWorldSize = FVector2f::ZeroVector;
	TArray<TObjectPtr<UStaticMesh>> Meshes;
	const UMeshPartitionDefinition* Definition = nullptr;
	if (ACompiledSection* Compiled = Cast<ACompiledSection>(SectionActor))
	{
		UnitUVWorldSize = Compiled->GetChannelTexcoordDesc();
		Meshes = Compiled->GetStaticMeshes();
		Definition = Compiled->GetBuildInfo().GetMegaMeshDefinition();
	}
#if WITH_EDITOR
	else if (APreviewSection* Preview = Cast<APreviewSection>(SectionActor))
	{
		UnitUVWorldSize = Preview->GetChannelTexcoordDesc();
		Meshes = Preview->GetMeshes();
		const AMeshPartition* Parent = Preview->GetParent();
		Definition = Parent ? Parent->GetMeshPartitionDefinition() : nullptr;
	}
#endif

	const int32 NumMeshes = static_cast<int32>(Algo::CountIf(Meshes, [](const TObjectPtr<UStaticMesh>& Mesh)
	{
		return Mesh != nullptr;
	}));

	if (NumMeshes > 1)
	{
		return Skip(FText::Format(LOCTEXT("MultipleMeshes", "Skipping section '{0}': Mesh Terrain Sampler currently requires one mesh per section."), FText::FromString(SectionActor->GetName())), /*bIsError=*/false);
	}

	if (!FMath::IsFinite(UnitUVWorldSize.X) || !FMath::IsFinite(UnitUVWorldSize.Y) || UnitUVWorldSize.X <= 0.0f || UnitUVWorldSize.Y <= 0.0f)
	{
		return Skip(FText::Format(LOCTEXT("MissingTexcoordDesc", "Skipping section '{0}': channel texcoord metrics are unavailable."), FText::FromString(SectionActor->GetName())), /*bIsError=*/false);
	}

	const FVector Scale = SectionActor->GetActorScale3D().GetAbs();
	if (Scale.ContainsNaN() || !FMath::IsNearlyEqual(Scale.X, Scale.Y) || !FMath::IsNearlyEqual(Scale.X, Scale.Z) || Scale.X <= UE_SMALL_NUMBER)
	{
		return Skip(LOCTEXT("NonUniformScale", "Mesh Terrain Sampler requires a nonzero uniform section scale to preserve channel UV density."), /*bIsError=*/false);
	}

	// By default the bake matches the channel texture density the terrain was authored with, so it follows changes to the definition.
	float SurfaceTexelSize = 0.0f;
	if (KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, bOverrideSurfaceTexelSize)))
	{
		SurfaceTexelSize = KernelParams->GetValueFloat(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, SurfaceTexelSize));
	}
	else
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
		return Skip(LOCTEXT("InvalidSurfaceTexelSize", "Surface texel size must be finite and at least 1 cm."), /*bIsError=*/true);
	}

	const double SamplesPerCentimeter = 1.0 / SurfaceTexelSize;
	const FVector2D RequestedResolution(UnitUVWorldSize.X * Scale.X * SamplesPerCentimeter, UnitUVWorldSize.Y * Scale.Y * SamplesPerCentimeter);
	const int32 MaxResolution = GMaxTextureDimensions / TileSize * TileSize;
	if (!FMath::IsFinite(RequestedResolution.X) || !FMath::IsFinite(RequestedResolution.Y) || RequestedResolution.X > MaxResolution || RequestedResolution.Y > MaxResolution)
	{
		return Skip(LOCTEXT("SurfaceTexelSizeTooSmall", "The section size and surface texel size exceed the GPU texture dimension limit. Increase the channel texel size of the Mesh Partition Definition, or override Surface Texel Size."), /*bIsError=*/true);
	}

	// Complete tiles let each analysis thread group own a whole tile.
	const FIntPoint Resolution(
		FMath::Max(1, FMath::CeilToInt(RequestedResolution.X / TileSize)) * TileSize,
		FMath::Max(1, FMath::CeilToInt(RequestedResolution.Y / TileSize)) * TileSize);

	const double TileWorldSizeU = UnitUVWorldSize.X * Scale.X * TileSize / Resolution.X;
	const double TileWorldSizeV = UnitUVWorldSize.Y * Scale.Y * TileSize / Resolution.Y;
	// Density is per square meter and tile sizes are in centimeters, so divide by 10000 cm^2 per m^2.
	const double PointsPerTile = Density *TileWorldSizeU * TileWorldSizeV / 10000.0;
	if (!FMath::IsFinite(PointsPerTile) || PointsPerTile > MAX_int32 || PointsPerTile <= 0.0)
	{
		return Skip(LOCTEXT("InvalidTileDensity", "The requested density and section UV metrics produce an unsupported sample count."), /*bIsError=*/true);
	}

	// Sections usually share their partition's transform, so section-local positions can be far from zero and lose precision when baked to 16 bits.
	// Baking relative to the generation bounds center keeps them small where points are sampled, whatever the section size.
	const FTransform& SectionTransform = SectionActor->GetActorTransform();
	const FVector PositionOffset = SectionTransform.InverseTransformPosition(GenerationBounds.GetCenter());

	FSectionLayout Layout;
	Layout.LocalToWorld = FMatrix44f(FTranslationMatrix(PositionOffset) * SectionTransform.ToMatrixWithScale());
	Layout.PositionOffset = FVector3f(PositionOffset);
	Layout.Resolution = Resolution;
	Layout.PointsPerTile = static_cast<float>(PointsPerTile);
	Layout.CandidatesPerTile = FMath::CeilToInt(PointsPerTile);
	Layout.SectionSeed = PCGHelpers::ComputeSeedFromPosition(SectionActor->GetActorLocation());
	Layout.MaskTolerance = static_cast<float>(FMath::Max(TileWorldSizeU, TileWorldSizeV) * 2.0 / TileSize);
	Layout.bFullPrecisionPositions = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGMeshTerrainSamplerSettings, bFullPrecisionPositions));
	return Layout;
}

}

#undef LOCTEXT_NAMESPACE
