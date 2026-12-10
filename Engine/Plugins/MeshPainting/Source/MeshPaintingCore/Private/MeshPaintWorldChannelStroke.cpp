// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintWorldChannelStroke.h"

#include "Engine/Texture2D.h"
#include "MeshPaintSession.h"
#include "MeshPaintStrokeUtils.h"
#include "Misc/ScopeExit.h"
#include "RenderCooker/TextureBuildData.h"

namespace UE::MeshPaintingCore
{
	namespace WorldChannelStrokePrivate
	{
		static bool IsSingleChannel(const ERawImageFormat::Type InFormat)
		{
			return InFormat == ERawImageFormat::G8 || InFormat == ERawImageFormat::G16 || InFormat == ERawImageFormat::R16F || InFormat == ERawImageFormat::R32F;
		}

		static FMeshPaintWorldChannelPreviewFactory& GetPreviewFactory()
		{
			static FMeshPaintWorldChannelPreviewFactory Factory;
			return Factory;
		}

		static void UnionInto(FIntRect& InOutRect, FIntRect const& InOther)
		{
			if (InOther.Area() <= 0)
			{
				return;
			}
			if (InOutRect.Area() <= 0)
			{
				InOutRect = InOther;
				return;
			}
			InOutRect.Union(InOther);
		}

		static FLinearColor ApplyMasked(FLinearColor const& InValue, FLinearColor const& InTarget, FLinearColor const& InWriteMask)
		{
			return FLinearColor(
				InWriteMask.R > 0.0f ? InTarget.R : InValue.R,
				InWriteMask.G > 0.0f ? InTarget.G : InValue.G,
				InWriteMask.B > 0.0f ? InTarget.B : InValue.B,
				InWriteMask.A > 0.0f ? InTarget.A : InValue.A);
		}
	}

	void RegisterWorldChannelPreviewFactory(FMeshPaintWorldChannelPreviewFactory InFactory)
	{
		WorldChannelStrokePrivate::GetPreviewFactory() = MoveTemp(InFactory);
	}

	void UnregisterWorldChannelPreviewFactory()
	{
		WorldChannelStrokePrivate::GetPreviewFactory() = nullptr;
	}

	FMeshPaintWorldChannelStroke::FMeshPaintWorldChannelStroke(UTexture2D* InTexture, FMeshPaintWorldChannelMapping const& InMapping, FMeshPaintBrush const& InBrush, FText const& InTransactionName, FMeshPaintSession* InSession)
		: Texture(InTexture)
		, Mapping(InMapping)
		, TransactionName(InTransactionName)
		, Session(InSession)
	{
		SetBrush(InBrush);

		Support = GetTextureAssetPaintSupport(InTexture);
		if (Support != ETextureAssetPaintSupport::Paintable)
		{
			return;
		}

		FImage Source;
		if (!Private::DecodeTextureSource(InTexture, Source, SourceFormat, SourceGammaSpace))
		{
			Support = ETextureAssetPaintSupport::UnsupportedLayout;
			return;
		}

		// A single channel source keeps only red when the working texels are written back, and decodes to grey or to red alone.
		// Writing any color channel of it writes them all, so the paint reaches the one channel the source has.
		if (WorldChannelStrokePrivate::IsSingleChannel(SourceFormat))
		{
			const bool bWritesColor = Mapping.bWriteRed || Mapping.bWriteGreen || Mapping.bWriteBlue;
			Mapping.bWriteRed = bWritesColor;
			Mapping.bWriteGreen = bWritesColor;
			Mapping.bWriteBlue = bWritesColor;
			// The brush takes its write mask from the mapping.
			SetBrush(InBrush);
		}

		TextureSize = FIntPoint(Source.SizeX, Source.SizeY);
		ClampTexels = Mapping.GetClampTexelRect(TextureSize);
		if (ClampTexels.Area() <= 0)
		{
			return;
		}

		Working.Init(ClampTexels.Width(), ClampTexels.Height(), ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		TouchedTexels.Init(false, ClampTexels.Area());
		TArrayView64<const FLinearColor> SourcePixels = Source.AsRGBA32F();
		TArrayView64<FLinearColor> WorkingPixels = Working.AsRGBA32F();
		for (int32 Y = 0; Y < ClampTexels.Height(); ++Y)
		{
			const int64 SourceRow = (int64)(ClampTexels.Min.Y + Y) * TextureSize.X + ClampTexels.Min.X;
			FMemory::Memcpy(&WorkingPixels[(int64)Y * ClampTexels.Width()], &SourcePixels[SourceRow], ClampTexels.Width() * sizeof(FLinearColor));
		}
	}

	FMeshPaintWorldChannelStroke::~FMeshPaintWorldChannelStroke()
	{
		if (!bEnded)
		{
			Cancel();
		}
	}

	ETextureAssetPaintSupport FMeshPaintWorldChannelStroke::GetSupport() const
	{
		return Support;
	}

	void FMeshPaintWorldChannelStroke::SetBrush(FMeshPaintBrush const& InBrush)
	{
		Brush = InBrush;
		// The channel decides what is written, whatever the brush says.
		Brush.bWriteRed = Mapping.bWriteRed;
		Brush.bWriteGreen = Mapping.bWriteGreen;
		Brush.bWriteBlue = Mapping.bWriteBlue;
		Brush.bWriteAlpha = Mapping.bWriteAlpha;
		Brush.Alpha = nullptr;
		Falloff = MakeBrushFalloff(Brush);
	}

	bool FMeshPaintWorldChannelStroke::CanPaint() const
	{
		return !bEnded && Support == ETextureAssetPaintSupport::Paintable && Texture.IsValid() && ClampTexels.Area() > 0;
	}

	int32 FMeshPaintWorldChannelStroke::GetWorkingIndex(FIntPoint const& InTexel) const
	{
		return (InTexel.Y - ClampTexels.Min.Y) * ClampTexels.Width() + (InTexel.X - ClampTexels.Min.X);
	}

	FMeshPaintWorldChannelStroke::FStrokeTexel& FMeshPaintWorldChannelStroke::FindOrAddStrokeTexel(const int32 InWorkingIndex)
	{
		if (FStrokeTexel* Existing = StrokeTexels.Find(InWorkingIndex))
		{
			return *Existing;
		}
		FStrokeTexel& Added = StrokeTexels.Add(InWorkingIndex);
		Added.Base = Working.AsRGBA32F()[InWorkingIndex];
		MarkTouched(InWorkingIndex);
		return Added;
	}

	void FMeshPaintWorldChannelStroke::MarkTouched(const int32 InWorkingIndex)
	{
		TouchedTexels[InWorkingIndex] = true;
		bTouchedAny = true;
	}

	void FMeshPaintWorldChannelStroke::MarkDirty(FIntRect const& InTexels)
	{
		WorldChannelStrokePrivate::UnionInto(DirtyTexels, InTexels);
		WorldChannelStrokePrivate::UnionInto(PaintedTexels, InTexels);
	}

	float FMeshPaintWorldChannelStroke::ComputeCoverage(FVector const& InCentre, FIntPoint const& InTexel, FIntPoint const& InCentreTexel) const
	{
		const FVector2D TexelWorldXY = Mapping.TexelCentreToWorldXY(InTexel, TextureSize);
		const float Distance = (float)FVector2D::Distance(TexelWorldXY, FVector2D(InCentre));
		const float Coverage = ComputeBrushFalloff(Falloff, Distance, 0.0f);
		// A brush smaller than a texel would otherwise paint nothing.
		return InTexel == InCentreTexel ? FMath::Max(Coverage, ComputeBrushFalloff(Falloff, 0.0f, 0.0f)) : Coverage;
	}

	void FMeshPaintWorldChannelStroke::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, const EMeshPaintWorldChannelOp InOp)
	{
		if (!CanPaint())
		{
			return;
		}
		for (FMeshPaintDab const& Dab : InDabs)
		{
			if (InOp == EMeshPaintWorldChannelOp::Smooth)
			{
				ApplySmoothDab(Dab);
			}
			else
			{
				ApplyPaintDab(Dab, InOp == EMeshPaintWorldChannelOp::Erase || Dab.bErase);
			}
		}
	}

	void FMeshPaintWorldChannelStroke::ApplyPaintDab(FMeshPaintDab const& InDab, const bool bInErase)
	{
		const FIntRect DabTexels = Mapping.GetDabTexelRect(InDab.Location, Falloff.Radius, TextureSize);
		if (DabTexels.Area() <= 0)
		{
			return;
		}

		const FVector2D CentreUV = Mapping.WorldToUV(InDab.Location) * FVector2D(TextureSize);
		const FIntPoint CentreTexel(FMath::FloorToInt32(CentreUV.X), FMath::FloorToInt32(CentreUV.Y));
		FLinearColor const& DabColor = bInErase ? Brush.EraseColor : Brush.PaintColor;
		TArrayView64<FLinearColor> WorkingPixels = Working.AsRGBA32F();

		for (int32 Y = DabTexels.Min.Y; Y < DabTexels.Max.Y; ++Y)
		{
			for (int32 X = DabTexels.Min.X; X < DabTexels.Max.X; ++X)
			{
				const FIntPoint Texel(X, Y);
				const float Coverage = ComputeCoverage(InDab.Location, Texel, CentreTexel);
				if (Coverage <= 0.0f)
				{
					continue;
				}
				const int32 WorkingIndex = GetWorkingIndex(Texel);
				FStrokeTexel& StrokeTexel = FindOrAddStrokeTexel(WorkingIndex);
				AccumulateStrokeLayer(DabColor, Coverage, Brush.Flow, StrokeTexel.Layer);
				WorkingPixels[WorkingIndex] = ComposeStrokeResult(Brush, StrokeTexel.Base, StrokeTexel.Layer);
			}
		}
		MarkDirty(DabTexels);
	}

	void FMeshPaintWorldChannelStroke::ApplySmoothDab(FMeshPaintDab const& InDab)
	{
		const FIntRect DabTexels = Mapping.GetDabTexelRect(InDab.Location, Falloff.Radius, TextureSize);
		if (DabTexels.Area() <= 0)
		{
			return;
		}
		const FVector2D CentreUV = Mapping.WorldToUV(InDab.Location) * FVector2D(TextureSize);
		const FIntPoint CentreTexel(FMath::FloorToInt32(CentreUV.X), FMath::FloorToInt32(CentreUV.Y));
		SmoothTexels(DabTexels, [this, &InDab, CentreTexel](FIntPoint const& InTexel)
		{
			return ComputeCoverage(InDab.Location, InTexel, CentreTexel);
		});
		MarkDirty(DabTexels);
	}

	void FMeshPaintWorldChannelStroke::SmoothTexels(FIntRect const& InTexels, TFunctionRef<float(FIntPoint const&)> InGetCoverage)
	{
		// The blur reads the values from before the pass, so a texel does not blur its own output.
		FIntRect ReadTexels(InTexels.Min - FIntPoint(1, 1), InTexels.Max + FIntPoint(1, 1));
		ReadTexels.Clip(ClampTexels);
		TArray<FLinearColor> Before;
		Before.SetNumUninitialized(ReadTexels.Area());
		TArrayView64<FLinearColor> WorkingPixels = Working.AsRGBA32F();
		for (int32 Y = ReadTexels.Min.Y; Y < ReadTexels.Max.Y; ++Y)
		{
			for (int32 X = ReadTexels.Min.X; X < ReadTexels.Max.X; ++X)
			{
				Before[(Y - ReadTexels.Min.Y) * ReadTexels.Width() + (X - ReadTexels.Min.X)] = WorkingPixels[GetWorkingIndex(FIntPoint(X, Y))];
			}
		}

		const FLinearColor WriteMask = Mapping.GetWriteMask();
		const float Flow = FMath::Clamp(Brush.Flow, 0.0f, 1.0f);

		for (int32 Y = InTexels.Min.Y; Y < InTexels.Max.Y; ++Y)
		{
			for (int32 X = InTexels.Min.X; X < InTexels.Max.X; ++X)
			{
				const FIntPoint Texel(X, Y);
				const float Amount = InGetCoverage(Texel) * Flow;
				if (Amount <= 0.0f)
				{
					continue;
				}

				FLinearColor Sum = FLinearColor::Transparent;
				int32 Count = 0;
				for (int32 NeighbourY = FMath::Max(Y - 1, ReadTexels.Min.Y); NeighbourY < FMath::Min(Y + 2, ReadTexels.Max.Y); ++NeighbourY)
				{
					for (int32 NeighbourX = FMath::Max(X - 1, ReadTexels.Min.X); NeighbourX < FMath::Min(X + 2, ReadTexels.Max.X); ++NeighbourX)
					{
						Sum += Before[(NeighbourY - ReadTexels.Min.Y) * ReadTexels.Width() + (NeighbourX - ReadTexels.Min.X)];
						++Count;
					}
				}
				const FLinearColor Mean = Sum / (float)Count;

				// The result becomes the base of later dabs. A texel with no stroke texel needs none, FindOrAddStrokeTexel reads its base from Working.
				const int32 WorkingIndex = GetWorkingIndex(Texel);
				const FLinearColor Current = WorkingPixels[WorkingIndex];
				const FLinearColor Smoothed = WorldChannelStrokePrivate::ApplyMasked(Current, FMath::Lerp(Current, Mean, Amount), WriteMask);
				WorkingPixels[WorkingIndex] = Smoothed;
				if (FStrokeTexel* StrokeTexel = StrokeTexels.Find(WorkingIndex))
				{
					StrokeTexel->Base = Smoothed;
					StrokeTexel->Layer = FStrokeLayerTexel();
				}
				MarkTouched(WorkingIndex);
			}
		}
	}

	void FMeshPaintWorldChannelStroke::SmoothFill()
	{
		if (!CanPaint())
		{
			return;
		}
		const float Strength = Brush.Strength;
		SmoothTexels(ClampTexels, [Strength](FIntPoint const&)
		{
			return Strength;
		});
		MarkDirty(ClampTexels);
	}

	void FMeshPaintWorldChannelStroke::Fill(const float InValue)
	{
		if (!CanPaint())
		{
			return;
		}

		const FLinearColor WriteMask = Mapping.GetWriteMask();
		const FLinearColor Target(InValue, InValue, InValue, InValue);
		TArrayView64<FLinearColor> WorkingPixels = Working.AsRGBA32F();
		// The result becomes the base of later dabs, so the texels need no stroke layer. A texel painted before keeps its entry with a new base.
		for (int32 WorkingIndex = 0; WorkingIndex < ClampTexels.Area(); ++WorkingIndex)
		{
			WorkingPixels[WorkingIndex] = WorldChannelStrokePrivate::ApplyMasked(WorkingPixels[WorkingIndex], Target, WriteMask);
			if (FStrokeTexel* StrokeTexel = StrokeTexels.Find(WorkingIndex))
			{
				StrokeTexel->Base = WorkingPixels[WorkingIndex];
				StrokeTexel->Layer = FStrokeLayerTexel();
			}
		}
		TouchedTexels.SetRange(0, TouchedTexels.Num(), true);
		bTouchedAny = true;
		MarkDirty(ClampTexels);
	}

	void FMeshPaintWorldChannelStroke::UpdatePreview()
	{
		if (!CanPaint() || Session == nullptr)
		{
			return;
		}

		if (!Preview.IsValid())
		{
			FMeshPaintWorldChannelPreviewFactory const& Factory = WorldChannelStrokePrivate::GetPreviewFactory();
			if (!Factory)
			{
				return;
			}
			Preview = Factory(*Session);
			if (!Preview.IsValid())
			{
				return;
			}
			// The first update shows everything the stroke changed so far.
			DirtyTexels = PaintedTexels;
		}

		if (DirtyTexels.Area() <= 0)
		{
			return;
		}

		const FVector2D CornerA = (FVector2D(DirtyTexels.Min) / FVector2D(TextureSize) - Mapping.WorldToUVBias) * Mapping.UVToWorldScale;
		const FVector2D CornerB = (FVector2D(DirtyTexels.Max) / FVector2D(TextureSize) - Mapping.WorldToUVBias) * Mapping.UVToWorldScale;
		const FBox2D DirtyWorldXY(FVector2D(FMath::Min(CornerA.X, CornerB.X), FMath::Min(CornerA.Y, CornerB.Y)), FVector2D(FMath::Max(CornerA.X, CornerB.X), FMath::Max(CornerA.Y, CornerB.Y)));
		Preview->Update(Texture.Get(), Working, ClampTexels.Min, DirtyTexels, DirtyWorldXY);
		DirtyTexels = FIntRect();
	}

	void FMeshPaintWorldChannelStroke::FinishPreview(const bool bInCommitted)
	{
		if (Preview.IsValid())
		{
			Preview->Finish(bInCommitted);
			Preview.Reset();
		}
	}

	void FMeshPaintWorldChannelStroke::End()
	{
		if (bEnded)
		{
			return;
		}
		// The preview finishes after the commit, so the materials never show the texture from before the stroke in between.
		ON_SCOPE_EXIT
		{
			FinishPreview(true);
		};

		UTexture2D* PaintTexture = Texture.Get();
		const bool bChanged = CanPaint() && bTouchedAny;
		bEnded = true;
		if (!bChanged || PaintTexture == nullptr)
		{
			return;
		}

		FImage Source;
		ERawImageFormat::Type CurrentFormat = SourceFormat;
		EGammaSpace CurrentGammaSpace = SourceGammaSpace;
		if (!Private::DecodeTextureSource(PaintTexture, Source, CurrentFormat, CurrentGammaSpace) || Source.SizeX != TextureSize.X || Source.SizeY != TextureSize.Y)
		{
			UE_LOGF(LogMeshPaintCore, Warning, "The texture %ls changed during a world channel stroke, the stroke is dropped.", *PaintTexture->GetName());
			return;
		}

		// The source is read again, so what something else wrote during the stroke stays outside the texels and channels the stroke painted.
		TArrayView64<FLinearColor> SourcePixels = Source.AsRGBA32F();
		TArrayView64<const FLinearColor> WorkingPixels = Working.AsRGBA32F();
		const FLinearColor WriteMask = Mapping.GetWriteMask();
		for (TConstSetBitIterator<> It(TouchedTexels); It; ++It)
		{
			const int32 WorkingIndex = It.GetIndex();
			const int64 SourceIndex = (int64)(ClampTexels.Min.Y + WorkingIndex / ClampTexels.Width()) * TextureSize.X + ClampTexels.Min.X + WorkingIndex % ClampTexels.Width();
			SourcePixels[SourceIndex] = WorldChannelStrokePrivate::ApplyMasked(SourcePixels[SourceIndex], WorkingPixels[WorkingIndex], WriteMask);
		}

		Private::FNestableTransaction Transaction(TransactionName);

		// Keep the source format, so painting never lowers the precision of a texture.
		FImage EncodedImage;
		Source.CopyTo(EncodedImage, SourceFormat, SourceGammaSpace);

		PaintTexture->SetFlags(RF_Transactional);
		PaintTexture->PreEditChange(nullptr);
		PaintTexture->GetPartial<FTextureBuildData>().Source.Init(FImageView(EncodedImage));
		PaintTexture->bHasBeenPaintedInEditor = true;
		PaintTexture->PostEditChange();
		StrokeTexels.Empty();
		bTouchedAny = false;
	}

	void FMeshPaintWorldChannelStroke::Cancel()
	{
		if (bEnded)
		{
			return;
		}
		FinishPreview(false);
		StrokeTexels.Empty();
		bTouchedAny = false;
		bEnded = true;
	}

	float FMeshPaintWorldChannelStroke::Sample(FVector const& InWorldPosition, const int32 InChannel) const
	{
		if (!IsInClampRect(InWorldPosition))
		{
			return 0.0f;
		}
		const FVector2D TexelPosition = Mapping.WorldToUV(InWorldPosition) * FVector2D(TextureSize);
		const FIntPoint Texel(FMath::FloorToInt32(TexelPosition.X), FMath::FloorToInt32(TexelPosition.Y));
		FLinearColor const& Value = Working.AsRGBA32F()[GetWorkingIndex(Texel)];
		return Value.Component(FMath::Clamp(InChannel, 0, 3));
	}

	bool FMeshPaintWorldChannelStroke::IsInClampRect(FVector const& InWorldPosition) const
	{
		if (ClampTexels.Area() <= 0 || Working.GetNumPixels() == 0)
		{
			return false;
		}
		const FVector2D TexelPosition = Mapping.WorldToUV(InWorldPosition) * FVector2D(TextureSize);
		const FIntPoint Texel(FMath::FloorToInt32(TexelPosition.X), FMath::FloorToInt32(TexelPosition.Y));
		return ClampTexels.Contains(Texel);
	}

	FIntRect FMeshPaintWorldChannelStroke::GetPaintedTexelRect() const
	{
		return PaintedTexels;
	}

	bool FMeshPaintWorldChannelStroke::HasChanges() const
	{
		return CanPaint() && bTouchedAny;
	}
}
