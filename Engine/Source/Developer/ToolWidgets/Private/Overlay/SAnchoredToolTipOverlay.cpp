// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Overlay/SAnchoredToolTipOverlay.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SToolTip.h"

namespace UE::ToolWidgets
{

namespace SAnchoredToolTipOverlayLocals
{
	/** Mirrors SlateDefs in Slate/Private/Framework/Application/SlateUser.cpp, where these are file-local. */
	static const FVector2f OffsetFromCursor(12.0f, 8.0f);
	static const FVector2f OffsetFromEdge(4.0f, 3.0f);

	/** Both timings are statics in that same file, so they are reachable only by cvar name. */
	float GetTooltipTiming(const TCHAR* InCVarName, const float InFallback)
	{
		if (const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InCVarName))
		{
			return Variable->GetFloat();
		}

		return InFallback;
	}
}

void SAnchoredToolTipOverlay::Construct(const FArguments& InArgs)
{
	ToolTipText = InArgs._ToolTipText;
	AnchorPosition = InArgs._AnchorPosition;
	SummonDelayOverride = InArgs._SummonDelayOverride;

	ChildSlot
	[
		SNew(SCanvas)
		.Visibility(EVisibility::HitTestInvisible)

		+ SCanvas::Slot()
			.Position(this, &SAnchoredToolTipOverlay::GetToolTipPosition)
			.Size(this, &SAnchoredToolTipOverlay::GetToolTipSize)
		[
			SAssignNew(ToolTipWidget, SToolTip)
			.Font(FCoreStyle::Get().GetFontStyle("ToolTip.Font"))
			.Text_Lambda([this]() { return ShownText; })
			.Visibility(EVisibility::Collapsed)
		]
	];
}

void SAnchoredToolTipOverlay::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);

	CachedLocalSize = FVector2f(InAllottedGeometry.GetLocalSize());
	CachedAnchorPosition = ResolveAnchorPosition();

	const FText RequestedText = ToolTipText.Get();

	if (RequestedText.IsEmpty() || !CachedAnchorPosition.IsSet())
	{
		ShownText = FText::GetEmpty();
		CachedToolTipSize = FVector2f::ZeroVector;
		ElapsedHoverTime = 0.0f;
		ToolTipWidget->SetVisibility(EVisibility::Collapsed);

		return;
	}

	ShownText = RequestedText;
	ElapsedHoverTime += InDeltaTime;

	const float SummonDelay = GetSummonDelay();
	if (ElapsedHoverTime < SummonDelay)
	{
		return;
	}

	ToolTipWidget->SetVisibility(EVisibility::HitTestInvisible);

	// Measured here, not from the slot attribute: a prepass during the parent's arrange re-enters layout.
	ToolTipWidget->SlatePrepass(InAllottedGeometry.GetAccumulatedLayoutTransform().GetScale());
	CachedToolTipSize = FVector2f(ToolTipWidget->GetDesiredSize());

	const float IntroDuration = SAnchoredToolTipOverlayLocals::GetTooltipTiming(TEXT("Slate.TooltipIntroDuration"), 0.1f);

	ToolTipWidget->SetRenderOpacity(IntroDuration > 0.0f
		? FMath::Clamp((ElapsedHoverTime - SummonDelay) / IntroDuration, 0.0f, 1.0f)
		: 1.0f);
}

TOptional<FVector2f> SAnchoredToolTipOverlay::ResolveAnchorPosition() const
{
	if (const TOptional<FVector2f> SuppliedPosition = AnchorPosition.Get(); SuppliedPosition.IsSet())
	{
		return SuppliedPosition;
	}

	const FVector2f CursorPosition = FVector2f(GetTickSpaceGeometry().AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()));

	// A cursor outside these bounds is over another surface; anchoring to it would pin the tooltip to an edge.
	const bool bIsCursorInside =
		CursorPosition.X >= 0.0f && CursorPosition.X <= CachedLocalSize.X &&
		CursorPosition.Y >= 0.0f && CursorPosition.Y <= CachedLocalSize.Y;

	return bIsCursorInside ? TOptional<FVector2f>(CursorPosition) : TOptional<FVector2f>();
}

FVector2D SAnchoredToolTipOverlay::GetToolTipPosition() const
{
	using namespace SAnchoredToolTipOverlayLocals;

	if (!CachedAnchorPosition.IsSet())
	{
		return FVector2D::ZeroVector;
	}

	const FVector2f Anchor = CachedAnchorPosition.GetValue();

	FVector2f Position = Anchor + OffsetFromCursor;

	// Flipped rather than clamped, so the tooltip never covers what it describes.
	if (Position.X + CachedToolTipSize.X + OffsetFromEdge.X > CachedLocalSize.X)
	{
		Position.X = Anchor.X - OffsetFromCursor.X - CachedToolTipSize.X;
	}

	if (Position.Y + CachedToolTipSize.Y + OffsetFromEdge.Y > CachedLocalSize.Y)
	{
		Position.Y = Anchor.Y - OffsetFromCursor.Y - CachedToolTipSize.Y;
	}

	return FVector2D(FMath::Max(Position.X, 0.0f), FMath::Max(Position.Y, 0.0f));
}

FVector2D SAnchoredToolTipOverlay::GetToolTipSize() const
{
	return FVector2D(CachedToolTipSize);
}

float SAnchoredToolTipOverlay::GetSummonDelay() const
{
	const TOptional<float> Override = SummonDelayOverride.Get();

	return Override.IsSet()
		? Override.GetValue()
		: SAnchoredToolTipOverlayLocals::GetTooltipTiming(TEXT("Slate.TooltipSummonDelay"), 0.15f);
}

} // namespace UE::ToolWidgets
