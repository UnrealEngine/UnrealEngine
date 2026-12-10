// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TimePointsTrack.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"

// TraceInsightsCore
#include "InsightsCore/Common/PaintUtils.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TimingViewDrawHelper.h"
#include "InsightsCore/Timing/ViewModels/TimingViewLayout.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

void ClampTrackExtentToViewport(const FTimingTrackViewport& Viewport, ETimingTrackLocation Location, float& InOutY1, float& InOutY2)
{
	switch (Location)
	{
	case ETimingTrackLocation::Scrollable:
	{
		const float TopY = Viewport.GetPosY() + Viewport.GetTopOffset();
		if (InOutY1 < TopY)
		{
			InOutY1 = TopY;
		}
		const float BottomY = Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset();
		if (InOutY2 > BottomY)
		{
			InOutY2 = BottomY;
		}
		break;
	}
	case ETimingTrackLocation::TopDocked:
	{
		const float TopY = Viewport.GetPosY();
		if (InOutY1 < TopY)
		{
			InOutY1 = TopY;
		}
		const float BottomY = Viewport.GetPosY() + Viewport.GetTopOffset();
		if (InOutY2 > BottomY)
		{
			InOutY2 = BottomY;
		}
		break;
	}
	case ETimingTrackLocation::BottomDocked:
	{
		const float TopY = Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset();
		if (InOutY1 < TopY)
		{
			InOutY1 = TopY;
		}
		const float BottomY = Viewport.GetPosY() + Viewport.GetHeight();
		if (InOutY2 > BottomY)
		{
			InOutY2 = BottomY;
		}
		break;
	}
	default:
		break;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimePointsTrack
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FTimePointsTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////

FTimePointsTrack::FTimePointsTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex, uint32 InThreadId)
	: FThreadTimingTrackImpl(InSharedState, InName, nullptr, InTimelineIndex, InThreadId)
	, WhiteBrush(FAppStyle::Get().GetBrush("WhiteBrush"))
	, Font(FAppStyle::Get().GetFontStyle("SmallFont"))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrack::Reset()
{
	FThreadTimingTrackImpl::Reset();

	ResetCache();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrack::ResetCache()
{
	Boxes.Empty();
	Texts.Empty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrack::Draw(const ITimingTrackDrawContext& Context) const
{
	//////////////////////////////////////////////////
	// Draw texts (strings are already truncated).
	FDrawContext& DrawContext = Context.GetDrawContext();
	const FTimingTrackViewport& Viewport = Context.GetViewport();

	const FTimingViewDrawHelper& Helper = *static_cast<const FTimingViewDrawHelper*>(&Context.GetHelper());
	const FTimingViewLayout& Layout = Viewport.GetLayout();
	const int32 EventTextLayerId = Helper.GetTextLayerId();
	const float TextY = GetPosY() - (FTimingViewLayout::NormalLayoutEventH - Layout.EventH) / 2.0f + 3.0f;

	constexpr float TextMinEventH = 7.0f;
	if (Layout.EventH > TextMinEventH)
	{
		float TextOpacity = 1.0f;
		if (Layout.EventH < FTimingViewLayout::NormalLayoutEventH)
		{
			TextOpacity *= (Layout.EventH - TextMinEventH + 1.0f) / (FTimingViewLayout::NormalLayoutEventH - TextMinEventH + 1.0f);
		}
		for (const FTimePointTextInfo& TextInfo : Texts)
		{
			DrawContext.DrawText(EventTextLayerId, TextInfo.X, TextY, TextInfo.Text, Font, TextInfo.Color.CopyWithNewOpacity(TextInfo.Color.A * TextOpacity));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrack::PostDraw(const ITimingTrackDrawContext& Context) const
{
	FDrawContext& DrawContext = Context.GetDrawContext();
	const FTimingTrackViewport& Viewport = Context.GetViewport();

	//////////////////////////////////////////////////
	// Draw vertical lines.
	// Multiple adjacent vertical lines with same color are merged into a single box.

	DrawContext.LayerId++;

	const bool bExtendLines = AreLinesExtended(Viewport);

	float BoxY1 = GetPosY();
	float BoxY2 = GetPosY() + GetHeight();
	ETimingTrackLocation LocalLocation = GetLocation();

	TSharedPtr<FBaseTimingTrack> ParentTrackShared = GetParentTrack().Pin();
	if (bExtendLines && ParentTrackShared.IsValid())
	{
		// Extend down to the bottom of the parent track.
		BoxY2 = ParentTrackShared->GetPosY() + ParentTrackShared->GetHeight();
		LocalLocation = ParentTrackShared->GetLocation();
	}

	ClampTrackExtentToViewport(Viewport, LocalLocation, BoxY1, BoxY2);

	const float BoxH = BoxY2 - BoxY1;
	if (BoxH > 0.0f)
	{
		const float Opacity = GetLinesOpacity(bExtendLines);
		for (const FTimePointBoxInfo& Box : Boxes)
		{
			DrawContext.DrawBox(Box.X, BoxY1, Box.W, BoxH, WhiteBrush, Box.Color.CopyWithNewOpacity(Opacity));
		}
	}
	DrawContext.LayerId++;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FTimePointsTrackBuilder
////////////////////////////////////////////////////////////////////////////////////////////////////

FTimePointsTrackBuilder::FTimePointsTrackBuilder(FTimePointsTrack& InTrack, const FTimingTrackViewport& InViewport, float InFontScale)
	: Track(InTrack)
	, Viewport(InViewport)
	, FontMeasureService(FSlateApplication::Get().GetRenderer()->GetFontMeasureService())
	, Font(FAppStyle::Get().GetFontStyle("SmallFont"))
	, FontScale(InFontScale)
{
	Track.ResetCache();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrackBuilder::AddTimePoint(double Time, const FLinearColor& Color)
{
	const float X = Viewport.TimeToSlateUnitsRounded(Time);
	const float W = X - LastX2;
	constexpr float BoxWidth = 1.0f;

	if (!bHasPendingBox)
	{
		LastX1 = X;
		LastX2 = X + BoxWidth;
	}
	else if (W > 0.0f) // There is at least 1px from previous box?
	{
		Flush(W, Time);

		LastX1 = X;
		LastX2 = X + BoxWidth;
	}
	else if (W == 0.0f) // Adjacent to previous box?
	{
		if (Color == LastColor)
		{
			// Extend previous box.
			LastX2++;
		}
		else
		{
			Flush(0.0f, Time);

			LastX1 = X;
			LastX2 = X + BoxWidth;
		}
	}
	else // Overlaps previous box?
	{
		if (Color != LastColor)
		{
			// Shrink previous box.
			LastX2--;

			if (LastX2 > LastX1)
			{
				Flush(0.0f, Time);
			}

			LastX1 = X;
			LastX2 = X + BoxWidth;
		}
	}

	LastPointTime = Time;
	LastColor = Color;
	bHasPendingBox = true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrackBuilder::Flush(double NextPointTime)
{
	Flush(Viewport.GetWidth() - LastX2, NextPointTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTimePointsTrackBuilder::Flush(float AvailableTextW, double NextPointTime)
{
	if (!bHasPendingBox)
	{
		return;
	}

	bool bAddNewBox = true;
	if (Track.Boxes.Num() > 0)
	{
		FTimePointBoxInfo& PrevBox = Track.Boxes.Last();
		if (PrevBox.X + PrevBox.W == LastX1 &&
			PrevBox.Color == LastColor)
		{
			// Extend previous box instead.
			PrevBox.W += LastX2 - LastX1;
			bAddNewBox = false;
		}
	}

	if (bAddNewBox)
	{
		// Add new Box info to cache.
		FTimePointBoxInfo& Box = Track.Boxes.AddDefaulted_GetRef();
		Box.X = LastX1;
		Box.W = LastX2 - LastX1;
		Box.Color = LastColor;
	}

	if (AvailableTextW > 6.0f)
	{
		const FString Label = MakeLabel(NextPointTime);
		if (!Label.IsEmpty())
		{
			const int32 HorizontalOffset = FMath::RoundToInt((AvailableTextW - 2.0f) * FontScale);
			const int32 LastWholeCharacterIndex = FontMeasureService->FindLastWholeCharacterIndexBeforeOffset(Label, Font, HorizontalOffset, FontScale);

			if (LastWholeCharacterIndex >= 0)
			{
				// Add new Text info to cache.
				FTimePointTextInfo& TextInfo = Track.Texts.AddDefaulted_GetRef();
				TextInfo.X = LastX2 + 2.0f;
				TextInfo.Color = LastColor;
				TextInfo.Text.AppendChars(*Label, LastWholeCharacterIndex + 1);
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
