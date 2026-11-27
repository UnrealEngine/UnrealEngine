// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"

class IMeshPaintComponentAdapter;
class UTexture;

namespace UE::MeshPaintingGpu
{
	class FMeshPaintUVAtlas;
	struct FDabPassBatch;
	struct FStrokeTextures;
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
		/** @param InSession	Optional session of an interactive caller: its paint adapters are shared and it gets a preview. */
		explicit FTextureGpuBackend(UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr);
		virtual ~FTextureGpuBackend() override;

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

	private:
		struct FTexture
		{
			FGpuWorkingTexture* WorkingTexture = nullptr;
			/** GPU textures of the stroke: the texture as it was when the stroke began, and the stroke layer. */
			TSharedPtr<FStrokeTextures, ESPMode::ThreadSafe> StrokeTextures;
			/** Tiles a dab pass wrote to. A dab can reach a tile without changing any of its texels. */
			TBitArray<> DirtyTiles;
			bool bHasDirtyTiles = false;
			/** Tiles written since the preview was last updated. */
			TBitArray<> PreviewTiles;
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
			bool bPainted = false;
		};

		bool BeginCpuTarget(FMeshPaintTargetKey const& InKey, UTexture* InTexture);
		/** True if the stroke changed at least one texel of the texture. Blocks on the GPU the first time after new dabs. */
		bool HasTextureChanged(FTexture const& InTexture) const;
		void ApplyDabsToTexture(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch);
		/** Lets go of the working textures. With bInDropPaint the paint they hold is discarded. */
		void ReleaseTextures(const bool bInDropPaint);

		UE::MeshPaintingCore::FMeshPaintSession* PaintSession = nullptr;
		UE::MeshPaintingCore::Private::FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		UE::MeshPaintingCore::Private::FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		TArray<FTexture> Textures;
		/** Handles the targets this backend doesn't. */
		TUniquePtr<IMeshPaintTargetBackend> CpuBackend;
		/** Textures of the targets given to the CPU backend. */
		TSet<TObjectKey<UTexture>> CpuTextures;
	};
}
