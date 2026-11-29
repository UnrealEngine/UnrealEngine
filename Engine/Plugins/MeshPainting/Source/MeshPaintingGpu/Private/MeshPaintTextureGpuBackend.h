// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "Math/Box.h"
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
	class FMeshPaintUVAtlas;
	struct FDabPass;
	struct FDabPassBatch;
	struct FStrokeTextures;
	struct FBrushAlphaRenderState;
	struct FGpuWorkingTexture;

	/**
	 * Paints mesh paint textures on the GPU. A compute pass evaluates each dab batch per texel, using the position atlas of the
	 * mesh to know where each texel is, instead of rasterizing the triangles under every dab.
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

		/** The component as the GPU paints it, or null when the backend hands it to its inner CPU backend. */
		static UStaticMeshComponent* GetGpuPaintedComponent(UMeshComponent* InComponent);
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
			/** Tiles a dab pass wrote to. A dab can reach a tile without changing any of its texels. */
			TBitArray<> DirtyTiles;
			bool bHasDirtyTiles = false;
			/** Tiles written since the preview was last updated. */
			TBitArray<> PreviewTiles;
			/** World box of the paint applied since the preview was last updated. Handed to the working texture by UpdatePreview. */
			FBox PreviewWorldBounds = FBox(ForceInit);
			/** World box of all the paint of the stroke, handed to the working texture when the stroke ends, for the redraw of the commit. */
			FBox StrokeWorldBounds = FBox(ForceInit);
			/** Whether the dirty tiles really differ from the texture source. Found out on demand, because it needs a readback. */
			mutable bool bChangeChecked = false;
			mutable bool bChanged = false;
			bool bWarnedSeveralAtlases = false;
		};

		struct FTarget
		{
			FMeshPaintTargetKey Key;
			TSharedPtr<IMeshPaintComponentAdapter> Adapter;
			TSharedPtr<FMeshPaintUVAtlas> Atlas;
			int32 TextureIndex = INDEX_NONE;
			int32 UVChannel = 0;
			/** The sections that take paint, every section for a mesh paint texture. */
			UE::MeshPaintingCore::FMeshPaintTextureSections Sections;
			bool bPainted = false;
		};

		bool BeginCpuTarget(FMeshPaintTargetKey const& InKey, UTexture* InTexture);
		/** True if the stroke changed at least one texel of the texture. Blocks on the GPU the first time after new dabs. */
		bool HasTextureChanged(FTexture const& InTexture) const;
		void ApplyDabsToTexture(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		void FillTexture(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		/** Adds copies of the pass that together run over the tiles, and records the tiles as written. Returns the number of tiles. */
		int32 AddDabPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TBitArray<> const& InTiles, FDabPassBatch& InOutBatch);
		/** Lets go of the working textures. With bInDropPaint the paint they hold is discarded. */
		void ReleaseTextures(const bool bInDropPaint);

		UE::MeshPaintingCore::FMeshPaintSession* PaintSession = nullptr;
		/** The stroke paints TargetTexture, mapped with TargetUVChannel, instead of the components' mesh paint textures. */
		bool bTextureAsset = false;
		TWeakObjectPtr<UTexture2D> TargetTexture;
		int32 TargetUVChannel = 0;
		/** The stroke said once why TargetTexture can't be painted. */
		bool bWarnedUnpaintableTexture = false;
		UE::MeshPaintingCore::Private::FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		UE::MeshPaintingCore::Private::FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		TArray<FTexture> Textures;
		/** Handles the targets this backend doesn't. */
		TUniquePtr<IMeshPaintTargetBackend> CpuBackend;
		/** Textures of the targets given to the CPU backend. */
		TSet<TObjectKey<UTexture>> CpuTextures;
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
