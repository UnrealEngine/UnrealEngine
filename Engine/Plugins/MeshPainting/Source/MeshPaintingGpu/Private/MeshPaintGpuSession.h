// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Misc/Guid.h"
#include "PixelFormat.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IMeshPaintComponentAdapter;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture;

namespace UE::MeshPaintingGpu
{
	class FMeshPaintUVAtlas;

	/** The GPU copy of a texture being painted. It holds linear values, like the working image of the CPU backend. */
	struct FGpuWorkingTexture
	{
		TWeakObjectPtr<UTexture> Texture;
		/** PF_A16B16G16R16 for 8 and 16 bit sources, which round trips them exactly, and PF_A32B32G32R32F for float sources. */
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
		/** Id of the texture source the render target matches. A different id means the texture changed behind our back. */
		FGuid SourceId;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
		/** Set when the render target holds paint that was dropped. */
		bool bStale = false;
		/** Number of strokes using it. It is never evicted while this is above zero. */
		int32 UseCount = 0;
		/** Number of previews showing it. It is never evicted while this is above zero either. */
		int32 HoldCount = 0;
		uint64 LastUse = 0;
	};

	/**
	 * GPU paint state that outlives a stroke: the working copy of each painted texture and the position atlas of each mesh.
	 * Keeping them between strokes means a stroke only pays for an upload or a bake the first time.
	 * Game thread only.
	 */
	class FMeshPaintGpuSession
	{
	public:
		static FMeshPaintGpuSession& Get();

		/**
		 * Returns the working texture of a texture and marks it in use. Source mip 0 is uploaded when the working texture is new,
		 * stale, or the texture source changed since the last upload or commit.
		 * @return Null if the source can't be decoded, or if another stroke is using the working texture.
		 */
		FGpuWorkingTexture* AcquireWorkingTexture(UTexture* InTexture);
		void ReleaseWorkingTexture(FGpuWorkingTexture* InWorkingTexture);

		/** The working texture of a texture as it is, without refreshing or acquiring it. Null if there is none. */
		FGpuWorkingTexture* FindWorkingTexture(UTexture const* InTexture) const;

		/** Uploads linear texels, row by row, into a rect of the working texture. */
		void UploadRect(FGpuWorkingTexture& InOutWorkingTexture, FIntRect const& InRect, TConstArrayView<FLinearColor> InTexels);

		/** Reads linear texels, row by row, from a rect of the working texture. Blocks on the GPU. */
		TArray<FLinearColor> ReadRect(FGpuWorkingTexture const& InWorkingTexture, FIntRect const& InRect) const;

		/**
		 * Returns the position atlas for the LOD 0 geometry of a component, baking it the first time.
		 * An atlas baked from a full detail Nanite duplicate is preferred over one baked from the fallback mesh.
		 * @param InAdapter	LOD 0 paint adapter of the component.
		 */
		TSharedPtr<FMeshPaintUVAtlas> FindOrBakeAtlas(UStaticMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter, const int32 InUVChannel, const FIntPoint InSize);

		/** Drops the atlases baked from a mesh. Called when the mesh is rebuilt. */
		void InvalidateMesh(UStaticMesh const* InSourceMesh);

		void ReleaseAll();

		/** GPU memory held, in bytes. */
		uint64 GetMemorySize() const;

	private:
		struct FAtlasEntry
		{
			TWeakObjectPtr<UStaticMesh> SourceMesh;
			int32 UVChannel = 0;
			FIntPoint Size = FIntPoint::ZeroValue;
			bool bFullDetail = false;
			TSharedPtr<FMeshPaintUVAtlas> Atlas;
			uint64 LastUse = 0;
		};

		void OnMeshBuilt(UStaticMesh* InMesh);
		void EnforceBudget();

		TArray<TUniquePtr<FGpuWorkingTexture>> WorkingTextures;
		TArray<FAtlasEntry> Atlases;
		TMap<TObjectKey<UStaticMesh>, FDelegateHandle> MeshBuildHandles;
		uint64 UseCounter = 0;
	};
}
