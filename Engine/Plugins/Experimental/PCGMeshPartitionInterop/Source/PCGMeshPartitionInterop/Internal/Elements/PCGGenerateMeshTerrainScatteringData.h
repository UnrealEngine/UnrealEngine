// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"

#include "RendererInterface.h"
#include "RenderGraphResources.h"
#include "RHIGPUReadback.h"

#include "PCGGenerateMeshTerrainScatteringData.generated.h"

namespace UE::MeshPartition
{

/**
 * Generates mesh terrain scattering data. Consumes the outputs of Analyze Mesh Section plus externally generated grass maps.
 *
 * Runs as a sequence of GPU passes with two CPU sync points (GPU readbacks):
 *  1. Grass mask: combines the position mask with grass map coverage per layer via tile-indirect sparse dispatch, then builds a Max-filtered
 *     mip chain on the result. Usable tile inputs and matching grass maps / position mask resolutions are required (validated up front).
 *  2. Layer info: converts each layer's density and mask coverage into { TargetLod, MaxCellCount }, and reads the total cell count back to the
 *     CPU to size the seeding pass exactly.
 *  3. Scattering seeds: emits one seed per candidate cell into the scattering data buffer, and reads back the live thread count.
 *
 * Outputs Layer Info and Scattering Data as GPU-resident raw buffer proxies, plus NumScatteringThreads as an attribute set so downstream
 * custom HLSL kernels can size their dispatch.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGGenerateMeshTerrainScatteringDataSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	//~End UObject interface

	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GenerateMeshTerrainScatteringData")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	/** True (unpadded) channel texture resolution, used for layer info cell counts. Falls back to the Position input's resolution when zero. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	int32 ChannelTextureResolutionX = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	int32 ChannelTextureResolutionY = 0;

	/** Debug: when >= 0, analyzes only this grass layer and treats all others as empty, so downstream scattering emits only this layer. -1 disables. Transient: never saved; Serialize keeps it in the CRC. */
	UPROPERTY(EditAnywhere, Transient, Category = Debug, meta = (PCG_Overridable))
	int32 DebugGrassLayer = -1;
};

struct FPCGGenerateMeshTerrainScatteringDataContext : public FPCGContext
{
public:
	bool bEnqueuedGrassMask = false;

	/** GPU grass mask (Texture2DArray, one slice per grass map slice) produced by the analysis pass. */
	TRefCountPtr<IPooledRenderTarget> GrassMaskTexture;

	/** Layer info output: int2 { TargetLod, MaxCellCount } per layer. */
	TRefCountPtr<FRDGPooledBuffer> LayerInfoBuffer;
	uint32 LayerInfoSizeBytes = 0;

	/** Tile coords as consumed by the grass mask/seeding passes: the registered GPU input, or the uploaded copy of a CPU input. */
	TRefCountPtr<FRDGPooledBuffer> TileCoordsBuffer;

	/** In-flight readback of the total cell count, which sizes the scattering seeds buffer and dispatch exactly. */
	TSharedPtr<FRHIGPUBufferReadback> TotalCellsReadback;
	bool bEnqueuedScatteringData = false;

	/** Scattering group seeds (uint4 per seed). */
	TRefCountPtr<FRDGPooledBuffer> ScatteringDataBuffer;
	uint32 ScatteringDataSizeBytes = 0;

	/** In-flight readback of the scattering thread count, emitted as the NumScatteringThreads attribute set. */
	TSharedPtr<FRHIGPUBufferReadback> NumThreadsReadback;
	uint32 NumScatteringThreads = 0;
	bool bNumScatteringThreadsValid = false;
};

class FPCGGenerateMeshTerrainScatteringDataElement : public IPCGElementWithCustomContext<FPCGGenerateMeshTerrainScatteringDataContext>
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool SupportsGPUResidentData(FPCGContext* InContext) const override { return true; }
};

} // namespace UE::MeshPartition
