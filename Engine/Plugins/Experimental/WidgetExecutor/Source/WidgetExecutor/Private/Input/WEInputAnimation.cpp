// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Input/WEInputAnimation.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Layout/Visibility.h"
#include "Layout/WidgetPath.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Rendering/DrawElements.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SWindow.h"

namespace UE::WidgetExecutor::Private
{
	static float GInputAnimationSeconds = 0.5f;
	static FAutoConsoleVariableRef CVarInputAnimationSeconds(
		TEXT("WidgetExecutor.InputAnimationSeconds"),
		GInputAnimationSeconds,
		TEXT("Seconds the animation of a pointer input lasts, for the tools called with bShowAnimation. Raise it for a recording."),
		ECVF_Default);

	/** Marks kept at most, so a long drag cannot grow the list without bound. The oldest go first. */
	constexpr int32 MaxInputAnimationMarks = 256;

	constexpr float PressRingRadius = 28.0f;
	constexpr float MoveDotRadius = 3.0f;
	constexpr int32 RingSegments = 32;

	/** One pointer event to draw, in desktop space. */
	struct FInputAnimationMark
	{
		EInputStep Step = EInputStep::Move;
		FVector2D ScreenPosition = FVector2D::ZeroVector;
		FLinearColor Color = FLinearColor::White;
		double StartTime = 0.0;
	};

	/** The Widget Reflector's demo mode colors, so both read the same. A finger is white. */
	static FLinearColor GetInputAnimationColor(const FPointerEvent& PointerEvent)
	{
		if (PointerEvent.IsTouchEvent())
		{
			return FLinearColor::White;
		}

		// A move has no button of its own, so it takes the colour of one held, which makes the trail of a drag read as its press.
		const auto IsButton = [&PointerEvent](const FKey& Button)
		{
			return PointerEvent.GetEffectingButton() == Button
				|| (!PointerEvent.GetEffectingButton().IsValid() && PointerEvent.IsMouseButtonDown(Button));
		};
		if (IsButton(EKeys::RightMouseButton))
		{
			return FLinearColor::Yellow;
		}
		if (IsButton(EKeys::MiddleMouseButton))
		{
			return FLinearColor(FColor::Cyan);
		}
		if (IsButton(EKeys::ThumbMouseButton))
		{
			return FLinearColor(0.33f, 0.33f, 0.33f);
		}
		if (IsButton(EKeys::ThumbMouseButton2))
		{
			return FLinearColor(0.66f, 0.66f, 0.66f);
		}
		return FLinearColor(FColor::Magenta);
	}

	/** Draws the marks of one window over its content. Never takes input, and leaves the window once nothing is left to draw. */
	class SWEInputAnimationOverlay : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SWEInputAnimationOverlay)
		{
			_Visibility = EVisibility::HitTestInvisible;
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SWindow>& InWindow)
		{
			Window = InWindow;
			SetCanTick(false);
		}

		TWeakPtr<SWindow> GetWindow() const
		{
			return Window;
		}

		void AddMark(const FInputAnimationMark& Mark)
		{
			if (Marks.Num() >= MaxInputAnimationMarks)
			{
				Marks.RemoveAt(0, Marks.Num() - MaxInputAnimationMarks + 1);
			}
			Marks.Add(Mark);

			if (!bAnimating)
			{
				bAnimating = true;
				RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SWEInputAnimationOverlay::Animate));
			}
			Invalidate(EInvalidateWidgetReason::Paint);
		}

		void RemoveFromWindow()
		{
			Marks.Reset();
			if (const TSharedPtr<SWindow> Pinned = Window.Pin())
			{
				Pinned->RemoveOverlaySlot(AsShared());
			}
		}

		//~ Begin SWidget Interface
		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D::ZeroVector;
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const double Now = FPlatformTime::Seconds();
			const float Duration = FMath::Max(GInputAnimationSeconds, UE_KINDA_SMALL_NUMBER);
			const int32 MarkLayer = LayerId + 1;
			for (const FInputAnimationMark& Mark : Marks)
			{
				const float Progress = FMath::Clamp(static_cast<float>(Now - Mark.StartTime) / Duration, 0.0f, 1.0f);

				// A press grows, a release shrinks, so the two halves of a click read apart. A move stays a dot.
				float Radius = MoveDotRadius;
				if (Mark.Step == EInputStep::Press || Mark.Step == EInputStep::Wheel)
				{
					Radius = FMath::Lerp(MoveDotRadius, PressRingRadius, FMath::InterpEaseOut(0.0f, 1.0f, Progress, 2.0f));
				}
				else if (Mark.Step == EInputStep::Release)
				{
					Radius = FMath::Lerp(PressRingRadius, MoveDotRadius, FMath::InterpEaseOut(0.0f, 1.0f, Progress, 2.0f));
				}

				FLinearColor Color = Mark.Color;
				Color.A = 1.0f - Progress * Progress;

				// Paint geometry is in the space of the window, so the desktop point loses the window's position first.
				const FVector2f Center(AllottedGeometry.AbsoluteToLocal(FVector2f(Mark.ScreenPosition) - Args.GetWindowToDesktopTransform()));
				TArray<FVector2f> Points;
				Points.Reserve(RingSegments + 1);
				for (int32 Segment = 0; Segment <= RingSegments; ++Segment)
				{
					const float Angle = UE_TWO_PI * static_cast<float>(Segment) / RingSegments;
					Points.Add(Center + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
				}
				FSlateDrawElement::MakeLines(OutDrawElements, MarkLayer, AllottedGeometry.ToPaintGeometry(), MoveTemp(Points),
					ESlateDrawEffect::None, Color, /*bAntialias*/ true, 2.0f);
			}
			return MarkLayer;
		}
		//~ End SWidget Interface

	private:
		EActiveTimerReturnType Animate(double /*CurrentTime*/, float /*DeltaTime*/)
		{
			const double Now = FPlatformTime::Seconds();
			const double Duration = GInputAnimationSeconds;
			Marks.RemoveAll([Now, Duration](const FInputAnimationMark& Mark) { return Now - Mark.StartTime >= Duration; });
			if (Marks.IsEmpty())
			{
				// The window's slot holds the only strong reference, so the overlay outlives its own removal through this one.
				const TSharedRef<SWidget> KeepAlive = AsShared();
				bAnimating = false;
				RemoveFromWindow();
				return EActiveTimerReturnType::Stop;
			}

			Invalidate(EInvalidateWidgetReason::Paint);
			return EActiveTimerReturnType::Continue;
		}

		TWeakPtr<SWindow> Window;
		TArray<FInputAnimationMark> Marks;
		bool bAnimating = false;
	};

	/** The overlay of each window showing animations. An overlay that left its window is dropped on the next call. */
	static TArray<TWeakPtr<SWEInputAnimationOverlay>> GInputAnimationOverlays;

	void ShowPointerInputAnimation(EInputStep Step, const FPointerEvent& PointerEvent)
	{
		if (!FSlateApplication::IsInitialized() || GInputAnimationSeconds <= 0.0f)
		{
			return;
		}

		FSlateApplication& SlateApp = FSlateApplication::Get();
		const FVector2D ScreenPosition(PointerEvent.GetScreenSpacePosition());
		const FWidgetPath PathUnderPoint = SlateApp.LocateWindowUnderMouse(FVector2f(ScreenPosition), SlateApp.GetInteractiveTopLevelWindows());
		if (!PathUnderPoint.IsValid())
		{
			return;
		}

		// Adding a slot to a window built without an overlay would trip an ensure in SWindow.
		const TSharedRef<SWindow> Window = PathUnderPoint.GetWindow();
		if (!Window->HasOverlay())
		{
			return;
		}

		GInputAnimationOverlays.RemoveAll([](const TWeakPtr<SWEInputAnimationOverlay>& Other)
		{
			const TSharedPtr<SWEInputAnimationOverlay> Pinned = Other.Pin();
			return !Pinned.IsValid() || !Pinned->GetWindow().IsValid() || !Pinned->GetParentWidget().IsValid();
		});

		TSharedPtr<SWEInputAnimationOverlay> Overlay;
		for (const TWeakPtr<SWEInputAnimationOverlay>& Other : GInputAnimationOverlays)
		{
			const TSharedPtr<SWEInputAnimationOverlay> Pinned = Other.Pin();
			if (Pinned.IsValid() && Pinned->GetWindow() == Window)
			{
				Overlay = Pinned;
				break;
			}
		}

		if (!Overlay.IsValid())
		{
			Overlay = SNew(SWEInputAnimationOverlay, Window);
			Window->AddOverlaySlot()
			[
				Overlay.ToSharedRef()
			];
			GInputAnimationOverlays.Add(Overlay);
		}

		FInputAnimationMark Mark;
		Mark.Step = Step;
		Mark.ScreenPosition = ScreenPosition;
		Mark.Color = GetInputAnimationColor(PointerEvent);
		Mark.StartTime = FPlatformTime::Seconds();
		Overlay->AddMark(Mark);
	}

	void RemoveInputAnimations()
	{
		for (const TWeakPtr<SWEInputAnimationOverlay>& Other : TArray<TWeakPtr<SWEInputAnimationOverlay>>(MoveTemp(GInputAnimationOverlays)))
		{
			if (const TSharedPtr<SWEInputAnimationOverlay> Pinned = Other.Pin())
			{
				Pinned->RemoveFromWindow();
			}
		}
		GInputAnimationOverlays.Reset();
	}
}
