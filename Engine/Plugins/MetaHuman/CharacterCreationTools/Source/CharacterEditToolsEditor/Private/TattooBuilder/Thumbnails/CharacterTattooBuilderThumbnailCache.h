// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Color.h"
#include "Misc/Guid.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;

/**
 * Gallery thumbnails of artwork without an authored Preset.Thumbnail.
 * One transient InSize x InSize texture per artwork, letterboxed by aspect, filtered with an area box in linear light:
 * - GPU: CETS AddTattooThumbnailDownsamplePass into a sRGB render target used directly as the brush resource;
 * - CPU: FImage of the artwork (Texture->Source in the editor, else uncompressed platform data), FImageCore::ResizeImage (Box),
 *   transient BGRA8 UTexture2D.
 * The backend is CharacterEditTools.TattooBuilder.ThumbnailBackend (Auto = GPU when the shader is available, else CPU). LRU of
 * Capacity entries. Game thread.
 */
class FCharacterTattooBuilderThumbnailCache : public FGCObject
{
public:
	enum class EBackend : uint8
	{
		Auto,
		CPU,
		GPU,
	};

	static constexpr int32 DefaultSize = 128;
	static constexpr int32 DefaultCapacity = 256;

	explicit FCharacterTattooBuilderThumbnailCache(EBackend InBackend = EBackend::Auto, int32 InSize = DefaultSize, int32 InCapacity = DefaultCapacity);

	/** The thumbnail of InArtwork, made on first use (null when neither backend can read it). */
	UTexture* Get(UTexture2D* InArtwork);
	/** True when InArtwork's thumbnail is cached. */
	bool Contains(const UTexture2D* InArtwork) const;
	/** True when the cached thumbnail still matches InArtwork's source and resource identity. */
	bool IsThumbnailCurrent(const UTexture2D* InArtwork) const;
	/** True when compilation or mip streaming means thumbnail generation should be retried later. */
	bool ShouldRetry(const UTexture2D* InArtwork) const;
	int32 Num() const;
	void Reset();
	/** The backend Get uses (Auto resolved; GPU falls back to CPU when the shader is unavailable). */
	EBackend GetResolvedBackend() const;
	/** Approximate resident bytes of the cached thumbnails (size x size x 4 each). */
	int64 GetResidentBytes() const;

	// ---------------- Backends (tests, benchmark) ----------------

	/** Box-downsampled, letterboxed sRGB BGRA8 pixels of InArtwork (CPU reference). False when the artwork's pixels can't be read on the CPU. */
	static bool MakeCPUPixels(UTexture2D* InArtwork, int32 InSize, TArray<FColor>& OutPixels);
	/** A transient texture of MakeCPUPixels. */
	static UTexture2D* MakeCPU(UTexture2D* InArtwork, int32 InSize);
	/** An sRGB render target filled by the GPU pass (enqueued; not flushed). Null when the shader or the artwork resource is unavailable. */
	static UTextureRenderTarget2D* MakeGPU(UTexture2D* InArtwork, int32 InSize);
	/** Reads InTarget back (flushes rendering). */
	static bool ReadPixels(UTextureRenderTarget2D* InTarget, TArray<FColor>& OutPixels);
	/** The letterbox content rect of a InSourceW x InSourceH artwork in a InSize square (same rule as the GPU pass). */
	static void GetContentRect(int32 InSourceW, int32 InSourceH, int32 InSize, FIntPoint& OutMin, FIntPoint& OutSize);

	//~Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~End FGCObject interface

private:
	struct FEntry
	{
		TWeakObjectPtr<UTexture2D> Artwork;
		TObjectPtr<UTexture> Thumbnail;
		FGuid ArtworkSourceId;
		const void* ResourceIdentity = nullptr;
		bool bSRGB = true;
		uint64 LastUse = 0;
	};

	void Evict();

	EBackend Backend;
	int32 Size;
	int32 Capacity;
	uint64 UseCounter = 0;
	TMap<FObjectKey, FEntry> Entries;
};
