// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/ITimingEvent.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewDrawHelper.h"
#include "InsightsCore/Timing/ViewModels/TimingEventsTrack.h" // for ITimingEventsTrackDrawStateBuilder

#define UE_API TRACEINSIGHTSCORE_API

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FSlateBrush;

namespace UE::Insights { class FDrawContext; }

class ITimingTrackDrawContext;
class FTimingEventsTrack;
class FTimingTrackViewport;

enum class EDrawEventMode : uint32;

struct FTimingViewLayout;

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FTimingEventsTrackDrawState
{
	struct FBoxPrimitive
	{
		int32 Depth;
		float X;
		float W;
		FLinearColor Color;
	};

	struct FTextPrimitive
	{
		int32 Depth;
		float X;
		FString Text;
		bool bWhite;
		FLinearColor Color;
	};

	FTimingEventsTrackDrawState()
		: Boxes()
		, InsideBoxes()
		, Borders()
		, Texts()
		, NumLanes(0)
		, NumEvents(0)
		, NumMergedBoxes(0)
	{
	}

	void Reset()
	{
		Boxes.Reset();
		InsideBoxes.Reset();
		Borders.Reset();
		Texts.Reset();
		NumLanes = 0;
		NumEvents = 0;
		NumMergedBoxes = 0;
	}

	int32 GetNumLanes() const { return NumLanes; }

	int32 GetNumEvents() const { return NumEvents; }
	int32 GetNumMergedBoxes() const { return NumMergedBoxes; }
	int32 GetTotalNumBoxes() const { return Boxes.Num() + InsideBoxes.Num(); }

	TArray<FBoxPrimitive> Boxes;
	TArray<FBoxPrimitive> InsideBoxes;
	TArray<FBoxPrimitive> Borders;
	TArray<FTextPrimitive> Texts;

	int32 NumLanes;

	// Debug stats.
	int32 NumEvents;
	int32 NumMergedBoxes;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Builds the draw state of a timing events track from its events.
 * Converts each event to the boxes, borders and texts of an FTimingEventsTrackDrawState, in Slate units of the viewport.
 * Events of at most 2 Slate units that have the same color and touch on the same depth are merged into one box.
 * The events of each depth are expected in increasing order of their start time.
 * Call Flush() after the last AddEvent() to add the pending merged boxes.
 */
class FTimingEventsTrackDrawStateBuilder : public ITimingEventsTrackDrawStateBuilder
{
private:
	struct FBoxData
	{
		float X1;
		float X2;
		uint32 Color;
		FLinearColor LinearColor;

		FBoxData() : X1(0.0f), X2(0.0f), Color(0) {}
		void Reset() { X1 = 0.0f; X2 = 0.0f; Color = 0; }
	};

public:
	/** Resets InState. InState and InViewport must outlive the builder. */
	UE_API explicit FTimingEventsTrackDrawStateBuilder(FTimingEventsTrackDrawState& InState, const FTimingTrackViewport& InViewport, float InFontScale);
	virtual ~FTimingEventsTrackDrawStateBuilder() = default;

	/**
	 * Non-copyable
	 */
	FTimingEventsTrackDrawStateBuilder(const FTimingEventsTrackDrawStateBuilder&) = delete;
	FTimingEventsTrackDrawStateBuilder& operator=(const FTimingEventsTrackDrawStateBuilder&) = delete;

	const FTimingTrackViewport& GetViewport() const { return Viewport; }

	/** Adds an event. If InEventColor is 0, the color is computed from InEventName. */
	UE_API virtual void AddEvent(double InEventStartTime, double InEventEndTime, uint32 InEventDepth, const TCHAR* InEventName, uint64 InEventType = 0, uint32 InEventColor = 0) override;
	/** Adds an event. InGetEventNameCallback is called with the event width only if the event is wider than 8 slate units. */
	UE_API virtual void AddEvent(double InEventStartTime, double InEventEndTime, uint32 InEventDepth, uint32  InEventColor, GetEventNameCallback InGetEventNameCallback) override;
	UE_API void Flush();

	int32 GetMaxDepth() const { return MaxDepth; }

	/** Appends " (<duration>)" to InOutEventName, with the duration formatted by UE::Insights::FormatTimeAuto. */
	static UE_API void AppendDurationToEventName(FString& InOutEventName, const double InDuration);

private:
	void FlushBox(const FBoxData& Box, const int32 Depth);

private:
	FTimingEventsTrackDrawState& DrawState; // cached draw state to build
	const FTimingTrackViewport& Viewport;

	int32 MaxDepth;

	TArray<float> LastEventX2; // X2 value for last event on each depth
	TArray<FBoxData> LastBox;

	const FSlateFontInfo EventFont;
	float FontScale;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Draws the tracks of a timing view during one paint.
 * Call DrawBackground() first, then BeginDrawTracks() before the tracks are drawn and EndDrawTracks() after them.
 * BeginDrawTracks() reserves one layer id per draw layer, in this order: track background, event borders, event fills,
 * event texts, event highlights, relation backgrounds, relations, track header backgrounds and track header texts.
 * Whatever the order of the tracks, what is drawn on these layers is layered in that order. The reserved layer ids
 * stay valid after EndDrawTracks(), so event highlights and relations can be drawn after it. Nothing that draws on the
 * reserved layers may be called before BeginDrawTracks(). DrawMarkers() does not use the reserved layers.
 * In a timing view, ITimingTrackDrawContext::GetHelper() returns an FTimingViewDrawHelper, so a track can static_cast
 * the helper to FTimingViewDrawHelper to use the public draw functions below.
 */
class FTimingViewDrawHelper final : public ITimingViewDrawHelper
{
	friend class FTimingEventsTrack;
	friend class FGraphTrack;

private:
	enum class EDrawLayer : int32
	{
		TrackBackground,
		EventBorder,
		EventFill,
		EventText,
		EventHighlight,
		RelationBackground,
		Relation,
		HeaderBackground,
		HeaderText,

		Count,
	};
	static int32 ToInt32(EDrawLayer Layer) { return static_cast<int32>(Layer); }

public:
	/** InDrawContext and InViewport must outlive the helper. */
	UE_API explicit FTimingViewDrawHelper(const UE::Insights::FDrawContext& InDrawContext, const FTimingTrackViewport& InViewport);
	UE_API ~FTimingViewDrawHelper();

	/**
	 * Non-copyable
	 */
	FTimingViewDrawHelper(const FTimingViewDrawHelper&) = delete;
	FTimingViewDrawHelper& operator=(const FTimingViewDrawHelper&) = delete;

	// ITimingViewDrawHelper interface
	virtual const FSlateBrush* GetWhiteBrush() const override { return WhiteBrush; }
	virtual const FSlateBrush* GetEventBorderBrush() const override { return EventBorderBrush; }
	virtual const FSlateBrush* GetHoveredEventBorderBrush() const override { return HoveredEventBorderBrush; }
	virtual const FSlateBrush* GetSelectedEventBorderBrush() const override { return SelectedEventBorderBrush; }
	virtual const FSlateFontInfo& GetEventFont() const override { return EventFont; }
	virtual FLinearColor GetEdgeColor() const override { return EdgeColor; }
	virtual FLinearColor GetValidAreaColor() const override { return ValidAreaColor; }
	virtual FLinearColor GetInvalidAreaColor() const override { return InvalidAreaColor; }
	UE_API virtual FLinearColor GetTrackNameTextColor(const FBaseTimingTrack& Track) const override;
	UE_API virtual FLinearColor GetTrackNameBackgroundColor(const FBaseTimingTrack& Track) const override;
	virtual int32 GetHeaderBackgroundLayerId() const override { return ReservedLayerId + ToInt32(EDrawLayer::HeaderBackground); }
	virtual int32 GetHeaderTextLayerId() const override { return ReservedLayerId + ToInt32(EDrawLayer::HeaderText); }
	virtual int32 GetRelationLayerId() const override {return ReservedLayerId + ToInt32(EDrawLayer::Relation); };
	virtual int32 GetTextLayerId() const override {return ReservedLayerId + ToInt32(EDrawLayer::EventText); };
	virtual int32 GetFirstLayerId() const override { return ReservedLayerId; }
	virtual int32 GetNumLayerIds() const override { return ToInt32(EDrawLayer::Count); }

	const UE::Insights::FDrawContext& GetDrawContext() const { return DrawContext; }
	const FTimingTrackViewport& GetViewport() const { return Viewport; }

	/**
	 * Draws the background of the viewport, with the valid time range highlighted.
	 * Also computes the valid area that EndDrawTracks() uses.
	 */
	UE_API void DrawBackground() const;

	//////////////////////////////////////////////////

	/** Reserves the layer ids of the draw layers, from the current layer id of the draw context, and moves it past them. */
	UE_API void BeginDrawTracks() const;

	// OffsetY = 1.0f is for the top horizontal line (which separates the timelines) added by DrawTrackHeader.
	/** Draws each event as a box in the lane of its depth, with its border and its name. */
	UE_API void DrawEvents(const FTimingEventsTrackDrawState& DrawState, const FTimingEventsTrack& Track, const float OffsetY = 1.0f) const;
	/** Draws the events as DrawEvents() does, with Opacity as the alpha of the boxes and borders and as a factor of the text alpha. */
	UE_API void DrawFadedEvents(const FTimingEventsTrackDrawState& DrawState, const FTimingEventsTrack& Track, const float OffsetY = 1.0f, const float Opacity = 0.1f) const;

	/**
	 * Draws each event as a thin horizontal line at the bottom of the first lane (the depth of the events is not used),
	 * with short vertical ends, and the event names.
	 */
	UE_API void DrawLineEvents(const FTimingEventsTrackDrawState& DrawState, const FTimingEventsTrack& Track, const float OffsetY = 1.0f) const;
	/** Draws the events as DrawLineEvents() does; Opacity is not used. */
	UE_API void DrawFadedLineEvents(const FTimingEventsTrackDrawState& DrawState, const FTimingEventsTrack& Track, const float OffsetY = 1.0f, const float Opacity = 0.1f) const;
	/**
	 * Draws markers between LineY and LineY + LineH for the events of DrawState:
	 * if bDrawVerticalLines, vertical lines over the merged boxes of small events and at both ends of each larger event;
	 * if bDrawOverlays, a dark overlay over the valid time range not covered by any event.
	 * Draws on the event highlight layer. Opacity applies to the vertical lines only. Does nothing if LineH is not positive.
	 */
	UE_API void DrawContextSwitchMarkers(const FTimingEventsTrackDrawState& DrawState, float LineY, float LineH, float Opacity, bool bDrawOverlays, bool bDrawVerticalLines) const;

	/**
	 * Draws markers between LineY and LineY + LineH for the events of DrawState, with the given opacity: the merged boxes
	 * of small events and vertical lines at both ends of each larger event. Draws on the current layer id of the draw
	 * context and then moves it up by one. Does nothing if LineH is not positive.
	 */
	UE_API void DrawMarkers(const FTimingEventsTrackDrawState& DrawState, float LineY, float LineH, float Opacity) const;

	/**
	 * Draws the line below the last scrollable track. Within the valid area computed by DrawBackground(), fills the empty
	 * areas above and below the scrollable tracks with the invalid area color.
	 */
	UE_API void EndDrawTracks() const;

	UE_API void DrawRelations(const TArray<TUniquePtr<ITimingEventRelation>>& Relations, ITimingEventRelation::EDrawFilter Filter) const;

	//////////////////////////////////////////////////

	/**
	 * Draws a border around the event box from StartTime to EndTime, with its top at Y, on the event highlight layer:
	 * yellow if Mode is Hovered, else a color that pulses to black and back (selected).
	 */
	UE_API void DrawTimingEventHighlight(double StartTime, double EndTime, float Y, EDrawEventMode Mode) const;

	int32 GetNumEvents() const { return NumEvents; }
	int32 GetNumMergedBoxes() const { return NumMergedBoxes; }
	int32 GetNumDrawBoxes() const { return NumDrawBoxes; }
	int32 GetNumDrawBorders() const { return NumDrawBorders; }
	int32 GetNumDrawTexts() const { return NumDrawTexts; }

private:
	/** Tracks draw their header through FTimingEventsTrack::DrawHeader() or FGraphTrack::DrawHeader(). */
	void DrawTrackHeader(const FBaseTimingTrack& Track) const;
	void DrawTrackHeader(const FBaseTimingTrack& Track, const int32 HeaderLayerId, const int32 HeaderTextLayerId) const;

private:
	const UE::Insights::FDrawContext& DrawContext;
	const FTimingTrackViewport& Viewport;

	const FSlateBrush* WhiteBrush;
	const FSlateBrush* EventBorderBrush;
	const FSlateBrush* HoveredEventBorderBrush;
	const FSlateBrush* SelectedEventBorderBrush;
	const FSlateBrush* BackgroundAreaBrush;
	const FLinearColor ValidAreaColor;
	const FLinearColor InvalidAreaColor;
	const FLinearColor EdgeColor;
	const FSlateFontInfo EventFont;

	mutable int32 ReservedLayerId;

	mutable float ValidAreaX;
	mutable float ValidAreaW;

	mutable int32 NumEvents;
	mutable int32 NumMergedBoxes;
	mutable int32 NumDrawBoxes;
	mutable int32 NumDrawBorders;
	mutable int32 NumDrawTexts;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

#undef UE_API
