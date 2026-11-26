// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/UnrealString.h"
#include "Math/Color.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h" // for ITimeMarker


////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A named, colored time marker. A time ruler (FTimeRulerTrack) draws the visible markers added to it as a vertical
 * line with a label box; the timing view lets the user drag them. FTimeRulerTrack::Reset() removes all markers, so a
 * host adds its markers again after the view is reset.
 *
 * The setters only store the value; they do not notify anyone. The timing view broadcasts
 * ITimingViewSession::OnCustomTimeMarkerChanged() only in these cases:
 *  - when the user drags a marker on the ruler: on each mouse move while the view has the mouse capture
 *    (Interactive), and when the view handles the release of the mouse button that started the drag, also if the
 *    marker did not move. If the view does not handle that release (for example, a track handles it first, or the
 *    view lost the mouse capture and the mouse left the view), the final broadcast is not sent;
 *  - for the view's default time marker, whenever the view sets its time (ITimingViewSession::SetTimeMarker() and
 *    SetAndCenterOnTimeMarker()).
 * For the default time marker the view also broadcasts ITimingViewSession::OnTimeMarkerChanged() in the same cases.
 * Moving a marker with the ruler's context menu ("Move Time Marker") sets its time and broadcasts nothing.
 */
class FTimeMarker : public Timing::ITimeMarker
{
	friend class FTimeRulerTrack;

public:
	FTimeMarker() {}
	virtual ~FTimeMarker() = default;

	double GetTime() const override { return Time; }
	void SetTime(const double  InTime) override { Time = InTime; }

	const FString& GetName() const { return Name; }
	void SetName(const FString& InName) { Name = InName; }

	const FLinearColor& GetColor() const { return Color; }
	void SetColor(const FLinearColor& InColor) { Color = InColor; }

	bool IsVisible() const { return bIsVisible; }
	void SetVisibility(bool bOnOff) { bIsVisible = bOnOff; }

	bool IsDragging() const { return bIsDragging; }

private:
	void StartDragging() { bIsDragging = true; }
	void StopDragging() { bIsDragging = false; }

	float GetCrtTextWidth() const { return CrtTextWidth; }
	void SetCrtTextWidthAnimated(const float InTextWidth) const { CrtTextWidth = CrtTextWidth * 0.6f + InTextWidth * 0.4f; }

private:
	double Time = 0.0;
	FString Name = TEXT("T");
	FLinearColor Color = FLinearColor(1.0f, 1.0f, 1.0f, 0.5f);
	bool bIsVisible = true;
	bool bIsDragging = false;

	// Smoothed time marker text width to avoid flickering
	mutable float CrtTextWidth = 0.0f;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights
