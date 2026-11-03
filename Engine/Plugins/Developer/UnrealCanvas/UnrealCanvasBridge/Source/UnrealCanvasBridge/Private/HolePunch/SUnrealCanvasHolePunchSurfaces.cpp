// Copyright Epic Games, Inc. All Rights Reserved.

#include "HolePunch/SUnrealCanvasHolePunchSurfaces.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "HAL/PlatformTime.h"
#include "HolePunch/UnrealCanvasHolePunchViewport.h"
#include "HolePunch/UnrealCanvasHolePunchBinding.h"
#include "HolePunch/UnrealCanvasPunchMediaKinds.h"
#include "HolePunch/SUnrealCanvasHolePunchMedia.h"
#include "HolePunch/SUnrealCanvasPunchCutout.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

void SUnrealCanvasHolePunchSurfaces::Construct(const FArguments& InArgs)
{
	Binding = InArgs._Binding;
	KeyForwardTarget = InArgs._KeyForwardTarget;
	RectToOffset = InArgs._RectToOffset;
	ChildSlot
	[
		SAssignNew(Canvas, SConstraintCanvas)
	];

	// The surfaces' tiers exist from the start, not from the first tick: a
	// rebuilt panel (F11) builds this while the old one still runs, so each new
	// media tier takes its clip over from the old one where it is.
	if (const UUnrealCanvasHolePunchBinding* B = Binding.Get())
	{
		SyncSurfaceCount(B->GetSurfaces().Num());
	}
}

void SUnrealCanvasHolePunchSurfaces::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	const UUnrealCanvasHolePunchBinding* B = Binding.Get();
	int32 Count = B ? B->GetSurfaces().Num() : 0;
	// Viewports go only once the rect has named fewer surfaces for a moment: a
	// payload can drop them for a frame or two (a React remount), and a
	// rebuilt viewport starts over, without its content or camera. Meanwhile
	// the surplus is collapsed, as a surface the rect does not name.
	if (Count < SurfaceWidgets.Num())
	{
		if (ShrinkSince == 0.0)
		{
			ShrinkSince = InCurrentTime;
		}
		if (InCurrentTime - ShrinkSince < UUnrealCanvasHolePunchBinding::SurfaceGraceSeconds)
		{
			Count = SurfaceWidgets.Num();
		}
	}
	else
	{
		ShrinkSince = 0.0;
	}
	SyncSurfaceCount(Count);
}

void SUnrealCanvasHolePunchSurfaces::SyncSurfaceCount(int32 Count)
{
	while (SurfaceWidgets.Num() > Count)
	{
		Canvas->RemoveSlot(SurfaceWidgets.Pop());
	}
	while (SurfaceWidgets.Num() < Count)
	{
		const int32 Index = SurfaceWidgets.Num();
		const TWeakObjectPtr<UUnrealCanvasHolePunchBinding> WeakBinding = Binding;
		const FRectToOffset ToOffset = RectToOffset;
		auto Surface = [WeakBinding, Index](FUnrealCanvasHolePunchRect& Out)
		{
			const UUnrealCanvasHolePunchBinding* B = WeakBinding.Get();
			return B && B->GetSurface(Index, Out);
		};
		auto IsReady = [WeakBinding, Index]()
		{
			const UUnrealCanvasHolePunchBinding* B = WeakBinding.Get();
			return B && B->IsSurfaceContentReady(Index);
		};
		// Which tier draws the surface, as the panel decides for the primary.
		auto IsMedia = [Surface]()
		{
			FUnrealCanvasHolePunchRect R;
			return Surface(R) && FUnrealCanvasPunchMediaKinds::Contains(R.View);
		};

		const TSharedRef<SWidget> Widget =
			SNew(SUnrealCanvasPunchCutout)
			.Covers_Lambda([WeakBinding, Index]() -> TArray<FBox2f>
			{
				const UUnrealCanvasHolePunchBinding* B = WeakBinding.Get();
				FUnrealCanvasHolePunchRect R;
				return B && B->GetDelayedSurface(Index, UUnrealCanvasHolePunchBinding::GetConfiguredDelay(), R) ? R.Covers : TArray<FBox2f>();
			})
			.Visibility_Lambda([Surface, IsReady]() -> EVisibility
			{
				// Same freshness rule as the panel's own punch: a probe that
				// stopped sending (page reload) must not leave a frozen viewport.
				FUnrealCanvasHolePunchRect R;
				const bool bFresh = Surface(R)
					&& ((FPlatformTime::Seconds() - R.ReceivedAt) < 1.0 || (GFrameCounter - R.ReceivedFrame) <= 5);
				if (!bFresh || !R.bVisible || R.Size.X <= 1.0f)
				{
					return EVisibility::Collapsed;
				}
				// Content not ready (loading, or failed for good): curtained,
				// and the mouse goes to the page beneath. It stays painted rather
				// than collapsed, because its client loads content as it ticks,
				// and only a painted viewport ticks. A video takes no input at
				// all: the page under it handles the click, as for the primary.
				return IsReady() && !FUnrealCanvasPunchMediaKinds::Contains(R.View)
					? EVisibility::Visible
					: EVisibility::HitTestInvisible;
			})
			[
				SNew(SOverlay)
				// Visibility on wrapper boxes: SEditorViewport does not forward it.
				+ SOverlay::Slot()
				[
					SNew(SBox)
					.Visibility_Lambda([IsMedia]() { return IsMedia() ? EVisibility::Collapsed : EVisibility::Visible; })
					[
						SNew(SUnrealCanvasHolePunchViewport)
						.Binding(WeakBinding)
						.Slot(2 + Index)
						.KeyForwardTarget(KeyForwardTarget.Pin())
					]
				]
				// Ticks on its own, so it opens its clip while still collapsed.
				+ SOverlay::Slot()
				[
					SNew(SBox)
					.Visibility_Lambda([IsMedia]() { return IsMedia() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					[
						SNew(SUnrealCanvasHolePunchMedia)
						.Binding(WeakBinding)
						.Slot(2 + Index)
					]
				]
				// The punch's background over content that is not ready, as the
				// primary's curtain covers its own wait.
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(UUnrealCanvasHolePunchBinding::PunchBackgroundColor())
					.Visibility_Lambda([IsReady]()
					{
						return IsReady() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
					})
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Bottom)
				.Padding(6.0f)
				[
					MakeCaption(TAttribute<FString>::CreateLambda([Surface]() -> FString
					{
						FUnrealCanvasHolePunchRect R;
						return Surface(R) ? R.Label : FString();
					}))
				]
			];

		Canvas->AddSlot()
			.Anchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f))
			.Alignment(FVector2D::ZeroVector)
			.AutoSize(false)
			// Delayed as the primary's rect is, so all surfaces stay with the page.
			.Offset(TAttribute<FMargin>::CreateLambda([WeakBinding, Index, ToOffset]() -> FMargin
			{
				const UUnrealCanvasHolePunchBinding* B = WeakBinding.Get();
				FUnrealCanvasHolePunchRect R;
				return B && B->GetDelayedSurface(Index, UUnrealCanvasHolePunchBinding::GetConfiguredDelay(), R) && ToOffset.IsBound()
					? ToOffset.Execute(R) : FMargin(0.0f);
			}))
			[
				Widget
			];
		SurfaceWidgets.Add(Widget);
	}
}

TSharedRef<SWidget> SUnrealCanvasHolePunchSurfaces::MakeCaption(TAttribute<FString> Text)
{
	// The page's tile caption: white on translucent black, 11 px, rounded.
	static const FSlateRoundedBoxBrush Background(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f), 4.0f);
	return SNew(SBorder)
		.BorderImage(&Background)
		.Padding(FMargin(8.0f, 2.0f))
		.Visibility_Lambda([Text]() -> EVisibility
		{
			return Text.Get().IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
		})
		[
			SNew(STextBlock)
			.Text_Lambda([Text]() { return FText::FromString(Text.Get()); })
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			.ColorAndOpacity(FLinearColor::White)
		];
}
