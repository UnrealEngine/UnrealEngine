// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckGlyphAtlas.h"
#include "PlayCheckModule.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

namespace PlayCheckGlyphAtlas
{
	constexpr int32 CharacterCount = FPlayCheckGlyphAtlas::LastCharacter - FPlayCheckGlyphAtlas::FirstCharacter + 1;
	constexpr int32 SheetColumns = 16;
	constexpr int32 SheetRows = (CharacterCount + SheetColumns - 1) / SheetColumns;
	constexpr int32 MaxFontSize = 256;

	// Every printable ASCII character in its own cell, white on transparent, for one scale's atlas.
	class SPlayCheckGlyphSheet : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPlayCheckGlyphSheet) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		void SetContent(const FSlateFontInfo& InFont, const FIntPoint InCellSize, const FVector2f InGlyphOffset)
		{
			Font = InFont;
			CellSize = InCellSize;
			GlyphOffset = InGlyphOffset;
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			// Space has no ink, and a text element that draws nothing is a render batch Slate refuses.
			for (int32 CharacterIndex = 1; CharacterIndex < CharacterCount; ++CharacterIndex)
			{
				const FVector2f CellOrigin(static_cast<float>((CharacterIndex % SheetColumns) * CellSize.X), static_cast<float>((CharacterIndex / SheetColumns) * CellSize.Y));
				const FString Character = FString::Chr(static_cast<TCHAR>(FPlayCheckGlyphAtlas::FirstCharacter + CharacterIndex));
				FSlateDrawElement::MakeText(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(FVector2f(CellSize), FSlateLayoutTransform(CellOrigin + GlyphOffset)),
					Character, Font, ESlateDrawEffect::None, FLinearColor::White);
			}
			return LayerId;
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(CellSize.X * SheetColumns, CellSize.Y * SheetRows);
		}

	private:
		FSlateFontInfo Font;
		FIntPoint CellSize = FIntPoint::ZeroValue;
		FVector2f GlyphOffset = FVector2f::ZeroVector;
	};

	TSharedPtr<const FPlayCheckGlyphAtlas> BuiltAtlas;
	bool bBuildAttempted = false;
	int32 BuiltBaseCellWidth = 0;
	int32 BuiltBaseCellHeight = 0;
}

TSharedPtr<const FPlayCheckGlyphAtlas> FPlayCheckGlyphAtlas::GetOrBuild(const int32 BaseCellWidth, const int32 BaseCellHeight)
{
	using namespace PlayCheckGlyphAtlas;
	check(IsInGameThread());
	if (!bBuildAttempted)
	{
		bBuildAttempted = true;
		BuiltBaseCellWidth = BaseCellWidth;
		BuiltBaseCellHeight = BaseCellHeight;
		BuiltAtlas = Build(BaseCellWidth, BaseCellHeight);
	}
	check(BaseCellWidth == BuiltBaseCellWidth && BaseCellHeight == BuiltBaseCellHeight);
	return BuiltAtlas;
}

TSharedPtr<const FPlayCheckGlyphAtlas> FPlayCheckGlyphAtlas::Build(const int32 BaseCellWidth, const int32 BaseCellHeight)
{
	using namespace PlayCheckGlyphAtlas;
	check(BaseCellWidth > 0 && BaseCellHeight > 1);
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		UE_LOGF(LogPlayCheck, Log,
			"glyph atlas: nothing can render in this process (CanEverRender=%d, Slate=%d), so burned-in text keeps the 5x7 bitmap font",
			FApp::CanEverRender() ? 1 : 0, FSlateApplication::IsInitialized() ? 1 : 0);
		return nullptr;
	}
	const double StartSeconds = FPlatformTime::Seconds();
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	TSharedRef<FPlayCheckGlyphAtlas> Atlas = MakeShared<FPlayCheckGlyphAtlas>();
	Atlas->BaseCellWidth = BaseCellWidth;
	Atlas->BaseCellHeight = BaseCellHeight;
	Atlas->CellsByScale.SetNum(MaxScale);

	FWidgetRenderer* const WidgetRenderer = new FWidgetRenderer(true, true);
	const TSharedRef<SPlayCheckGlyphSheet> Sheet = SNew(SPlayCheckGlyphSheet);
	TArray<FString> FontSizes;
	for (int32 Scale = 1; Scale <= MaxScale; ++Scale)
	{
		FScaleCells& Cells = Atlas->CellsByScale[Scale - 1];
		Cells.CellSize = FIntPoint(BaseCellWidth * Scale, BaseCellHeight * Scale);
		// The ink fits the backing box: the cell less its last Scale rows, which the line gap holds.
		const int32 InkHeight = (BaseCellHeight - 1) * Scale;

		// The largest size whose advance fits the cell and whose line fits the ink height.
		int32 FontSize = 1;
		for (int32 Candidate = 1; Candidate <= MaxFontSize; ++Candidate)
		{
			const FSlateFontInfo CandidateFont = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), static_cast<float>(Candidate));
			if (FontMeasure->Measure(FString(TEXT("0")), CandidateFont).X > Cells.CellSize.X || FontMeasure->GetMaxCharacterHeight(CandidateFont) > InkHeight)
			{
				break;
			}
			FontSize = Candidate;
		}
		Cells.FontSize = static_cast<float>(FontSize);
		FontSizes.Add(FString::FromInt(FontSize));
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), Cells.FontSize);
		const FVector2f Advance = FontMeasure->Measure(FString(TEXT("0")), Font);
		const FVector2f GlyphOffset(FMath::FloorToFloat((Cells.CellSize.X - static_cast<float>(Advance.X)) * 0.5f),
			FMath::FloorToFloat((InkHeight - static_cast<float>(FontMeasure->GetMaxCharacterHeight(Font))) * 0.5f));

		const FIntPoint SheetSize(Cells.CellSize.X * SheetColumns, Cells.CellSize.Y * SheetRows);
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(FWidgetRenderer::CreateTargetFor(FVector2D(SheetSize), TF_Bilinear, true));
		check(RenderTarget.IsValid());
		Sheet->SetContent(Font, Cells.CellSize, GlyphOffset);
		WidgetRenderer->DrawWidget(RenderTarget.Get(), Sheet, 1.0f, FVector2D(SheetSize), 0.0f);
		FTextureRenderTargetResource* const Resource = RenderTarget->GameThread_GetRenderTargetResource();
		check(Resource);
		TArray<FColor> SheetPixels;
		FReadSurfaceDataFlags ReadFlags(RCM_UNorm);
		ReadFlags.SetLinearToGamma(false);
		const bool bRead = Resource->ReadPixels(SheetPixels, ReadFlags);
		if (!ensureMsgf(bRead && SheetPixels.Num() == SheetSize.X * SheetSize.Y, TEXT("glyph atlas: reading back the %dx%d sheet at scale %d failed"),
			SheetSize.X, SheetSize.Y, Scale))
		{
			BeginCleanup(WidgetRenderer);
			return nullptr;
		}

		const int32 CellPixels = Cells.CellSize.X * Cells.CellSize.Y;
		Cells.Coverage.SetNumZeroed(CellPixels * CharacterCount);
		Cells.Halo.SetNumZeroed(CellPixels * CharacterCount);
		for (int32 CharacterIndex = 0; CharacterIndex < CharacterCount; ++CharacterIndex)
		{
			const FIntPoint CellOrigin((CharacterIndex % SheetColumns) * Cells.CellSize.X, (CharacterIndex / SheetColumns) * Cells.CellSize.Y);
			uint8* const Coverage = &Cells.Coverage[CharacterIndex * CellPixels];
			uint8* const Halo = &Cells.Halo[CharacterIndex * CellPixels];
			for (int32 CellY = 0; CellY < InkHeight; ++CellY)
			{
				for (int32 CellX = 0; CellX < Cells.CellSize.X; ++CellX)
				{
					Coverage[CellY * Cells.CellSize.X + CellX] = SheetPixels[(CellOrigin.Y + CellY) * SheetSize.X + CellOrigin.X + CellX].A;
				}
			}
			for (int32 CellY = 0; CellY < Cells.CellSize.Y; ++CellY)
			{
				for (int32 CellX = 0; CellX < Cells.CellSize.X; ++CellX)
				{
					uint8 Dilated = 0;
					for (int32 NeighbourY = FMath::Max(0, CellY - 1); NeighbourY <= FMath::Min(Cells.CellSize.Y - 1, CellY + 1); ++NeighbourY)
					{
						for (int32 NeighbourX = FMath::Max(0, CellX - 1); NeighbourX <= FMath::Min(Cells.CellSize.X - 1, CellX + 1); ++NeighbourX)
						{
							Dilated = FMath::Max(Dilated, Coverage[NeighbourY * Cells.CellSize.X + NeighbourX]);
						}
					}
					Halo[CellY * Cells.CellSize.X + CellX] = Dilated;
				}
			}
		}
	}
	BeginCleanup(WidgetRenderer);
	UE_LOGF(LogPlayCheck, Log, "glyph atlas: %d printable ASCII characters at scales 1..%d in %dx%d-unit cells (Mono font sizes %ls) built in %.2f s",
		CharacterCount, MaxScale, BaseCellWidth, BaseCellHeight, *FString::Join(FontSizes, TEXT(",")), FPlatformTime::Seconds() - StartSeconds);
	return Atlas;
}

FIntPoint FPlayCheckGlyphAtlas::GetCellSize(const int32 Scale) const
{
	check(Scale >= 1 && Scale <= MaxScale);
	return CellsByScale[Scale - 1].CellSize;
}

const uint8* FPlayCheckGlyphAtlas::FindCoverage(const TCHAR Character, const int32 Scale) const
{
	check(Scale >= 1 && Scale <= MaxScale);
	if (Character < FirstCharacter || Character > LastCharacter)
	{
		return nullptr;
	}
	const FScaleCells& Cells = CellsByScale[Scale - 1];
	return &Cells.Coverage[(Character - FirstCharacter) * Cells.CellSize.X * Cells.CellSize.Y];
}

const uint8* FPlayCheckGlyphAtlas::FindHalo(const TCHAR Character, const int32 Scale) const
{
	check(Scale >= 1 && Scale <= MaxScale);
	if (Character < FirstCharacter || Character > LastCharacter)
	{
		return nullptr;
	}
	const FScaleCells& Cells = CellsByScale[Scale - 1];
	return &Cells.Halo[(Character - FirstCharacter) * Cells.CellSize.X * Cells.CellSize.Y];
}
