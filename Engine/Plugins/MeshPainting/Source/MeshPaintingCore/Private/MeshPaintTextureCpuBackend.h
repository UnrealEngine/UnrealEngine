// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "ImageCore.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTexture;

namespace UE::MeshPaintingCore::Private
{
	/**
	 * Paints mesh paint textures on the CPU by rasterizing the triangles under each dab in UV space.
	 * Meant for scripted strokes and as a fallback. It has no preview: the result only shows after Commit.
	 */
	class FTextureCpuBackend final : public IMeshPaintTargetBackend
	{
	public:
		/** @param InSession	Optional session whose paint adapters are shared. */
		explicit FTextureCpuBackend(FMeshPaintSession* InSession = nullptr);

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

	private:
		struct FStrokeTexel
		{
			FLinearColor Start = FLinearColor::Transparent;
			FStrokeLayerTexel Layer;
		};

		/** Components can share a texture through MeshPaintTextureAsset, so a texture is decoded and committed once per stroke. */
		struct FWorkingTexture
		{
			TWeakObjectPtr<UTexture> Texture;
			/** Linear RGBA32F copy of source mip 0. */
			FImage Image;
			ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
			EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
			bool bModified = false;
			/** Largest coverage the current dab has at the texels inside a triangle of any target. */
			TMap<int32, float> DabCoverage;
			/** Same for the texels that are only in the gutter of a triangle. A texel inside a triangle ignores its gutter entry. */
			TMap<int32, float> DabGutterCoverage;
			/** The texels the stroke has painted: their value when the stroke began and the paint of the stroke. */
			TMap<int32, FStrokeTexel> StrokeTexels;
		};

		struct FTarget
		{
			FMeshPaintTargetKey Key;
			TSharedPtr<IMeshPaintComponentAdapter> Adapter;
			int32 TextureIndex = INDEX_NONE;
			int32 UVChannel = 0;
			bool bPainted = false;
		};

		struct FRasterTriangle
		{
			FVector2D Texel[3];
			FVector World[3];
		};

		bool RasterizeTriangle(FRasterTriangle const& InTriangle, const double InGutter, FBrushFrame const& InFrame, FWorkingTexture& InOutTexture) const;
		/** Gathers the coverage a dab has on the texels of a target. */
		void GatherDabCoverage(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);
		/** Adds the gathered coverage of a dab to the stroke layer and updates the working image. */
		void ApplyDabCoverage(FWorkingTexture& InOutTexture, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);

		FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		TArray<FWorkingTexture> Textures;
	};
}
