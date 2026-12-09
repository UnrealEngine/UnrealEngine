// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"

#include "RendererInterface.h"
#include "RenderGraphResources.h"

#include "PCGAnalyzeMeshSection.generated.h"

class UPCGTextureData;

namespace UE::MeshPartition
{

/**
 * Analyzes a mesh terrain section's baked position texture, producing a position mask and populated tile data.
 *
 * Runs as a single render command with no CPU readbacks:
 *  1. Position mask: marks each texel whose (unpadded) input position falls inside the generation bounds, into a square power-of-two R8 mask.
 *     Analysis deliberately excludes padding texels so downstream scattering spends no work on them.
 *  2. Mask mip chain: Max-filtered downsample, allocated/built only down to the tile-collection mip.
 *  3. Collect tiles: gathers the populated 8x8 tile coords and count, so downstream passes only dispatch where the mask overlaps the
 *     generation volume (Tile Coords / Num Tiles outputs).
 *  4. Pad positions (output only, last): copies the input positions into a pooled texture and dilates content one texel into empty regions,
 *     so downstream bilinear samples at mask edges read valid positions (Padded Position output).
 *
 * Outputs the two textures as GPU-resident texture data and the tile buffers as raw buffer proxies.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnalyzeMeshSectionSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("AnalyzeMeshSection")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface
};

struct FPCGAnalyzeMeshSectionContext : public FPCGContext
{
protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

public:
	/** Pooled copy of the incoming positions with content dilated into empty texels; wrapped as the Padded Position output. */
	TRefCountPtr<IPooledRenderTarget> PaddedPositionHandle;
	TObjectPtr<UPCGTextureData> PaddedPositionData;

	/** Pooled square power-of-two R8 mask with a Max-filtered mip chain down to the tile-collection mip only; wrapped as the Position Mask output. */
	TRefCountPtr<IPooledRenderTarget> PositionMaskHandle;
	TObjectPtr<UPCGTextureData> PositionMaskData;

	bool bEnqueuedPositionMaskAnalysis = false;
	bool bCreatedOutputData = false;

	/** Coords of populated position mask tile texels, plus a { Count, 1, 1 } indirect-args buffer, for tile-indirect downstream dispatches. */
	TRefCountPtr<FRDGPooledBuffer> TileCoordsBuffer;
	TRefCountPtr<FRDGPooledBuffer> TileCountBuffer;
	uint32 TileCoordsSizeBytes = 0;

	/** Single uint32 holding the tile count, output as a raw buffer GPU proxy. */
	TRefCountPtr<FRDGPooledBuffer> NumTilesBuffer;
};

class FPCGAnalyzeMeshSectionElement : public IPCGElementWithCustomContext<FPCGAnalyzeMeshSectionContext>
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool SupportsGPUResidentData(FPCGContext* InContext) const override { return true; }
};

} // namespace UE::MeshPartition
