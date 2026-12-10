// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
// Both are needed by SLATE_STYLE_ARGUMENT, which calls into them from within a template.
#include "Styling/ISlateStyle.h"
#include "Styling/SlateWidgetStyleAsset.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SlidingPanelAreaStyle.h"
#include "Widgets/SlidingPanelChildren.h"
#include "Widgets/SPanel.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage::NavigationContext
{

DECLARE_DELEGATE_OneParam(FOnSlidingPanelRevealed, int32 /*PanelIndex*/);
DECLARE_DELEGATE_OneParam(FOnSlidingPanelActivated, int32 /*PanelIndex*/);

struct FSlidingPanelAreaSettings
{
	/** Width of the header strip at the start of each panel. Stacked panels collapse down to this width. */
	float HeaderWidth = 40.0f;

	/** Whether the header is shown when the area holds a single panel. When hidden, the content fills the whole panel. */
	bool bSinglePanelShowsHeader = false;

	/** Width given to panels the user hasn't resized, when there is room for it. Panels ease to it when it changes. */
	TAttribute<float> PreferredPanelWidth = 800.0f;

	/** Smallest width a user can resize a panel to. When it grows, resized panels left narrower than it ease out to it. */
	TAttribute<float> MinPanelWidth = 400.0f;

	/**
	 * Width of the resize zone along the left edge of each header (except the first). When the panel covers its left
	 * neighbor, the whole zone resizes the panel. When the two sit side by side, the outer half resizes the neighbor and
	 * the inner half resizes the panel.
	 */
	float ResizeZoneWidth = 8.0f;

	/** Panel background and shadow appearance. Null uses FSlidingPanelAreaStyle::GetDefault(). */
	const FSlidingPanelAreaStyle* Style = nullptr;

	FOnSlidingPanelRevealed OnRevealedPanelChanged;

	/**
	 * Called when the user picks a panel, as opposed to it merely being revealed. Currently that is a left mouse press on
	 * the panel that doesn't start a resize, reported before the press reaches the panel's widgets.
	 */
	FOnSlidingPanelActivated OnPanelActivated;
};

/**
 * Lays out panels of header & content components that scroll and stack up horizontally as focus shifts between them.
 */
class SSlidingPanelAreaBase : public SPanel
{
public:
	UE_API SSlidingPanelAreaBase();
	UE_API virtual ~SSlidingPanelAreaBase() override;

	/**
	 * @return the index of the panel whose header or content is, or contains, the given widget, or INDEX_NONE.
	 */
	virtual int32 FindPanelContaining(const TSharedRef<SWidget>& Widget) const = 0;

	/**
	 * Scrolls the area so the panel is fully visible. Applied on the next tick, where only the most recent reveal counts.
	 * Snaps into place if nothing has been shown yet, otherwise animates.
	 */
	UE_API void RevealPanel(int32 PanelIndex);
	UE_API void RevealPanel(const TSharedRef<SWidget>& WidgetInPanel);	

	/** Jumps straight to the layout on the next tick, including any pending reveal, instead of animating to it. */
	UE_API void SkipNextAnimation();

	/** @return the index of the most recently revealed panel, or INDEX_NONE. */
	UE_API int32 GetRevealedPanelIndex() const;

	UE_API bool IsPanelFull(int32 PanelIndex) const;
	UE_API bool IsPanelFull(const TSharedRef<SWidget>& WidgetInPanel) const;
	UE_API void SetPanelFull(int32 PanelIndex, bool bInIsFull);
	UE_API void SetPanelFull(const TSharedRef<SWidget>& WidgetInPanel, bool bInIsFull);
	UE_API void TogglePanelFull(int32 PanelIndex);
	UE_API void TogglePanelFull(const TSharedRef<SWidget>& WidgetInPanel);

	/** Sets or clears the user-chosen width of a panel. Set widths are clamped to the minimum panel width. */
	UE_API void SetPanelWidthOverride(int32 PanelIndex, TOptional<float> InWidth);
	UE_API void SetPanelWidthOverride(const TSharedRef<SWidget>& WidgetInPanel, TOptional<float> InWidth);

	UE_API float GetScrollPosition() const;
	UE_API void SetScrollPosition(float InScrollPosition);

	// SWidget interface
	UE_API virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	UE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	UE_API virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual FReply OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent) override;
	UE_API virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	UE_API virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	UE_API virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
	// End of SWidget interface

	// SPanel interface
	UE_API virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	// End of SPanel interface

protected:
	UE_API void ConstructBase(const FSlidingPanelAreaSettings& InSettings);

	/** The number of active panels. */
	virtual int32 GetNumPanels() const = 0;

	/** The entry count is the active panels + panels sliding out. */
	virtual int32 GetNumEntries() const = 0;
	/** @return whether the entry is a removed panel that is sliding out. */
	virtual bool IsEntryLeaving(int32 EntryIndex) const = 0;
	/** Panel and entry indices are mapped by scanning the entries. */
	virtual int32 GetEntryIndex(int32 PanelIndex) const = 0;
	/** @return the panel index of an entry, or INDEX_NONE for a removed panel that is sliding out. */
	virtual int32 GetPanelIndex(int32 EntryIndex) const = 0;

	/** Changes whenever the entry list or any entry's layout state changes. */
	virtual uint32 GetPanelsVersion() const = 0;
	/** Changes whenever panels are added, removed or moved, but not when their widgets or layout state change. */
	virtual uint32 GetPanelListVersion() const = 0;
	
	virtual TSharedRef<SWidget> GetEntryHeader(int32 EntryIndex) const = 0;
	virtual TSharedRef<SWidget> GetEntryContent(int32 EntryIndex) const = 0;
	virtual uint32 GetEntryId(int32 EntryIndex) const = 0;
	virtual const FSlidingPanelState& GetEntryState(int32 EntryIndex) const = 0;
	virtual FSlidingPanelState& GetMutableEntryState(int32 EntryIndex) = 0;
	
	/** Drops a removed panel once it has finished sliding out. */
	virtual void DiscardLeavingEntry(int32 EntryIndex) = 0;

private:
	/** Which panel a resize zone acts on. */
	enum class EResizeTarget : uint8
	{
		None,
		/** The panel whose header holds the zone. Resized from its left edge, so it grows leftward. */
		Owner,
		/** The owner's left neighbor. Resized from its right edge, which is the shared boundary. */
		Sibling,
	};

	struct FResizeZoneHit
	{
		/** The entry whose header holds the zone. Never the first panel. */
		int32 OwnerIndex = INDEX_NONE;
		EResizeTarget Target = EResizeTarget::None;

		bool IsValid() const
		{
			return OwnerIndex != INDEX_NONE && Target != EResizeTarget::None;
		}

		int32 GetResizedEntryIndex() const
		{
			return Target == EResizeTarget::Sibling ? OwnerIndex - 1 : OwnerIndex;
		}

		bool operator==(const FResizeZoneHit& Other) const = default;
	};

	struct FResizeDrag
	{
		/** The panel being resized, which is the owner or the sibling depending on Target. */
		uint32 PanelId = 0;
		EResizeTarget Target = EResizeTarget::None;
		/** Cursor position in area space when the drag started. */
		float StartCursorX = 0.0f;
		/** Width the panel was shown at when the drag started, so its edge stays under the cursor. */
		float StartWidth = 0.0f;
		/**
		 * Settled width as of the previous drag update, used to shift the scroll position when the owner grows leftward.
		 * Compared against settled widths, so it starts from the settled width even if the panel was still easing.
		 */
		float LastWidth = 0.0f;
		/**
		 * Set while the panel is still full. A full panel ignores its width override, so it only stops being full once the
		 * drag actually changes its width. A press without a drag leaves it full.
		 */
		bool bIsFull = false;
	};

	/** Entry sizes along the unscrolled strip of entries. Independent of the scroll position. */
	struct FPanelSizing
	{
		/** Full width of each entry. */
		TArray<float> Widths;
		/** Distance from the start of the strip to each entry. Entries take up only as much of the strip as they are present. */
		TArray<float> Offsets;
		float TotalWidth = 0.0f;
		/**
		 * Combined width of the headers before each entry, plus a final element for every entry. Entries stack against the
		 * edges of the area behind these headers.
		 */
		TArray<float> HeaderOffsets;
	};

	/** Where an entry sits within the area after scrolling and stacking. */
	struct FPanelPlacement
	{
		float Left = 0.0f;
		float Width = 0.0f;
		/** Width of the part not covered by later entries. The entry is clipped to it for painting and hit testing. */
		float VisibleWidth = 0.0f;
		/** Removed panels are still placed while they slide out, but can't be interacted with. */
		bool bIsLeaving = false;
	};

	/** A value that eases toward a target on a critically damped spring. */
	struct FSpringValue
	{
		float Value = 0.0f;
		float Velocity = 0.0f;

		/** Moves toward the target, landing on it once close and slow enough. @return whether it has settled. */
		bool Step(float Target, float DeltaTime, float SpringConstant, float Tolerance);

		/** Jumps straight to the target and stops. */
		void Snap(float Target)
		{
			Value = Target;
			Velocity = 0.0f;
		}
	};

	/** How an entry is currently shown. Eases toward the target layout as panels come, go and change size. */
	struct FPanelMotion
	{
		/** The true width of the panel. Used for laying out contents. */
		FSpringValue Width;
		/** The fractional amount of width that affects area layout, from 0 to 1. */
		FSpringValue Presence;
	};

	/**
	 * Layout results along with the inputs they were computed from. Entries are recomputed lazily whenever a query's
	 * inputs differ, so callers never need to invalidate it explicitly.
	 */
	struct FLayoutCache
	{
		FPanelSizing TargetSizing;
		float TargetSizingAreaWidth = 0.0f;
		float TargetSizingMinPanelWidth = 0.0f;
		float TargetSizingPreferredPanelWidth = 0.0f;
		uint32 TargetSizingPanelsVersion = 0;
		bool bIsTargetSizingValid = false;

		FPanelSizing Sizing;
		float SizingAreaWidth = 0.0f;
		uint32 SizingPanelsVersion = 0;
		uint32 SizingMotionVersion = 0;
		bool bIsSizingValid = false;

		TArray<FPanelPlacement> Placements;
		float PlacementsScrollPosition = 0.0f;
		bool bArePlacementsValid = false;
	};

	/**
	 * Sizing once every animation has settled: removed panels are gone and the rest are fully in the strip at their
	 * final widths. The returned sizing is only valid until the next layout query.
	 */
	const FPanelSizing& GetTargetSizing(float AreaWidth) const;

	/** The current minimum panel width, never narrower than a header. */
	float GetMinPanelWidth() const;
	/** The current preferred panel width, never narrower than the minimum. */
	float GetPreferredPanelWidth() const;
	/** Sizing as currently shown. The returned sizing is only valid until the next layout query. */
	const FPanelSizing& GetPanelSizing(float AreaWidth) const;
	/** The returned placements are only valid until the next layout query. */
	TConstArrayView<FPanelPlacement> GetPanelPlacements(float AreaWidth) const;
	void ComputeTargetSizing(float AreaWidth, FPanelSizing& OutSizing) const;
	void ComputePanelSizing(const FPanelSizing& TargetSizing, FPanelSizing& OutSizing) const;
	void ComputePanelPlacements(float AreaWidth, const FPanelSizing& Sizing, TArray<FPanelPlacement>& OutPlacements) const;
	void MakePanelChildGeometries(const FGeometry& AreaGeometry, const FPanelPlacement& Placement, FGeometry& OutHeaderGeometry, FGeometry& OutContentGeometry) const;

	/** Steps every entry toward the target layout, and discards removed panels once they have slid out. */
	void UpdateMotions(float AreaWidth, double CurrentTime, float DeltaTime);

	bool AreMotionsInitialized() const;

	/** @return whether panel headers are currently laid out, which depends on the number of panels. */
	bool AreHeadersShown() const;
	/** @return the width of each panel's header as currently laid out: zero while headers are hidden. */
	float GetHeaderWidth() const;
	/** @return the width the headers are heading toward, which depends on the number of panels. */
	float GetTargetHeaderWidth() const;

	/** @return the furthest the target layout can scroll. */
	float GetMaxScrollPosition() const;
	void UpdateRevealTarget(int32 EntryIndex);

	/** Like GetPanelIndex, but also accepts INDEX_NONE. */
	int32 EntryToPanelIndex(int32 EntryIndex) const;
	int32 FindEntryIndexById(uint32 PanelId) const;
	/** @return the top entry at the position, or INDEX_NONE if there is none or it is leaving. */
	static int32 FindEntryAt(TConstArrayView<FPanelPlacement> Placements, float LocalX);
	FResizeZoneHit FindResizeZoneAt(TConstArrayView<FPanelPlacement> Placements, float LocalX) const;
	FResizeZoneHit GetHighlightedZone() const;
	void SetHoveredZone(const FResizeZoneHit& InZone);
	void PaintResizeHighlight(const FGeometry& AllottedGeometry, TConstArrayView<FPanelPlacement> Placements, const FWidgetStyle& InWidgetStyle, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

	/** @return the width of the shadow a panel casts over the panel beneath it, placed as given. */
	float GetShadowWidth(const FPanelPlacement& BeneathPlacement) const;
	void EndResizeDrag();

	FSlidingPanelAreaSettings Settings;

	FSpringValue Scroll;
	float TargetScrollPosition = 0.0f;

	/** Area width from the last tick, used by operations that run outside of layout. */
	float CachedAreaWidth = 0.0f;

	mutable FLayoutCache LayoutCache;

	/** Per-panel animation, keyed by panel ID */
	TMap<uint32, FPanelMotion> Motions;
	FSpringValue ShownHeaderWidth;
	/** Changes whenever any motion does. Keys the cached layout. */
	uint32 MotionVersion = 0;
	
	/**
	 * Unset until the first motion update. Until the area has been laid out there is nothing on screen to animate from,
	 * so everything starts in place.
	 */
	TOptional<double> LastMotionUpdateTime;
	/** The panel list version as of the last motion update. */
	uint32 LastPanelListVersion = 0;
	/** The minimum and preferred panel widths as of the last motion update. Unset until the first one. */
	TOptional<float> LastMinPanelWidth;
	TOptional<float> LastPreferredPanelWidth;
	
	/**
	 * True while panels are easing to new widths.
	 */
	bool bAreWidthsEasing = false;

	TOptional<uint32> RevealedPanelId;
	/** Set when the scroll target for the revealed panel still has to be worked out on the next tick. */
	bool bIsRevealPending = false;
	/** Set when the next tick should jump to the layout rather than animate. @see SkipNextAnimation */
	bool bIsSnapPending = false;

	FResizeZoneHit HoveredZone;
	TOptional<FResizeDrag> ActiveDrag;
};

/**
 * Lays panels out horizontally so they slide over each other. Panels scrolled out of view stack up against the
 * edges of the area, leaving only their header visible. Each panel is a strongly typed pair of a header widget
 * and a content widget; both are supplied and owned by the caller and can be manipulated at any time through
 * GetPanels().
 *
 * Added panels slide into the strip as if scrolled in, and removed panels slide out of it, while the remaining panels
 * ease to their new widths. A removed panel keeps its widgets alive & painted until it is gone.
 *
 * Because SNew is a macro, name the specialization with an alias before constructing it:
 *
 *     using SMyPanelArea = SSlidingPanelArea<SMyHeader, SMyContent>;
 *     TSharedRef<SMyPanelArea> Area = SNew(SMyPanelArea);
 *     Area->GetPanels().AddPanel(SNew(SMyHeader), SNew(SMyContent));
 *
 * Indices are only valid for the duration of a call. Anything that needs to act on its own panel later (for example
 * a button inside a header toggling full width) should pass itself to the widget overloads, e.g.
 * Area->TogglePanelFull(SharedThis(this)), which resolve the panel at that time via FindPanelContaining().
 */
template<typename HeaderType = SWidget, typename ContentType = SWidget>
class SSlidingPanelArea : public SSlidingPanelAreaBase
{
public:
	using FPanelChildren = TSlidingPanelChildren<HeaderType, ContentType>;

	SLATE_BEGIN_ARGS(SSlidingPanelArea)
		: _HeaderWidth(40.0f)
		, _SinglePanelShowsHeader(false)
		, _PreferredPanelWidth(800.0f)
		, _MinPanelWidth(400.0f)
		, _ResizeZoneWidth(8.0f)
		, _Style(&FSlidingPanelAreaStyle::GetDefault())
	{}
		SLATE_ARGUMENT(float, HeaderWidth)

		/** Whether the header is shown when the area holds a single panel. */
		SLATE_ARGUMENT(bool, SinglePanelShowsHeader)

		SLATE_ATTRIBUTE(float, PreferredPanelWidth)
		SLATE_ATTRIBUTE(float, MinPanelWidth)
		SLATE_ARGUMENT(float, ResizeZoneWidth)
		SLATE_STYLE_ARGUMENT(FSlidingPanelAreaStyle, Style)

		/** Called with the panel's index whenever a different panel is revealed. */
		SLATE_EVENT(FOnSlidingPanelRevealed, OnRevealedPanelChanged)

		/** Called with the panel's index when the user picks it, as opposed to it merely being revealed. */
		SLATE_EVENT(FOnSlidingPanelActivated, OnPanelActivated)
	SLATE_END_ARGS()

	SSlidingPanelArea()
		: Panels(this)
	{
	}

	void Construct(const FArguments& InArgs)
	{
		FSlidingPanelAreaSettings AreaSettings;
		AreaSettings.HeaderWidth = InArgs._HeaderWidth;
		AreaSettings.bSinglePanelShowsHeader = InArgs._SinglePanelShowsHeader;
		AreaSettings.PreferredPanelWidth = InArgs._PreferredPanelWidth;
		AreaSettings.MinPanelWidth = InArgs._MinPanelWidth;
		AreaSettings.ResizeZoneWidth = InArgs._ResizeZoneWidth;
		AreaSettings.Style = InArgs._Style;
		AreaSettings.OnRevealedPanelChanged = InArgs._OnRevealedPanelChanged;
		AreaSettings.OnPanelActivated = InArgs._OnPanelActivated;
		ConstructBase(AreaSettings);
	}

	FPanelChildren& GetPanels()
	{
		return Panels;
	}

	const FPanelChildren& GetPanels() const
	{
		return Panels;
	}

	virtual FChildren* GetChildren() override
	{
		return &Panels;
	}

	virtual int32 FindPanelContaining(const TSharedRef<SWidget>& Widget) const override
	{
		return Panels.FindPanelContaining(Widget);
	}

protected:
	virtual int32 GetNumPanels() const override
	{
		return Panels.NumPanels();
	}

	virtual int32 GetNumEntries() const override
	{
		return Panels.NumEntries();
	}

	virtual bool IsEntryLeaving(int32 EntryIndex) const override
	{
		return Panels.IsEntryLeaving(EntryIndex);
	}

	virtual int32 GetEntryIndex(int32 PanelIndex) const override
	{
		return Panels.GetEntryIndex(PanelIndex);
	}

	virtual int32 GetPanelIndex(int32 EntryIndex) const override
	{
		return Panels.GetPanelIndex(EntryIndex);
	}

	virtual uint32 GetPanelsVersion() const override
	{
		return Panels.GetLayoutVersion();
	}

	virtual uint32 GetPanelListVersion() const override
	{
		return Panels.GetPanelListVersion();
	}

	virtual TSharedRef<SWidget> GetEntryHeader(int32 EntryIndex) const override
	{
		return Panels.GetEntry(EntryIndex).Header;
	}

	virtual TSharedRef<SWidget> GetEntryContent(int32 EntryIndex) const override
	{
		return Panels.GetEntry(EntryIndex).Content;
	}

	virtual uint32 GetEntryId(int32 EntryIndex) const override
	{
		return Panels.GetEntry(EntryIndex).Id;
	}

	virtual const FSlidingPanelState& GetEntryState(int32 EntryIndex) const override
	{
		return Panels.GetEntry(EntryIndex).State;
	}

	virtual FSlidingPanelState& GetMutableEntryState(int32 EntryIndex) override
	{
		return Panels.GetMutableEntryState(EntryIndex);
	}

	virtual void DiscardLeavingEntry(int32 EntryIndex) override
	{
		Panels.DiscardLeavingEntry(EntryIndex);
	}

	FPanelChildren Panels;
};

} // namespace UE::Editor::DataStorage::NavigationContext

#undef UE_API
