// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "ImageCore.h"
#include "Math/Sphere.h"
#include "MeshPaintBrushAlpha.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureAssets.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTexture;

namespace UE::MeshPaintingCore::Private
{
	/**
	 * Paints mesh paint textures, or the sections of a texture asset's meshes that sample it, on the CPU by rasterizing the triangles under each dab in UV space.
	 * Meant for scripted strokes and as a fallback. It has no preview: the result only shows after Commit.
	 */
	class FTextureCpuBackend final : public IMeshPaintTargetBackend
	{
	public:
		/** @param InSession	Optional session whose paint adapters are shared. */
		explicit FTextureCpuBackend(FMeshPaintSession* InSession = nullptr);
		/** Paints the texture of InParams for TextureAsset, and the components' mesh paint textures for MeshPaintTexture. */
		FTextureCpuBackend(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams);

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		/** Decodes the alpha now, through the session when there is one. */
		virtual void SetBrushAlpha(UTexture2D* InTexture, TConstArrayView<FMeshPaintTargetKey> InTargets) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual bool Fill(FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

		/** Largest number of texels one dab gathered on one working texture so far. Lets a test check that a dab costs what its footprint covers. */
		int32 GetLargestDabGatherCount() const
		{
			return LargestDabGatherCount;
		}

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
			/** Largest coverage the current dab has at the texels inside a triangle of any target. With a brush alpha it also holds the inside texels the dab leaves at 0. */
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
			/** The triangles of the target that take paint. A mesh paint texture target has every section. */
			UE::MeshPaintingCore::FMeshPaintTextureSections Sections;
			bool bPainted = false;
			/** World size of a texel before the component transform. Below 0 until a brush alpha needs it. */
			float LocalTexelWorldSize = -1.0f;
		};

		struct FRasterTriangle
		{
			FVector2D Texel[3];
			FVector World[3];
		};

		/** Coverage of a texel from the world position it maps to. */
		using FGetTexelCoverage = TFunctionRef<float(FVector const& InWorldPosition)>;

		FRasterTriangle MakeRasterTriangle(FTarget const& InTarget, FMatrix const& InComponentToWorld, const FVector2D InTextureSize, const uint32 InTriangleIndex) const;
		/** @param InKeepUncoveredWithin	When set, the inside texels left at 0 within this world sphere are recorded too, so the gutter of another triangle can't reach them. */
		bool RasterizeTriangle(FRasterTriangle const& InTriangle, const double InGutter, FGetTexelCoverage InGetCoverage, FSphere const* InKeepUncoveredWithin, FWorkingTexture& InOutTexture) const;
		/** Gathers the coverage of the texels inside a triangle and of those in its gutter. Returns true if any texel is covered. */
		bool RasterizeTriangleWithGutter(FRasterTriangle const& InTriangle, FGetTexelCoverage InGetCoverage, FSphere const* InKeepUncoveredWithin, FWorkingTexture& InOutTexture) const;
		/** Gathers the coverage a dab has on the texels of a target. */
		void GatherDabCoverage(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);
		/** Adds the gathered coverage to the stroke layer and updates the working image. */
		void ApplyGatheredCoverage(FWorkingTexture& InOutTexture, FLinearColor const& InColor, const float InFlow, FMeshPaintBrush const& InBrush);
		/** World size of a texel of a target before its component transform, from the area of its triangles in space and in UV space. */
		float ComputeLocalTexelWorldSize(FTarget const& InTarget) const;
		/** The mip the brush alpha is sampled at on each working texture for a batch of dabs, from the largest texel of its targets they reach. */
		void ComputeAlphaMips(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, TArray<float>& OutMips);

		FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		TArray<FWorkingTexture> Textures;
		FMeshPaintSession* Session = nullptr;
		/** The stroke paints TargetTexture, mapped with TargetUVChannel, instead of the components' mesh paint textures. */
		bool bTextureAsset = false;
		TWeakObjectPtr<UTexture2D> TargetTexture;
		int32 TargetUVChannel = 0;
		/** An unpaintable TargetTexture is reported once, not once per component. */
		bool bWarnedUnpaintableTexture = false;
		/** Decodes the alpha of a backend without a session. */
		FBrushAlphaCache OwnBrushAlphaCache;
		TSharedPtr<const FMeshPaintBrushAlpha> BrushAlpha;
		int32 LargestDabGatherCount = 0;
	};
}
