// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGElement.h"
#include "PCGSettings.h"

#include "Containers/Array.h"
#include "UObject/NameTypes.h"

#include "PCGMeshTerrainSampler.generated.h"

namespace UE::MeshPartition
{

/** A baked terrain channel to sample into a float attribute. */
USTRUCT(BlueprintType)
struct FPCGMeshTerrainSamplerChannel
{
	GENERATED_BODY()

	/** Name of the baked terrain channel to sample, as defined in the Mesh Partition Definition asset. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	FName ChannelName;

	/** Float attribute receiving the sampled weight. Leave empty to use Channel Name. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	FName OutputAttributeName;
};

/** Generates surface-aligned points on mesh terrain sections using the GPU, clipped to the generation bounds. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGMeshTerrainSamplerSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	UPCGMeshTerrainSamplerSettings();

	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MeshTerrainSampler")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMeshTerrainSampler", "NodeTitle", "Mesh Terrain Sampler"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMeshTerrainSampler", "NodeTooltip", "Generates surface-aligned points on mesh terrain sections using the GPU, clipped to the generation bounds."); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Sampler; }
	virtual void CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const override;
#endif
	virtual bool UseSeed() const override { return true; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	/** Target number of points per square meter, using the section's channel UV metrics. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_OverridableCPUAndGPUWithReadback, ClampMin = "0"))
	float PointsPerSquareMeter = 1.0f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay, meta = (PCG_OverridableCPUAndGPUWithReadback, InlineEditConditionToggle))
	bool bOverrideSurfaceTexelSize = false;

	/** Overrides the channel texel size of the section's Mesh Partition Definition. World-space size of the texels in the baked surface texture used to place and orient points. The texel count along each axis of a section is rounded up to a multiple of 8, so the actual texel size can be slightly smaller. Smaller values capture finer surface detail at increased GPU memory cost. Changing this value reshuffles point placement. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay, meta = (PCG_OverridableCPUAndGPUWithReadback, EditCondition = "bOverrideSurfaceTexelSize", ClampMin = "1", Units = "Centimeters"))
	float SurfaceTexelSize = 100.0f;

	/** Bake surface positions as 32-bit floats instead of 16-bit. Positions are stored relative to the center of the generation bounds, so 16-bit precision drops with distance from it, which mostly matters for large unpartitioned generation bounds. Doubles the GPU memory of the baked surface texture. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay, meta = (PCG_OverridableCPUAndGPUWithReadback))
	bool bFullPrecisionPositions = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Attributes", meta = (InlineEditConditionToggle))
	bool bOutputChannelUV = false;

	/** Output the section's channel-atlas UV, using mesh UV0. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Attributes", meta = (EditCondition = "bOutputChannelUV"))
	FName ChannelUVAttributeName = FName("ChannelUV");

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Attributes", meta = (InlineEditConditionToggle))
	bool bOutputSurfaceNormal = false;

	/** Output the world-space normal used for point rotation, reconstructed from the position bake rather than interpolated vertex normals. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Attributes", meta = (EditCondition = "bOutputSurfaceNormal"))
	FName SurfaceNormalAttributeName = FName("SurfaceNormal");

	/**
	 * Baked channel weights sampled with bilinear filtering at mip 0. Channels absent from a section produce zero.
	 * Adding a channel does not filter points; use its output attribute in a downstream filter to restrict placement to that channel.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Attributes", meta = (TitleProperty = "ChannelName"))
	TArray<FPCGMeshTerrainSamplerChannel> Channels;
};

}
