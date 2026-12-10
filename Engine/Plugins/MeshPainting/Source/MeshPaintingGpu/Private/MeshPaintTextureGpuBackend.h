// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "Math/Box.h"
#include "Misc/Optional.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureAssets.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IMeshPaintComponentAdapter;
class UStaticMeshComponent;
class UTexture;
class UTexture2D;

namespace UE::MeshPaintingGpu
{
	class FMeshPaintSampleList;
	class FMeshPaintUVAtlas;
	struct FDabPass;
	struct FMeshPaintDabData;
	struct FMeshPaintTargetData;
	struct FDabPassBatch;
	struct FStrokeTextures;
	struct FBrushAlphaRenderState;
	struct FGpuWorkingTexture;

	/**
	 * Paints mesh paint textures on the GPU. A compute pass evaluates each dab batch per texel, using the position atlas of the
	 * mesh to know where each texel is, instead of rasterizing the triangles under every dab.
	 * A mesh whose UVs map several surface points to a texel is painted through a sample list instead: a sample per texel
	 * and surface, so paint reaches a texel through any of its surfaces. A texture is painted through atlases or through
	 * sample lists, never both in one batch: when a target of a texture needs a list, the others get one too.
	 *
	 * It handles plain static mesh components. Every other target goes to an inner CPU backend, so the choice of backend
	 * never makes a target unpaintable. A texture is owned by one of the two for the whole stroke.
	 * A stroke made with a session shows its progress through the session's preview. Without one the result shows after Commit.
	 */
	class FTextureGpuBackend final : public IMeshPaintTargetBackend
	{
	public:
		/** How long each SetBrush keeps every mip of a streamed brush alpha resident. A timed request, so it lapses by itself. */
		static constexpr float BrushAlphaResidentSeconds = 5.0f;

		/** @param InSession	Optional session of an interactive caller: its paint adapters are shared and it gets a preview. */
		explicit FTextureGpuBackend(UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr);
		/** Paints the texture of InParams for TextureAsset, and the components' mesh paint textures for MeshPaintTexture. */
		FTextureGpuBackend(const EMeshPaintStrokeTarget InTarget, UE::MeshPaintingCore::FMeshPaintBackendParams const& InParams);
		virtual ~FTextureGpuBackend() override;

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		/**
		 * The passes sample the texture's own render resource, its RHI texture taken on the render thread. The inner CPU backend
		 * decodes the alpha now if a target of the stroke will go to it. A texture the GPU can't sample paints the round brush.
		 */
		virtual void SetBrushAlpha(UTexture2D* InTexture, TConstArrayView<FMeshPaintTargetKey> InTargets) override;

		/** True when the GPU paints the component, false when the backend hands it to its inner CPU backend. */
		bool IsGpuPainted(UMeshComponent* InComponent);
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual bool Fill(FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

		/** Bytes of GPU textures the running stroke holds, on top of the working textures. */
		uint64 GetStrokeMemorySize() const;

	private:
		struct FTexture
		{
			FGpuWorkingTexture* WorkingTexture = nullptr;
			/** GPU textures of the stroke: the texture as it was when the stroke began, and the stroke layer. */
			TSharedPtr<FStrokeTextures, ESPMode::ThreadSafe> StrokeTextures;
			/** The color of the first dab of the stroke on this texture. */
			FVector4f StrokeColor = FVector4f::Zero();
			bool bHasStrokeColor = false;
			/** Set once a dab has another color than StrokeColor. The stroke stores a layer color per texel from then on. */
			bool bHasLayerColor = false;
			/** Pages a dab pass ran on, of the page size of the working texture. */
			TBitArray<> DirtyPages;
			bool bHasDirtyPages = false;
			/** Pages a dab pass ran on since the preview was last updated. */
			TBitArray<> PreviewPages;
			/** World box of the paint applied since the preview was last updated. Handed to the working texture by UpdatePreview. */
			FBox PreviewWorldBounds = FBox(ForceInit);
			/** World box of all the paint of the stroke, handed to the working texture when the stroke ends, for the redraw of the commit. */
			FBox StrokeWorldBounds = FBox(ForceInit);
			bool bWarnedSeveralAtlases = false;
			/** The targets of the texture are painted through sample lists, because one of them needs it. */
			bool bSampleLists = false;
		};

		struct FTarget
		{
			FMeshPaintTargetKey Key;
			TSharedPtr<IMeshPaintComponentAdapter> Adapter;
			/** One of the two: a sample list when the texture is painted through sample lists. */
			TSharedPtr<FMeshPaintUVAtlas> Atlas;
			TSharedPtr<FMeshPaintSampleList> SampleList;
			int32 TextureIndex = INDEX_NONE;
			int32 UVChannel = 0;
			/** The sections that take paint, every section for a mesh paint texture. */
			UE::MeshPaintingCore::FMeshPaintTextureSections Sections;
			bool bPainted = false;
		};

		bool BeginCpuTarget(FMeshPaintTargetKey const& InKey, UTexture* InTexture);
		void ApplyDabsToTexture(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		void FillTexture(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		/** The same for a texture painted through sample lists: runs of dabs of one color, each through every list and then composed. */
		void ApplyDabsToSampleLists(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		void FillSampleLists(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		/** Gives a pass its dabs and targets, with what the brush says about them. */
		void SetPassDabs(FDabPass& InOutPass, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs, FVector const& InOrigin, TArray<FMeshPaintTargetData>&& InTargets, const float InLargestTexelWorldSize) const;
		/** Paints the targets of a texture through sample lists from now on. Those begun with an atlas get a list of their mesh. */
		void SwitchToSampleLists(const int32 InTextureIndex);
		/** Records passes as written: their pages, and the colors of their dabs, which decide whether the stroke stores a layer color. */
		void RecordPasses(FTexture& InOutTexture, TBitArray<> const& InPages, TConstArrayView<FMeshPaintDabData> InDabs);
		/** Adds copies of the pass that together run over the tiles, or the blocks of a sample pass. Returns their number. */
		int32 EmitPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TConstArrayView<uint32> InTiles, FDabPassBatch& InOutBatch);
		/** RecordPasses with the dabs of the pass, then EmitPasses. */
		int32 AddDabPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TBitArray<> const& InPages, TConstArrayView<uint32> InTiles, FDabPassBatch& InOutBatch);
		/** Lets go of the working textures. With bInDropPaint the paint they hold is discarded. */
		void ReleaseTextures(const bool bInDropPaint);

		UE::MeshPaintingCore::FMeshPaintSession* PaintSession = nullptr;
		/** The stroke paints TargetTexture, mapped with TargetUVChannel, instead of the components' mesh paint textures. */
		bool bTextureAsset = false;
		TWeakObjectPtr<UTexture2D> TargetTexture;
		int32 TargetUVChannel = 0;
		/** The stroke said once why TargetTexture can't be painted. */
		bool bWarnedUnpaintableTexture = false;
		/** The stroke said once that a mesh needs a sample list this machine can't paint through. */
		bool bWarnedNoSampleLists = false;
		UE::MeshPaintingCore::Private::FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		UE::MeshPaintingCore::Private::FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		TArray<FTexture> Textures;
		/** Handles the targets this backend doesn't. */
		TUniquePtr<IMeshPaintTargetBackend> CpuBackend;
		/** Textures of the targets given to the CPU backend. */
		TSet<TObjectKey<UTexture>> CpuTextures;
		/** Of those, the textures given to it because a mesh needs a sample list the GPU can't paint through here. */
		TSet<TObjectKey<UTexture>> SampleListCpuTextures;
		/** Whether the stroke paints through sample lists where a mesh needs one. Asked when its first target begins. */
		TOptional<bool> bCanPaintThroughSampleLists;
		/** The RHI texture of the brush alpha, set on the render thread. Null for the round brush. */
		TSharedPtr<FBrushAlphaRenderState, ESPMode::ThreadSafe> BrushAlphaRenderState;
		/** The last alpha texture the GPU could not sample, so the stroke says why once. */
		TObjectKey<UTexture2D> UnusableBrushAlpha;
		/** The brush has an alpha, and whether the inner CPU backend was given it. */
		bool bBrushAlphaSet = false;
		bool bCpuBrushAlphaSet = false;
		bool bWarnedRoundBrushOnCpu = false;
	};
}
