// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

namespace SOnScreenInputsOverlayPrivate
{
	/** Font size for the frame counter text at the top of the panel. */
	constexpr float FrameCounterFontSize = 13.0f;

	/** Reserved vertical strip for the frame counter above the two panels. */
	constexpr float FrameCounterStripHeight = 20.0f;
}

using namespace SOnScreenInputsOverlayPrivate;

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
		.Visibility(EVisibility::HitTestInvisible)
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
						// Use opaque white text with a dark shadow for readability;
						// OutlineColor is reserved for shape borders.
						SNew(STextBlock)
						.Font(FrameFont)
						.ColorAndOpacity(FSlateColor(FLinearColor::White))
						.ShadowOffset(FVector2D(1.0, 1.0))
						.ShadowColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.85f))
						.Text(this, &SOnScreenInputsOverlay::GetFrameCounterText)
					]
				]

				// Input-panel row — gamepad OR (keyboard+mouse) driven by
				// CommonInput selects gamepad versus keyboard/mouse. Both panels
				// stack in an SOverlay; only one is visible at a time.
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
// per game-thread frame.  The processor's UE_LOGF lines format it the same way
// (see the "[Frame %llu]" format strings in OnScreenInputProcessor.cpp), so
// this on-screen counter and any log line printed the same frame carry the
// identical numeric value.
// -----------------------------------------------------------------------------

FText SOnScreenInputsOverlay::GetFrameCounterText() const
{
	return FText::FromString(FString::Printf(TEXT("Frame: %llu"), (unsigned long long)GFrameCounter));
}

// -----------------------------------------------------------------------------
// Device switching — driven by CommonInput's authoritative input method.
// The manager initializes bIsGamepadInputActive from GetCurrentInputType() and
// updates it from OnInputMethodChangedNative. CommonInput owns input-method
// filtering and thrashing protection, so this widget does not infer the mode
// from raw pointer events or timestamps.
// -----------------------------------------------------------------------------

EVisibility SOnScreenInputsOverlay::GetGamepadVisibility() const
{
	if (!State)
	{
		return EVisibility::Collapsed;
	}

	return State->bIsGamepadInputActive
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

EVisibility SOnScreenInputsOverlay::GetKBMVisibility() const
{
	if (!State)
	{
		return EVisibility::Collapsed;
	}

	// A missing CommonInput subsystem leaves the default KBM state active.
	return !State->bIsGamepadInputActive
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

#endif // !UE_BUILD_SHIPPING
