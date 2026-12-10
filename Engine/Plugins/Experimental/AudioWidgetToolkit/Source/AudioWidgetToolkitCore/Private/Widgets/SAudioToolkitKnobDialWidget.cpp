// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitKnobDialWidget.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/RenderingCommon.h"
#include "Rendering/SlateRenderTransform.h"
#include "Styling/CoreStyle.h"
#include "Utils/AudioToolkitArcFillPainter.h"
#include "WidgetInterfaces/IAudioToolkitProceduralFill.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitKnobDialWidgetPrivate
	{
		// Vertical cursor travel for a full sweep, in slate units; the common DAW knob feel.
		constexpr float DragTravel = 200.0f;

		// Paints the solid indicator as custom-vertex geometry: a rounded-box outline sampled around
		// InCenter (InCornerRadius 0 is a sharp rectangle; half the smaller dimension forms a circle or
		// capsule), filled by a center fan and edged by a one-pixel alpha feather. Custom verts get no
		// MSAA, and local-space vertices keep it correct under any zoom.
		void PaintFeatheredRoundedBox(FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FGeometry& InGeometry, const FVector2f& InCenter, const FVector2f& InDirection, const FVector2f& InSize, float InCornerRadius, const FLinearColor& InColor, const ESlateDrawEffect InDrawEffects)
		{
			if (InSize.X <= 0.0 || InSize.Y <= 0.0)
			{
				return;
			}

			const FSlateRenderTransform& RenderTransform = InGeometry.GetAccumulatedRenderTransform();

			// One pixel in local units, from the accumulated transform so render-transform scale counts as well as layout scale.
			const FVector2f PixelScale = RenderTransform.GetMatrix().GetScale().GetVector();
			const float Feather = 1.0f / FMath::Max3(PixelScale.X, PixelScale.Y, UE_KINDA_SMALL_NUMBER);
			const FVector2f Perpendicular(-InDirection.Y, InDirection.X);

			// Local frame: X along the radial direction, Y across it. The outline point for an angle is its
			// corner-circle center (the straight half-extents, signed like the normal) plus the corner radius
			// along the normal; uniform angle steps trace the corners and chord the straight edges.
			const float CornerRadius   = FMath::Clamp(InCornerRadius, 0.0f, static_cast<float>(FMath::Min(InSize.X, InSize.Y)) * 0.5f);
			const float StraightAlong  = static_cast<float>(InSize.Y) * 0.5f - CornerRadius;
			const float StraightAcross = static_cast<float>(InSize.X) * 0.5f - CornerRadius;

			constexpr int32 NumOutlinePoints = 48;

			TArray<FSlateVertex> Vertices;
			Vertices.Reserve(1 + 2 * NumOutlinePoints);

			const auto AddVertex = [&Vertices, &RenderTransform, &InCenter, &InDirection, &Perpendicular, &InColor](const FVector2f& InLocalPosition, float InAlpha)
			{
				FLinearColor VertexLinearColor = InColor;
				VertexLinearColor.A *= InAlpha;

				const FVector2f Position = InCenter + InDirection * InLocalPosition.X + Perpendicular * InLocalPosition.Y;

				Vertices.Add(FSlateVertex::Make(RenderTransform, Position, FVector2f::ZeroVector, VertexLinearColor.ToFColor(true /*bSRGB*/)));
			};

			AddVertex(FVector2f::ZeroVector, 1.0f);

			for (int32 Point = 0; Point < NumOutlinePoints; ++Point)
			{
				const float Angle = 2.0f * UE_PI * Point / NumOutlinePoints;
				const FVector2f Normal(FMath::Cos(Angle), FMath::Sin(Angle));
				const FVector2f CornerCenter(Normal.X >= 0.0f ? StraightAlong : -StraightAlong, Normal.Y >= 0.0f ? StraightAcross : -StraightAcross);
				const FVector2f OutlinePoint = CornerCenter + Normal * CornerRadius;

				AddVertex(OutlinePoint, 1.0f);
				AddVertex(OutlinePoint + Normal * Feather, 0.0f);
			}

			TArray<SlateIndex> Indices;
			Indices.Reserve(9 * NumOutlinePoints);

			for (int32 Point = 0; Point < NumOutlinePoints; ++Point)
			{
				const int32 Inner = 1 + 2 * Point;
				const int32 Outer = Inner + 1;
				const int32 NextInner = 1 + 2 * ((Point + 1) % NumOutlinePoints);
				const int32 NextOuter = NextInner + 1;

				// Interior fan triangle, then the feather quad between this outline point and the next.
				Indices.Add(static_cast<SlateIndex>(0));
				Indices.Add(static_cast<SlateIndex>(Inner));
				Indices.Add(static_cast<SlateIndex>(NextInner));

				Indices.Add(static_cast<SlateIndex>(Inner));
				Indices.Add(static_cast<SlateIndex>(Outer));
				Indices.Add(static_cast<SlateIndex>(NextInner));
				Indices.Add(static_cast<SlateIndex>(NextInner));
				Indices.Add(static_cast<SlateIndex>(Outer));
				Indices.Add(static_cast<SlateIndex>(NextOuter));
			}

			FSlateDrawElement::MakeCustomVerts(
				OutDrawElements,
				InLayerId,
				FCoreStyle::Get().GetBrush("WhiteBrush")->GetRenderingResource(),
				Vertices,
				Indices,
				nullptr /*InInstanceData*/,
				0 /*InInstanceOffset*/,
				0 /*InNumInstances*/,
				InDrawEffects);
		}

		// True when any of the layer's attributes the arc painter reads is bound, so the dial must be polled every frame.
		bool IsAnyFillAttributeBound(const FAudioToolkitFillPainterSettingsSlate& InFill)
		{
			return InFill.bShowFill.IsBound() || InFill.FillMode.IsBound() || InFill.Color.IsBound() || InFill.GradientStops.IsBound() || InFill.GradientMode.IsBound() || InFill.GradientEndpoint.IsBound();
		}
	}

	void SAudioToolkitKnobDialWidget::Construct(const FArguments& InArgs)
	{
		OnDragStarted    = InArgs._OnDragStarted;
		OnDragged        = InArgs._OnDragged;
		OnDragFinished   = InArgs._OnDragFinished;
		OnWheel          = InArgs._OnWheel;
		OnResetRequested = InArgs._OnResetRequested;
	}

	void SAudioToolkitKnobDialWidget::SetVisualSettings(const FAudioToolkitKnobWidgetSettingsSlate& InSettings)
	{
		Settings = InSettings;

		BodyOutlineFill.Color = Settings.BodyOutlineColor;

		UpdateProceduralTimer();

		// Volatility included: a push can change which attributes are bound, which changes ComputeVolatility's result.
		Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint | EInvalidateWidgetReason::Volatility);
	}

	void SAudioToolkitKnobDialWidget::SetNormalizedValue(float InNormalizedValue)
	{
		NormalizedValue = FMath::Clamp(InNormalizedValue, 0.0f, 1.0f);

		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitKnobDialWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		if (bAnimatedFill == bInAnimatedFill)
		{
			return;
		}

		bAnimatedFill = bInAnimatedFill;

		Invalidate(EInvalidateWidgetReason::PaintAndVolatility);
	}

	void SAudioToolkitKnobDialWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		if (ProceduralFill == InProceduralFill)
		{
			return;
		}

		ProceduralFill = InProceduralFill;

		UpdateProceduralTimer();

		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FVector2D SAudioToolkitKnobDialWidget::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		return Settings.DesiredSize;
	}

	bool SAudioToolkitKnobDialWidget::ComputeVolatility() const
	{
		using namespace SAudioToolkitKnobDialWidgetPrivate;

		return SLeafWidget::ComputeVolatility()
			|| (IsTrackVisible() && (IsAnyFillAttributeBound(Settings.TrackBackground) || IsAnyFillAttributeBound(Settings.Fill)))
			|| IsAnyFillAttributeBound(Settings.Body)
			|| Settings.IndicatorColor.IsBound()
			|| bAnimatedFill;
	}

	SAudioToolkitKnobDialWidget::FDialGeometry SAudioToolkitKnobDialWidget::ComputeDialGeometry(const FVector2f& InLocalSize) const
	{
		// The body radius is authored as a fraction of the knob radius (the dial radius minus the tick band); the track ring
		// sits on the body's clearance and takes the authored fraction of the space left up to the knob edge.
		const float OuterRadius = FMath::Min(InLocalSize.X, InLocalSize.Y) * 0.5f;
		const float TickBand    = AreTicksVisible() ? Settings.TickLength + FMath::Max(Settings.TickToTrackOffset, 0.0f) : 0.0f;
		const float KnobRadius  = FMath::Max(OuterRadius - TickBand, 0.0f);
		const float BodyRadius  = KnobRadius * FMath::Clamp(Settings.BodySize, 0.0f, 1.0f);
		const float InnerRadius = FMath::Min(BodyRadius + FMath::Max(Settings.TrackToBodyOffset, 0.0f), KnobRadius);

		return FDialGeometry
		{
			.Center           = InLocalSize * 0.5f,
			.OuterRadius      = OuterRadius,
			.KnobRadius       = KnobRadius,
			.TrackOuterRadius = InnerRadius + FMath::Clamp(Settings.TrackThickness, 0.0f, 1.0f) * (KnobRadius - InnerRadius),
			.InnerRadius      = InnerRadius,
			.BodyRadius       = BodyRadius,
			.ArcStartRadians  = FMath::DegreesToRadians(Settings.ArcStartAngle),
			.ArcSweepRadians  = FMath::DegreesToRadians(Settings.ArcSweepAngle)
		};
	}

	int32 SAudioToolkitKnobDialWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		using namespace SAudioToolkitKnobDialWidgetPrivate;

		const FDialGeometry DialGeometry = ComputeDialGeometry(InAllottedGeometry.GetLocalSize());
		const float ArcStartRadians = DialGeometry.ArcStartRadians;
		const float ArcSweepRadians = DialGeometry.ArcSweepRadians;
		const FLinearColor WidgetStyleTint = InWidgetStyle.GetColorAndOpacityTint();
		const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

		if (IsTrackVisible() && Settings.Fill.FillMode.Get() == EAudioWidgetToolkitFillMode::Procedural)
		{
			// The timer has no geometry, so capture the arc bounding square's pixel size here for
			// UpdateProceduralTexture. Scaled by the geometry's accumulated scale so the texture matches
			// physical pixels under DPI scaling.
			const float PixelSize = DialGeometry.TrackOuterRadius * 2.0f * InAllottedGeometry.Scale;
			CachedPixelSize = FIntPoint(FMath::Max(1, FMath::RoundToInt(PixelSize)), FMath::Max(1, FMath::RoundToInt(PixelSize)));
		}

		int32 LayerId = InLayerId;

		// Track arc layer (full sweep, behind the fill)
		if (IsTrackVisible())
		{
			const FAudioToolkitArcFillPaintParams TrackParams{
				.Center          = FVector2D(DialGeometry.Center),
				.InnerRadius     = DialGeometry.InnerRadius,
				.OuterRadius     = DialGeometry.TrackOuterRadius,
				.ArcStartAngle   = ArcStartRadians,
				.ArcSweepAngle   = ArcSweepRadians,
				.WidgetStyleTint = WidgetStyleTint,
				.DrawEffects     = DrawEffects };

			LayerId = ArcFillPainter::PaintArcFill(OutDrawElements, LayerId, InAllottedGeometry, Settings.TrackBackground, TrackParams);
		}

		++LayerId;

		// Value fill arc layer
		if (IsTrackVisible())
		{
			const FAudioToolkitArcFillPaintParams FillParams{
				.Center             = FVector2D(DialGeometry.Center),
				.InnerRadius        = DialGeometry.InnerRadius,
				.OuterRadius        = DialGeometry.TrackOuterRadius,
				.ArcStartAngle      = ArcStartRadians,
				.ArcSweepAngle      = ArcSweepRadians,

				// The value arc's fill amount is the dial's value channel.
				.FillAmount         = NormalizedValue,
				.ProceduralViewport = ProceduralFill.IsValid() ? ProceduralFill->GetViewport() : nullptr,
				.WidgetStyleTint    = WidgetStyleTint,
				.DrawEffects        = DrawEffects };

			LayerId = ArcFillPainter::PaintArcFill(OutDrawElements, LayerId, InAllottedGeometry, Settings.Fill, FillParams);
		}

		++LayerId;

		// Tick marks across the sweep, measured inward from the dial edge, under the body like a scale printed around the knob.
		if (AreTicksVisible())
		{
			const float TickLength = FMath::Min(Settings.TickLength, DialGeometry.OuterRadius);
			const float TickCenterRadius = DialGeometry.OuterRadius - TickLength * 0.5f;

			// A full-circle sweep ends where it starts, so its last tick would repaint the first.
			const int32 NumTicks = Settings.ArcSweepAngle >= 360.0f ? Settings.NumTickIntervals : Settings.NumTickIntervals + 1;

			for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
			{
				const bool bMajorTick = Settings.MajorTickInterval > 0 && TickIndex % Settings.MajorTickInterval == 0;
				const float TickAngle = ArcStartRadians + ArcSweepRadians * static_cast<float>(TickIndex) / static_cast<float>(Settings.NumTickIntervals);
				const FVector2f TickDirection(FMath::Sin(TickAngle), -FMath::Cos(TickAngle));
				const FVector2f TickSize(bMajorTick ? Settings.MajorTickThickness : Settings.MinorTickThickness, TickLength);
				const FLinearColor& TickColor = bMajorTick ? Settings.MajorTickColor : Settings.MinorTickColor;

				PaintFeatheredRoundedBox(OutDrawElements, LayerId, InAllottedGeometry, DialGeometry.Center + TickDirection * TickCenterRadius, TickDirection, TickSize, 0.0f, WidgetStyleTint * TickColor, DrawEffects);
			}
		}

		++LayerId;

		// Body layer: a full-circle disc through the arc painter, so it carries the same fill modes.
		const FAudioToolkitArcFillPaintParams BodyParams{
			.Center          = FVector2D(DialGeometry.Center),
			.InnerRadius     = 0.0f,
			.OuterRadius     = DialGeometry.BodyRadius,
			.ArcStartAngle   = ArcStartRadians,
			.ArcSweepAngle   = 2.0f * UE_PI,
			.WidgetStyleTint = WidgetStyleTint,
			.DrawEffects     = DrawEffects };

		LayerId = ArcFillPainter::PaintArcFill(OutDrawElements, LayerId, InAllottedGeometry, Settings.Body, BodyParams);

		// Body outline: a solid ring on the inside of the body's rim, over the body fill.
		const float OutlineThickness = FMath::Min(Settings.BodyOutlineThickness, DialGeometry.BodyRadius);

		if (OutlineThickness > 0.0f)
		{
			const FAudioToolkitArcFillPaintParams OutlineParams{
				.Center          = FVector2D(DialGeometry.Center),
				.InnerRadius     = DialGeometry.BodyRadius - OutlineThickness,
				.OuterRadius     = DialGeometry.BodyRadius,
				.ArcStartAngle   = ArcStartRadians,
				.ArcSweepAngle   = 2.0f * UE_PI,
				.WidgetStyleTint = WidgetStyleTint,
				.DrawEffects     = DrawEffects };

			LayerId = ArcFillPainter::PaintArcFill(OutDrawElements, LayerId + 1, InAllottedGeometry, BodyOutlineFill, OutlineParams);
		}

		++LayerId;

		// Indicator at the value angle, centered along the value direction at the authored radial offset.
		const float ValueAngle = ArcStartRadians + ArcSweepRadians * NormalizedValue;
		const FVector2f Direction(FMath::Sin(ValueAngle), -FMath::Cos(ValueAngle));

		const bool bIndicatorBrushValid = Settings.IndicatorBrush.GetResourceObject() || Settings.IndicatorBrush.GetResourceName() != NAME_None;

		// The shape keeps its authored size; the center clamps inward instead, so the offset saturates once
		// the shape's outer edge reaches the dial edge (a wide box's corners may poke slightly past it).
		const FVector2f IndicatorSize(Settings.IndicatorSize);
		const FVector2f HalfSize = IndicatorSize * 0.5f;
		const float OffsetRadius = DialGeometry.KnobRadius * FMath::Clamp(Settings.IndicatorRadialOffset, 0.0f, 1.0f);
		const float MarkerRadius = FMath::Max(FMath::Min(OffsetRadius, DialGeometry.KnobRadius - HalfSize.Y), 0.0f);
		const FVector2f MarkerCenter = DialGeometry.Center + Direction * MarkerRadius;

		if (Settings.IndicatorShape == EAudioWidgetToolkitHandleShape::Brush && bIndicatorBrushValid)
		{
			// The draw element does not apply the brush's authored tint itself; pass it explicitly.
			FSlateDrawElement::MakeRotatedBox(
				OutDrawElements,
				LayerId,
				InAllottedGeometry.ToPaintGeometry(IndicatorSize, FSlateLayoutTransform(MarkerCenter - HalfSize)),
				&Settings.IndicatorBrush,
				DrawEffects,
				ValueAngle,
				TOptional<FVector2f>(),
				FSlateDrawElement::RelativeToElement,
				WidgetStyleTint * Settings.IndicatorBrush.GetTint(InWidgetStyle));
		}
		else
		{
			// Solid, and the fallback for a Brush shape with no resource assigned. The corner radius clamps
			// to half the smaller dimension (circle or capsule), matching the fill painter.
			const float CornerRadius = FMath::Clamp(Settings.IndicatorCornerRadius, 0.0f, FMath::Min(HalfSize.X, HalfSize.Y));

			PaintFeatheredRoundedBox(OutDrawElements, LayerId, InAllottedGeometry, MarkerCenter, Direction, IndicatorSize, CornerRadius, WidgetStyleTint * Settings.IndicatorColor.Get(), DrawEffects);
		}

		return LayerId;
	}

	bool SAudioToolkitKnobDialWidget::IsCursorOverInteractiveArea(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const
	{
		const FVector2f LocalPosition    = InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		const FDialGeometry DialGeometry = ComputeDialGeometry(InMyGeometry.GetLocalSize());

		return FVector2f::Distance(LocalPosition, DialGeometry.Center) <= DialGeometry.OuterRadius;
	}

	FReply SAudioToolkitKnobDialWidget::OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		using namespace ValueControlInput;

		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && IsCursorOverInteractiveArea(InMyGeometry, InMouseEvent))
		{
			OnDragStarted.ExecuteIfBound();

			// Every knob drag anchors at the current value; the press position never jumps the value.
			DragState.Anchor(GetInputEventMultiplier(InMouseEvent, ShiftDragMultiplier), NormalizedValue, InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

			ResetClick.HandlePress(InMouseEvent);

			return FReply::Handled().CaptureMouse(SharedThis(this));
		}

		return FReply::Unhandled();
	}

	FReply SAudioToolkitKnobDialWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		// Slate routes a quick second press only as a double click, so treat it as a press to let the drag start.
		return OnMouseButtonDown(InMyGeometry, InMouseEvent);
	}

	FReply SAudioToolkitKnobDialWidget::OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		if (!HasMouseCapture())
		{
			return FReply::Unhandled();
		}

		using namespace ValueControlInput;
		using namespace SAudioToolkitKnobDialWidgetPrivate;

		// Re-anchor whenever the modifier state changes mid-drag, so switching modes never jumps the value.
		const float DragMultiplier    = GetInputEventMultiplier(InMouseEvent, ShiftDragMultiplier);
		const FVector2f LocalPosition = InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());

		// A pending reset click reports nothing; once it moves past the drag threshold it re-anchors here, so the
		// threshold travel never jumps the value.
		if (ResetClick.IsPending())
		{
			if (!ResetClick.EndIfTravelled(InMouseEvent.GetScreenSpacePosition(), FSlateApplication::Get().GetDragTriggerDistance()))
			{
				return FReply::Handled();
			}

			DragState.Anchor(DragMultiplier, NormalizedValue, LocalPosition);
		}
		else if (DragMultiplier != DragState.Multiplier)
		{
			DragState.Anchor(DragMultiplier, NormalizedValue, LocalPosition);
		}

		// Dragging up increases the value.
		const float CursorDelta = static_cast<float>(DragState.AnchorPosition.Y - LocalPosition.Y);

		OnDragged.ExecuteIfBound(DragState.ComputeDraggedValue(CursorDelta, DragTravel));

		return FReply::Handled();
	}

	FReply SAudioToolkitKnobDialWidget::OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
		{
			// The drag finishes in OnMouseCaptureLost, reached through the capture release below, so a
			// capture stolen mid-drag (window deactivation, a modal) commits the same way as a mouse up.
			ResetClick.MarkReleased();

			return FReply::Handled().ReleaseMouseCapture();
		}

		return FReply::Unhandled();
	}

	void SAudioToolkitKnobDialWidget::OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent)
	{
		// The reset follows the drag's finish, so the owner sees a closed gesture before the value jumps.
		const bool bResetClick = ResetClick.ConsumeReset();

		OnDragFinished.ExecuteIfBound();

		if (bResetClick)
		{
			OnResetRequested.ExecuteIfBound();
		}

		SLeafWidget::OnMouseCaptureLost(InCaptureLostEvent);
	}

	FReply SAudioToolkitKnobDialWidget::OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		using namespace ValueControlInput;

		// Gated like a press: the dial's empty corners pass the wheel through (e.g. to a parent scroll box).
		if (!IsCursorOverInteractiveArea(InMyGeometry, InMouseEvent))
		{
			return FReply::Unhandled();
		}

		const bool bConsumed = OnWheel.IsBound() && OnWheel.Execute(InMouseEvent.GetWheelDelta(), GetInputEventMultiplier(InMouseEvent, ShiftWheelMultiplier));

		return bConsumed ? FReply::Handled() : FReply::Unhandled();
	}

	FCursorReply SAudioToolkitKnobDialWidget::OnCursorQuery(const FGeometry& InMyGeometry, const FPointerEvent& InCursorEvent) const
	{
		if (HasMouseCapture() || IsCursorOverInteractiveArea(InMyGeometry, InCursorEvent))
		{
			return FCursorReply::Cursor(EMouseCursor::ResizeUpDown);
		}

		return FCursorReply::Unhandled();
	}

	bool SAudioToolkitKnobDialWidget::ShouldRunProceduralTimer() const
	{
		// A bound ShowFill can flip without any setter call, so the timer stays registered and idles while it reads false.
		const bool bShowable = Settings.Fill.bShowFill.IsBound() || Settings.Fill.bShowFill.Get();

		// Likewise, a bound FillMode keeps the timer registered and idles while it reads another mode.
		const bool bProceduralMode = Settings.Fill.FillMode.IsBound() || Settings.Fill.FillMode.Get() == EAudioWidgetToolkitFillMode::Procedural;

		return IsTrackVisible() && bShowable && bProceduralMode && ProceduralFill.IsValid();
	}

	void SAudioToolkitKnobDialWidget::UpdateProceduralTimer()
	{
		if (ShouldRunProceduralTimer())
		{
			StartProceduralTimer();
		}
		else
		{
			StopProceduralTimer();
		}
	}

	void SAudioToolkitKnobDialWidget::StartProceduralTimer()
	{
		if (ProceduralTimerHandle.IsValid())
		{
			return;
		}

		// 0.0f ticks every frame and keeps Slate rendering continuously (no idle throttle), so the fill animates smoothly.
		ProceduralTimerHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SAudioToolkitKnobDialWidget::UpdateProceduralTexture));
	}

	void SAudioToolkitKnobDialWidget::StopProceduralTimer()
	{
		if (ProceduralTimerHandle.IsValid())
		{
			UnRegisterActiveTimer(ProceduralTimerHandle.ToSharedRef());
			ProceduralTimerHandle.Reset();
		}
	}

	EActiveTimerReturnType SAudioToolkitKnobDialWidget::UpdateProceduralTexture(double InCurrentTime, float InDeltaTime)
	{
		if (!ShouldRunProceduralTimer())
		{
			// Clear the handle so StartProceduralTimer can re-register; a stale handle would block it forever.
			ProceduralTimerHandle.Reset();

			return EActiveTimerReturnType::Stop;
		}

		// A bound ShowFill reading false is temporary; keep ticking so the fill resumes when it flips back.
		// The same holds for a bound FillMode reading another mode.
		if (!Settings.Fill.bShowFill.Get() || Settings.Fill.FillMode.Get() != EAudioWidgetToolkitFillMode::Procedural)
		{
			return EActiveTimerReturnType::Continue;
		}

		// A zero fill clips the procedural texture away entirely, so skip regenerating it.
		if (NormalizedValue <= 0.0f)
		{
			return EActiveTimerReturnType::Continue;
		}

		// Timers run before the first paint has cached a pixel size; a zero extent would create zero-sized resources.
		if (CachedPixelSize.X <= 0 || CachedPixelSize.Y <= 0)
		{
			return EActiveTimerReturnType::Continue;
		}

		ProceduralFill->Update(CachedPixelSize, InCurrentTime);

		Invalidate(EInvalidateWidgetReason::Paint);

		return EActiveTimerReturnType::Continue;
	}
}
