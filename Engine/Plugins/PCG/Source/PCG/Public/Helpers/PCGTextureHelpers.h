// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "PixelFormat.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

class FReferenceCollector;
class UObject;
class UPCGTexture2DSingleBaseData;
class UTexture;
class UTexture2D;
struct FPCGContext;

/**
 * Helpers for copying PCG texture data (texture assets, render targets, GPU textures) into UTexture2D objects owned by the caller.
 * The copy is done with a GPU readback to the CPU, then written into the texture source, so it only exists in the editor.
 *
 * Typical use from an element that runs on the game thread:
 *   1. FReadbackBatch::Init with the input texture data.
 *   2. FReadbackBatch::Poll every execution until it returns true (pause the context in between, Poll wakes it up when the GPU is done).
 *   3. InitializeTextureFromImage for each image into an asset (Save Texture to Asset) or an object owned by the caller (CreateTextureObject).
 *   4. Wait for IsTextureReady before handing the texture to anything that reads it.
 */
namespace PCGTextureHelpers
{
	/** CPU copy of one texture slice. Rows are tightly packed (Width * BytesPerPixel). Empty Data means there was no texture or the readback failed. */
	struct FReadbackImage
	{
		TArray64<uint8> Data;
		int32 Width = 0;
		int32 Height = 0;
		/** Uncompressed format of Data, chosen from the source texture format so that precision is kept (see InitializeTextureFromImage). */
		EPixelFormat Format = PF_Unknown;

		bool IsValid() const { return !Data.IsEmpty(); }
	};

	/**
	 * GPU readback of a batch of textures: Sources[i] produces GetImages()[i]. Null sources produce empty images.
	 * Init and Poll must be called on the game thread. The readback callbacks only touch shared state, so the batch can be
	 * destroyed while readbacks are in flight.
	 */
	class FReadbackBatch
	{
	public:
		PCG_API FReadbackBatch();
		PCG_API ~FReadbackBatch();
		FReadbackBatch(const FReadbackBatch&) = delete;
		FReadbackBatch& operator=(const FReadbackBatch&) = delete;

		/** Sets the textures to read back. Nothing is dispatched until the first Poll. */
		PCG_API void Init(TArray<TObjectPtr<const UPCGTexture2DSingleBaseData>> InSources);

		/**
		 * Dispatches readbacks whose source texture is ready, and returns true once every image is complete.
		 * When a readback completes, InContextToWake (optional) is unpaused, so callers can pause it until then.
		 */
		PCG_API bool Poll(FPCGContext* InContextToWake);

		/** Same indexing as the sources. Only valid once Poll returned true. */
		PCG_API TConstArrayView<FReadbackImage> GetImages() const;

		TConstArrayView<TObjectPtr<const UPCGTexture2DSingleBaseData>> GetSources() const { return Sources; }

		/** Must be called by the owner (e.g. from FPCGContext::AddExtraStructReferencedObjects) to keep the sources alive while reading back. */
		PCG_API void AddReferencedObjects(FReferenceCollector& Collector);

	private:
		enum class EState : uint8
		{
			/** Not dispatched yet. Waiting for the source texture resource if needed. */
			Pending,
			/** UpdateResource was called on the source texture, waiting for it to complete. */
			UpdatingResource,
			/** Readback dispatched, or finished without a readback (null/invalid source). */
			Dispatched
		};

		struct FSharedState;

		TArray<TObjectPtr<const UPCGTexture2DSingleBaseData>> Sources;
		TArray<EState> States;
		TSharedRef<FSharedState, ESPMode::ThreadSafe> SharedState;
	};

	/** True once the texture has finished compiling, initializing and streaming, i.e. it can be read from (CPU or GPU). */
	PCG_API bool IsTextureReady(const UTexture& InTexture);

#if WITH_EDITOR
	/**
	 * Writes the image into the texture source (1 slice, 1 mip, format matching the image), applies compression settings that keep the
	 * image precision (HDR/grayscale formats are not compressed lossily), turns sRGB off (the readback data is linear) and starts the resource update. Poll IsTextureReady afterwards.
	 * The image must be valid.
	 */
	PCG_API void InitializeTextureFromImage(UTexture2D& InTexture, const FReadbackImage& InImage);

	/**
	 * Creates a non-asset UTexture2D outered to InOuter, named InBaseName (with a unique suffix if needed). The texture is not
	 * public/standalone: it is saved with its outer if something in the outer references it, and garbage collected otherwise.
	 * Transient if the outer is transient. Returns null if InOuter is a package other than the transient package, as that would make the
	 * texture an asset.
	 */
	PCG_API UTexture2D* CreateTextureObject(UObject& InOuter, FName InBaseName);
#endif // WITH_EDITOR
}
