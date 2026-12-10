// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#define UE_API CHARACTEREDITTOOLS_API

class UTexture;
class UTextureRenderTarget2D;
struct FImage;

/** One UV layer as the compositor needs it (resolved from FCharacterTattooBuilderLayer). */
struct FCharacterTattooBuilderCompositeLayer
{
	FGuid Id;
	/** GPU path samples its RHI texture; CPU path reads it via the artwork reader. */
	TObjectPtr<UTexture> Artwork;
	/** Authoring UV. */
	FVector2f Center;
	/** UV units. */
	FVector2f Size;
	float AngleRadians = 0.f;
	float Opacity = 1.f;
	/** Position in the layer stack (bottom = 0); orders UV layers against stamps. INDEX_NONE = array order. */
	int32 StackIndex = INDEX_NONE;
};

/** CPU-projected stamp geometry on one surface (prototype Patch, already unpacked to the surface's UV0). */
struct FCharacterTattooBuilderStampPatch
{
	/** 3 per triangle: (projector U, projector V, normalized depth, facing). */
	TArray<FVector4f> ProjectorCorners;
	/** 3 per triangle: surface UV0 (render position). */
	TArray<FVector2f> TargetUVs;
	/** 1 per triangle: the surface-data triangle the patch triangle was cut from (ghost/footprint mapping onto posed positions). */
	TArray<int32> SurfaceTriangles;
	/** Cache identity (projection key + snapshot revision). */
	FString Key;
};

/** Orthographic projector of a stamp in reference space (prototype project_steps frame). */
struct FCharacterTattooBuilderStampProjector
{
	FVector3f Center = FVector3f::ZeroVector;
	/** Rotated by RotationDegrees (c*r + s*u). */
	FVector3f Right = FVector3f::ForwardVector;
	/** (-s*r + c*u). */
	FVector3f Up = FVector3f::UpVector;
	FVector3f Normal = FVector3f::RightVector;
	/** Width, height, depth. */
	FVector3f SizeCm = FVector3f(12.f, 12.f, 3.6f);
	float MinFacing = 0.25f;
};

/** GPU mode inputs shared by every surface of one stamp: occluder triangles (all surfaces) in reference space. */
struct FCharacterTattooBuilderStampOccluders
{
	/** 3 per triangle. */
	TArray<FVector3f> Positions;
	FString Key;
};

/** Per-surface vertex/index buffers of the GPU stamp mode (defined by the compositor's stamp buffers). */
struct FCharacterTattooBuilderStampSurfaceGeometry;

/** One stamp's contribution to one surface. */
struct FCharacterTattooBuilderCompositeStamp
{
	FGuid Id;
	/** Position in the layer stack (bottom = 0), shared with FCharacterTattooBuilderCompositeLayer::StackIndex. */
	int32 StackIndex = INDEX_NONE;
	TObjectPtr<UTexture> Artwork;
	float Opacity = 1.f;
	float MinFacing = 0.25f;
	/** "CPU" mode: the patch of this surface (empty patch = nothing on this surface). */
	TSharedPtr<const FCharacterTattooBuilderStampPatch> Patch;
	/** "GPU" mode: projector, connected triangles of this surface (surface triangle indices), occluders, surface buffers. */
	TOptional<FCharacterTattooBuilderStampProjector> Projector;
	TSharedPtr<const TArray<int32>> ConnectedTriangles;
	TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
	TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> SurfaceGeometry;
};

/** Skin triangles of a surface in its output UV (final mask + gutter, prototype skin_baker). */
struct FCharacterTattooBuilderSkinMaskGeometry
{
	/** 3 per triangle. */
	TArray<FVector2f> TargetUVs;
	FString Key;
	/** Dilation of the mask in pixels at the request resolution; -1 = the transfer gutter of the surface, else Resolution / 256 (prototype). */
	int32 GutterPixels = -1;
};

/** Optional UV transfer of a Transfer-mode surface. */
struct FCharacterTattooBuilderTransferGeometry
{
	/** Triangle corners: SourceUV (authoring) → TargetUV (mesh UV channel); 3 per triangle, built once per body. */
	TSharedPtr<const struct FCharacterTattooBuilderUVTransferBuffers> Buffers;
	int32 GutterPixels = 0;
};

struct FCharacterTattooBuilderSurfaceRequest
{
	FName Surface;
	/** Composite size. When the targets have another size (InteractiveResolution), the result is resampled bilinearly into the whole target. */
	int32 Resolution = 2048;
	/** Bottom to top, contributing only. */
	TArray<FCharacterTattooBuilderCompositeLayer> Layers;
	TOptional<FCharacterTattooBuilderTransferGeometry> Transfer;
	/** Stamp contributions, ordered against Layers by StackIndex. */
	TArray<FCharacterTattooBuilderCompositeStamp> Stamps;
	/** Null = no final mask. */
	TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> SkinMask;
	/** Destination (UAV-capable, RTF_RGBA16F). */
	TObjectPtr<UTextureRenderTarget2D> ColorTarget;
	TObjectPtr<UTextureRenderTarget2D> AlphaTarget;
	/**
	 * Owner's counter of writes to the targets outside this compositor (another backend, a clear, recreation, a restore). The GPU
	 * backend only updates the changed region of targets it wrote last with the same generation; any other value recomposites
	 * the whole surface.
	 */
	uint64 TargetGeneration = 0;
};

struct FCharacterTattooBuilderCompositeRequest
{
	int64 Revision = 0;
	TArray<FCharacterTattooBuilderSurfaceRequest> Surfaces;
	/** UV layers per accumulate dispatch (config Quality.LayersPerPass, clamped to the shader limit); <= 0 = the backend default. */
	int32 LayersPerPass = 0;
	/** "GPU" stamp mode: projector depth-map size and depth bias (config Quality.StampDepthResolution / StampDepthBias). */
	int32 StampDepthResolution = 1024;
	float StampDepthBias = 0.002f;
	/**
	 * GPU backend: true keeps the pixel-id (coverage) maps built for this request resident for later requests at the same
	 * resolution. false builds them for this request only and leaves none behind (one-off bakes at another resolution than
	 * the live maps, e.g. 4K maps of 64 MB each). The CPU backend ignores it.
	 */
	bool bCacheCoverage = true;
	/** GPU backend: false = the targets are written once (bakes); no dirty-rect history (and no reference) is kept for them. */
	bool bKeepTargetHistory = true;
};

/** Composite timings (filled when the request asked for them). */
struct FCharacterTattooBuilderCompositeStats
{
	/** Request build + submit. */
	double GameThreadMs = 0.0;
	/** Graph setup + execute on RT. */
	double RenderThreadMs = 0.0;
	/** RDG GPU timestamp; -1 when unavailable. */
	double GpuMs = -1.0;
	/** Submit → completion observed on the game thread. */
	double EndToEndMs = 0.0;
	/** False when the backend could not write every requested surface (shaders unavailable, target size/format unsupported). */
	bool bSucceeded = true;
};

DECLARE_DELEGATE_TwoParams(FOnCharacterTattooBuilderCompositeDone, int64 /*Revision*/, const FCharacterTattooBuilderCompositeStats&);

/**
 * Turns resolved layers into Face/Body maps. GPU backend: one RDG graph per request, enqueued in order on the render thread,
 * so the last submission always wins on the shared targets (no stale overwrite). CPU backend: ParallelFor reference
 * implementation (CPU reference + benchmark) that uploads its result into the same targets.
 */
class ICharacterTattooBuilderCompositor
{
public:
	virtual ~ICharacterTattooBuilderCompositor() = default;
	/** "GPU" or "CPU". */
	virtual ECharacterTattooBuilderBackend GetBackend() const = 0;
	/** Game thread. InOnDone runs on the game thread once the targets hold Revision. */
	virtual void Submit(FCharacterTattooBuilderCompositeRequest&& InRequest, FOnCharacterTattooBuilderCompositeDone InOnDone) = 0;
	/** Drops completion callbacks of revisions older than InRevision (work already on the GPU still runs; it is overwritten). */
	virtual void CancelBefore(int64 InRevision) = 0;
	/** Blocks until all submitted work completed (FlushRenderingCommands for GPU). */
	virtual void Flush() = 0;
	/** Drops the backend's caches (GPU: also the dirty-rect histories and their references to the targets). */
	virtual void ResetCaches() {}
};

/**
 * Reads artwork pixels for the CPU backend (CPU reference + benchmark baseline), so shipping paths never need CPU texture data.
 * Default (editor) reader: Texture->Source mip 0, converted to linear float as the SRV would (sRGB decoded when SRGB).
 * Tests supply an in-memory reader.
 */
class ICharacterTattooBuilderArtworkReader
{
public:
	virtual ~ICharacterTattooBuilderArtworkReader() = default;
	/** Fills OutImage with InTexture's mip 0 as linear RGBA32F. Returns false when the pixels are unavailable. */
	virtual bool ReadLinear(UTexture* InTexture, FImage& OutImage) const = 0;
};

/**
 * Factory for InBackend. InArtworkReader is used by the CPU backend; null = the default reader. A GPU request falls back to the
 * CPU backend where the GPU one is unavailable (editor builds only).
 */
UE_API TSharedRef<ICharacterTattooBuilderCompositor> MakeTattooBuilderCompositor(ECharacterTattooBuilderBackend InBackend, TSharedPtr<const ICharacterTattooBuilderArtworkReader> InArtworkReader = nullptr);

#undef UE_API
