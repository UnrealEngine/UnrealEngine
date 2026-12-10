// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "ImageCore.h"
#include "Internationalization/Text.h"
#include "Math/Box2D.h"
#include "Math/IntRect.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintCore.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintWorldChannel.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MESHPAINTINGCORE_API

class UTexture2D;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;

	enum class EMeshPaintWorldChannelOp : uint8
	{
		Paint,
		Erase,
		/** Blurs the channel under the brush. */
		Smooth,
	};

	/** Shows the working pixels of a world channel stroke in place of its texture. Implemented by MeshPaintingGpu. */
	class IMeshPaintWorldChannelPreview
	{
	public:
		virtual ~IMeshPaintWorldChannelPreview() = default;

		/**
		 * @param InWorking			Linear RGBA32F texels of InTexture, starting at InWorkingOrigin.
		 * @param InDirtyTexels		Texture texels changed since the last update.
		 * @param InDirtyWorldXY	World XY covered by InDirtyTexels.
		 */
		virtual void Update(UTexture2D* InTexture, FImage const& InWorking, FIntPoint const& InWorkingOrigin, FIntRect const& InDirtyTexels, FBox2D const& InDirtyWorldXY) = 0;
		/** The stroke is over. A cancelled stroke leaves the texture as it was, so the preview has to show it again. */
		virtual void Finish(const bool bInCommitted) = 0;
	};

	using FMeshPaintWorldChannelPreviewFactory = TFunction<TUniquePtr<IMeshPaintWorldChannelPreview>(FMeshPaintSession&)>;

	/** Only one factory, a second registration replaces the first. */
	UE_API void RegisterWorldChannelPreviewFactory(FMeshPaintWorldChannelPreviewFactory InFactory);
	UE_API void UnregisterWorldChannelPreviewFactory();

	/**
	 * One stroke on a world channel: dabs are discs in world XY, written to the texels of the channel's clamp rect and write mask.
	 * Paints the texture source on the CPU, no mesh is involved. The texture changes at End, in one undo transaction.
	 */
	class FMeshPaintWorldChannelStroke
	{
	public:
		/** @param InSession	Optional, needed for the preview. */
		UE_API FMeshPaintWorldChannelStroke(UTexture2D* InTexture, FMeshPaintWorldChannelMapping const& InMapping, FMeshPaintBrush const& InBrush, FText const& InTransactionName, FMeshPaintSession* InSession);
		/** Cancels a stroke that has not ended. */
		UE_API ~FMeshPaintWorldChannelStroke();

		FMeshPaintWorldChannelStroke(FMeshPaintWorldChannelStroke const&) = delete;
		FMeshPaintWorldChannelStroke& operator=(FMeshPaintWorldChannelStroke const&) = delete;

		/** Whether the texture can be painted. A stroke on a texture that can't changes nothing. */
		UE_API ETextureAssetPaintSupport GetSupport() const;

		/** Paint moves toward the paint color of the brush and Erase toward its erase color. The write mask of the brush is ignored, the channel decides it. */
		UE_API void SetBrush(FMeshPaintBrush const& InBrush);

		/** A dab with bErase set erases when InOp is Paint. */
		UE_API void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, const EMeshPaintWorldChannelOp InOp);

		/** Sets every texel of the clamp rect to InValue on the channels written. */
		UE_API void Fill(const float InValue);

		/** Blurs every texel of the clamp rect once, as a Smooth dab with no falloff would, by the brush strength times its flow. */
		UE_API void SmoothFill();

		UE_API void UpdatePreview();

		/** Writes the result into the texture in one undo transaction. */
		UE_API void End();

		/** Leaves the texture as it was. */
		UE_API void Cancel();

		/** Working value of one channel (0 to 3) at a world position, 0 outside the clamp rect. */
		UE_API float Sample(FVector const& InWorldPosition, const int32 InChannel) const;

		/** Whether a world position falls on a texel of the clamp rect, where Sample reads the texture. */
		UE_API bool IsInClampRect(FVector const& InWorldPosition) const;

		/** Texture texels changed by the stroke so far. */
		UE_API FIntRect GetPaintedTexelRect() const;

		/** Whether a texel took paint, so End writes the texture. */
		UE_API bool HasChanges() const;

	private:
		struct FStrokeTexel
		{
			/** Value the stroke layer composes over. Smooth moves it, since a blur is not a colour the layer can hold. */
			FLinearColor Base = FLinearColor::Transparent;
			FStrokeLayerTexel Layer;
		};

		bool CanPaint() const;
		/** Index into Working of a texture texel inside the clamp rect. */
		int32 GetWorkingIndex(FIntPoint const& InTexel) const;
		FStrokeTexel& FindOrAddStrokeTexel(const int32 InWorkingIndex);
		void MarkDirty(FIntRect const& InTexels);
		void MarkTouched(const int32 InWorkingIndex);
		void ApplyPaintDab(FMeshPaintDab const& InDab, const bool bInErase);
		void ApplySmoothDab(FMeshPaintDab const& InDab);
		/** 3x3 box blur of InTexels, each texel moved toward its blur by InGetCoverage times the brush flow. */
		void SmoothTexels(FIntRect const& InTexels, TFunctionRef<float(FIntPoint const&)> InGetCoverage);
		float ComputeCoverage(FVector const& InCentre, FIntPoint const& InTexel, FIntPoint const& InCentreTexel) const;
		void FinishPreview(const bool bInCommitted);

		TWeakObjectPtr<UTexture2D> Texture;
		FMeshPaintWorldChannelMapping Mapping;
		FMeshPaintBrush Brush;
		FBrushFalloff Falloff;
		FText TransactionName;
		FMeshPaintSession* Session = nullptr;
		ETextureAssetPaintSupport Support = ETextureAssetPaintSupport::NoTexture;
		FIntPoint TextureSize = FIntPoint::ZeroValue;
		/** Texels of the clamp rect, linear RGBA32F. */
		FImage Working;
		FIntRect ClampTexels;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::Linear;
		TMap<int32, FStrokeTexel> StrokeTexels;
		/** Texels of the clamp rect the stroke changed. Only these, on the channels written, go back into the texture. */
		TBitArray<> TouchedTexels;
		bool bTouchedAny = false;
		FIntRect PaintedTexels;
		FIntRect DirtyTexels;
		TUniquePtr<IMeshPaintWorldChannelPreview> Preview;
		bool bEnded = false;
	};
}

#undef UE_API
