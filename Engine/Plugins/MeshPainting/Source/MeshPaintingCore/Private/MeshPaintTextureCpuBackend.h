// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "ImageCore.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTexture;

namespace UE::MeshPaintingCore
{
	struct FBrushFrame;
}

namespace UE::MeshPaintingCore::Private
{
	/**
	 * Paints mesh paint textures on the CPU by rasterizing the triangles under each dab in UV space.
	 * Meant for scripted strokes and as a fallback. It has no preview: the result only shows after Commit.
	 */
	class FTextureCpuBackend final : public IMeshPaintTargetBackend
	{
	public:
		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

	private:
		/** Components can share a texture through MeshPaintTextureAsset, so a texture is decoded and committed once per stroke. */
		struct FWorkingTexture
		{
			TWeakObjectPtr<UTexture> Texture;
			/** Linear RGBA32F copy of source mip 0. */
			FImage Image;
			ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
			EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
			bool bModified = false;
			/** Texels painted by the current dab, so texels reached by several triangles or gutters are painted once per dab. */
			TSet<int32> DabTexels;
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

		bool RasterizeTriangle(FRasterTriangle const& InTriangle, const double InGutter, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush, FWorkingTexture& InOutTexture) const;
		void ApplyDab(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);

		FAdapterCache AdapterCache;
		TArray<FTarget> Targets;
		TArray<FWorkingTexture> Textures;
	};
}
