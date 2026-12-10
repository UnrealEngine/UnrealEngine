// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SPlayCheckInputDeck.h"
#include "PlayCheckModule.h"
#include "Algo/AllOf.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace PlayCheckInputDeck
{
	TAutoConsoleVariable<float> CVarScale(
		TEXT("capture.InputDisplay.Scale"),
		1.0f,
		TEXT("Size of PlayCheck's input display (the Deck), as a multiple of its designed size in viewport pixels (0.25..4, default 1). ")
		TEXT("The game's own UI scale is undone, so 1 is the same pixel size in every window."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarTestPattern(
		TEXT("capture.InputDisplay.TestPattern"),
		0,
		TEXT("For tests only. 1 draws the input display as flat test colours a test can count in captured pixels: the panel ")
		TEXT("(128,0,128), idle controls (0,255,255), held or struck controls (255,0,255), after-effects (255,255,0) and ")
		TEXT("unregistered inputs (255,0,0), with no text, glow or anti-aliasing. 0 (default) draws the real display."),
		ECVF_Default);

	TAutoConsoleVariable<FString> CVarLabelStyle(
		TEXT("capture.InputDisplay.LabelStyle"),
		TEXT("name"),
		TEXT("How the input display labels an input. name (default): an action's own name without its IA_ prefix, underscores ")
		TEXT("as spaces (Look Mouse), and a key's short name (Space, LMB, LT). asset: the raw name (IA_Look_Mouse, SpaceBar). ")
		TEXT("both: \"Look Mouse (IA_Look_Mouse)\". role is accepted as name."),
		ECVF_Default);

	TAutoConsoleVariable<FString> CVarAnchor(
		TEXT("capture.InputDisplay.Anchor"),
		TEXT("bottom-left"),
		TEXT("Where the input display sits in each driven player's window: top-left, top, top-right, left, right, bottom-left ")
		TEXT("(default), bottom or bottom-right. The panel moves as one piece, kept capture.InputDisplay.OffsetX/OffsetY from the ")
		TEXT("anchored edges, and grows away from them."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarOffsetX(
		TEXT("capture.InputDisplay.OffsetX"),
		24,
		TEXT("Viewport pixels between the input display and the anchored left or right edge (0..4096, default 24). Ignored by ")
		TEXT("the top and bottom anchors, which centre the panel horizontally."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarOffsetY(
		TEXT("capture.InputDisplay.OffsetY"),
		24,
		TEXT("Viewport pixels between the input display and the anchored top or bottom edge (0..4096, default 24). Ignored by ")
		TEXT("the left and right anchors, which centre the panel vertically."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarMaxWidthFraction(
		TEXT("capture.InputDisplay.MaxWidthFraction"),
		0.45f,
		TEXT("The widest the input display may be, as a fraction of the viewport width (0.1..1, default 0.45). Button chips ")
		TEXT("narrow to fit, then the chip grid gains rows."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarMaxHeightFraction(
		TEXT("capture.InputDisplay.MaxHeightFraction"),
		0.4f,
		TEXT("The tallest the input display may be, as a fraction of the viewport height (0.1..1, default 0.4). When its button ")
		TEXT("chips cannot fit within this and MaxWidthFraction at capture.InputDisplay.MinChipWidth, the panel takes the shape ")
		TEXT("that spills least past the two."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarChipRows(
		TEXT("capture.InputDisplay.ChipRows"),
		3,
		TEXT("Rows of button chips the input display starts with, filled column by column (1..12, default 3). More are added ")
		TEXT("when chips would be narrower than capture.InputDisplay.MinChipWidth."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarMinChipWidth(
		TEXT("capture.InputDisplay.MinChipWidth"),
		80,
		TEXT("The narrowest a button chip of the input display may be, in viewport pixels at scale 1 (16..400, default 80, about ")
		TEXT("nine characters of label). Narrower than that the chip grid gains rows instead, or moves to a tier of its own."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarFontSize(
		TEXT("capture.InputDisplay.FontSize"),
		8.0f,
		TEXT("Font size of the input display's labels at scale 1 (4..32, default 8)."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarPanelOpacity(
		TEXT("capture.InputDisplay.PanelOpacity"),
		0.58f,
		TEXT("Opacity of the input display's backing panel (0..1, default 0.58)."),
		ECVF_Default);

	TAutoConsoleVariable<FString> CVarAccentColor(
		TEXT("capture.InputDisplay.AccentColor"),
		TEXT("FFC94A"),
		TEXT("The input display's accent colour as RRGGBB hex (default FFC94A, amber): held edges, strikes and after-effects."),
		ECVF_Default);

	// The designed sizes at scale 1, in viewport pixels: the approved sketch's Deck (sketch 002).
	constexpr float PanelPadding = 12.0f;
	constexpr float PanelRadius = 15.0f;
	constexpr float DiscRadius = 30.0f;
	constexpr float DiscSlot = 74.0f;
	constexpr float SliderSlot = 50.0f;
	constexpr float SliderWidth = 12.0f;
	constexpr float CaptionHeight = 30.0f;
	constexpr float GroupGap = 14.0f;
	constexpr float ChipHeight = 22.0f;
	constexpr float ChipRowGap = 4.0f;
	constexpr float ChipColumnGap = 6.0f;
	constexpr float MaxChipWidth = 104.0f;
	constexpr float RingGap = 4.0f;

	// The sketch's Amber HUD palette.
	const FLinearColor PanelStrongColor(FColor(12, 14, 18, 199));
	const FLinearColor InkColor(FColor(243, 245, 247));
	const FLinearColor InkDimColor(FColor(243, 245, 247, 117));
	const FLinearColor InkFaintColor(FColor(243, 245, 247, 46));
	const FLinearColor AccentInkColor(FColor(26, 20, 6));
	const FLinearColor WarnColor(FColor(255, 91, 77));

	// The test pattern's colours, as sRGB bytes so the same bytes reach the backbuffer.
	const FLinearColor TestPanelColor(FColor(128, 0, 128));
	const FLinearColor TestIdleColor(FColor(0, 255, 255));
	const FLinearColor TestLitColor(FColor(255, 0, 255));
	const FLinearColor TestAfterEffectColor(FColor(255, 255, 0));
	const FLinearColor TestUnregisteredColor(FColor(255, 0, 0));

	// The layers one paint draws on, back to front: one per pass rather than one per element, so Slate batches each pass.
	// Within a layer Slate draws its boxes before its lines whatever order they were made in, and merges same-sized boxes
	// across controls, so no two elements of one pass rely on their order.
	enum class EDeckLayer : int32
	{
		// The panel and every glow outside a control.
		Back = 1,
		// Control bodies and the boxes inside them.
		Fill,
		// Lines, and the boxes they draw over.
		Line,
		// Dots and level marks over the lines.
		Mark,
		// Slider outlines over their level marks.
		Edge,
		Text,
	};

	// Where SBox places content along one axis of its slot.
	enum class EDeckPlacement : uint8
	{
		Leading,
		Centre,
		Trailing,
	};

	FLinearColor WithAlpha(const FLinearColor& Color, const float Alpha)
	{
		return FLinearColor(Color.R, Color.G, Color.B, Color.A * FMath::Clamp(Alpha, 0.0f, 1.0f));
	}

	// Logs once per distinct value a look setting rejects; the setting then keeps its default.
	void WarnRejectedOnce(const TCHAR* const VariableName, const FString& Value, const TCHAR* const Expected)
	{
		check(IsInGameThread());
		static TSet<FString> WarnedValues;
		bool bAlreadyWarned = false;
		WarnedValues.Add(FString::Printf(TEXT("%s=%s"), VariableName, *Value), &bAlreadyWarned);
		if (!bAlreadyWarned)
		{
			UE_LOGF(LogPlayCheck, Warning, "%ls is '%ls', which is not %ls -- the input display keeps the default", VariableName, *Value, Expected);
		}
	}

	bool ParseAccentColor(const FString& Text, FLinearColor& OutColor)
	{
		const FString Trimmed = Text.TrimStartAndEnd().Replace(TEXT("#"), TEXT(""));
		if (Trimmed.Len() != 6 || !Algo::AllOf(Trimmed, [](const TCHAR Character) { return FChar::IsHexDigit(Character); }))
		{
			return false;
		}
		OutColor = FLinearColor(FColor::FromHex(Trimmed));
		return true;
	}

	bool IsDiscType(const EPlayCheckInputValueType ValueType)
	{
		return ValueType == EPlayCheckInputValueType::Axis2D || ValueType == EPlayCheckInputValueType::Axis3D;
	}

	int32 GetControlGroup(const FPlayCheckDeckControl& Control)
	{
		FPlayCheckRecordedInputDesc Desc;
		Desc.ValueType = Control.ValueType;
		Desc.bTriggerAxis = Control.bTriggerAxis;
		return UE::PlayCheck::GetInputDisplayGroup(Desc);
	}

	float PlaceOnAxis(const EDeckPlacement Placement, const float Before, const float After, const float Size, const float Frame)
	{
		switch (Placement)
		{
		case EDeckPlacement::Leading:
			return Before;
		case EDeckPlacement::Trailing:
			return Frame - After - Size;
		case EDeckPlacement::Centre:
			return Before + (Frame - Before - After - Size) * 0.5f;
		}
		checkNoEntry();
		return Before;
	}

	TArray<FVector2f> MakeCirclePoints(const FVector2f Center, const float Radius, const int32 Segments = 40)
	{
		TArray<FVector2f> Points;
		Points.Reserve(Segments + 1);
		for (int32 Segment = 0; Segment <= Segments; ++Segment)
		{
			const float Angle = 2.0f * UE_PI * static_cast<float>(Segment) / static_cast<float>(Segments);
			Points.Add(Center + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
		return Points;
	}

	TArray<FVector2f> MakeRectPoints(const FSlateRect& Rect)
	{
		return { FVector2f(Rect.Left, Rect.Top), FVector2f(Rect.Right, Rect.Top), FVector2f(Rect.Right, Rect.Bottom),
			FVector2f(Rect.Left, Rect.Bottom), FVector2f(Rect.Left, Rect.Top) };
	}

	FVector2f GetDiscCenter(const FSlateRect& Slot, const float Scale)
	{
		return FVector2f((Slot.Left + Slot.Right) * 0.5f, Slot.Top + DiscRadius * Scale);
	}

	float GetChipTextLeft(const FSlateRect& Slot)
	{
		return Slot.Left + Slot.GetSize2f().Y * 0.85f;
	}

	// The gap (at scale 1) a lit chip's key caption keeps from its label.
	constexpr float ChipCaptionGap = 4.0f;

	float GetChipLabelRoom(const FSlateRect& Slot, const float Scale)
	{
		return Slot.Right - GetChipTextLeft(Slot) - 6.0f * Scale;
	}

	// Everything one OnPaint draws with.
	struct FDeckPainter
	{
		const FGeometry& Geometry;
		FSlateWindowElementList& DrawElements;
		// The layer the Deck was given; each pass draws on its own layer above it.
		int32 BaseLayerId = 0;
		float Scale = 1.0f;
		const FSlateFontInfo& LabelFont;
		const FSlateFontInfo& ValueFont;
		float LabelLineHeight = 0.0f;
		// The opacity the Deck is painted at (its widget style's, e.g. the live display fading out); every colour is scaled by it.
		float Opacity = 1.0f;

		int32 GetLayer(const EDeckLayer Layer) const
		{
			return BaseLayerId + static_cast<int32>(Layer);
		}

		FLinearColor Faded(const FLinearColor& Color) const
		{
			return Color.CopyWithNewOpacity(Color.A * Opacity);
		}

		// A rounded box filling Rect, its outline drawn inside it.
		void Box(const EDeckLayer Layer, const FSlateRect& Rect, const float Radius, const FLinearColor& Fill,
			const FLinearColor& Outline = FLinearColor::Transparent, const float OutlineWidth = 0.0f) const
		{
			// MakeBox takes the fill as its tint and never applies the brush's own; the outline colour is the brush's.
			const FSlateRoundedBoxBrush Brush(FLinearColor::White, Radius, Faded(Outline), OutlineWidth);
			FSlateDrawElement::MakeBox(DrawElements, GetLayer(Layer),
				Geometry.ToPaintGeometry(Rect.GetSize2f(), FSlateLayoutTransform(Rect.GetTopLeft2f())), &Brush, ESlateDrawEffect::None, Faded(Fill));
		}

		// A flat, unrounded box, for the test pattern.
		void FlatBox(const EDeckLayer Layer, const FSlateRect& Rect, const FLinearColor& Color) const
		{
			FSlateDrawElement::MakeBox(DrawElements, GetLayer(Layer),
				Geometry.ToPaintGeometry(Rect.GetSize2f(), FSlateLayoutTransform(Rect.GetTopLeft2f())),
				FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Faded(Color));
		}

		void Circle(const EDeckLayer Layer, const FVector2f Center, const float Radius, const FLinearColor& Fill,
			const FLinearColor& Outline = FLinearColor::Transparent, const float OutlineWidth = 0.0f) const
		{
			Box(Layer, FSlateRect(Center - FVector2f(Radius), Center + FVector2f(Radius)), Radius, Fill, Outline, OutlineWidth);
		}

		void Lines(TArray<FVector2f> Points, const FLinearColor& Color, const float Thickness, const bool bDashed = false) const
		{
			if (bDashed)
			{
				FSlateDrawElement::MakeDashedLines(DrawElements, GetLayer(EDeckLayer::Line), Geometry.ToPaintGeometry(), MoveTemp(Points),
					ESlateDrawEffect::None, Faded(Color), Thickness, 4.0f * Scale);
				return;
			}
			FSlateDrawElement::MakeLines(DrawElements, GetLayer(EDeckLayer::Line), Geometry.ToPaintGeometry(), MoveTemp(Points),
				ESlateDrawEffect::None, Faded(Color), true, Thickness);
		}

		void Text(const FString& InText, const FVector2f Position, const FSlateFontInfo& Font, const FLinearColor& Color) const
		{
			FSlateDrawElement::MakeText(DrawElements, GetLayer(EDeckLayer::Text),
				Geometry.ToPaintGeometry(FVector2f(1.0f, 1.0f), FSlateLayoutTransform(Position)), InText, Font, ESlateDrawEffect::None, Faded(Color));
		}
	};

	const TCHAR* const Ellipsis = TEXT("\u2026");

	bool IsWordBreak(const TCHAR Character)
	{
		return Character == TEXT(' ') || Character == TEXT('_');
	}

	// The first space or underscore in Text, INDEX_NONE when there is none.
	int32 FindFirstWordBreak(const FString& Text)
	{
		for (int32 CharacterIndex = 0; CharacterIndex < Text.Len(); ++CharacterIndex)
		{
			if (IsWordBreak(Text[CharacterIndex]))
			{
				return CharacterIndex;
			}
		}
		return INDEX_NONE;
	}

	// Shortens Text until it fits MaxWidth. A name of words joined by spaces or underscores first drops whole words from its
	// front, which names that differ only at their end share (Weapon Fire, Weapon Reload), marking the cut with a leading
	// ellipsis; what still does not fit loses letters from its end.
	FString FitText(const FString& Text, const float MaxWidth, const TFunctionRef<float(const FString&)> Measure)
	{
		const auto Fits = [MaxWidth, &Measure](const FString& Candidate) { return Measure(Candidate) <= MaxWidth; };
		if (Fits(Text))
		{
			return Text;
		}
		FString Kept = Text;
		FString Cut;
		int32 BreakIndex = FindFirstWordBreak(Kept);
		for (; BreakIndex != INDEX_NONE && BreakIndex < Kept.Len() - 1; BreakIndex = FindFirstWordBreak(Kept))
		{
			Kept.RightChopInline(BreakIndex + 1);
			Cut = Ellipsis;
			if (Fits(Cut + Kept))
			{
				return Cut + Kept;
			}
		}
		while (Kept.Len() > 1)
		{
			Kept.LeftChopInline(1);
			const FString Candidate = Cut + Kept + Ellipsis;
			if (Fits(Candidate))
			{
				return Candidate;
			}
		}
		return Cut + Kept;
	}

	// Text's head kept and its end trimmed: the longest prefix that fits with a trailing ellipsis, then, with bKeepLastWord,
	// the last word after that ellipsis. The bare ellipsis-ended first letter when nothing fits.
	FString FitTextHead(const FString& Text, const float MaxWidth, const TFunctionRef<float(const FString&)> Measure, const bool bKeepLastWord)
	{
		FString LastWord;
		int32 HeadEnd = Text.Len() - 1;
		if (bKeepLastWord)
		{
			const int32 LastBreak = Text.FindLastCharByPredicate(IsWordBreak);
			if (LastBreak != INDEX_NONE && LastBreak < Text.Len() - 1)
			{
				LastWord = Text.RightChop(LastBreak + 1);
				HeadEnd = LastBreak;
			}
		}
		for (int32 HeadLength = HeadEnd; HeadLength >= 1; --HeadLength)
		{
			const FString Candidate = Text.Left(HeadLength).TrimEnd() + Ellipsis + LastWord;
			if (Measure(Candidate) <= MaxWidth)
			{
				return Candidate;
			}
		}
		return Text.Left(1) + Ellipsis;
	}

	// A key caption whole when it fits MaxWidth, else its head with a trailing ellipsis while that keeps at least three
	// letters, else empty: a caption cut to a letter or two names no key.
	FString FitKeyCaption(const FString& Caption, const float MaxWidth, const TFunctionRef<float(const FString&)> Measure)
	{
		constexpr int32 MinCaptionLetters = 3;
		if (Measure(Caption) <= MaxWidth)
		{
			return Caption;
		}
		const FString Head = FitTextHead(Caption, MaxWidth, Measure, false);
		const bool bKeepsEnough = Head.Len() - FCString::Strlen(Ellipsis) >= MinCaptionLetters && Measure(Head) <= MaxWidth;
		return bKeepsEnough ? Head : FString();
	}

	FString FormatValue(const FPlayCheckDeckControl& Control, const FVector& Value)
	{
		if (IsDiscType(Control.ValueType))
		{
			return FString::Printf(TEXT("%.2f, %.2f"), Value.X, Value.Y);
		}
		return FString::Printf(TEXT("%.2f"), Value.X);
	}

	FLinearColor GetTestPatternColor(const FPlayCheckDeckControlState& State)
	{
		if (State.bUnregistered)
		{
			return TestUnregisteredColor;
		}
		if (State.bHeld || State.Strike > 0.0f)
		{
			return TestLitColor;
		}
		if (State.AfterEffect > 0.0f)
		{
			return TestAfterEffectColor;
		}
		return TestIdleColor;
	}

	// Caption under a disc or slider: the label, and beneath it IGNORED, or the driving key with the held value when both fit
	// the slot (the key alone when they do not), or the held value.
	void PaintCaption(const FDeckPainter& Painter, const FSlateRect& Slot, const float CaptionTop, const FPlayCheckDeckPlacedPaint& Paint,
		const FPlayCheckDeckControl& Control, const FPlayCheckDeckControlState& State)
	{
		const float CenterX = (Slot.Left + Slot.Right) * 0.5f;
		const bool bActive = State.bHeld || State.Strike > 0.0f;
		Painter.Text(Paint.Label, FVector2f(CenterX - Paint.LabelWidth * 0.5f, CaptionTop), Painter.LabelFont, bActive ? InkColor : InkDimColor);
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const auto MeasureValue = [&FontMeasure, &Painter](const FString& Text) { return static_cast<float>(FontMeasure->Measure(Text, Painter.ValueFont).X); };
		FString ValueText;
		if (State.bUnregistered)
		{
			ValueText = TEXT("IGNORED");
		}
		else if (!State.KeyCaption.IsEmpty())
		{
			const float Room = Slot.GetSize2f().X - 4.0f * Painter.Scale;
			const FString WithValue = State.bHeld ? FString::Printf(TEXT("%s %s"), *State.KeyCaption, *FormatValue(Control, State.Value)) : FString();
			ValueText = !WithValue.IsEmpty() && MeasureValue(WithValue) <= Room ? WithValue : FitKeyCaption(State.KeyCaption, Room, MeasureValue);
		}
		else if (State.bHeld)
		{
			ValueText = FormatValue(Control, State.Value);
		}
		if (!ValueText.IsEmpty())
		{
			Painter.Text(ValueText, FVector2f(CenterX - MeasureValue(ValueText) * 0.5f, CaptionTop + Painter.LabelLineHeight),
				Painter.ValueFont, State.bUnregistered ? WarnColor : InkDimColor);
		}
	}

	void PaintDisc(const FDeckPainter& Painter, const FSlateRect& Slot, const FPlayCheckDeckPlacedPaint& Paint, const FPlayCheckDeckControl& Control,
		const FPlayCheckDeckControlState& State, const FPlayCheckDeckSettings& Settings)
	{
		const float Scale = Painter.Scale;
		const float Radius = DiscRadius * Scale;
		const FVector2f Center = GetDiscCenter(Slot, Scale);
		const FLinearColor Hot = State.bUnregistered ? WarnColor : Settings.Accent;
		const bool bIdle = !State.bHeld && State.Strike <= 0.0f && State.AfterEffect <= 0.0f;
		const float IdleAlpha = bIdle ? 0.6f : 1.0f;
		const float Reach = Radius * 0.7f;

		if (State.Strike > 0.0f)
		{
			Painter.Circle(EDeckLayer::Back, Center, Radius + 9.0f * Scale, WithAlpha(Hot, 0.12f));
			Painter.Circle(EDeckLayer::Back, Center, Radius + 5.0f * Scale, WithAlpha(Hot, 0.22f));
		}
		Painter.Circle(EDeckLayer::Fill, Center, Radius, WithAlpha(PanelStrongColor, IdleAlpha), WithAlpha(InkFaintColor, IdleAlpha), 1.5f * Scale);
		const float Cross = Radius * 0.55f;
		Painter.Lines({ Center - FVector2f(Cross, 0.0f), Center + FVector2f(Cross, 0.0f) }, WithAlpha(InkFaintColor, IdleAlpha), 1.0f * Scale);
		Painter.Lines({ Center - FVector2f(0.0f, Cross), Center + FVector2f(0.0f, Cross) }, WithAlpha(InkFaintColor, IdleAlpha), 1.0f * Scale);

		if (State.AfterEffect > 0.0f)
		{
			Painter.Lines(Paint.OuterRing, WithAlpha(Hot, 0.45f * State.AfterEffect), 2.0f * Scale, State.bBetween);
		}
		if (State.bHeld)
		{
			const bool bStrike = State.Strike > 0.0f;
			// The dot stays on the disc however far the value reaches (a direct turn rate in degrees per second, a mouse-style
			// delta); the caption shows the value itself.
			const FVector2f Direction(static_cast<float>(State.Value.X), -static_cast<float>(State.Value.Y));
			const FVector2f Dot = Center + (Direction.SizeSquared() > 1.0f ? Direction.GetSafeNormal() : Direction) * Reach;
			Painter.Lines(Paint.Ring, Hot, (bStrike ? 3.5f : 2.0f) * Scale);
			Painter.Lines({ Center, Dot }, Hot, 3.0f * Scale);
			if (bStrike)
			{
				Painter.Circle(EDeckLayer::Mark, Dot, 15.0f * Scale, WithAlpha(Hot, 0.25f));
			}
			Painter.Circle(EDeckLayer::Mark, Dot, (bStrike ? 10.0f : 8.0f) * Scale, Hot);
		}
		else
		{
			Painter.Circle(EDeckLayer::Mark, Center, 3.0f * Scale, InkDimColor);
		}
		if (State.Strike > 0.0f)
		{
			Painter.Lines(Paint.OuterRing, WithAlpha(Hot, 0.85f), 2.5f * Scale, State.bBetween);
		}
		PaintCaption(Painter, Slot, Slot.Top + Radius * 2.0f + 4.0f * Scale, Paint, Control, State);
	}

	void PaintSlider(const FDeckPainter& Painter, const FSlateRect& Slot, const FPlayCheckDeckPlacedPaint& Paint, const FPlayCheckDeckControl& Control,
		const FPlayCheckDeckControlState& State, const FPlayCheckDeckSettings& Settings)
	{
		const float Scale = Painter.Scale;
		const FLinearColor Hot = State.bUnregistered ? WarnColor : Settings.Accent;
		const bool bIdle = !State.bHeld && State.Strike <= 0.0f && State.AfterEffect <= 0.0f;
		const float IdleAlpha = bIdle ? 0.6f : 1.0f;
		const bool bBipolar = !Control.bTriggerAxis;
		const float Width = SliderWidth * Scale;
		const float Top = Slot.Top + 2.0f * Scale;
		const float Height = DiscRadius * 2.0f * Scale - 4.0f * Scale;
		const float Left = (Slot.Left + Slot.Right) * 0.5f - Width * 0.5f;
		const FSlateRect Track(Left, Top, Left + Width, Top + Height);
		const float Base = bBipolar ? Top + Height * 0.5f : Top + Height;
		const bool bStrike = State.Strike > 0.0f;

		if (State.AfterEffect > 0.0f)
		{
			const float Grow = RingGap * Scale;
			Painter.Box(EDeckLayer::Back, FSlateRect(Track.Left - Grow, Track.Top - Grow, Track.Right + Grow, Track.Bottom + Grow), Width * 0.5f + Grow,
				FLinearColor::Transparent, WithAlpha(Hot, 0.45f * State.AfterEffect), 2.0f * Scale);
		}
		if (bStrike)
		{
			const float Grow = 5.0f * Scale;
			Painter.Box(EDeckLayer::Back, FSlateRect(Track.Left - Grow, Track.Top - Grow, Track.Right + Grow, Track.Bottom + Grow), Width * 0.5f + Grow,
				WithAlpha(Hot, 0.2f));
		}
		// Slate merges same-sized boxes of one layer across sliders, so boxes that must stack go on different layers: the
		// track and its centre line, then the level fill under the lines (a layer draws its boxes before its lines), then the
		// level mark, then the track's outline over it.
		Painter.Box(EDeckLayer::Fill, Track, Width * 0.5f, WithAlpha(PanelStrongColor, IdleAlpha));
		if (bBipolar)
		{
			Painter.Box(EDeckLayer::Fill, FSlateRect(Track.Left - 2.0f * Scale, Base - 0.75f * Scale, Track.Right + 2.0f * Scale, Base + 0.75f * Scale), 0.0f,
				InkDimColor);
		}
		if (State.bHeld)
		{
			const float Level = FMath::Clamp(static_cast<float>(State.Value.X), bBipolar ? -1.0f : 0.0f, 1.0f);
			const float LevelY = bBipolar ? Top + Height * 0.5f - Level * Height * 0.5f : Top + Height - Level * Height;
			const float FillTop = FMath::Min(LevelY, Base);
			const float FillBottom = FMath::Max(FMath::Max(LevelY, Base), FillTop + 2.0f * Scale);
			Painter.Box(EDeckLayer::Line, FSlateRect(Track.Left, FillTop, Track.Right, FillBottom), Width * 0.5f, Hot);
			Painter.Box(EDeckLayer::Mark, FSlateRect(Track.Left - 4.0f * Scale, LevelY - 2.0f * Scale, Track.Right + 4.0f * Scale, LevelY + 2.0f * Scale),
				2.0f * Scale, bStrike ? Hot : InkColor);
		}
		Painter.Box(EDeckLayer::Edge, Track, Width * 0.5f, FLinearColor::Transparent, State.bHeld ? Hot : WithAlpha(InkFaintColor, IdleAlpha),
			(bStrike ? 3.0f : 1.5f) * Scale);
		if (State.bBetween && (bStrike || State.AfterEffect > 0.0f))
		{
			const float Grow = 3.0f * Scale;
			Painter.Lines(MakeRectPoints(FSlateRect(Track.Left - Grow, Track.Top - Grow, Track.Right + Grow, Track.Bottom + Grow)), Hot, 1.5f * Scale, true);
		}
		PaintCaption(Painter, Slot, Slot.Top + DiscRadius * 2.0f * Scale + 4.0f * Scale, Paint, Control, State);
	}

	// A chip always draws the label SetContent fitted, so a label never changes as the chip lights. While a key drives the
	// chip, its caption sits right-aligned in the room the label leaves, as FitKeyCaption fits it, or is left out.
	void PaintChip(const FDeckPainter& Painter, const FSlateRect& Slot, const FPlayCheckDeckPlacedPaint& Paint, const FPlayCheckDeckControlState& State,
		const FPlayCheckDeckSettings& Settings)
	{
		const float Scale = Painter.Scale;
		const FLinearColor Hot = State.bUnregistered ? WarnColor : Settings.Accent;
		const bool bStrike = State.Strike > 0.0f;
		const float Height = Slot.GetSize2f().Y;
		const float Radius = FMath::Min(Height * 0.5f, 12.0f * Scale);

		if (bStrike)
		{
			const float Glow = 4.0f * Scale;
			Painter.Box(EDeckLayer::Back, FSlateRect(Slot.Left - Glow * 2.0f, Slot.Top - Glow * 2.0f, Slot.Right + Glow * 2.0f, Slot.Bottom + Glow * 2.0f),
				Radius + Glow * 2.0f, WithAlpha(Hot, 0.12f));
			Painter.Box(EDeckLayer::Back, FSlateRect(Slot.Left - Glow, Slot.Top - Glow, Slot.Right + Glow, Slot.Bottom + Glow), Radius + Glow, WithAlpha(Hot, 0.25f));
		}
		FLinearColor Ink = InkDimColor;
		FLinearColor DotColor = InkFaintColor;
		if (State.bHeld || bStrike)
		{
			Painter.Box(EDeckLayer::Fill, Slot, Radius, bStrike ? Hot : PanelStrongColor, WithAlpha(Hot, bStrike ? 1.0f : 0.8f), (bStrike ? 2.5f : 1.5f) * Scale);
			Ink = bStrike ? AccentInkColor : InkColor;
			DotColor = bStrike ? AccentInkColor : Hot;
		}
		else if (State.AfterEffect > 0.0f)
		{
			Painter.Box(EDeckLayer::Fill, Slot, Radius, WithAlpha(PanelStrongColor, 0.45f), WithAlpha(Hot, 0.75f * State.AfterEffect), 1.8f * Scale);
			Ink = WithAlpha(InkColor, 0.45f + 0.5f * State.AfterEffect);
			DotColor = WithAlpha(Hot, State.AfterEffect);
		}
		else
		{
			Painter.Box(EDeckLayer::Fill, Slot, Radius, WithAlpha(PanelStrongColor, 0.45f), State.bUnregistered ? WarnColor : InkFaintColor, 1.0f * Scale);
		}
		if (State.bBetween && (bStrike || State.AfterEffect > 0.0f))
		{
			const float Inset = 2.0f * Scale;
			Painter.Lines(MakeRectPoints(FSlateRect(Slot.Left - Inset, Slot.Top - Inset, Slot.Right + Inset, Slot.Bottom + Inset)), Hot, 1.5f * Scale, true);
		}

		const float CenterY = (Slot.Top + Slot.Bottom) * 0.5f;
		Painter.Circle(EDeckLayer::Mark, FVector2f(Slot.Left + Height * 0.5f, CenterY), Height * 0.15f, DotColor);
		const float TextLeft = GetChipTextLeft(Slot);
		Painter.Text(Paint.Label, FVector2f(TextLeft, CenterY - Painter.LabelLineHeight * 0.5f), Painter.LabelFont, Ink);
		const float CaptionRoom = GetChipLabelRoom(Slot, Scale) - Paint.LabelWidth - ChipCaptionGap * Scale;
		if (State.KeyCaption.IsEmpty() || CaptionRoom <= 0.0f)
		{
			return;
		}
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const auto MeasureValue = [&FontMeasure, &Painter](const FString& Text) { return static_cast<float>(FontMeasure->Measure(Text, Painter.ValueFont).X); };
		const FString Caption = FitKeyCaption(State.KeyCaption, CaptionRoom, MeasureValue);
		if (Caption.IsEmpty())
		{
			return;
		}
		const float CaptionWidth = MeasureValue(Caption);
		const float ValueLineHeight = FontMeasure->GetMaxCharacterHeight(Painter.ValueFont);
		Painter.Text(Caption, FVector2f(Slot.Right - 6.0f * Scale - CaptionWidth, CenterY - ValueLineHeight * 0.5f), Painter.ValueFont, WithAlpha(Ink, 0.75f));
	}
}

// ============================================================================
// Settings, layout, labels and placement
// ============================================================================

FPlayCheckDeckSettings FPlayCheckDeckSettings::FromConsoleVariables()
{
	using namespace PlayCheckInputDeck;
	FPlayCheckDeckSettings Settings;
	Settings.Scale = FMath::Clamp(CVarScale.GetValueOnGameThread(), 0.25f, 4.0f);
	Settings.bTestPattern = CVarTestPattern.GetValueOnGameThread() != 0;
	const FString LabelStyleText = CVarLabelStyle.GetValueOnGameThread();
	if (!UE::PlayCheck::ParseInputLabelStyle(LabelStyleText, Settings.LabelStyle))
	{
		WarnRejectedOnce(TEXT("capture.InputDisplay.LabelStyle"), LabelStyleText, TEXT("name, asset or both"));
	}
	const FString AnchorText = CVarAnchor.GetValueOnGameThread();
	if (!UE::PlayCheck::ParseDeckAnchor(AnchorText, Settings.Anchor))
	{
		WarnRejectedOnce(TEXT("capture.InputDisplay.Anchor"), AnchorText, TEXT("top-left, top, top-right, left, right, bottom-left, bottom or bottom-right"));
	}
	Settings.Offset = FVector2f(static_cast<float>(FMath::Clamp(CVarOffsetX.GetValueOnGameThread(), 0, 4096)),
		static_cast<float>(FMath::Clamp(CVarOffsetY.GetValueOnGameThread(), 0, 4096)));
	Settings.MaxWidthFraction = FMath::Clamp(CVarMaxWidthFraction.GetValueOnGameThread(), 0.1f, 1.0f);
	Settings.MaxHeightFraction = FMath::Clamp(CVarMaxHeightFraction.GetValueOnGameThread(), 0.1f, 1.0f);
	Settings.ChipRows = FMath::Clamp(CVarChipRows.GetValueOnGameThread(), 1, 12);
	Settings.MinChipWidth = static_cast<float>(FMath::Clamp(CVarMinChipWidth.GetValueOnGameThread(), 16, 400));
	Settings.FontSize = FMath::Clamp(CVarFontSize.GetValueOnGameThread(), 4.0f, 32.0f);
	Settings.PanelOpacity = FMath::Clamp(CVarPanelOpacity.GetValueOnGameThread(), 0.0f, 1.0f);
	const FString AccentText = CVarAccentColor.GetValueOnGameThread();
	if (!ParseAccentColor(AccentText, Settings.Accent))
	{
		WarnRejectedOnce(TEXT("capture.InputDisplay.AccentColor"), AccentText, TEXT("an RRGGBB hex colour"));
	}
	return Settings;
}

FPlayCheckDeckLayout UE::PlayCheck::BuildDeckLayout(const TConstArrayView<FPlayCheckDeckControl> Controls, const FVector2f AvailableSize,
	const FPlayCheckDeckSettings& Settings)
{
	using namespace PlayCheckInputDeck;
	const float Scale = Settings.Scale;
	FPlayCheckDeckLayout Layout;
	Layout.Scale = Scale;

	TArray<int32> Order;
	Order.Reserve(Controls.Num());
	for (int32 ControlIndex = 0; ControlIndex < Controls.Num(); ++ControlIndex)
	{
		Order.Add(ControlIndex);
	}
	Order.StableSort([&Controls](const int32 First, const int32 Second)
	{
		const int32 FirstGroup = GetControlGroup(Controls[First]);
		const int32 SecondGroup = GetControlGroup(Controls[Second]);
		return FirstGroup != SecondGroup ? FirstGroup < SecondGroup : Controls[First].DeclarationIndex < Controls[Second].DeclarationIndex;
	});

	TArray<int32> Discs;
	TArray<int32> Sliders;
	TArray<int32> Chips;
	for (const int32 ControlIndex : Order)
	{
		const int32 Group = GetControlGroup(Controls[ControlIndex]);
		(Group == 0 ? Discs : Group == 3 ? Chips : Sliders).Add(ControlIndex);
	}

	const float Padding = PanelPadding * Scale;
	const float Gap = GroupGap * Scale;
	const float AnalogWidth = Discs.Num() * DiscSlot * Scale + Sliders.Num() * SliderSlot * Scale + (!Discs.IsEmpty() && !Sliders.IsEmpty() ? Gap : 0.0f);
	const float BodyHeight = AnalogWidth > 0.0f ? (DiscRadius * 2.0f + CaptionHeight) * Scale : 0.0f;
	const float MaxWidth = AvailableSize.X > 0.0f ? AvailableSize.X * Settings.MaxWidthFraction : TNumericLimits<float>::Max();
	const float MaxHeight = AvailableSize.Y > 0.0f ? AvailableSize.Y * Settings.MaxHeightFraction : TNumericLimits<float>::Max();
	const float RowHeight = ChipHeight * Scale;
	const float RowGap = ChipRowGap * Scale;
	const float ColumnGap = ChipColumnGap * Scale;
	const float MinimumChipWidth = Settings.MinChipWidth * Scale;

	// One way of fitting the chip grid: beside the discs and sliders, or stacked in a tier of its own across the panel.
	struct FGridFit
	{
		int32 Rows = 0;
		float ChipWidth = 0.0f;
		FVector2f GridSize = FVector2f::ZeroVector;
		FVector2f PanelSize = FVector2f::ZeroVector;
		// How far the panel spills past the share of the viewport it may take, as a fraction of each share.
		float Overflow = 0.0f;
	};
	const auto FitGrid = [&](const bool bStacked) -> FGridFit
	{
		const float AvailableForGrid = bStacked ? MaxWidth - Padding * 2.0f : MaxWidth - Padding * 2.0f - AnalogWidth - (AnalogWidth > 0.0f ? Gap : 0.0f);
		FGridFit Best;
		// Never fewer than the configured rows, even for fewer chips, so a chip added later never changes the grid's height
		// and moves the chips already placed.
		for (int32 Rows = Settings.ChipRows; Rows <= FMath::Max(Settings.ChipRows, Chips.Num()); ++Rows)
		{
			const int32 Columns = FMath::DivideAndRoundUp(Chips.Num(), Rows);
			FGridFit Candidate;
			Candidate.Rows = Rows;
			Candidate.ChipWidth = FMath::Max(FMath::Min(MaxChipWidth * Scale, (AvailableForGrid - (Columns - 1) * ColumnGap) / Columns), MinimumChipWidth);
			Candidate.GridSize = FVector2f(Columns * Candidate.ChipWidth + (Columns - 1) * ColumnGap, Rows * RowHeight + (Rows - 1) * RowGap);
			Candidate.PanelSize = bStacked
				? FVector2f(Padding * 2.0f + FMath::Max(AnalogWidth, Candidate.GridSize.X), Padding * 2.0f + BodyHeight + Gap + Candidate.GridSize.Y)
				: FVector2f(Padding * 2.0f + AnalogWidth + (AnalogWidth > 0.0f ? Gap : 0.0f) + Candidate.GridSize.X,
					Padding * 2.0f + FMath::Max(BodyHeight, Candidate.GridSize.Y));
			Candidate.Overflow = FMath::Max(0.0f, Candidate.PanelSize.X - MaxWidth) / MaxWidth + FMath::Max(0.0f, Candidate.PanelSize.Y - MaxHeight) / MaxHeight;
			if (Best.Rows == 0 || Candidate.Overflow < Best.Overflow - KINDA_SMALL_NUMBER)
			{
				Best = Candidate;
			}
			if (Candidate.Overflow <= 0.0f)
			{
				break;
			}
		}
		return Best;
	};

	FGridFit Grid;
	if (!Chips.IsEmpty())
	{
		Grid = FitGrid(false);
		// Discs and sliders wide enough to leave the grid beside them only chips under the minimum width, in a small
		// viewport, leave it room across the panel instead.
		if (AnalogWidth > 0.0f && Grid.Overflow > 0.0f)
		{
			const FGridFit Stacked = FitGrid(true);
			if (Stacked.Overflow < Grid.Overflow - KINDA_SMALL_NUMBER)
			{
				Grid = Stacked;
				Layout.bChipsStacked = true;
			}
		}
		Layout.Size = Grid.PanelSize;
	}
	else
	{
		Layout.Size = FVector2f(Padding * 2.0f + AnalogWidth, Padding * 2.0f + BodyHeight);
	}
	Layout.ChipRows = Grid.Rows;
	Layout.ChipWidth = Grid.ChipWidth;
	const float ContentTop = Padding;
	const float ContentBottom = Layout.Size.Y - Padding;

	// Each group sits against the edge the anchor holds, so a taller group added later does not move it on screen; a stacked
	// grid sits farther from that edge than the discs and sliders, so it grows away from it.
	const FPlayCheckDeckAlignment Alignment = GetDeckAlignment(Settings.Anchor, Settings.Offset);
	const bool bFromTop = Alignment.Vertical == VAlign_Top;
	const float AnalogTop = bFromTop ? ContentTop : ContentBottom - BodyHeight;
	float GridTop = bFromTop ? ContentTop : ContentBottom - Grid.GridSize.Y;
	const float AnalogSeparatorTop = Layout.bChipsStacked ? AnalogTop : ContentTop;
	const float AnalogSeparatorBottom = Layout.bChipsStacked ? AnalogTop + BodyHeight : ContentBottom;
	if (Layout.bChipsStacked)
	{
		GridTop = bFromTop ? ContentTop + BodyHeight + Gap : ContentTop;
		const float SeparatorY = bFromTop ? ContentTop + BodyHeight + Gap * 0.5f : ContentBottom - BodyHeight - Gap * 0.5f;
		Layout.Separators.Add({ FVector2f(Padding, SeparatorY), FVector2f(Layout.Size.X - Padding, SeparatorY) });
	}

	float Cursor = Padding;
	for (const int32 ControlIndex : Discs)
	{
		Layout.Placed.Add({ ControlIndex, EPlayCheckDeckWidget::Disc, FSlateRect(Cursor, AnalogTop, Cursor + DiscSlot * Scale, AnalogTop + BodyHeight) });
		Cursor += DiscSlot * Scale;
	}
	if (!Discs.IsEmpty() && !Sliders.IsEmpty())
	{
		Layout.Separators.Add({ FVector2f(Cursor + Gap * 0.5f, AnalogSeparatorTop), FVector2f(Cursor + Gap * 0.5f, AnalogSeparatorBottom) });
		Cursor += Gap;
	}
	for (const int32 ControlIndex : Sliders)
	{
		Layout.Placed.Add({ ControlIndex, EPlayCheckDeckWidget::Slider, FSlateRect(Cursor, AnalogTop, Cursor + SliderSlot * Scale, AnalogTop + BodyHeight) });
		Cursor += SliderSlot * Scale;
	}
	if (Layout.bChipsStacked)
	{
		Cursor = Padding;
	}
	else if (AnalogWidth > 0.0f && !Chips.IsEmpty())
	{
		Layout.Separators.Add({ FVector2f(Cursor + Gap * 0.5f, ContentTop), FVector2f(Cursor + Gap * 0.5f, ContentBottom) });
		Cursor += Gap;
	}
	for (int32 ChipIndex = 0; ChipIndex < Chips.Num(); ++ChipIndex)
	{
		const int32 Column = ChipIndex / Grid.Rows;
		const int32 Row = ChipIndex % Grid.Rows;
		const float Left = Cursor + Column * (Grid.ChipWidth + ColumnGap);
		const float Top = GridTop + Row * (RowHeight + RowGap);
		Layout.Placed.Add({ Chips[ChipIndex], EPlayCheckDeckWidget::Chip, FSlateRect(Left, Top, Left + Grid.ChipWidth, Top + RowHeight) });
	}

	// A right anchor holds the panel's right edge, so the controls run from it instead: the left-to-right placement mirrored.
	if (Alignment.Horizontal == HAlign_Right)
	{
		for (FPlayCheckDeckPlacedControl& Placed : Layout.Placed)
		{
			Placed.Rect = FSlateRect(Layout.Size.X - Placed.Rect.Right, Placed.Rect.Top, Layout.Size.X - Placed.Rect.Left, Placed.Rect.Bottom);
		}
		for (FPlayCheckDeckSeparator& Separator : Layout.Separators)
		{
			Separator = { FVector2f(Layout.Size.X - Separator.End.X, Separator.Start.Y), FVector2f(Layout.Size.X - Separator.Start.X, Separator.End.Y) };
		}
	}
	return Layout;
}

FString UE::PlayCheck::MakeInputLabel(const FString& InputName, const bool bKey, const EPlayCheckInputLabelStyle Style)
{
	switch (Style)
	{
	case EPlayCheckInputLabelStyle::Asset:
		return InputName;
	case EPlayCheckInputLabelStyle::Both:
	{
		const FString Name = MakeInputLabel(InputName, bKey, EPlayCheckInputLabelStyle::Name);
		return Name == InputName ? InputName : FString::Printf(TEXT("%s (%s)"), *Name, *InputName);
	}
	case EPlayCheckInputLabelStyle::Name:
	default:
		if (bKey)
		{
			return MakeKeyShortName(InputName);
		}
		FString Name = InputName.StartsWith(TEXT("IA_"), ESearchCase::CaseSensitive) ? InputName.RightChop(3) : InputName;
		Name.ReplaceCharInline(TEXT('_'), TEXT(' '));
		return Name;
	}
}

FString UE::PlayCheck::MakeKeyShortName(const FString& KeyName)
{
	// The engine's long names for gamepad keys depend on the platform, and its short ones are still long, so these are
	// PlayCheck's own.
	static const TMap<FKey, FString> ShortNames = {
		{ EKeys::Gamepad_FaceButton_Bottom, TEXT("A") },
		{ EKeys::Gamepad_FaceButton_Right, TEXT("B") },
		{ EKeys::Gamepad_FaceButton_Left, TEXT("X") },
		{ EKeys::Gamepad_FaceButton_Top, TEXT("Y") },
		{ EKeys::Gamepad_LeftShoulder, TEXT("LB") },
		{ EKeys::Gamepad_RightShoulder, TEXT("RB") },
		{ EKeys::Gamepad_LeftTrigger, TEXT("LT") },
		{ EKeys::Gamepad_LeftTriggerAxis, TEXT("LT") },
		{ EKeys::Gamepad_RightTrigger, TEXT("RT") },
		{ EKeys::Gamepad_RightTriggerAxis, TEXT("RT") },
		{ EKeys::Gamepad_LeftThumbstick, TEXT("L3") },
		{ EKeys::Gamepad_RightThumbstick, TEXT("R3") },
		{ EKeys::Gamepad_LeftX, TEXT("LS X") },
		{ EKeys::Gamepad_LeftY, TEXT("LS Y") },
		{ EKeys::Gamepad_RightX, TEXT("RS X") },
		{ EKeys::Gamepad_RightY, TEXT("RS Y") },
		{ EKeys::Gamepad_Left2D, TEXT("LS") },
		{ EKeys::Gamepad_Right2D, TEXT("RS") },
		{ EKeys::Gamepad_LeftStick_Up, TEXT("LS\u2191") },
		{ EKeys::Gamepad_LeftStick_Down, TEXT("LS\u2193") },
		{ EKeys::Gamepad_LeftStick_Left, TEXT("LS\u2190") },
		{ EKeys::Gamepad_LeftStick_Right, TEXT("LS\u2192") },
		{ EKeys::Gamepad_RightStick_Up, TEXT("RS\u2191") },
		{ EKeys::Gamepad_RightStick_Down, TEXT("RS\u2193") },
		{ EKeys::Gamepad_RightStick_Left, TEXT("RS\u2190") },
		{ EKeys::Gamepad_RightStick_Right, TEXT("RS\u2192") },
		{ EKeys::Gamepad_DPad_Up, TEXT("D\u2191") },
		{ EKeys::Gamepad_DPad_Down, TEXT("D\u2193") },
		{ EKeys::Gamepad_DPad_Left, TEXT("D\u2190") },
		{ EKeys::Gamepad_DPad_Right, TEXT("D\u2192") },
		{ EKeys::Gamepad_Special_Left, TEXT("View") },
		{ EKeys::Gamepad_Special_Right, TEXT("Menu") },
		{ EKeys::MiddleMouseButton, TEXT("MMB") },
		{ EKeys::ThumbMouseButton, TEXT("M4") },
		{ EKeys::ThumbMouseButton2, TEXT("M5") },
		{ EKeys::MouseWheelAxis, TEXT("Wheel") },
		{ EKeys::MouseScrollUp, TEXT("Wheel\u2191") },
		{ EKeys::MouseScrollDown, TEXT("Wheel\u2193") },
		{ EKeys::MouseX, TEXT("Mouse X") },
		{ EKeys::MouseY, TEXT("Mouse Y") },
		{ EKeys::Mouse2D, TEXT("Mouse") },
		{ EKeys::LeftShift, TEXT("LShift") },
		{ EKeys::RightShift, TEXT("RShift") },
		{ EKeys::LeftControl, TEXT("LCtrl") },
		{ EKeys::RightControl, TEXT("RCtrl") },
		{ EKeys::LeftAlt, TEXT("LAlt") },
		{ EKeys::RightAlt, TEXT("RAlt") },
		{ EKeys::BackSpace, TEXT("Bksp") },
	};
	const FKey Key{ FName(*KeyName) };
	if (const FString* const ShortName = ShortNames.Find(Key))
	{
		return *ShortName;
	}
	return Key.GetDisplayName(false).ToString();
}

FString UE::PlayCheck::MakeKeyCaption(const TConstArrayView<FString> KeyNames)
{
	TArray<FString> ShortNames;
	TArray<bool> Paired;
	Paired.Init(false, KeyNames.Num());
	for (int32 KeyIndex = 0; KeyIndex < KeyNames.Num(); ++KeyIndex)
	{
		if (Paired[KeyIndex])
		{
			continue;
		}
		FString ShortName;
		const FKey PairedKey = FKey(FName(*KeyNames[KeyIndex])).GetPairedAxisKey();
		if (PairedKey.IsValid())
		{
			// The other axis of the same pair, driven too, reads as the pair.
			for (int32 OtherIndex = KeyIndex + 1; OtherIndex < KeyNames.Num(); ++OtherIndex)
			{
				if (!Paired[OtherIndex] && KeyNames[OtherIndex] != KeyNames[KeyIndex] && FKey(FName(*KeyNames[OtherIndex])).GetPairedAxisKey() == PairedKey)
				{
					Paired[OtherIndex] = true;
					ShortName = MakeKeyShortName(PairedKey.GetFName().ToString());
					break;
				}
			}
		}
		if (ShortName.IsEmpty())
		{
			ShortName = MakeKeyShortName(KeyNames[KeyIndex]);
		}
		ShortNames.AddUnique(ShortName);
	}
	return FString::Join(ShortNames, TEXT("+"));
}

void UE::PlayCheck::FoldDeckControlState(FPlayCheckDeckControlState& Control, bool& bControlHoldsReading, const FPlayCheckDeckControlState& InputState,
	const bool bGameReading)
{
	if (InputState.bHeld)
	{
		if (!Control.bHeld)
		{
			Control.Value = InputState.Value;
			bControlHoldsReading = bGameReading;
		}
		else if (bGameReading && !bControlHoldsReading)
		{
			Control.Value = InputState.Value;
			bControlHoldsReading = true;
		}
		Control.bHeld = true;
	}
	Control.Strike = FMath::Max(Control.Strike, InputState.Strike);
	Control.AfterEffect = FMath::Max(Control.AfterEffect, InputState.AfterEffect);
	Control.bBetween |= InputState.bBetween;
	Control.bUnregistered |= InputState.bUnregistered;
}

TArray<FString> UE::PlayCheck::FitDeckLabels(const TConstArrayView<FString> Labels, const TConstArrayView<float> MaxWidths,
	const TFunctionRef<float(const FString&)> Measure)
{
	using namespace PlayCheckInputDeck;
	check(Labels.Num() == MaxWidths.Num());
	const int32 LabelCount = Labels.Num();

	// A number is kept whole: the label is fitted in what the number leaves.
	const auto FitNumbered = [&Measure](const FString& Label, const FString& Number, const float MaxWidth)
	{
		return FitText(Label, MaxWidth - (Number.IsEmpty() ? 0.0f : Measure(Number)), Measure) + Number;
	};

	// Identical full labels (two actions of one name in different folders) are numbered.
	TArray<FString> Numbers;
	Numbers.SetNum(LabelCount);
	TMap<FString, int32> TimesSeen;
	for (int32 LabelIndex = 0; LabelIndex < LabelCount; ++LabelIndex)
	{
		int32& Seen = TimesSeen.FindOrAdd(Labels[LabelIndex]);
		++Seen;
		if (Seen > 1)
		{
			Numbers[LabelIndex] = FString::Printf(TEXT(" %d"), Seen);
		}
	}

	TArray<FString> Fitted;
	Fitted.Reserve(LabelCount);
	for (int32 LabelIndex = 0; LabelIndex < LabelCount; ++LabelIndex)
	{
		Fitted.Add(FitNumbered(Labels[LabelIndex], Numbers[LabelIndex], MaxWidths[LabelIndex]));
	}

	// Labels whose fits collide although the labels differ keep their head instead, then their head and their last word.
	TMap<FString, TArray<int32>> Groups;
	for (int32 LabelIndex = 0; LabelIndex < LabelCount; ++LabelIndex)
	{
		Groups.FindOrAdd(Fitted[LabelIndex]).Add(LabelIndex);
	}
	for (const TPair<FString, TArray<int32>>& Group : Groups)
	{
		if (Group.Value.Num() < 2)
		{
			continue;
		}
		for (const bool bKeepLastWord : { false, true })
		{
			TArray<FString> Refitted;
			TSet<FString> Distinct;
			for (const int32 LabelIndex : Group.Value)
			{
				const FString& Number = Numbers[LabelIndex];
				const float Room = MaxWidths[LabelIndex] - (Number.IsEmpty() ? 0.0f : Measure(Number));
				const FString& Label = Labels[LabelIndex];
				const FString Candidate = (Measure(Label) <= Room ? Label : FitTextHead(Label, Room, Measure, bKeepLastWord)) + Number;
				Refitted.Add(Candidate);
				Distinct.Add(Candidate);
			}
			const bool bResolved = Distinct.Num() == Refitted.Num();
			if (bResolved || bKeepLastWord)
			{
				for (int32 MemberIndex = 0; MemberIndex < Group.Value.Num(); ++MemberIndex)
				{
					Fitted[Group.Value[MemberIndex]] = Refitted[MemberIndex];
				}
			}
			if (bResolved)
			{
				break;
			}
		}
	}

	// Whatever is still alike is numbered, the first of each kind keeping its label.
	TSet<FString> Taken;
	for (int32 LabelIndex = 0; LabelIndex < LabelCount; ++LabelIndex)
	{
		if (Taken.Contains(Fitted[LabelIndex]))
		{
			const FString Base = Labels[LabelIndex] + Numbers[LabelIndex];
			int32 Reserved = 2;
			FString Candidate;
			do
			{
				Candidate = FitNumbered(Base, FString::Printf(TEXT(" %d"), Reserved++), MaxWidths[LabelIndex]);
			}
			while (Taken.Contains(Candidate));
			Fitted[LabelIndex] = Candidate;
		}
		Taken.Add(Fitted[LabelIndex]);
	}
	return Fitted;
}

FPlayCheckDeckAlignment UE::PlayCheck::GetDeckAlignment(const EPlayCheckDeckAnchor Anchor, const FVector2f Offset)
{
	FPlayCheckDeckAlignment Alignment;
	switch (Anchor)
	{
	case EPlayCheckDeckAnchor::TopLeft:
	case EPlayCheckDeckAnchor::Left:
	case EPlayCheckDeckAnchor::BottomLeft:
		Alignment.Horizontal = HAlign_Left;
		Alignment.Padding.Left = Offset.X;
		break;
	case EPlayCheckDeckAnchor::TopRight:
	case EPlayCheckDeckAnchor::Right:
	case EPlayCheckDeckAnchor::BottomRight:
		Alignment.Horizontal = HAlign_Right;
		Alignment.Padding.Right = Offset.X;
		break;
	default:
		Alignment.Horizontal = HAlign_Center;
		break;
	}
	switch (Anchor)
	{
	case EPlayCheckDeckAnchor::TopLeft:
	case EPlayCheckDeckAnchor::Top:
	case EPlayCheckDeckAnchor::TopRight:
		Alignment.Vertical = VAlign_Top;
		Alignment.Padding.Top = Offset.Y;
		break;
	case EPlayCheckDeckAnchor::BottomLeft:
	case EPlayCheckDeckAnchor::Bottom:
	case EPlayCheckDeckAnchor::BottomRight:
		Alignment.Vertical = VAlign_Bottom;
		Alignment.Padding.Bottom = Offset.Y;
		break;
	default:
		Alignment.Vertical = VAlign_Center;
		break;
	}
	return Alignment;
}

FVector2f UE::PlayCheck::ComputeDeckOrigin(const EPlayCheckDeckAnchor Anchor, const FVector2f Offset, const FVector2f PanelSize, const FVector2f FrameSize)
{
	using namespace PlayCheckInputDeck;
	const FPlayCheckDeckAlignment Alignment = GetDeckAlignment(Anchor, Offset);
	const EDeckPlacement Horizontal = Alignment.Horizontal == HAlign_Left ? EDeckPlacement::Leading
		: Alignment.Horizontal == HAlign_Right ? EDeckPlacement::Trailing : EDeckPlacement::Centre;
	const EDeckPlacement Vertical = Alignment.Vertical == VAlign_Top ? EDeckPlacement::Leading
		: Alignment.Vertical == VAlign_Bottom ? EDeckPlacement::Trailing : EDeckPlacement::Centre;
	return FVector2f(PlaceOnAxis(Horizontal, Alignment.Padding.Left, Alignment.Padding.Right, PanelSize.X, FrameSize.X),
		PlaceOnAxis(Vertical, Alignment.Padding.Top, Alignment.Padding.Bottom, PanelSize.Y, FrameSize.Y));
}

bool UE::PlayCheck::ParseDeckAnchor(const FString& Text, EPlayCheckDeckAnchor& OutAnchor)
{
	static const TPair<const TCHAR*, EPlayCheckDeckAnchor> Names[] = {
		{ TEXT("top-left"), EPlayCheckDeckAnchor::TopLeft }, { TEXT("top"), EPlayCheckDeckAnchor::Top },
		{ TEXT("top-right"), EPlayCheckDeckAnchor::TopRight }, { TEXT("left"), EPlayCheckDeckAnchor::Left },
		{ TEXT("right"), EPlayCheckDeckAnchor::Right }, { TEXT("bottom-left"), EPlayCheckDeckAnchor::BottomLeft },
		{ TEXT("bottom"), EPlayCheckDeckAnchor::Bottom }, { TEXT("bottom-right"), EPlayCheckDeckAnchor::BottomRight },
	};
	const FString Trimmed = Text.TrimStartAndEnd();
	for (const TPair<const TCHAR*, EPlayCheckDeckAnchor>& Name : Names)
	{
		if (Trimmed.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutAnchor = Name.Value;
			return true;
		}
	}
	return false;
}

bool UE::PlayCheck::ParseInputLabelStyle(const FString& Text, EPlayCheckInputLabelStyle& OutStyle)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	// role was the default before labels came from the action's own name, so a setting that still names it gets that.
	if (Trimmed.Equals(TEXT("name"), ESearchCase::IgnoreCase) || Trimmed.Equals(TEXT("role"), ESearchCase::IgnoreCase))
	{
		OutStyle = EPlayCheckInputLabelStyle::Name;
		return true;
	}
	if (Trimmed.Equals(TEXT("asset"), ESearchCase::IgnoreCase))
	{
		OutStyle = EPlayCheckInputLabelStyle::Asset;
		return true;
	}
	if (Trimmed.Equals(TEXT("both"), ESearchCase::IgnoreCase))
	{
		OutStyle = EPlayCheckInputLabelStyle::Both;
		return true;
	}
	return false;
}

// ============================================================================
// SPlayCheckInputDeck
// ============================================================================

void SPlayCheckInputDeck::Construct(const FArguments& InArgs)
{
	SetCanTick(false);
	ForceVolatile(true);
}

void SPlayCheckInputDeck::SetContent(const FPlayCheckDeckLayout& InLayout, const TConstArrayView<FPlayCheckDeckControl> InControls,
	const FPlayCheckDeckSettings& InSettings)
{
	using namespace PlayCheckInputDeck;
	Layout = InLayout;
	Controls = TArray<FPlayCheckDeckControl>(InControls);
	Settings = InSettings;
	ViewState.Controls.Reset();
	ViewState.Controls.SetNum(Controls.Num());
	PlacedPaint.Reset();
	if (!Settings.bTestPattern)
	{
		const float Scale = Layout.Scale;
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		LabelFont = FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), FMath::RoundToInt(Settings.FontSize * Scale));
		ValueFont = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), FMath::RoundToInt((Settings.FontSize - 1.0f) * Scale));
		LabelLineHeight = FontMeasure->GetMaxCharacterHeight(LabelFont);
		TArray<FString> Labels;
		TArray<float> MaxLabelWidths;
		Labels.Reserve(Layout.Placed.Num());
		MaxLabelWidths.Reserve(Layout.Placed.Num());
		for (const FPlayCheckDeckPlacedControl& Placed : Layout.Placed)
		{
			Labels.Add(Controls[Placed.ControlIndex].Label);
			MaxLabelWidths.Add(Placed.Widget == EPlayCheckDeckWidget::Chip ? GetChipLabelRoom(Placed.Rect, Scale) : Placed.Rect.GetSize2f().X - 4.0f * Scale);
		}
		const TArray<FString> FittedLabels = UE::PlayCheck::FitDeckLabels(Labels, MaxLabelWidths,
			[&FontMeasure, this](const FString& Text) { return static_cast<float>(FontMeasure->Measure(Text, LabelFont).X); });
		PlacedPaint.Reserve(Layout.Placed.Num());
		for (int32 PlacedIndex = 0; PlacedIndex < Layout.Placed.Num(); ++PlacedIndex)
		{
			const FPlayCheckDeckPlacedControl& Placed = Layout.Placed[PlacedIndex];
			FPlayCheckDeckPlacedPaint& Paint = PlacedPaint.AddDefaulted_GetRef();
			Paint.Label = FittedLabels[PlacedIndex];
			Paint.LabelWidth = FontMeasure->Measure(Paint.Label, LabelFont).X;
			if (Placed.Widget == EPlayCheckDeckWidget::Disc)
			{
				const FVector2f Center = GetDiscCenter(Placed.Rect, Scale);
				Paint.Ring = MakeCirclePoints(Center, DiscRadius * Scale);
				Paint.OuterRing = MakeCirclePoints(Center, (DiscRadius + RingGap) * Scale);
			}
		}
	}
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SPlayCheckInputDeck::SetViewState(const FPlayCheckDeckViewState& InViewState)
{
	check(InViewState.Controls.Num() == Controls.Num());
	ViewState = InViewState;
}

FVector2D SPlayCheckInputDeck::ComputeDesiredSize(const float LayoutScaleMultiplier) const
{
	return FVector2D(Layout.Size);
}

int32 SPlayCheckInputDeck::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FWidgetStyle& InWidgetStyle, const bool bParentEnabled) const
{
	using namespace PlayCheckInputDeck;
	check(ViewState.Controls.Num() == Controls.Num());
	const FDeckPainter Painter{ AllottedGeometry, OutDrawElements, LayerId, Layout.Scale, LabelFont, ValueFont, LabelLineHeight,
		InWidgetStyle.GetColorAndOpacityTint().A };
	const FSlateRect PanelRect(FVector2f::ZeroVector, Layout.Size);
	const int32 TopLayerId = Painter.GetLayer(EDeckLayer::Text);

	if (Settings.bTestPattern)
	{
		Painter.FlatBox(EDeckLayer::Back, PanelRect, TestPanelColor);
		for (const FPlayCheckDeckPlacedControl& Placed : Layout.Placed)
		{
			Painter.FlatBox(EDeckLayer::Fill, Placed.Rect, GetTestPatternColor(ViewState.Controls[Placed.ControlIndex]));
		}
		return TopLayerId;
	}

	check(PlacedPaint.Num() == Layout.Placed.Num());
	Painter.Box(EDeckLayer::Back, PanelRect, PanelRadius * Layout.Scale, FLinearColor(FColor(12, 14, 18)).CopyWithNewOpacity(Settings.PanelOpacity));
	const float SeparatorHalfWidth = 0.5f * Layout.Scale;
	const float SeparatorInset = 4.0f * Layout.Scale;
	for (const FPlayCheckDeckSeparator& Separator : Layout.Separators)
	{
		const bool bVertical = FMath::IsNearlyEqual(Separator.Start.X, Separator.End.X);
		const FSlateRect LineRect = bVertical
			? FSlateRect(Separator.Start.X - SeparatorHalfWidth, Separator.Start.Y + SeparatorInset, Separator.Start.X + SeparatorHalfWidth, Separator.End.Y - SeparatorInset)
			: FSlateRect(Separator.Start.X + SeparatorInset, Separator.Start.Y - SeparatorHalfWidth, Separator.End.X - SeparatorInset, Separator.Start.Y + SeparatorHalfWidth);
		Painter.Box(EDeckLayer::Fill, LineRect, 0.0f, InkFaintColor);
	}
	for (int32 PlacedIndex = 0; PlacedIndex < Layout.Placed.Num(); ++PlacedIndex)
	{
		const FPlayCheckDeckPlacedControl& Placed = Layout.Placed[PlacedIndex];
		const FPlayCheckDeckPlacedPaint& Paint = PlacedPaint[PlacedIndex];
		const FPlayCheckDeckControl& Control = Controls[Placed.ControlIndex];
		const FPlayCheckDeckControlState& State = ViewState.Controls[Placed.ControlIndex];
		switch (Placed.Widget)
		{
		case EPlayCheckDeckWidget::Disc:
			PaintDisc(Painter, Placed.Rect, Paint, Control, State, Settings);
			break;
		case EPlayCheckDeckWidget::Slider:
			PaintSlider(Painter, Placed.Rect, Paint, Control, State, Settings);
			break;
		case EPlayCheckDeckWidget::Chip:
			PaintChip(Painter, Placed.Rect, Paint, State, Settings);
			break;
		}
	}
	return TopLayerId;
}
