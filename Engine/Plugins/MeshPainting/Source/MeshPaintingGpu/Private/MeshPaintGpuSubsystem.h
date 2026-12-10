// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorSubsystem.h"
#include "ImageCore.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintTextureAssets.h"
#include "Misc/Guid.h"
#include "PixelFormat.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshPaintGpuSubsystem.generated.h"

class FReferenceCollector;
class IMeshPaintComponentAdapter;
class USkeletalMesh;
class UStaticMesh;
class UMeshComponent;
class UStaticMeshComponent;
class UTexture;
class UTextureRenderTarget2D;
class UVirtualTextureAdapter;

namespace UE::MeshPaintingCore
{
	struct FMeshPaintTextureSections;
}

namespace UE::MeshPaintingGpu
{
	class FMeshPaintSampleList;
	class FMeshPaintUVAtlas;
	struct FMeshPaintPositionBake;

	/**
	 * The GPU copy of a texture being painted. It holds linear values, like the working image of the CPU backend.
	 * The objects it points at are kept alive by UMeshPaintGpuSubsystem::AddReferencedObjects, which has to report every
	 * object member added here.
	 */
	struct FGpuWorkingTexture
	{
		TWeakObjectPtr<UTexture> Texture;
		/** In the format GetWorkingTextureFormat picks for the source. */
		TObjectPtr<UTextureRenderTarget2D> RenderTarget;
		/**
		 * Presents the render target as a virtual texture while a preview shows a virtual textured paint texture.
		 * Null without a preview, or when the render target is shown directly.
		 */
		TObjectPtr<UVirtualTextureAdapter> PreviewAdapter;
		FIntPoint Size = FIntPoint::ZeroValue;
		/**
		 * Texels along each side of a page of dab culling, dirty tracking and preview flush.
		 * We usually set to the virtual texture tile size so that we can reuse 1-1 for virtual texture page invalidation.
		 */
		int32 PageSize = UE::MeshPaintingGpu::GDefaultAtlasPageSize;
		EPixelFormat Format = PF_Unknown;
		/** Id of the texture source the render target matches. A different id means the texture changed behind our back. */
		FGuid SourceId;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
		/** Set when the render target holds paint that was dropped. */
		bool bStale = false;
		/** The texture is painted as a texture asset, not as a mesh paint texture. Set by the backend in BeginTarget. */
		bool bTextureAsset = false;
		/** Number of strokes using it. It is never evicted while this is above zero. */
		int32 UseCount = 0;
		/** Number of previews showing it. It is never evicted while this is above zero either. */
		int32 HoldCount = 0;
		/**
		 * The atlases the texture was last painted through, kept while a preview holds it so the budget doesn't evict them and the
		 * next stroke doesn't bake them again. Plain C++ objects, they need no reporting to the garbage collector.
		 */
		TArray<TSharedPtr<FMeshPaintUVAtlas>> HeldAtlases;
		/** The sample lists the texture was last painted through, held like the atlases. */
		TArray<TSharedPtr<FMeshPaintSampleList>> HeldSampleLists;
		/** World box of the paint applied since the preview last drew it. Filled by the backend, emptied by the preview. */
		FBox PreviewWorldBounds = FBox(ForceInit);
		uint64 LastUse = 0;
	};
}

/**
 * GPU paint state that outlives a stroke: the working copy of each painted texture and the position atlas of each mesh.
 * Keeping them between strokes means a stroke only pays for an upload or a bake the first time.
 * Game thread only.
 */
UCLASS()
class UMeshPaintGpuSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	using FGpuWorkingTexture = UE::MeshPaintingGpu::FGpuWorkingTexture;
	using FMeshPaintUVAtlas = UE::MeshPaintingGpu::FMeshPaintUVAtlas;
	using FMeshPaintSampleList = UE::MeshPaintingGpu::FMeshPaintSampleList;

	/** Null without an editor, and once the editor has shut its subsystems down. Pointers to working textures are dead by then. */
	static UMeshPaintGpuSubsystem* Get();
	/** For code that only runs while a GPU backend exists, which needs the subsystem. */
	static UMeshPaintGpuSubsystem& GetChecked();

	//~ Begin USubsystem Interface.
	virtual void Deinitialize() override;
	//~ End USubsystem Interface.

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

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
	 * Each gutter width is its own atlas, so switching back to a width that was used before doesn't bake again.
	 * @param InSections	Bakes only the triangles of these sections. Null, or every section, bakes the whole mesh, which is the
	 *						atlas mesh paint textures share. Each other section set is its own atlas, an empty one has none.
	 */
	TSharedPtr<FMeshPaintUVAtlas> FindOrBakeAtlas(
		UMeshComponent const* InComponent,
		IMeshPaintComponentAdapter const& InAdapter,
		const int32 InUVChannel,
		const FIntPoint InSize,
		const int32 InGutterTexels = UE::MeshPaintingCore::GDefaultSeamGutterTexels,
		UE::MeshPaintingCore::FMeshPaintTextureSections const* InSections = nullptr);

	/**
	 * Returns the position source of the LOD 0 geometry of a component for a request, baking it the first time.
	 * The result will be an atlas, a sample list, or with an automatic request whichever the UVs of the mesh need.
	 * A mesh can have an atlas and a sample list in the cache, and what an automatic request baked also serves a request for that kind.
	 * A mesh where sample counts per UV are too high to paint returns only bTooDeep. That answer is cached as well.
	 */
	UE::MeshPaintingGpu::FMeshPaintPositionBake FindOrBakePositionSource(
		UMeshComponent const* InComponent,
		IMeshPaintComponentAdapter const& InAdapter,
		const int32 InUVChannel,
		const FIntPoint InSize,
		const int32 InGutterTexels,
		UE::MeshPaintingCore::FMeshPaintTextureSections const* InSections,
		const UE::MeshPaintingGpu::EMeshPaintPositionSourceRequest InRequest,
		const int32 InPageSize);

	/** Number of atlases and sample lists baked since the editor started. Used by tests. */
	int32 GetNumAtlasBakes() const
	{
		return NumAtlasBakes;
	}

	/**
	 * Replaces the atlases and the sample lists a working texture holds. Only those still in the cache are kept: one dropped
	 * while a stroke painted through it, by a mesh rebuild, ReleaseAll or a full detail bake, would stay alive without being counted.
	 */
	void HoldAtlases(FGpuWorkingTexture& InOutWorkingTexture, TConstArrayView<TSharedPtr<FMeshPaintUVAtlas>> InAtlases, TConstArrayView<TSharedPtr<FMeshPaintSampleList>> InSampleLists = TConstArrayView<TSharedPtr<FMeshPaintSampleList>>());

	/** Drops the atlases baked from a mesh, a static or skeletal mesh. Called when the mesh is rebuilt. */
	void InvalidateMesh(UObject const* InSourceMesh);

	/** Releases what no stroke and no preview is using. */
	void ReleaseAll();

	/** Memory held, in bytes. Mostly GPU textures, plus the CPU culling data of the atlases. */
	uint64 GetMemorySize() const;

	/**
	 * The texture that keeps the mesh paint virtual texture space bound while previews exist. It is made by the first
	 * acquire and dropped by the last release.
	 */
	UTexture* AcquirePlaceholderTexture();
	void ReleasePlaceholderTexture();
	UTexture* GetPlaceholderTexture() const
	{
		return PlaceholderTexture;
	}

	/**
	 * For tests: working textures uploaded from now on use this format instead of the one GetWorkingTextureFormat picks,
	 * until it is set back to PF_Unknown. The GPU must load the format through unordered access views.
	 */
	void SetWorkingFormatOverrideForTests(const EPixelFormat InFormat)
	{
		WorkingFormatOverrideForTests = InFormat;
	}

private:
	struct FAtlasEntry
	{
		/** What the geometry belongs to: the mesh when every component of it shows the same geometry, else the component. */
		TWeakObjectPtr<UObject const> GeometrySource;
		/** Tells two shapes of one source apart, 0 when the source always has the same shape. */
		uint32 GeometryHash = 0;
		/** The asset the component shows, whose rebuild drops the entry. */
		TWeakObjectPtr<UObject const> SourceAsset;
		int32 UVChannel = 0;
		FIntPoint Size = FIntPoint::ZeroValue;
		int32 PageSize = UE::MeshPaintingGpu::GDefaultAtlasPageSize;
		int32 GutterTexels = UE::MeshPaintingCore::GDefaultSeamGutterTexels;
		/** The sections baked, ascending. Empty means every section. */
		TArray<int32> SectionIndices;
		/** The triangles of those slots, a geometry collection can move triangles between slots. */
		TArray<UE::MeshPaintingCore::FMeshPaintTriangleRange> TriangleRanges;
		bool bFullDetail = false;
		UE::MeshPaintingGpu::EMeshPaintPositionSourceRequest Request = UE::MeshPaintingGpu::EMeshPaintPositionSourceRequest::Atlas;
		/** One of the two, or neither for a mesh too deep to paint. */
		TSharedPtr<FMeshPaintUVAtlas> Atlas;
		TSharedPtr<FMeshPaintSampleList> SampleList;
		bool bTooDeep = false;
		bool bTooLargeForSampleList = false;
		uint64 LastUse = 0;

		uint64 GetMemorySize() const;
		/** Nothing but the cache holds the position source. */
		bool IsUnused() const;
	};

	void OnMeshBuilt(UStaticMesh* InMesh);
	void OnSkeletalMeshCached(USkeletalMesh* InMesh);
	void EnforceBudget();

	TArray<TUniquePtr<FGpuWorkingTexture>> WorkingTextures;
	TArray<FAtlasEntry> Atlases;
	TMap<TObjectKey<UStaticMesh>, FDelegateHandle> MeshBuildHandles;
	TMap<TObjectKey<USkeletalMesh>, FDelegateHandle> SkeletalMeshCachedHandles;
	uint64 UseCounter = 0;
	int32 NumAtlasBakes = 0;
	EPixelFormat WorkingFormatOverrideForTests = PF_Unknown;

	UPROPERTY(Transient)
	TObjectPtr<UTexture> PlaceholderTexture;

	int32 PlaceholderUseCount = 0;
};
