// Copyright Epic Games, Inc. All Rights Reserved.

#include "SOnScreenInputsOverlay.h"

#if !UE_BUILD_SHIPPING

#include "CoreGlobals.h"                           // GFrameCounter
#include "OnScreenInputState.h"
#include "OnScreenInputsStyle.h"
#include "SGamepadInputWidget.h"
#include "SKeyboardInputWidget.h"
#include "SMouseInputWidget.h"

#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** Font size for the frame counter text at the top of the panel. */
	constexpr float FrameCounterFontSize = 13.0f;

	/** Reserved vertical strip for the frame counter above the two panels. */
	constexpr float FrameCounterStripHeight = 20.0f;
}

void SOnScreenInputsOverlay::Construct(const FArguments& InArgs)
{
	State = InArgs._State;
	check(State);

	const FOnScreenInputsStyle& Style = FOnScreenInputsStyle::Get();

	// Keep painting every frame so trail fade, analog animation, keyboard
	// linger fade AND the per-frame counter text stay smooth on frames with
	// no fresh input event.
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SOnScreenInputsOverlay::HandleRepaintTick));

	SAssignNew(GamepadWidget,  SGamepadInputWidget) .State(State);
	SAssignNew(KeyboardWidget, SKeyboardInputWidget).State(State);
	SAssignNew(MouseWidget,    SMouseInputWidget)   .State(State);

	// Layer stack:
	//   SBox (fixed size)
	//     SOverlay
	//       Slot 0: translucent background SImage (Style.bShowBackground)
	//       Slot 1: SVerticalBox
	//                 [row] frame counter text strip
	//                 [fill] SOverlay
	//                          gamepad panel (visibility-bound)
	//                          KBM panel: SHorizontalBox with keyboard + mouse
	// The nested layout looks like:
	//
	//   ┌──────────────────────────────────────────┐
	//   │                Frame: 12345              │  ← FrameCounterStripHeight
	//   ├──────────────────────────────────────────┤
	//   │  ┌────────────────────┐ ┌──────────────┐ │
	//   │  │   Keyboard         │ │   Mouse      │ │
	//   │  │   (fills L width)  │ │  (fixed W)   │ │
	//   │  └────────────────────┘ └──────────────┘ │
	//   │  ← OR — gamepad graphic filling the row  │
	//   └──────────────────────────────────────────┘

	const FSlateFontInfo FrameFont = FCoreStyle::GetDefaultFontStyle("Regular", FrameCounterFontSize);

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(Style.OverlayWidth)
		.HeightOverride(Style.OverlayHeight)
		[
			SNew(SOverlay)

			// ------ Optional translucent background panel ------
			+ SOverlay::Slot()
			[
				SNew(SImage)
				.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.ColorAndOpacity(Style.BackgroundColor)
				.Visibility(Style.bShowBackground ? EVisibility::HitTestInvisible : EVisibility::Collapsed)
			]

			// ------ Main vertical stack: frame counter above input panels ------
			+ SOverlay::Slot()
			[
				SNew(SVerticalBox)

				// Frame counter — always visible regardless of active device.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.f, 2.f, 6.f, 2.f)
				[
					SNew(SBox)
					.HeightOverride(FrameCounterStripHeight)
					[
						// Fully opaque white text with a black shadow — the
						// old OutlineColor tint made this hard to read (it
						// carried the outline's low alpha).  Style.OutlineColor
						// is designed for shape borders, not text.
						SNew(STextBlock)
						.Font(FrameFont)
						.ColorAndOpacity(FSlateColor(FLinearColor::White))
						.ShadowOffset(FVector2D(1.0, 1.0))
						.ShadowColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.85f))
						.Text(this, &SOnScreenInputsOverlay::GetFrameCounterText)
					]
				]

				// Input-panel row — gamepad OR (keyboard+mouse) driven by
				// last-input-wins visibility.  Both panels stack in an SOverlay
				// filling the remaining vertical space; only one is visible at
				// a time (Visibility=Collapsed removes the other from layout).
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SOverlay)

					// Gamepad — fills the row.
					+ SOverlay::Slot()
					[
						SNew(SBox)
						.Visibility(this, &SOnScreenInputsOverlay::GetGamepadVisibility)
						[
							GamepadWidget.ToSharedRef()
						]
					]

					// KBM row — keyboard fills the left, mouse locks to the right
					// at fixed width and full height.
					+ SOverlay::Slot()
					[
						SNew(SBox)
						.Visibility(this, &SOnScreenInputsOverlay::GetKBMVisibility)
						[
							SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.FillWidth(1.f)
							[
								KeyboardWidget.ToSharedRef()
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SBox)
								.WidthOverride(Style.MouseColumnWidth)
								[
									MouseWidget.ToSharedRef()
								]
							]
						]
					]
				]
			]
		]
	];
}

EActiveTimerReturnType SOnScreenInputsOverlay::HandleRepaintTick(double /*InCurrentTime*/, float /*InDeltaTime*/)
{
	Invalidate(EInvalidateWidgetReason::Paint);
	return EActiveTimerReturnType::Continue;
}

// -----------------------------------------------------------------------------
// DetachState — cascade to every child so surviving refs paint nothing.
// -----------------------------------------------------------------------------

void SOnScreenInputsOverlay::DetachState()
{
	State = nullptr;
	if (GamepadWidget.IsValid())  { GamepadWidget->DetachState();  }
	if (KeyboardWidget.IsValid()) { KeyboardWidget->DetachState(); }
	if (MouseWidget.IsValid())    { MouseWidget->DetachState();    }
}

// -----------------------------------------------------------------------------
// Frame counter text — raw GFrameCounter.
// GFrameCounter is a CORE_API uint64 global (CoreGlobals.h) incremented once
// per game-thread frame.  The processor's UE_LOG lines format it the same way
// (see the "[Frame %llu]" format strings in OnScreenInputProcessor.cpp), so
// this on-screen counter and any log line printed the same frame carry the
// identical numeric value.
// -----------------------------------------------------------------------------

FText SOnScreenInputsOverlay::GetFrameCounterText() const
{
	return FText::FromString(FString::Printf(TEXT("Frame: %llu"), (unsigned long long)GFrameCounter));
}

// -----------------------------------------------------------------------------
// Device switching — pure last-input-wins.
//
// Simpler than the previous asymmetric-hysteresis logic: whichever of Last*Time
// is greater wins.  FOnScreenInputsManager::Show() seeds LastKBMInputTime to
// FPlatformTime::Seconds() at overlay creation time (the user just typed the
// console command, which is a KBM event), so LastKBMInputTime is strictly
// greater than LastGamepadInputTime on the very first paint — the overlay
// opens on the KBM panel until real gamepad input arrives.  This also fixes an
// idle-hides-both-panels bug in the old logic: with no hysteresis window, a
// long-idle state still shows whichever device was used most recently.
// -----------------------------------------------------------------------------

EVisibility SOnScreenInputsOverlay::GetGamepadVisibility() const
{
	if (!State)
	{
		return EVisibility::Collapsed;
	}

	return (State->LastGamepadInputTime > State->LastKBMInputTime)
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

EVisibility SOnScreenInputsOverlay::GetKBMVisibility() const
{
	if (!State)
	{
		return EVisibility::Collapsed;
	}

	// Ties go to KBM (LastKBMInputTime is seeded on Show() so a fresh overlay
	// opens on the KBM panel — see FOnScreenInputsManager::Show).
	return (State->LastKBMInputTime >= State->LastGamepadInputTime)
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

#endif // !UE_BUILD_SHIPPING
