// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicParameterKnob.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Containers/Array.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GenericPlatform/ICursor.h"
#include "Input/CursorReply.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Layout/SlateRect.h"
#include "Layout/WidgetPath.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/WidgetStyle.h"
#include "Textures/SlateIcon.h"
#include "Types/PaintArgs.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicParameterKnob"


namespace UE::Subsonic::Editor
{
	namespace ParameterKnobPrivate
	{
		// The v1.9 mock's knob: a 270 degree arc on a 46 px dial, in a 58 px column.
		constexpr float ArcDegrees = 270.0f;
		constexpr float ColumnWidth = 58.0f;
		constexpr float DialSize = 46.0f;

		// The mock turns its whole arc over two and a half dial heights of drag.
		constexpr float DragUnitsPerArc = DialSize * 2.5f;
		constexpr float FineDragUnitsPerArc = DragUnitsPerArc * 10.0f;

		FSlateColor GetStyleColor(FName Name)
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			ensureMsgf(Style, TEXT("Missing slate style 'SubsonicStyle'"));
			return Style ? Style->GetSlateColor(Name) : FSlateColor::UseForeground();
		}

		// Degrees run clockwise from straight up, so the arc is symmetric about the top of the dial.
		FVector2f MakeArcPoint(const FVector2f& Center, float Radius, float Degrees)
		{
			const float Radians = FMath::DegreesToRadians(Degrees);
			return Center + FVector2f(FMath::Sin(Radians), -FMath::Cos(Radians)) * Radius;
		}

		TArray<FVector2f> MakeArcPoints(const FVector2f& Center, float Radius, float StartDegrees, float EndDegrees)
		{
			constexpr float DegreesPerSegment = 6.0f;
			const int32 NumSegments = FMath::CeilToInt32(FMath::Abs(EndDegrees - StartDegrees) / DegreesPerSegment);
			if (NumSegments < 1)
			{
				return { MakeArcPoint(Center, Radius, StartDegrees), MakeArcPoint(Center, Radius, EndDegrees) };
			}

			TArray<FVector2f> Points;
			Points.Reserve(NumSegments + 1);
			for (int32 Segment = 0; Segment <= NumSegments; ++Segment)
			{
				Points.Add(MakeArcPoint(Center, Radius, FMath::Lerp(StartDegrees, EndDegrees, static_cast<float>(Segment) / NumSegments)));
			}

			return Points;
		}

		// The knob's dial: a track arc with the value's arc over it, ticks outside, and a pointer on a disc. A drag
		// reports arc positions; the dial draws whatever ArcPosition reads back.
		class SKnobDial : public SLeafWidget
		{
		public:
			SLATE_BEGIN_ARGS(SKnobDial) { }
				SLATE_ATTRIBUTE(float, ArcPosition)
				SLATE_ATTRIBUTE(FSlateColor, ValueColor)
				SLATE_EVENT(FOnFloatValueChanged, OnArcPositionChanged)
				SLATE_EVENT(FSimpleDelegate, OnDragEnded)
				SLATE_EVENT(FSimpleDelegate, OnDragStarted)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				ArcPosition = InArgs._ArcPosition;
				ValueColor = InArgs._ValueColor;
				OnArcPositionChanged = InArgs._OnArcPositionChanged;
				OnDragEnded = InArgs._OnDragEnded;
				OnDragStarted = InArgs._OnDragStarted;
			}

			virtual FVector2D ComputeDesiredSize(float) const override
			{
				return FVector2D(DialSize, DialSize);
			}

			virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override
			{
				return FCursorReply::Cursor(EMouseCursor::ResizeUpDown);
			}

			virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override
			{
				EndDrag();
			}

			virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				// A Ctrl+click is the knob's reset, not the start of a drag.
				if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || MouseEvent.IsControlDown() || !IsEnabled())
				{
					return FReply::Unhandled();
				}

				bIsDragging = true;
				DragPosition = FMath::Clamp(ArcPosition.Get(0.0f), 0.0f, 1.0f);
				LastDragY = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).Y;
				OnDragStarted.ExecuteIfBound();

				return FReply::Handled().CaptureMouse(SharedThis(this));
			}

			virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !HasMouseCapture())
				{
					return FReply::Unhandled();
				}

				EndDrag();
				return FReply::Handled().ReleaseMouseCapture();
			}

			virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				if (!bIsDragging || !HasMouseCapture())
				{
					return FReply::Unhandled();
				}

				// Incremental, so pressing or releasing Shift mid-drag changes the rate without a jump.
				const float DragY = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).Y;
				const float UnitsPerArc = MouseEvent.IsShiftDown() ? FineDragUnitsPerArc : DragUnitsPerArc;
				const float NewPosition = FMath::Clamp(DragPosition + (LastDragY - DragY) / UnitsPerArc, 0.0f, 1.0f);
				LastDragY = DragY;

				if (NewPosition != DragPosition)
				{
					DragPosition = NewPosition;
					OnArcPositionChanged.ExecuteIfBound(DragPosition);
				}

				return FReply::Handled();
			}

			virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
			{
				const FVector2f Size = AllottedGeometry.GetLocalSize();
				const float Diameter = FMath::Min(Size.X, Size.Y);
				if (Diameter < 1.0f)
				{
					return LayerId;
				}

				const FLinearColor MajorTickColor(FColor(0x4A, 0x4A, 0x4A));
				const FLinearColor MinorTickColor(FColor(0x33, 0x33, 0x33));
				const FLinearColor TrackColor(FColor(0x2A, 0x2A, 0x2A));

				// The mock's proportions: ticks in the outer 2.5 px, the arc 4 px in, the disc 9 px in.
				const FVector2f Center = Size * 0.5f;
				const float OuterRadius = Diameter * 0.5f;
				const float ArcRadius = OuterRadius - 4.0f;
				const float DiscRadius = OuterRadius - 9.0f;
				const float StartDegrees = -ArcDegrees * 0.5f;
				const float ValueDegrees = StartDegrees + ArcDegrees * FMath::Clamp(ArcPosition.Get(0.0f), 0.0f, 1.0f);

				const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
				const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
				const FLinearColor ValueLinearColor = ValueColor.Get(FSlateColor::UseForeground()).GetColor(InWidgetStyle) * Tint;
				const FPaintGeometry PaintGeometry = AllottedGeometry.ToPaintGeometry();

				FSlateDrawElement::MakeLines(OutDrawElements, LayerId, PaintGeometry, MakeArcPoints(Center, ArcRadius, StartDegrees, -StartDegrees), DrawEffects, TrackColor * Tint, true, 2.0f);

				constexpr int32 NumTickIntervals = 8;
				for (int32 Tick = 0; Tick <= NumTickIntervals; ++Tick)
				{
					const bool bIsMajorTick = Tick % 4 == 0;
					const float TickDegrees = StartDegrees + ArcDegrees * Tick / NumTickIntervals;
					TArray<FVector2f> TickPoints = { MakeArcPoint(Center, OuterRadius - 2.5f, TickDegrees), MakeArcPoint(Center, OuterRadius, TickDegrees) };
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, PaintGeometry, MoveTemp(TickPoints), DrawEffects, (bIsMajorTick ? MajorTickColor : MinorTickColor) * Tint, true, bIsMajorTick ? 1.0f : 0.75f);
				}

				if (ValueDegrees > StartDegrees)
				{
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, PaintGeometry, MakeArcPoints(Center, ArcRadius, StartDegrees, ValueDegrees), DrawEffects, ValueLinearColor, true, 2.0f);
				}

				// MakeBox fills with the tint it is passed; the brush's own colour is not applied for us.
				const FVector2f DiscSize(DiscRadius * 2.0f, DiscRadius * 2.0f);
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(DiscSize, FSlateLayoutTransform(Center - DiscSize * 0.5f)), &DiscBrush, DrawEffects, DiscBrush.GetTint(InWidgetStyle) * Tint);

				TArray<FVector2f> PointerPoints = { Center, MakeArcPoint(Center, DiscRadius - 1.0f, ValueDegrees) };
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, PaintGeometry, MoveTemp(PointerPoints), DrawEffects, ValueLinearColor, true, 2.0f);

				return LayerId + 3;
			}

		private:
			void EndDrag()
			{
				if (bIsDragging)
				{
					bIsDragging = false;
					OnDragEnded.ExecuteIfBound();
				}
			}

			TAttribute<float> ArcPosition;
			TAttribute<FSlateColor> ValueColor;
			FOnFloatValueChanged OnArcPositionChanged;
			FSimpleDelegate OnDragEnded;
			FSimpleDelegate OnDragStarted;

			// Rounded to a circle at the dial's fixed size.
			FSlateRoundedBoxBrush DiscBrush = FSlateRoundedBoxBrush(FLinearColor(FColor(0x0F, 0x0F, 0x0F)), DialSize * 0.5f - 9.0f, FLinearColor(FColor(0x3A, 0x3A, 0x3A)), 1.0f);

			float DragPosition = 0.0f;
			float LastDragY = 0.0f;
			bool bIsDragging = false;
		};
	} // namespace ParameterKnobPrivate

	void SSubsonicParameterKnob::Construct(const FArguments& InArgs)
	{
		using namespace ParameterKnobPrivate;

		OnResetToDefault = InArgs._OnResetToDefault;
		OnValueTextCommitted = InArgs._OnValueTextCommitted;
		ValueText = InArgs._ValueText;

		const FSlateColor AccentColor = GetStyleColor("SubsonicEditor.Color.Accent");
		const FSlateColor EditedColor = GetStyleColor("SubsonicEditor.Color.Edited");
		const TAttribute<bool> IsEdited = InArgs._IsEdited;

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(ColumnWidth)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(DialSize)
					.HeightOverride(DialSize)
					[
						SNew(SKnobDial)
						.ArcPosition(InArgs._ArcPosition)
						.ValueColor_Lambda([IsEdited, AccentColor, EditedColor]()
						{
							return IsEdited.Get(false) ? EditedColor : AccentColor;
						})
						.OnArcPositionChanged(InArgs._OnArcPositionChanged)
						.OnDragEnded(InArgs._OnDragEnded)
						.OnDragStarted(InArgs._OnDragStarted)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, 1.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.ColorAndOpacity_Lambda([IsEdited, EditedColor]()
					{
						return IsEdited.Get(false) ? EditedColor : FSlateColor::UseSubduedForeground();
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
					.Text(InArgs._Caption.ToUpper())
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SAssignNew(ValueTextBox, SEditableText)
					.ClearKeyboardFocusOnCommit(true)
					.ColorAndOpacity_Lambda([IsEdited, EditedColor]()
					{
						return IsEdited.Get(false) ? EditedColor : FSlateColor::UseForeground();
					})
					.Font(FCoreStyle::GetDefaultFontStyle("Mono", 7))
					.IsReadOnly_Lambda([this]()
					{
						return !IsEnabled();
					})
					.Justification(ETextJustify::Center)
					.OnTextCommitted(this, &SSubsonicParameterKnob::HandleValueTextCommitted)
					.RevertTextOnEscape(true)
					.SelectAllTextWhenFocused(true)
					.Text(ValueText)
				]
			]
		];
	}

	FReply SSubsonicParameterKnob::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && MouseEvent.IsControlDown())
		{
			if (IsEnabled())
			{
				OnResetToDefault.ExecuteIfBound();
			}

			return FReply::Handled();
		}

		// Claimed so the row, and the list's right-drag scrolling, never see the press the menu opens on.
		return MouseEvent.GetEffectingButton() == EKeys::RightMouseButton ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicParameterKnob::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
		{
			return FReply::Unhandled();
		}

		const FWidgetPath WidgetPath = MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath();
		FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MakeContextMenu(), MouseEvent.GetScreenSpacePosition(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
		return FReply::Handled();
	}

	void SSubsonicParameterKnob::HandleValueTextCommitted(const FText& Text, ETextCommit::Type CommitType)
	{
		// Leaving the readout commits too, and its rounded text would otherwise write the rounding back.
		if (CommitType != ETextCommit::OnCleared && IsEnabled() && !Text.EqualTo(ValueText.Get()))
		{
			OnValueTextCommitted.ExecuteIfBound(Text, CommitType);
		}

		// An editable text re-reads its binding only when the bound text changes, so a commit that wrote nothing
		// would leave the typed text showing.
		ValueTextBox->SetText(ValueText);
	}

	TSharedRef<SWidget> SSubsonicParameterKnob::MakeContextMenu()
	{
		FMenuBuilder MenuBuilder(true /* bInShouldCloseWindowAfterMenuSelection */, nullptr);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("ResetToDefault", "Reset to Default"),
			LOCTEXT("ResetToDefault_Tooltip", "Return this value to its default. Ctrl+click the knob does the same."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this]()
				{
					OnResetToDefault.ExecuteIfBound();
				}),
				FCanExecuteAction::CreateSPLambda(this, [this]()
				{
					return IsEnabled();
				})));

		return MenuBuilder.MakeWidget();
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
