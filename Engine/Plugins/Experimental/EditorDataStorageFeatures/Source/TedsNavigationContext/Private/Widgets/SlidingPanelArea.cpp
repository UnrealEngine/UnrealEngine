// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SlidingPanelArea.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/CursorReply.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Clipping.h"
#include "Rendering/DrawElements.h"

namespace UE::Editor::DataStorage::NavigationContext
{

namespace SlidingPanelAreaPrivate
{
	constexpr float WheelScrollDistance = 100.0f;
	constexpr float ScrollSpringConstant = 16.0f;
	constexpr float ScrollSettleTolerance = 0.01f;
	/** Matches scrolling so panels sliding in or out move in step with the scroll that reveals them. */
	constexpr float LayoutSpringConstant = ScrollSpringConstant;
	constexpr float WidthSettleTolerance = 0.01f;
	/** Presence is a fraction of a panel's width, so it needs a finer tolerance than positions do. */
	constexpr float PresenceSettleTolerance = 0.001f;
	/**
	 * The area only ticks while it is painted. After a gap this long, such as while its tab was in the background, the
	 * layout jumps to where it should be rather than replaying changes nobody saw.
	 */
	constexpr double MaxAnimatedTickGap = 0.5;
	/** Slack when deciding whether a header sits exactly against its left neighbor, to absorb float rounding. */
	constexpr float AlignmentTolerance = 0.5f;

	// Children can raise their layer ids under global invalidation without the area repainting, so each panel
	// reserves extra layers above its children (the same workaround SOverlay uses).
	constexpr int32 PanelLayerPadding = 10;
	constexpr int32 MaxPanelLayerPadding = 100;

	float CriticallyDampedSpringInterpolation(float Current, float Target, float DeltaTime, float& InOutVelocity, float SpringConstant)
	{
		const float DenominatorSquareRoot = 1.0f + SpringConstant * DeltaTime;
		const float NewVelocity = (InOutVelocity - (SpringConstant * SpringConstant) * DeltaTime * (Current - Target)) / (DenominatorSquareRoot * DenominatorSquareRoot);
		const float Result = Current + (InOutVelocity + NewVelocity) * 0.5f * DeltaTime;
		InOutVelocity = NewVelocity;
		return Result;
	}

	/**
	 * Draws a vertical bar along an edge, in area space, with caps along the top and bottom that extend over the panel
	 * being resized: to the left of the edge when bExtendsLeft, otherwise to the right.
	 */
	void PaintResizeHighlight(const FGeometry& AreaGeometry, float EdgeX, bool bExtendsLeft, float Thickness, float CapLength, const FSlateBrush& Brush, const FLinearColor& Color, FSlateWindowElementList& OutDrawElements, int32 LayerId)
	{
		const float Height = AreaGeometry.GetLocalSize().Y;

		const float BarX = bExtendsLeft ? EdgeX - Thickness : EdgeX;
		const float CapX = bExtendsLeft ? EdgeX - CapLength : EdgeX;

		auto MakeBox = [&](const FVector2f& BoxSize, const FVector2f& BoxOffset)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				AreaGeometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(BoxOffset)),
				&Brush,
				ESlateDrawEffect::None,
				Color);
		};

		MakeBox(FVector2f(Thickness, Height), FVector2f(BarX, 0.0f));
		MakeBox(FVector2f(CapLength, Thickness), FVector2f(CapX, 0.0f));
		MakeBox(FVector2f(CapLength, Thickness), FVector2f(CapX, Height - Thickness));
	}
} // namespace SlidingPanelAreaPrivate

bool SSlidingPanelAreaBase::FSpringValue::Step(float Target, float DeltaTime, float SpringConstant, float Tolerance)
{
	if (FMath::IsNearlyEqual(Value, Target, Tolerance) && FMath::IsNearlyZero(Velocity, Tolerance))
	{
		Snap(Target);
		return true;
	}

	Value = SlidingPanelAreaPrivate::CriticallyDampedSpringInterpolation(Value, Target, DeltaTime, Velocity, SpringConstant);
	return false;
}

SSlidingPanelAreaBase::SSlidingPanelAreaBase()
{
	SetCanTick(true);
	bCanSupportFocus = false;
}

SSlidingPanelAreaBase::~SSlidingPanelAreaBase() = default;

void SSlidingPanelAreaBase::ConstructBase(const FSlidingPanelAreaSettings& InSettings)
{
	Settings = InSettings;
	// The panel widths can change at any time, so they are clamped as they are read. @see GetMinPanelWidth
	Settings.HeaderWidth = FMath::Max(Settings.HeaderWidth, 0.0f);
	Settings.ResizeZoneWidth = FMath::Max(Settings.ResizeZoneWidth, 0.0f);
	if (!Settings.Style)
	{
		Settings.Style = &FSlidingPanelAreaStyle::GetDefault();
	}
}

bool SSlidingPanelAreaBase::AreMotionsInitialized() const
{
	return LastMotionUpdateTime.IsSet();
}

bool SSlidingPanelAreaBase::AreHeadersShown() const
{
	return GetHeaderWidth() > 0.0f;
}

float SSlidingPanelAreaBase::GetHeaderWidth() const
{
	return AreMotionsInitialized() ? ShownHeaderWidth.Value : GetTargetHeaderWidth();
}

float SSlidingPanelAreaBase::GetTargetHeaderWidth() const
{
	const int32 NumPanels = GetNumPanels();
	if (NumPanels == 0)
	{
		// Leave the headers of the last panels as they are while those panels slide out.
		return ShownHeaderWidth.Value;
	}

	return Settings.bSinglePanelShowsHeader || NumPanels != 1 ? Settings.HeaderWidth : 0.0f;
}

float SSlidingPanelAreaBase::GetShadowWidth(const FPanelPlacement& BeneathPlacement) const
{
	// Grows with how much of the panel beneath is covered, so the shadow doesn't jump as a panel starts sliding over.
	const float AlignedWidth = FMath::Max(Settings.Style->AlignedShadowWidth, 0.0f);
	const float CoveringWidth = FMath::Max(Settings.Style->CoveringShadowWidth, AlignedWidth);
	const float CoveredWidth = FMath::Max(BeneathPlacement.Width - BeneathPlacement.VisibleWidth, 0.0f);
	return FMath::Min(AlignedWidth + CoveredWidth, CoveringWidth);
}

void SSlidingPanelAreaBase::RevealPanel(int32 PanelIndex)
{
	if (PanelIndex < 0 || PanelIndex >= GetNumPanels())
	{
		return;
	}

	const int32 EntryIndex = GetEntryIndex(PanelIndex);
	const uint32 PanelId = GetEntryId(EntryIndex);
	const bool bIsNewPanel = !RevealedPanelId.IsSet() || RevealedPanelId.GetValue() != PanelId;
	RevealedPanelId = PanelId;

	// Worked out on the next tick, once the area's width is known. Only the last reveal before then counts.
	bIsRevealPending = true;

	if (bIsNewPanel)
	{
		Settings.OnRevealedPanelChanged.ExecuteIfBound(PanelIndex);
	}
}

void SSlidingPanelAreaBase::RevealPanel(const TSharedRef<SWidget>& WidgetInPanel)
{
	RevealPanel(FindPanelContaining(WidgetInPanel));
}

void SSlidingPanelAreaBase::SkipNextAnimation()
{
	bIsSnapPending = true;
	Invalidate(EInvalidateWidgetReason::Layout);
}

int32 SSlidingPanelAreaBase::GetRevealedPanelIndex() const
{
	return RevealedPanelId.IsSet() ? EntryToPanelIndex(FindEntryIndexById(RevealedPanelId.GetValue())) : INDEX_NONE;
}

bool SSlidingPanelAreaBase::IsPanelFull(int32 PanelIndex) const
{
	return PanelIndex >= 0 && PanelIndex < GetNumPanels() && GetEntryState(GetEntryIndex(PanelIndex)).bFull;
}

bool SSlidingPanelAreaBase::IsPanelFull(const TSharedRef<SWidget>& WidgetInPanel) const
{
	return IsPanelFull(FindPanelContaining(WidgetInPanel));
}

void SSlidingPanelAreaBase::SetPanelFull(int32 PanelIndex, bool bInIsFull)
{
	if (PanelIndex < 0 || PanelIndex >= GetNumPanels())
	{
		return;
	}

	const int32 EntryIndex = GetEntryIndex(PanelIndex);
	if (GetEntryState(EntryIndex).bFull != bInIsFull)
	{
		GetMutableEntryState(EntryIndex).bFull = bInIsFull;

		// Unlike a resize, which follows the cursor, this is a sudden jump in width, so ease into it.
		bAreWidthsEasing = AreMotionsInitialized();
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	// The panel's width just changed, so bring it back fully into view.
	RevealPanel(PanelIndex);
}

void SSlidingPanelAreaBase::SetPanelFull(const TSharedRef<SWidget>& WidgetInPanel, bool bInIsFull)
{
	SetPanelFull(FindPanelContaining(WidgetInPanel), bInIsFull);
}

void SSlidingPanelAreaBase::TogglePanelFull(int32 PanelIndex)
{
	SetPanelFull(PanelIndex, !IsPanelFull(PanelIndex));
}

void SSlidingPanelAreaBase::TogglePanelFull(const TSharedRef<SWidget>& WidgetInPanel)
{
	TogglePanelFull(FindPanelContaining(WidgetInPanel));
}

void SSlidingPanelAreaBase::SetPanelWidthOverride(int32 PanelIndex, TOptional<float> InWidth)
{
	if (PanelIndex < 0 || PanelIndex >= GetNumPanels())
	{
		return;
	}

	if (InWidth.IsSet())
	{
		InWidth = FMath::Max(InWidth.GetValue(), GetMinPanelWidth());
	}

	GetMutableEntryState(GetEntryIndex(PanelIndex)).WidthOverride = InWidth;
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SSlidingPanelAreaBase::SetPanelWidthOverride(const TSharedRef<SWidget>& WidgetInPanel, TOptional<float> InWidth)
{
	SetPanelWidthOverride(FindPanelContaining(WidgetInPanel), InWidth);
}

float SSlidingPanelAreaBase::GetScrollPosition() const
{
	return Scroll.Value;
}

void SSlidingPanelAreaBase::SetScrollPosition(float InScrollPosition)
{
	Scroll.Snap(FMath::Clamp(InScrollPosition, 0.0f, GetMaxScrollPosition()));
	TargetScrollPosition = Scroll.Value;

	// An explicit position overrides any reveal that hasn't been worked out yet.
	bIsRevealPending = false;
	Invalidate(EInvalidateWidgetReason::Layout);
}

const SSlidingPanelAreaBase::FPanelSizing& SSlidingPanelAreaBase::GetTargetSizing(float AreaWidth) const
{
	const uint32 PanelsVersion = GetPanelsVersion();
	const float MinPanelWidth = GetMinPanelWidth();
	const float PreferredPanelWidth = GetPreferredPanelWidth();
	if (!LayoutCache.bIsTargetSizingValid
		|| LayoutCache.TargetSizingAreaWidth != AreaWidth
		|| LayoutCache.TargetSizingMinPanelWidth != MinPanelWidth
		|| LayoutCache.TargetSizingPreferredPanelWidth != PreferredPanelWidth
		|| LayoutCache.TargetSizingPanelsVersion != PanelsVersion)
	{
		ComputeTargetSizing(AreaWidth, LayoutCache.TargetSizing);
		LayoutCache.TargetSizingAreaWidth = AreaWidth;
		LayoutCache.TargetSizingMinPanelWidth = MinPanelWidth;
		LayoutCache.TargetSizingPreferredPanelWidth = PreferredPanelWidth;
		LayoutCache.TargetSizingPanelsVersion = PanelsVersion;
		LayoutCache.bIsTargetSizingValid = true;
	}
	return LayoutCache.TargetSizing;
}

float SSlidingPanelAreaBase::GetMinPanelWidth() const
{
	return FMath::Max(Settings.MinPanelWidth.Get(), Settings.HeaderWidth);
}

float SSlidingPanelAreaBase::GetPreferredPanelWidth() const
{
	return FMath::Max(Settings.PreferredPanelWidth.Get(), GetMinPanelWidth());
}

const SSlidingPanelAreaBase::FPanelSizing& SSlidingPanelAreaBase::GetPanelSizing(float AreaWidth) const
{
	const uint32 PanelsVersion = GetPanelsVersion();
	if (!LayoutCache.bIsSizingValid
		|| LayoutCache.SizingAreaWidth != AreaWidth
		|| LayoutCache.SizingPanelsVersion != PanelsVersion
		|| LayoutCache.SizingMotionVersion != MotionVersion)
	{
		ComputePanelSizing(GetTargetSizing(AreaWidth), LayoutCache.Sizing);
		LayoutCache.SizingAreaWidth = AreaWidth;
		LayoutCache.SizingPanelsVersion = PanelsVersion;
		LayoutCache.SizingMotionVersion = MotionVersion;
		LayoutCache.bIsSizingValid = true;
		LayoutCache.bArePlacementsValid = false;
	}
	return LayoutCache.Sizing;
}

TConstArrayView<SSlidingPanelAreaBase::FPanelPlacement> SSlidingPanelAreaBase::GetPanelPlacements(float AreaWidth) const
{
	const FPanelSizing& Sizing = GetPanelSizing(AreaWidth);
	if (!LayoutCache.bArePlacementsValid || LayoutCache.PlacementsScrollPosition != Scroll.Value)
	{
		ComputePanelPlacements(AreaWidth, Sizing, LayoutCache.Placements);
		LayoutCache.PlacementsScrollPosition = Scroll.Value;
		LayoutCache.bArePlacementsValid = true;
	}
	return LayoutCache.Placements;
}

void SSlidingPanelAreaBase::ComputeTargetSizing(float AreaWidth, FPanelSizing& OutSizing) const
{
	const int32 NumEntries = GetNumEntries();
	const int32 NumPanels = GetNumPanels();

	// Leaving entries are gone once everything settles, so they take up no space.
	TArray<float>& OutWidths = OutSizing.Widths;
	OutWidths.Init(0.0f, NumEntries);
	OutSizing.Offsets.Reset(NumEntries);
	OutSizing.HeaderOffsets.Reset(NumEntries + 1);
	OutSizing.TotalWidth = 0.0f;

	const float HeaderWidth = GetTargetHeaderWidth();

	if (NumPanels > 0)
	{
		const float HeaderOverhead = HeaderWidth * static_cast<float>(NumPanels);

		// A full panel covers everything except the headers of the other panels.
		const float FullWidth = FMath::Max(HeaderWidth, AreaWidth - HeaderOverhead + HeaderWidth);
		const float DefaultWidth = FMath::Max(HeaderWidth, FMath::Min(GetPreferredPanelWidth(), AreaWidth - HeaderOverhead));
		// Overrides are clamped when set, but the minimum may have grown since.
		const float MinPanelWidth = GetMinPanelWidth();

		float TotalWidth = 0.0f;
		int32 NumOverriddenPanels = 0;
		for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
		{
			if (IsEntryLeaving(EntryIndex))
			{
				continue;
			}

			const FSlidingPanelState& State = GetEntryState(EntryIndex);
			if (State.WidthOverride.IsSet())
			{
				++NumOverriddenPanels;
			}

			const float Width = State.bFull
				? FullWidth
				: FMath::Min(State.WidthOverride.IsSet() ? FMath::Max(State.WidthOverride.GetValue(), MinPanelWidth) : DefaultWidth, FullWidth);

			OutWidths[EntryIndex] = Width;
			TotalWidth += Width;
		}

		if (TotalWidth < AreaWidth)
		{
			// Leftover space goes to the panels the user hasn't sized, or to every panel if all of them were sized.
			const bool bExpandAllPanels = NumOverriddenPanels == NumPanels;
			const int32 NumExpandingPanels = bExpandAllPanels ? NumPanels : NumPanels - NumOverriddenPanels;
			const float ExtraWidth = (AreaWidth - TotalWidth) / static_cast<float>(NumExpandingPanels);

			for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
			{
				if (!IsEntryLeaving(EntryIndex) && (bExpandAllPanels || !GetEntryState(EntryIndex).WidthOverride.IsSet()))
				{
					OutWidths[EntryIndex] += ExtraWidth;
				}
			}
		}
	}

	float HeaderOffset = 0.0f;
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		OutSizing.Offsets.Add(OutSizing.TotalWidth);
		OutSizing.HeaderOffsets.Add(HeaderOffset);
		OutSizing.TotalWidth += OutWidths[EntryIndex];
		HeaderOffset += IsEntryLeaving(EntryIndex) ? 0.0f : HeaderWidth;
	}
	OutSizing.HeaderOffsets.Add(HeaderOffset);
}

void SSlidingPanelAreaBase::ComputePanelSizing(const FPanelSizing& TargetSizing, FPanelSizing& OutSizing) const
{
	const int32 NumEntries = GetNumEntries();
	OutSizing.Widths.Reset(NumEntries);
	OutSizing.Offsets.Reset(NumEntries);
	OutSizing.HeaderOffsets.Reset(NumEntries + 1);
	OutSizing.TotalWidth = 0.0f;

	const float HeaderWidth = GetHeaderWidth();
	float HeaderOffset = 0.0f;
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		float Width = TargetSizing.Widths[EntryIndex];
		// Presence modulates how much of the strip an entry consumes.
		// Presence going to/from 0 is the same as scrolling out/in of view.
		float Presence = 0.0f;
		if (const FPanelMotion* Motion = Motions.Find(GetEntryId(EntryIndex)))
		{
			Width = Motion->Width.Value;
			Presence = Motion->Presence.Value;
		}
		else if (!AreMotionsInitialized() && !IsEntryLeaving(EntryIndex))
		{
			Presence = 1.0f;
		}

		OutSizing.Widths.Add(Width);
		OutSizing.Offsets.Add(OutSizing.TotalWidth);
		OutSizing.HeaderOffsets.Add(HeaderOffset);
		OutSizing.TotalWidth += Width * Presence;
		HeaderOffset += HeaderWidth * Presence;
	}
	OutSizing.HeaderOffsets.Add(HeaderOffset);
}

void SSlidingPanelAreaBase::ComputePanelPlacements(float AreaWidth, const FPanelSizing& Sizing, TArray<FPanelPlacement>& OutPlacements) const
{
	const int32 NumEntries = Sizing.Widths.Num();
	OutPlacements.Reset(NumEntries);

	const float TotalHeaderWidth = Sizing.HeaderOffsets.Last();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		// Entries can't slide past the headers of their neighbors, so scrolled-out entries stack on the edges.
		const float MinLeft = Sizing.HeaderOffsets[EntryIndex];
		const float MaxLeft = FMath::Max(MinLeft, AreaWidth - (TotalHeaderWidth - MinLeft));

		FPanelPlacement& Placement = OutPlacements.AddDefaulted_GetRef();
		Placement.Left = FMath::Clamp(Sizing.Offsets[EntryIndex] - Scroll.Value, MinLeft, MaxLeft);
		Placement.Width = Sizing.Widths[EntryIndex];
		Placement.VisibleWidth = Placement.Width;
		Placement.bIsLeaving = IsEntryLeaving(EntryIndex);
	}

	for (int32 EntryIndex = 0; EntryIndex + 1 < NumEntries; ++EntryIndex)
	{
		FPanelPlacement& Placement = OutPlacements[EntryIndex];
		const float CoveredFrom = OutPlacements[EntryIndex + 1].Left - Placement.Left;
		// Clip the content just to what is visible. Prevents paint & input bleed-through.
		Placement.VisibleWidth = FMath::Clamp(CoveredFrom, 0.0f, Placement.Width);
	}
}

void SSlidingPanelAreaBase::MakePanelChildGeometries(const FGeometry& AreaGeometry, const FPanelPlacement& Placement, FGeometry& OutHeaderGeometry, FGeometry& OutContentGeometry) const
{
	const float Height = AreaGeometry.GetLocalSize().Y;

	const float FullHeaderWidth = FMath::Min(Settings.HeaderWidth, Placement.Width);
	const float HeaderWidth = FMath::Min(GetHeaderWidth(), FullHeaderWidth);
	const float ContentWidth = Placement.Width - HeaderWidth;

	OutHeaderGeometry = AreaGeometry.MakeChild(FVector2f(FullHeaderWidth, Height), FSlateLayoutTransform(FVector2f(Placement.Left + HeaderWidth - FullHeaderWidth, 0.0f)));
	OutContentGeometry = AreaGeometry.MakeChild(FVector2f(ContentWidth, Height), FSlateLayoutTransform(FVector2f(Placement.Left + HeaderWidth, 0.0f)));
}

void SSlidingPanelAreaBase::UpdateMotions(float AreaWidth, double CurrentTime, float DeltaTime)
{
	using namespace SlidingPanelAreaPrivate;

	// A struggling editor would only show a few choppy steps of each animation, so the layout jumps there instead.
	const bool bIsRunningSmoothly = FSlateApplication::IsInitialized() && FSlateApplication::Get().IsRunningAtTargetFrameRate();
	const bool bSnap = bIsSnapPending || !LastMotionUpdateTime.IsSet() || !bIsRunningSmoothly || CurrentTime - LastMotionUpdateTime.GetValue() > MaxAnimatedTickGap;
	bIsSnapPending = false;
	bool bHasChanged = bSnap;
	bool bIsSettled = true;

	const uint32 PanelListVersion = GetPanelListVersion();
	if (PanelListVersion != LastPanelListVersion)
	{
		// Panels came, went or moved, so the others ease to their new widths. Apart from toggling full width, any other
		// width change, like a resize, is followed directly.
		bAreWidthsEasing = !bSnap;
		LastPanelListVersion = PanelListVersion;
	}

	// A new minimum or preferred width is a sudden jump for every panel it applies to, so ease into it.
	const float MinPanelWidth = GetMinPanelWidth();
	const float PreferredPanelWidth = GetPreferredPanelWidth();
	if ((LastMinPanelWidth.IsSet() && LastMinPanelWidth.GetValue() != MinPanelWidth)
		|| (LastPreferredPanelWidth.IsSet() && LastPreferredPanelWidth.GetValue() != PreferredPanelWidth))
	{
		bAreWidthsEasing = !bSnap;
	}
	LastMinPanelWidth = MinPanelWidth;
	LastPreferredPanelWidth = PreferredPanelWidth;

	auto Step = [DeltaTime, bSnap, &bHasChanged, &bIsSettled](FSpringValue& Spring, float Target, float Tolerance, bool bAnimate)
	{
		const float PreviousValue = Spring.Value;
		if (bSnap || !bAnimate)
		{
			Spring.Snap(Target);
		}
		else
		{
			bIsSettled &= Spring.Step(Target, DeltaTime, LayoutSpringConstant, Tolerance);
		}
		bHasChanged |= Spring.Value != PreviousValue;
	};

	Step(ShownHeaderWidth, GetTargetHeaderWidth(), WidthSettleTolerance, true);

	// Nothing below queries the layout, so the target sizing stays valid throughout.
	const FPanelSizing& TargetSizing = GetTargetSizing(AreaWidth);

	TArray<uint32, TInlineAllocator<4>> FinishedIds;
	for (int32 EntryIndex = 0; EntryIndex < GetNumEntries(); ++EntryIndex)
	{
		const uint32 PanelId = GetEntryId(EntryIndex);
		const bool bIsLeaving = IsEntryLeaving(EntryIndex);

		FPanelMotion* Motion = Motions.Find(PanelId);
		if (!Motion)
		{
			if (bIsLeaving)
			{
				// Removed before it was ever shown, so there is nothing to slide out.
				FinishedIds.Add(PanelId);
				continue;
			}

			// New panels start outside the strip at their final width.
			Motion = &Motions.Add(PanelId, FPanelMotion{ .Width = { .Value = TargetSizing.Widths[EntryIndex] } });
			bHasChanged = true;
		}

		// Leaving entries keep their width as they slide out.
		const float TargetWidth = bIsLeaving ? Motion->Width.Value : TargetSizing.Widths[EntryIndex];
		Step(Motion->Width, TargetWidth, WidthSettleTolerance, bAreWidthsEasing);
		Step(Motion->Presence, bIsLeaving ? 0.0f : 1.0f, PresenceSettleTolerance, true);

		if (bIsLeaving && Motion->Presence.Value == 0.0f)
		{
			FinishedIds.Add(PanelId);
		}
	}

	for (const uint32 PanelId : FinishedIds)
	{
		const int32 EntryIndex = FindEntryIndexById(PanelId);
		if (EntryIndex != INDEX_NONE)
		{
			DiscardLeavingEntry(EntryIndex);
		}
		bHasChanged = true;
	}

	// Every remaining entry has a motion, so any extras belong to entries that were discarded.
	if (Motions.Num() > GetNumEntries())
	{
		for (auto It = Motions.CreateIterator(); It; ++It)
		{
			if (FindEntryIndexById(It.Key()) == INDEX_NONE)
			{
				It.RemoveCurrent();
			}
		}
	}

	if (bIsSettled)
	{
		bAreWidthsEasing = false;
	}

	LastMotionUpdateTime = CurrentTime;

	if (bHasChanged)
	{
		++MotionVersion;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

float SSlidingPanelAreaBase::GetMaxScrollPosition() const
{
	return FMath::Max(0.0f, GetTargetSizing(CachedAreaWidth).TotalWidth - CachedAreaWidth);
}

void SSlidingPanelAreaBase::UpdateRevealTarget(int32 EntryIndex)
{
	// Aims for where the panel ends up once everything settles, so the scroll doesn't chase panels as they animate.
	const FPanelSizing& Sizing = GetTargetSizing(CachedAreaWidth);
	const int32 PanelIndex = EntryToPanelIndex(EntryIndex);
	if (!Sizing.Widths.IsValidIndex(EntryIndex) || PanelIndex == INDEX_NONE)
	{
		return;
	}

	const float TotalHeaderWidth = Sizing.HeaderOffsets.Last();
	const float PanelOffset = Sizing.Offsets[EntryIndex];
	const float PanelWidth = Sizing.Widths[EntryIndex];
	const float MinLeft = Sizing.HeaderOffsets[EntryIndex];
	const float MaxRight = CachedAreaWidth - (TotalHeaderWidth - Sizing.HeaderOffsets[EntryIndex + 1]);
	const float MaxScrollPosition = FMath::Max(0.0f, Sizing.TotalWidth - CachedAreaWidth);
	const float TargetLeft = PanelOffset - TargetScrollPosition;

	if (PanelIndex == 0)
	{
		TargetScrollPosition = 0.0f;
	}
	else if (PanelIndex == GetNumPanels() - 1)
	{
		TargetScrollPosition = MaxScrollPosition;
	}
	else if (TargetLeft + PanelWidth > MaxRight)
	{
		TargetScrollPosition = PanelOffset + PanelWidth - MaxRight;
	}
	else if (TargetLeft < MinLeft)
	{
		TargetScrollPosition = PanelOffset - MinLeft;
	}

	TargetScrollPosition = FMath::Clamp(TargetScrollPosition, 0.0f, MaxScrollPosition);

	// While nothing has been shown yet, animating would visibly slide the area in from its initial position.
	if (!AreMotionsInitialized() || bIsSnapPending)
	{
		Scroll.Snap(TargetScrollPosition);
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

int32 SSlidingPanelAreaBase::EntryToPanelIndex(int32 EntryIndex) const
{
	return EntryIndex == INDEX_NONE ? INDEX_NONE : GetPanelIndex(EntryIndex);
}

int32 SSlidingPanelAreaBase::FindEntryIndexById(uint32 PanelId) const
{
	const int32 NumEntries = GetNumEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		if (GetEntryId(EntryIndex) == PanelId)
		{
			return EntryIndex;
		}
	}
	return INDEX_NONE;
}

int32 SSlidingPanelAreaBase::FindEntryAt(TConstArrayView<FPanelPlacement> Placements, float LocalX)
{
	// Later entries draw over earlier ones, so search from the top down.
	for (int32 EntryIndex = Placements.Num() - 1; EntryIndex >= 0; --EntryIndex)
	{
		const FPanelPlacement& Placement = Placements[EntryIndex];
		if (LocalX >= Placement.Left && LocalX < Placement.Left + Placement.Width)
		{
			// A leaving entry still covers whatever is beneath it.
			return Placement.bIsLeaving ? INDEX_NONE : EntryIndex;
		}
	}
	return INDEX_NONE;
}

SSlidingPanelAreaBase::FResizeZoneHit SSlidingPanelAreaBase::FindResizeZoneAt(TConstArrayView<FPanelPlacement> Placements, float LocalX) const
{
	FResizeZoneHit Hit;

	// The first panel's left edge is pinned to the start of the area, so only later panels have a zone.
	const int32 OwnerIndex = FindEntryAt(Placements, LocalX);
	if (EntryToPanelIndex(OwnerIndex) < 1)
	{
		return Hit;
	}

	const FPanelPlacement& Owner = Placements[OwnerIndex];
	const float ZoneWidth = FMath::Min3(Settings.ResizeZoneWidth, GetHeaderWidth(), Owner.VisibleWidth);
	const float ZoneX = LocalX - Owner.Left;
	if (ZoneX < 0.0f || ZoneX >= ZoneWidth)
	{
		return Hit;
	}

	// A header edge either covers its left neighbor or sits exactly against it. Only in the second case is the
	// neighbor's edge reachable, so only then does the outer half of the zone resize the neighbor. A neighbor that is
	// sliding out can't be resized at all.
	const FPanelPlacement& Sibling = Placements[OwnerIndex - 1];
	const bool bCoversSibling = Sibling.VisibleWidth < Sibling.Width - SlidingPanelAreaPrivate::AlignmentTolerance;
	const bool bCanResizeSibling = !Sibling.bIsLeaving && !bCoversSibling;

	Hit.OwnerIndex = OwnerIndex;
	Hit.Target = bCanResizeSibling && ZoneX < ZoneWidth * 0.5f ? EResizeTarget::Sibling : EResizeTarget::Owner;
	return Hit;
}

SSlidingPanelAreaBase::FResizeZoneHit SSlidingPanelAreaBase::GetHighlightedZone() const
{
	if (!ActiveDrag.IsSet())
	{
		return HoveredZone;
	}

	FResizeZoneHit DragZone;
	const int32 ResizedIndex = FindEntryIndexById(ActiveDrag->PanelId);
	if (ResizedIndex != INDEX_NONE)
	{
		DragZone.OwnerIndex = ActiveDrag->Target == EResizeTarget::Sibling ? ResizedIndex + 1 : ResizedIndex;
		DragZone.Target = ActiveDrag->Target;
	}
	return DragZone;
}

void SSlidingPanelAreaBase::SetHoveredZone(const FResizeZoneHit& InZone)
{
	if (HoveredZone != InZone)
	{
		HoveredZone = InZone;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void SSlidingPanelAreaBase::PaintResizeHighlight(const FGeometry& AllottedGeometry, TConstArrayView<FPanelPlacement> Placements, const FWidgetStyle& InWidgetStyle, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	const FResizeZoneHit Zone = GetHighlightedZone();
	if (!Zone.IsValid() || Zone.OwnerIndex < 1 || !Placements.IsValidIndex(Zone.OwnerIndex))
	{
		return;
	}

	// The caps extend over whichever panel will be resized, so the user can tell the two halves of the zone apart.
	const bool bExtendsLeft = Zone.Target == EResizeTarget::Sibling;
	const FSlidingPanelAreaStyle& Style = *Settings.Style;
	const float Thickness = FMath::Max(Style.ResizeHighlightThickness, 0.0f);
	const float CapLength = FMath::Clamp(Style.ResizeHighlightCapLength, 0.0f, Placements[Zone.GetResizedEntryIndex()].VisibleWidth);
	const FLinearColor Color = InWidgetStyle.GetColorAndOpacityTint() * Style.ResizeHighlightBrush.GetTint(InWidgetStyle);
	SlidingPanelAreaPrivate::PaintResizeHighlight(AllottedGeometry, Placements[Zone.OwnerIndex].Left, bExtendsLeft, Thickness, CapLength, Style.ResizeHighlightBrush, Color, OutDrawElements, LayerId);
}

void SSlidingPanelAreaBase::EndResizeDrag()
{
	if (ActiveDrag.IsSet())
	{
		ActiveDrag.Reset();
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void SSlidingPanelAreaBase::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	const TConstArrayView<FPanelPlacement> Placements = GetPanelPlacements(AllottedGeometry.GetLocalSize().X);
	const bool bAreHeadersShown = AreHeadersShown();

	for (int32 EntryIndex = 0; EntryIndex < Placements.Num(); ++EntryIndex)
	{
		const FPanelPlacement& Placement = Placements[EntryIndex];

		FGeometry HeaderGeometry;
		FGeometry ContentGeometry;
		MakePanelChildGeometries(AllottedGeometry, Placement, HeaderGeometry, ContentGeometry);

		// Leaving entries are still arranged, matching how they are painted, but are never hit.
		auto GetArrangedVisibility = [&Placement](const TSharedRef<SWidget>& Child)
		{
			const EVisibility Visibility = Child->GetVisibility();
			return Placement.bIsLeaving && Visibility.IsVisible() ? EVisibility::HitTestInvisible : Visibility;
		};

		if (bAreHeadersShown)
		{
			const TSharedRef<SWidget> Header = GetEntryHeader(EntryIndex);
			ArrangedChildren.AddWidget(GetArrangedVisibility(Header), FArrangedWidget(Header, HeaderGeometry));
		}

		const TSharedRef<SWidget> Content = GetEntryContent(EntryIndex);
		ArrangedChildren.AddWidget(GetArrangedVisibility(Content), FArrangedWidget(Content, ContentGeometry));
	}
}

FVector2D SSlidingPanelAreaBase::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const int32 NumPanels = GetNumPanels();

	// Always leave room for every header. Sized for the settled layout, so it doesn't change every frame of an animation.
	const float HeaderWidth = GetTargetHeaderWidth();
	const bool bAreHeadersShown = HeaderWidth > 0.0f;
	FVector2f AreaDesiredSize(HeaderWidth * static_cast<float>(NumPanels), 0.0f);

	const int32 NumEntries = GetNumEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		if (IsEntryLeaving(EntryIndex))
		{
			continue;
		}

		const TSharedRef<SWidget> Header = GetEntryHeader(EntryIndex);
		const TSharedRef<SWidget> Content = GetEntryContent(EntryIndex);

		const bool bIsHeaderSized = bAreHeadersShown && Header->GetVisibility() != EVisibility::Collapsed;
		const FVector2f HeaderSize = bIsHeaderSized ? FVector2f(Header->GetDesiredSize()) : FVector2f::ZeroVector;
		const FVector2f ContentSize = Content->GetVisibility() != EVisibility::Collapsed ? FVector2f(Content->GetDesiredSize()) : FVector2f::ZeroVector;

		AreaDesiredSize.X = FMath::Max(AreaDesiredSize.X, HeaderWidth + ContentSize.X);
		AreaDesiredSize.Y = FMath::Max3(AreaDesiredSize.Y, HeaderSize.Y, ContentSize.Y);
	}

	return FVector2D(AreaDesiredSize);
}

int32 SSlidingPanelAreaBase::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace SlidingPanelAreaPrivate;

	// Copied so that children can modify panels.
	const TArray<FPanelPlacement, TInlineAllocator<8>> Placements(GetPanelPlacements(AllottedGeometry.GetLocalSize().X));

	const FPaintArgs NewArgs = Args.WithNewParent(this);
	FPaintArgs LeavingArgs = NewArgs;
	LeavingArgs.SetInheritedHittestability(false);

	const FSlidingPanelAreaStyle& Style = *Settings.Style;
	const bool bChildrenEnabled = ShouldBeEnabled(bParentEnabled);
	const float Height = AllottedGeometry.GetLocalSize().Y;
	const bool bAreHeadersShown = AreHeadersShown();

	int32 MaxLayerId = LayerId;
	for (int32 EntryIndex = 0; EntryIndex < Placements.Num() && EntryIndex < GetNumEntries(); ++EntryIndex)
	{
		const FPanelPlacement& Placement = Placements[EntryIndex];
		if (Placement.VisibleWidth <= 0.0f)
		{
			// Fully covered by later entries.
			continue;
		}

		const FGeometry VisibleGeometry = AllottedGeometry.MakeChild(FVector2f(Placement.VisibleWidth, Height), FSlateLayoutTransform(FVector2f(Placement.Left, 0.0f)));
		const FSlateRect VisibleRect = VisibleGeometry.GetLayoutBoundingRect();
		const bool bIsPanelVisible = FSlateRect::DoRectanglesIntersect(MyCullingRect, VisibleRect);

		// The shadow falls outside the panel, so it can be visible even when the panel itself is culled.
		const float ShadowWidth = EntryIndex > 0 ? FMath::Min(GetShadowWidth(Placements[EntryIndex - 1]), Placement.Left) : 0.0f;
		const FGeometry ShadowGeometry = AllottedGeometry.MakeChild(FVector2f(ShadowWidth, Height), FSlateLayoutTransform(FVector2f(Placement.Left - ShadowWidth, 0.0f)));
		const bool bIsShadowVisible = ShadowWidth > 0.0f && FSlateRect::DoRectanglesIntersect(MyCullingRect, ShadowGeometry.GetLayoutBoundingRect());

		if (!bIsPanelVisible && !bIsShadowVisible)
		{
			continue;
		}

		// Each entry draws above the previous one so entries sliding over their neighbors cover them.
		if (EntryIndex > 0)
		{
			++MaxLayerId;
		}

		const int32 PanelLayerId = MaxLayerId;

		if (bIsShadowVisible)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				PanelLayerId,
				ShadowGeometry.ToPaintGeometry(),
				&Style.PanelShadowBrush,
				ESlateDrawEffect::None,
				InWidgetStyle.GetColorAndOpacityTint() * Style.PanelShadowBrush.GetTint(InWidgetStyle));
		}

		if (!bIsPanelVisible)
		{
			continue;
		}

		const FSlateRect PanelCullingRect = MyCullingRect.IntersectionWith(VisibleRect);

		// Fetched up front for the same reason the placements are copied: painting a child may modify the panels.
		const TSharedRef<SWidget> Header = GetEntryHeader(EntryIndex);
		const TSharedRef<SWidget> Content = GetEntryContent(EntryIndex);

		// Leaving entries are only painted, so nothing in them can be interacted with as they slide out.
		const FPaintArgs& ChildArgs = Placement.bIsLeaving ? LeavingArgs : NewArgs;

		// Children are still arranged at the full panel size; only what is drawn and hit-testable is limited.
		OutDrawElements.PushClip(FSlateClippingZone(VisibleGeometry));

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			PanelLayerId,
			VisibleGeometry.ToPaintGeometry(),
			&Style.PanelBrush,
			ESlateDrawEffect::None,
			InWidgetStyle.GetColorAndOpacityTint() * Style.PanelBrush.GetTint(InWidgetStyle));

		FGeometry HeaderGeometry;
		FGeometry ContentGeometry;
		MakePanelChildGeometries(AllottedGeometry, Placement, HeaderGeometry, ContentGeometry);

		int32 PanelMaxLayerId = PanelLayerId;
		auto PaintChild = [&](const TSharedRef<SWidget>& Child, const FGeometry& ChildGeometry)
		{
			if (Child->GetVisibility().IsVisible())
			{
				const int32 ChildMaxLayerId = Child->Paint(ChildArgs, ChildGeometry, PanelCullingRect, OutDrawElements, PanelLayerId + 1, InWidgetStyle, bChildrenEnabled);
				PanelMaxLayerId = FMath::Max(PanelMaxLayerId, ChildMaxLayerId);
			}
		};

		if (bAreHeadersShown)
		{
			PaintChild(Header, HeaderGeometry);
		}
		PaintChild(Content, ContentGeometry);

		OutDrawElements.PopClip();

		const int32 LayerPadding = FMath::Min(FMath::Max((PanelMaxLayerId - MaxLayerId) / PanelLayerPadding, 1) * PanelLayerPadding, MaxPanelLayerPadding);
		MaxLayerId = PanelMaxLayerId + LayerPadding;
	}

	// Drawn above every panel and outside their clips, since the highlight can extend over either side of an edge.
	++MaxLayerId;
	PaintResizeHighlight(AllottedGeometry, Placements, InWidgetStyle, OutDrawElements, MaxLayerId);

	return MaxLayerId;
}

void SSlidingPanelAreaBase::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	using namespace SlidingPanelAreaPrivate;

	CachedAreaWidth = AllottedGeometry.GetLocalSize().X;

	if (CachedAreaWidth > 0.0f)
	{
		// Before the motions update, so a reveal made before anything was shown still jumps straight to its panel.
		if (bIsRevealPending)
		{
			bIsRevealPending = false;

			const int32 RevealedPanelIndex = GetRevealedPanelIndex();
			if (RevealedPanelIndex != INDEX_NONE)
			{
				UpdateRevealTarget(GetEntryIndex(RevealedPanelIndex));
			}
		}

		UpdateMotions(CachedAreaWidth, InCurrentTime, InDeltaTime);
	}

	// Panels may have been removed or shrunk since the target was chosen.
	TargetScrollPosition = FMath::Clamp(TargetScrollPosition, 0.0f, GetMaxScrollPosition());

	const float PreviousScrollPosition = Scroll.Value;
	Scroll.Step(TargetScrollPosition, InDeltaTime, ScrollSpringConstant, ScrollSettleTolerance);

	// The strip shrinks as panels slide out of it. Keep it filling the area rather than scrolling past its end.
	const float MaxShownScrollPosition = FMath::Max(0.0f, GetPanelSizing(CachedAreaWidth).TotalWidth - CachedAreaWidth);
	if (Scroll.Value > MaxShownScrollPosition)
	{
		Scroll.Snap(MaxShownScrollPosition);
	}

	if (Scroll.Value != PreviousScrollPosition)
	{
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

FReply SSlidingPanelAreaBase::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Use shift as a "scroll horizontally" directive.
	if (!MouseEvent.IsShiftDown())
	{
		return FReply::Unhandled();
	}

	TargetScrollPosition = FMath::Clamp(
		TargetScrollPosition - MouseEvent.GetWheelDelta() * SlidingPanelAreaPrivate::WheelScrollDistance,
		0.0f,
		GetMaxScrollPosition());
	return FReply::Handled();
}

FReply SSlidingPanelAreaBase::OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent)
{
	if (GestureEvent.GetGestureType() != EGestureEvent::Scroll)
	{
		return FReply::Unhandled();
	}

	// The area only scrolls horizontally, so mostly vertical swipes are left to its ancestors.
	const FVector2f Delta = GestureEvent.GetGestureDelta();
	if (FMath::Abs(Delta.X) <= FMath::Abs(Delta.Y))
	{
		return FReply::Unhandled();
	}

	SetScrollPosition(Scroll.Value - Delta.X);
	return FReply::Handled();
}

FReply SSlidingPanelAreaBase::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// The area holds mouse capture while resizing, so other presses during the drag come back here. Swallow them.
	if (ActiveDrag.IsSet())
	{
		return FReply::Handled();
	}

	const FVector2f LocalPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());

	const TConstArrayView<FPanelPlacement> Placements = GetPanelPlacements(MyGeometry.GetLocalSize().X);

	const int32 EntryIndex = FindEntryAt(Placements, LocalPosition.X);
	if (EntryIndex == INDEX_NONE)
	{
		return FReply::Unhandled();
	}

	// The back and forward buttons navigate, so they shouldn't also scroll the panel under the cursor into view.
	const FKey Button = MouseEvent.GetEffectingButton();
	if (Button == EKeys::ThumbMouseButton || Button == EKeys::ThumbMouseButton2)
	{
		return FReply::Unhandled();
	}

	const FResizeZoneHit Zone = Button == EKeys::LeftMouseButton
		? FindResizeZoneAt(Placements, LocalPosition.X)
		: FResizeZoneHit();

	if (!Zone.IsValid())
	{
		// The activation handler may modify the panels, so find the pressed panel again before revealing it.
		const uint32 PressedPanelId = GetEntryId(EntryIndex);
		if (Button == EKeys::LeftMouseButton)
		{
			Settings.OnPanelActivated.ExecuteIfBound(GetPanelIndex(EntryIndex));
		}

		RevealPanel(EntryToPanelIndex(FindEntryIndexById(PressedPanelId)));
		return FReply::Unhandled();
	}

	// Capture everything needed for the drag before revealing, since reveal listeners may modify the panels.
	const int32 ResizedIndex = Zone.GetResizedEntryIndex();
	FResizeDrag Drag;
	Drag.PanelId = GetEntryId(ResizedIndex);
	Drag.Target = Zone.Target;
	Drag.StartCursorX = LocalPosition.X;
	Drag.StartWidth = Placements[ResizedIndex].Width;
	Drag.bIsFull = GetEntryState(ResizedIndex).bFull;
	// Read after the placements, which the target sizing query may invalidate.
	Drag.LastWidth = GetTargetSizing(CachedAreaWidth).Widths[ResizedIndex];

	RevealPanel(GetPanelIndex(ResizedIndex));

	if (EntryToPanelIndex(FindEntryIndexById(Drag.PanelId)) == INDEX_NONE)
	{
		return FReply::Unhandled();
	}

	ActiveDrag = Drag;
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SSlidingPanelAreaBase::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (ActiveDrag.IsSet() && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		EndResizeDrag();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SSlidingPanelAreaBase::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	const FVector2f LocalPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());

	const FResizeZoneHit Zone = FindResizeZoneAt(GetPanelPlacements(MyGeometry.GetLocalSize().X), LocalPosition.X);
	if (!Zone.IsValid())
	{
		return FReply::Unhandled();
	}

	const int32 ResizedPanelIndex = GetPanelIndex(Zone.GetResizedEntryIndex());
	SetPanelWidthOverride(ResizedPanelIndex, TOptional<float>());
	RevealPanel(ResizedPanelIndex);
	return FReply::Handled();
}

FReply SSlidingPanelAreaBase::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2f LocalPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());

	if (!ActiveDrag.IsSet())
	{
		// Moves reach the area as they bubble up from the header beneath the zone.
		SetHoveredZone(FindResizeZoneAt(GetPanelPlacements(MyGeometry.GetLocalSize().X), LocalPosition.X));
		return FReply::Unhandled();
	}

	const int32 ResizedIndex = FindEntryIndexById(ActiveDrag->PanelId);
	if (EntryToPanelIndex(ResizedIndex) == INDEX_NONE)
	{
		// The panel was removed mid-drag.
		EndResizeDrag();
		return FReply::Handled().ReleaseMouseCapture();
	}

	// The owner is dragged by its left edge, so moving left grows it. The sibling is dragged by its right edge.
	const bool bIsOwner = ActiveDrag->Target == EResizeTarget::Owner;
	const float CursorDelta = LocalPosition.X - ActiveDrag->StartCursorX;

	if (ActiveDrag->bIsFull)
	{
		if (CursorDelta == 0.0f)
		{
			return FReply::Handled();
		}

		// From here on the drag sets the panel's width, starting from the width it filled.
		ActiveDrag->bIsFull = false;
		GetMutableEntryState(ResizedIndex).bFull = false;
	}

	SetPanelWidthOverride(GetPanelIndex(ResizedIndex), ActiveDrag->StartWidth + (bIsOwner ? -CursorDelta : CursorDelta));

	const float NewWidth = GetTargetSizing(CachedAreaWidth).Widths[ResizedIndex];
	if (bIsOwner)
	{
		// Growing from the left edge keeps the right edge in place by scrolling by the same amount.
		SetScrollPosition(Scroll.Value + (NewWidth - ActiveDrag->LastWidth));
	}
	ActiveDrag->LastWidth = NewWidth;

	UpdateRevealTarget(ResizedIndex);
	return FReply::Handled();
}

void SSlidingPanelAreaBase::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SPanel::OnMouseCaptureLost(CaptureLostEvent);
	EndResizeDrag();
}

void SSlidingPanelAreaBase::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SPanel::OnMouseLeave(MouseEvent);

	if (!ActiveDrag.IsSet())
	{
		SetHoveredZone(FResizeZoneHit());
	}
}

FCursorReply SSlidingPanelAreaBase::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	if (ActiveDrag.IsSet() || HoveredZone.IsValid())
	{
		return FCursorReply::Cursor(EMouseCursor::ResizeLeftRight);
	}
	return FCursorReply::Unhandled();
}

} // namespace UE::Editor::DataStorage::NavigationContext
