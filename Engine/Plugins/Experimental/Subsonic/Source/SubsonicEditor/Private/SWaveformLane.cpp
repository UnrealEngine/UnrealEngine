// Copyright Epic Games, Inc. All Rights Reserved.
#include "SWaveformLane.h"

#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/ICursor.h"
#include "Input/CursorReply.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleRegistry.h"

namespace UE::Subsonic::Editor
{
	namespace WaveformLanePrivate
	{
		constexpr float LabelInset = 4.0f;
		constexpr float MinBarHeight = 1.0f;
		constexpr float TimeRowHeight = 16.0f;
		constexpr float TimeRowTopPadding = 2.0f;
		constexpr float ValueLabelTop = 2.0f;
		constexpr float WaveTopPadding = 4.0f;

		// Bars sit at least one unit apart, so the bar count OnPaint fits and the spacing DrawWaveform places them at
		// agree for any style.
		float GetBarPitch(const FWaveformLaneStyle& Style)
		{
			return FMath::Max(1.0f, Style.BarWidth + Style.BarGap);
		}

		// Full scale fills this much of a band, so the loudest peaks stay clear of the value labels.
		constexpr float PeakHeightFraction = 0.9f;

		constexpr float EnvelopeThickness = 1.25f;

		// Local units either side of a window bound's bar that grab it; a fade's ramp also reaches at least this far
		// past the bar, and this far beyond its inner end (see FindWaveformLaneHandleAt).
		constexpr float HandleGrabPadding = 4.0f;
	} // namespace WaveformLanePrivate

	const FName FWaveformLaneStyle::TypeName(TEXT("FWaveformLaneStyle"));

	FWaveformLaneStyle::FWaveformLaneStyle()
		: BackgroundBrush(FLinearColor(FColor(0x0A, 0x0A, 0x0A)), 3.0f)
		, BarGap(1.0f)
		, BarWidth(2.0f)
		, CenterLineColor(FLinearColor(FColor(0x22, 0x22, 0x22)))
		, ClipColor(FLinearColor(FColor(0xEA, 0xB3, 0x08)))
		, EnvelopeColor(FLinearColor(FColor(0xFF, 0xB8, 0x00)).CopyWithNewOpacity(0.9f))
		, PlayheadColor(FLinearColor::White)
		, TimeTextColor(FLinearColor(FColor(0x55, 0x55, 0x55)))
		, TimeTextFont(FCoreStyle::GetDefaultFontStyle("Regular", 7))
		, ValueTextColor(FLinearColor(FColor(0x44, 0x44, 0x44)))
		, ValueTextFont(FCoreStyle::GetDefaultFontStyle("Mono", 7))
		, WaveformColor(FLinearColor(FColor(0x4A, 0xDE, 0x80)))
		, WaveformOpacity(0.65f)
		, WindowDimColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.6f))
		, WindowLineColor(FLinearColor(FColor(0x4A, 0x90, 0xD9)))
		, WindowLineThickness(2.0f)
	{
	}

	const FWaveformLaneStyle& FWaveformLaneStyle::GetDefault()
	{
		static FWaveformLaneStyle Default;
		return Default;
	}

	void FWaveformLaneStyle::GetResources(TArray<const FSlateBrush*>& OutBrushes) const
	{
		OutBrushes.Add(&BackgroundBrush);
	}

	SWaveformLane::~SWaveformLane()
	{
		// Slate does not report lost capture to a widget that is already gone, and the owner may rebuild this row
		// from the very value that a drag wrote, so the drag ends here.
		EndHandleDrag();
	}

	void SWaveformLane::Construct(const FArguments& InArgs)
	{
		bShowAxisLabels = InArgs._bShowAxisLabels;
		bShowEnvelope = InArgs._bShowEnvelope;
		bStackChannels = InArgs._bStackChannels;
		Data = InArgs._Data;
		Envelope = InArgs._Envelope;
		IsHandleEditable = InArgs._IsHandleEditable;
		LaneHeight = InArgs._LaneHeight;
		OnHandleDragEnded = InArgs._OnHandleDragEnded;
		OnHandleDragged = InArgs._OnHandleDragged;
		PlayheadSeconds = InArgs._PlayheadSeconds;

		if (InArgs._Style)
		{
			Style = *InArgs._Style;
		}
		else if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			Style = SubsonicStyle->GetWidgetStyle<FWaveformLaneStyle>("SubsonicEditor.WaveformLane");
		}
		else
		{
			Style = FWaveformLaneStyle::GetDefault();
		}
	}

	FVector2D SWaveformLane::ComputeDesiredSize(float) const
	{
		// Width is stretched by the parent container; only the height is meaningful here.
		return FVector2D(1.0f, LaneHeight);
	}

	void SWaveformLane::DrawEnvelope(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const
	{
		using namespace WaveformLanePrivate;

		const TArray<FVector2f> Outline = BuildWaveformEnvelopeOutline(Envelope.Get(FWaveformLaneEnvelope()), DurationSeconds);
		if (Outline.IsEmpty())
		{
			return;
		}

		const FVector2f LocalSize = WaveGeometry.GetLocalSize();
		TArray<FVector2f> LinePoints;
		LinePoints.Reserve(Outline.Num());
		for (const FVector2f& Point : Outline)
		{
			LinePoints.Add(FVector2f(Point.X / DurationSeconds * LocalSize.X, LocalSize.Y * GetWaveformLaneEnvelopeY(Point.Y)));
		}

		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, WaveGeometry.ToPaintGeometry(), MoveTemp(LinePoints), ESlateDrawEffect::None, Style.EnvelopeColor, true, EnvelopeThickness);
	}

	void SWaveformLane::DrawPlayhead(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const
	{
		const TOptional<float> CurrentPlayheadSeconds = PlayheadSeconds.Get(TOptional<float>());
		if (!CurrentPlayheadSeconds.IsSet() || DurationSeconds <= 0.0f)
		{
			return;
		}

		const FVector2D LocalSize = WaveGeometry.GetLocalSize();
		const float X = FMath::Clamp(CurrentPlayheadSeconds.GetValue() / DurationSeconds, 0.0f, 1.0f) * LocalSize.X;

		TArray<FVector2D> LinePoints;
		LinePoints.SetNum(2);
		LinePoints[0] = FVector2D(X, 0.0f);
		LinePoints[1] = FVector2D(X, LocalSize.Y);

		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, WaveGeometry.ToPaintGeometry(), LinePoints, ESlateDrawEffect::None, Style.PlayheadColor);
	}

	void SWaveformLane::DrawTimeLabels(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const
	{
		using namespace WaveformLanePrivate;

		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
		const float Y = LocalSize.Y - TimeRowHeight + TimeRowTopPadding;

		for (const float Fraction : { 0.0f, 0.5f, 1.0f })
		{
			const FString Label = FString::Printf(TEXT("%.2fs"), DurationSeconds * Fraction);
			const FVector2D LabelSize = FontMeasure->Measure(Label, Style.TimeTextFont);

			// Between left- and right-aligned, so the middle label centres and the ends stay inside the lane.
			const float X = FMath::Lerp(LabelInset, LocalSize.X - LabelInset - LabelSize.X, Fraction);

			FSlateDrawElement::MakeText(
				OutDrawElements,
				LayerId,
				AllottedGeometry.ToPaintGeometry(LabelSize, FSlateLayoutTransform(FVector2D(X, Y))),
				Label,
				Style.TimeTextFont,
				ESlateDrawEffect::None,
				Style.TimeTextColor);
		}
	}

	void SWaveformLane::DrawValueLabels(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float WaveBottom) const
	{
		using namespace WaveformLanePrivate;

		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FString TopLabel(TEXT("1.0"));
		const FString BottomLabel(TEXT("-1.0"));
		const FVector2D TopLabelSize = FontMeasure->Measure(TopLabel, Style.ValueTextFont);
		const FVector2D BottomLabelSize = FontMeasure->Measure(BottomLabel, Style.ValueTextFont);

		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId,
			AllottedGeometry.ToPaintGeometry(TopLabelSize, FSlateLayoutTransform(FVector2D(LabelInset, ValueLabelTop))),
			TopLabel,
			Style.ValueTextFont,
			ESlateDrawEffect::None,
			Style.ValueTextColor);

		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId,
			AllottedGeometry.ToPaintGeometry(BottomLabelSize, FSlateLayoutTransform(FVector2D(LabelInset, WaveBottom - BottomLabelSize.Y))),
			BottomLabel,
			Style.ValueTextFont,
			ESlateDrawEffect::None,
			Style.ValueTextColor);
	}

	void SWaveformLane::DrawWaveform(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWaveformLaneData& InData) const
	{
		using namespace WaveformLanePrivate;

		const FVector2D LocalSize = WaveGeometry.GetLocalSize();
		const int32 NumBands = CachedBands.Num();
		const float BandHeight = LocalSize.Y / FMath::Max(1, NumBands);
		const float BandPeakHeight = BandHeight * 0.5f * PeakHeightFraction;
		const float BarPitch = GetBarPitch(Style);
		const FWaveformLaneEnvelope CurrentEnvelope = Envelope.Get(FWaveformLaneEnvelope());
		const FSlateBrush* BarBrush = FAppStyle::Get().GetBrush(TEXT("WhiteBrush"));
		const FLinearColor BarColor = Style.WaveformColor.CopyWithNewOpacity(Style.WaveformOpacity);
		const FLinearColor ClippedBarColor = Style.ClipColor.CopyWithNewOpacity(Style.WaveformOpacity);

		for (int32 Band = 0; Band < NumBands; ++Band)
		{
			const TArray<FBarPeaks>& Bars = CachedBands[Band];
			const float BandCenterY = BandHeight * (Band + 0.5f);

			for (int32 Bar = 0; Bar < Bars.Num(); ++Bar)
			{
				const float TimeSeconds = InData.DurationSeconds * (static_cast<float>(Bar) / Bars.Num());
				const float Gain = CurrentEnvelope.EvaluateGain(TimeSeconds, InData.DurationSeconds);
				const float Top = BandCenterY - FMath::Clamp(Bars[Bar].Max * Gain, -1.0f, 1.0f) * BandPeakHeight;
				const float Bottom = BandCenterY - FMath::Clamp(Bars[Bar].Min * Gain, -1.0f, 1.0f) * BandPeakHeight;
				const float Height = FMath::Max(MinBarHeight, Bottom - Top);

				FSlateDrawElement::MakeBox(
					OutDrawElements,
					LayerId,
					WaveGeometry.ToPaintGeometry(FVector2D(Style.BarWidth, Height), FSlateLayoutTransform(FVector2D(Bar * BarPitch, (Top + Bottom - Height) * 0.5f))),
					BarBrush,
					ESlateDrawEffect::None,
					IsWaveformBinClipped(Bars[Bar].Max, Bars[Bar].Min, Gain) ? ClippedBarColor : BarColor);
			}
		}
	}

	void SWaveformLane::DrawWindow(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const
	{
		float WindowStartSeconds = 0.0f;
		float WindowEndSeconds = 0.0f;
		GetWaveformLaneWindowBounds(Envelope.Get(FWaveformLaneEnvelope()), DurationSeconds, WindowStartSeconds, WindowEndSeconds);

		// The full lane marks the bounds even at the wave's ends, as the mock does, since a fade of zero is grabbed
		// there; the mini lane marks only a window that cuts into the wave.
		if (!bShowEnvelope && WindowStartSeconds <= 0.0f && WindowEndSeconds >= DurationSeconds)
		{
			return;
		}

		const FVector2D LocalSize = WaveGeometry.GetLocalSize();
		const float PixelsPerSecond = DurationSeconds > 0.0f ? LocalSize.X / DurationSeconds : 0.0f;
		const float StartX = WindowStartSeconds * PixelsPerSecond;
		const float EndX = WindowEndSeconds * PixelsPerSecond;
		const FSlateBrush* DimBrush = FAppStyle::Get().GetBrush(TEXT("WhiteBrush"));

		if (StartX > 0.0f)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				WaveGeometry.ToPaintGeometry(FVector2D(StartX, LocalSize.Y), FSlateLayoutTransform(FVector2D::ZeroVector)),
				DimBrush,
				ESlateDrawEffect::None,
				Style.WindowDimColor);
		}

		if (EndX < LocalSize.X)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				WaveGeometry.ToPaintGeometry(FVector2D(LocalSize.X - EndX, LocalSize.Y), FSlateLayoutTransform(FVector2D(EndX, 0.0f))),
				DimBrush,
				ESlateDrawEffect::None,
				Style.WindowDimColor);
		}

		// Inset by half the line, so a bound at either end of the lane is not half clipped away.
		const float HalfThickness = Style.WindowLineThickness * 0.5f;
		const float MaxLineX = FMath::Max(HalfThickness, LocalSize.X - HalfThickness);

		TArray<FVector2D> LinePoints;
		LinePoints.SetNum(2);

		for (const float LineX : { StartX, EndX })
		{
			const float ClampedLineX = FMath::Clamp(LineX, HalfThickness, MaxLineX);
			LinePoints[0] = FVector2D(ClampedLineX, 0.0f);
			LinePoints[1] = FVector2D(ClampedLineX, LocalSize.Y);
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, WaveGeometry.ToPaintGeometry(), LinePoints, ESlateDrawEffect::None, Style.WindowLineColor, true, Style.WindowLineThickness);
		}
	}

	void SWaveformLane::EndHandleDrag()
	{
		if (DraggedHandle.IsSet())
		{
			DraggedHandle.Reset();
			OnHandleDragEnded.ExecuteIfBound();
		}
	}

	TOptional<EWaveformLaneHandle> SWaveformLane::FindDraggableHandle(float LocalX, float Width, float& OutDurationSeconds) const
	{
		using namespace WaveformLanePrivate;

		const TSharedPtr<const FWaveformLaneData> DataPtr = Data.Get();
		if (Width < 1.0f || !DataPtr.IsValid() || DataPtr->DurationSeconds <= 0.0f || !IsHandleEditable.IsBound())
		{
			return { };
		}

		const float DurationSeconds = DataPtr->DurationSeconds;
		OutDurationSeconds = DurationSeconds;
		const TOptional<EWaveformLaneHandle> Handle = FindWaveformLaneHandleAt(Envelope.Get(FWaveformLaneEnvelope()), DurationSeconds, LocalX / Width * DurationSeconds, HandleGrabPadding / Width * DurationSeconds);
		return Handle.IsSet() && IsHandleEditable.Execute(*Handle) ? Handle : TOptional<EWaveformLaneHandle>();
	}

	FCursorReply SWaveformLane::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
	{
		const float LocalX = MyGeometry.AbsoluteToLocal(CursorEvent.GetScreenSpacePosition()).X;
		float DurationSeconds = 0.0f;
		const TOptional<EWaveformLaneHandle> Handle = DraggedHandle.IsSet() ? DraggedHandle : FindDraggableHandle(LocalX, MyGeometry.GetLocalSize().X, DurationSeconds);
		if (Handle.IsSet())
		{
			return FCursorReply::Cursor(*Handle == EWaveformLaneHandle::Level ? EMouseCursor::ResizeUpDown : EMouseCursor::ResizeLeftRight);
		}

		return FCursorReply::Unhandled();
	}

	void SWaveformLane::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
	{
		EndHandleDrag();
	}

	FReply SWaveformLane::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			const FVector2f LocalPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
			float DurationSeconds = 0.0f;
			if (const TOptional<EWaveformLaneHandle> Handle = FindDraggableHandle(LocalPosition.X, MyGeometry.GetLocalSize().X, DurationSeconds))
			{
				DraggedHandle = Handle;
				DragDurationSeconds = DurationSeconds;
				DragEnvelope = Envelope.Get(FWaveformLaneEnvelope());
				DragLastValue = DragWaveformLaneHandle(*Handle, DragEnvelope, DragDurationSeconds, 0.0f, 0.0f);
				DragStartPosition = LocalPosition;
				return FReply::Handled().CaptureMouse(SharedThis(this));
			}
		}

		// Handled whether or not a handle drag starts: a drag started on the wave must never fall through to the
		// action row's reorder handler.
		return FReply::Handled();
	}

	FReply SWaveformLane::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		// Slate delivers a quick second press as a double click alone, and it would bubble to the row underneath, so it
		// is another press here.
		return OnMouseButtonDown(MyGeometry, MouseEvent);
	}

	FReply SWaveformLane::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !HasMouseCapture())
		{
			return FReply::Unhandled();
		}

		EndHandleDrag();
		return FReply::Handled().ReleaseMouseCapture();
	}

	FReply SWaveformLane::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		using namespace WaveformLanePrivate;

		const FVector2f LocalSize = MyGeometry.GetLocalSize();
		if (!DraggedHandle.IsSet() || !HasMouseCapture() || LocalSize.X < 1.0f)
		{
			return FReply::Unhandled();
		}

		// Relative to the press, so pressing alone changes nothing and the handle keeps its offset from the pointer.
		// The vertical travel is measured against the wave's height, the space the outline is drawn in.
		const FVector2f Travel = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) - DragStartPosition;
		const float WaveHeight = bShowAxisLabels ? LocalSize.Y - WaveTopPadding - TimeRowHeight : LocalSize.Y;
		const float DeltaYFraction = WaveHeight >= 1.0f ? Travel.Y / WaveHeight : 0.0f;
		const float Value = DragWaveformLaneHandle(*DraggedHandle, DragEnvelope, DragDurationSeconds, Travel.X / LocalSize.X * DragDurationSeconds, DeltaYFraction);
		if (Value != DragLastValue)
		{
			DragLastValue = Value;
			OnHandleDragged.ExecuteIfBound(*DraggedHandle, Value);
		}

		return FReply::Handled();
	}

	int32 SWaveformLane::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		using namespace WaveformLanePrivate;

		// MakeBox fills with the tint it is passed; the brush's own tint is not applied for us.
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), &Style.BackgroundBrush, ESlateDrawEffect::None, Style.BackgroundBrush.GetTint(InWidgetStyle));

		const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
		const float WaveTop = bShowAxisLabels ? WaveTopPadding : 0.0f;
		const float WaveBottom = bShowAxisLabels ? LocalSize.Y - TimeRowHeight : LocalSize.Y;
		const FGeometry WaveGeometry = AllottedGeometry.MakeChild(FVector2D(LocalSize.X, FMath::Max(0.0f, WaveBottom - WaveTop)), FSlateLayoutTransform(FVector2D(0.0f, WaveTop)));
		const FVector2D WaveSize = WaveGeometry.GetLocalSize();

		TArray<FVector2D> CenterLinePoints;
		CenterLinePoints.SetNum(2);
		CenterLinePoints[0] = FVector2D(0.0f, WaveSize.Y * 0.5f);
		CenterLinePoints[1] = FVector2D(WaveSize.X, WaveSize.Y * 0.5f);
		FSlateDrawElement::MakeLines(OutDrawElements, ++LayerId, WaveGeometry.ToPaintGeometry(), CenterLinePoints, ESlateDrawEffect::None, Style.CenterLineColor);

		TSharedPtr<const FWaveformLaneData> DataPtr = Data.Get();
		if (!DataPtr.IsValid() || DataPtr->Channels.Num() == 0 || LocalSize.X < 1.0f)
		{
			return LayerId;
		}

		const float BarPitch = GetBarPitch(Style);
		RebuildBarsIfNeeded(DataPtr.ToSharedRef(), FMath::Max(1, FMath::FloorToInt32((LocalSize.X + Style.BarGap) / BarPitch)));

		DrawWaveform(WaveGeometry, OutDrawElements, ++LayerId, *DataPtr);
		DrawWindow(WaveGeometry, OutDrawElements, ++LayerId, DataPtr->DurationSeconds);

		if (bShowEnvelope)
		{
			DrawEnvelope(WaveGeometry, OutDrawElements, ++LayerId, DataPtr->DurationSeconds);
		}

		if (bShowAxisLabels)
		{
			DrawValueLabels(AllottedGeometry, OutDrawElements, ++LayerId, WaveBottom);
			DrawTimeLabels(AllottedGeometry, OutDrawElements, LayerId, DataPtr->DurationSeconds);
		}

		DrawPlayhead(WaveGeometry, OutDrawElements, ++LayerId, DataPtr->DurationSeconds);

		return LayerId;
	}

	void SWaveformLane::RebuildBarsIfNeeded(const TSharedRef<const FWaveformLaneData>& InDataRef, int32 NumBars) const
	{
		if (CachedData == InDataRef && CachedNumBars == NumBars)
		{
			return;
		}

		const FWaveformLaneData& InData = *InDataRef;

		const int32 NumSourceBins = InData.Channels.Num() > 0 ? InData.Channels[0].Mins.Num() : 0;
		const int32 NumBands = bStackChannels ? FMath::Max(1, InData.Channels.Num()) : 1;

		CachedBands.SetNum(NumBands);

		for (int32 Band = 0; Band < NumBands; ++Band)
		{
			TArray<FBarPeaks>& Bars = CachedBands[Band];
			Bars.SetNumZeroed(NumBars);

			if (NumSourceBins == 0)
			{
				continue;
			}

			for (int32 Bar = 0; Bar < NumBars; ++Bar)
			{
				const int32 FirstBin = (Bar * NumSourceBins) / NumBars;
				const int32 LastBin = FMath::Max(FirstBin + 1, ((Bar + 1) * NumSourceBins) / NumBars);

				float BarMin = 0.0f;
				float BarMax = 0.0f;

				for (int32 Bin = FirstBin; Bin < LastBin && Bin < NumSourceBins; ++Bin)
				{
					if (bStackChannels)
					{
						const FWaveformLanePeaks& ChannelPeaks = InData.Channels[Band];
						BarMin = FMath::Min(BarMin, ChannelPeaks.Mins[Bin]);
						BarMax = FMath::Max(BarMax, ChannelPeaks.Maxs[Bin]);
					}
					else
					{
						for (const FWaveformLanePeaks& ChannelPeaks : InData.Channels)
						{
							BarMax = FMath::Max(BarMax, FMath::Max(FMath::Abs(ChannelPeaks.Mins[Bin]), FMath::Abs(ChannelPeaks.Maxs[Bin])));
						}
						BarMin = -BarMax;
					}
				}

				Bars[Bar] = FBarPeaks{ BarMax, BarMin };
			}
		}

		CachedData = InDataRef;
		CachedNumBars = NumBars;
	}
} // namespace UE::Subsonic::Editor
