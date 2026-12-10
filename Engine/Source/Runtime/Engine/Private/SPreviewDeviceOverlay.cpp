// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SPreviewDeviceOverlay.h"

#include "Async/Async.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Layout/Margin.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderTransform.h"
#include "Slate/SceneViewport.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SWindowTitleBarArea.h"
#include "Widgets/SWindow.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogDevicePreviewOverlay, Log, All);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<bool> CVarPreviewDeviceDebugSafeZoneOutline(
	TEXT("PreviewDeviceGeometry.DebugSafeZoneOutline"),
	false,
	TEXT("Draws the preview device's safe-area outline for debugging. The safe zones themselves apply to the UI regardless."));
#endif

void SPreviewDeviceOverlay::Construct(const FArguments& InArgs)
{
	Geometry = InArgs._Geometry;
	ScreenOrientation = InArgs._ScreenOrientation;
	ScreenAspect = InArgs._ScreenAspect;
	CornerColor = InArgs._CornerColor;
	DrawSafeZoneOutline = InArgs._DrawSafeZoneOutline;
	SetVisibility(EVisibility::HitTestInvisible);
}

int32 SPreviewDeviceOverlay::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const FPreviewDeviceScreenGeometry* DeviceGeometry = Geometry.Get();
	const FVector2f Win = AllottedGeometry.GetLocalSize();
	if (DeviceGeometry == nullptr || !DeviceGeometry->IsSet() || Win.X <= 0.0f || Win.Y <= 0.0f)
	{
		return LayerId;
	}

	const float GeomW = (float)DeviceGeometry->ResolutionX;
	const float GeomH = (float)DeviceGeometry->ResolutionY;

	const FPreviewDeviceScreenPlacement Placement = ComputePreviewDeviceScreenPlacement(*DeviceGeometry, ScreenOrientation.Get(), ScreenAspect.Get(), Win);
	const FVector2f ScreenSize = Placement.Size;
	const FVector2f ScreenOrigin = Placement.Origin;
	const int32 RotationSteps = Placement.RotationSteps;

	auto MapNorm = [&ScreenOrigin, &ScreenSize, RotationSteps](float NX, float NY) -> FVector2f
	{
		// Quarter-turn convention matches the safe-zone rotation: left edge -> top edge each step.
		for (int32 Step = 0; Step < RotationSteps; ++Step)
		{
			const float T = NX;
			NX = 1.0f - NY;
			NY = T;
		}
		return ScreenOrigin + FVector2f(NX * ScreenSize.X, NY * ScreenSize.Y);
	};

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	const FSlateRenderTransform& RT = AllottedGeometry.GetAccumulatedRenderTransform();
	const FColor Black(0, 0, 0, 255);
	const FColor FillCornerColor = CornerColor.Get();
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*WhiteBrush);

	// Rim antialiasing: shape edges get a ~1.5 backing-pixel alpha ramp, and tessellation follows on-screen arc length.
	const float PixelScale = AllottedGeometry.Scale;
	const float HalfFeather = 0.75f / PixelScale;
	const float AvgScale = 0.5f * (Placement.ScaleX + Placement.ScaleY);
	TArray<FVector2f> OpaqueRing;
	TArray<FVector2f> FadeRing;

	// Opaque fan from Hub over OpaqueRing, plus an alpha ramp from OpaqueRing out to FadeRing.
	auto AddFeatheredFan = [&RT](TArray<FSlateVertex>& Verts, TArray<SlateIndex>& Indices, const FVector2f& Hub, const TArray<FVector2f>& InOpaqueRing, const TArray<FVector2f>& InFadeRing, const FColor& FillColor)
	{
		const FColor FadeColor(FillColor.R, FillColor.G, FillColor.B, 0);
		const uint32 HubIdx = (uint32)Verts.Num();
		Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RT, Hub, FVector2f::ZeroVector, FillColor));
		for (const FVector2f& P : InOpaqueRing)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RT, P, FVector2f::ZeroVector, FillColor));
		}
		const uint32 FadeIdx = (uint32)Verts.Num();
		for (const FVector2f& P : InFadeRing)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RT, P, FVector2f::ZeroVector, FadeColor));
		}
		for (int32 i = 0; i < InOpaqueRing.Num() - 1; ++i)
		{
			Indices.Add(HubIdx);
			Indices.Add(HubIdx + 1 + (uint32)i);
			Indices.Add(HubIdx + 2 + (uint32)i);
			Indices.Add(HubIdx + 1 + (uint32)i);
			Indices.Add(FadeIdx + (uint32)i);
			Indices.Add(FadeIdx + 1 + (uint32)i);
			Indices.Add(HubIdx + 1 + (uint32)i);
			Indices.Add(FadeIdx + 1 + (uint32)i);
			Indices.Add(HubIdx + 2 + (uint32)i);
		}
	};

	int32 Layer = LayerId;

	{
		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indices;

		// Corner masks: fan from each device corner over its arc, sampled in device space and mapped (so rotation is free).
		for (const FPreviewDeviceScreenGeometry::FRoundedCorner& Corner : DeviceGeometry->RoundedCorners)
		{
			if (Corner.Radius <= 0.0f)
			{
				continue;
			}
			FVector2f ApexDev(0.0f, 0.0f);
			float StartDeg = 0.0f;
			float EndDeg = 90.0f;
			switch (Corner.Position)
			{
				case EPreviewDeviceCornerPosition::TopLeft: ApexDev = FVector2f(0.0f, 0.0f); StartDeg = 180.0f; EndDeg = 270.0f; break;
				case EPreviewDeviceCornerPosition::TopRight: ApexDev = FVector2f(GeomW, 0.0f); StartDeg = 270.0f; EndDeg = 360.0f; break;
				case EPreviewDeviceCornerPosition::BottomRight: ApexDev = FVector2f(GeomW, GeomH); StartDeg = 0.0f; EndDeg = 90.0f; break;
				case EPreviewDeviceCornerPosition::BottomLeft: ApexDev = FVector2f(0.0f, GeomH); StartDeg = 90.0f; EndDeg = 180.0f; break;
				default: continue;
			}
			const int32 Segments = FMath::Clamp(FMath::CeilToInt(0.5f * UE_PI * Corner.Radius * AvgScale * PixelScale / 4.0f), 16, 64);
			const FVector2f ApexLocal = MapNorm(ApexDev.X / GeomW, ApexDev.Y / GeomH);
			const FVector2f ArcCenterLocal = MapNorm(Corner.CenterX / GeomW, Corner.CenterY / GeomH);
			OpaqueRing.Reset();
			FadeRing.Reset();
			for (int32 i = 0; i <= Segments; ++i)
			{
				const float Theta = FMath::DegreesToRadians(FMath::Lerp(StartDeg, EndDeg, (float)i / (float)Segments));
				const FVector2f Dev(Corner.CenterX + Corner.Radius * FMath::Cos(Theta), Corner.CenterY + Corner.Radius * FMath::Sin(Theta));
				const FVector2f Local = MapNorm(Dev.X / GeomW, Dev.Y / GeomH);
				// The mask sits outside the arc, so its opaque side is radially outward (toward the apex).
				const FVector2f DirOut = (Local - ArcCenterLocal).GetSafeNormal();
				OpaqueRing.Add(Local + DirOut * HalfFeather);
				FadeRing.Add(Local - DirOut * HalfFeather);
			}
			AddFeatheredFan(Verts, Indices, ApexLocal, OpaqueRing, FadeRing, FillCornerColor);
		}

		// Cutouts draw as 2D capsules (cap radius = half the short side); a square rect degenerates to a circle.
		for (const FPreviewDeviceScreenGeometry::FCutout& Cutout : DeviceGeometry->Cutouts)
		{
			const float HalfW = (Cutout.Right - Cutout.Left) * 0.5f;
			const float HalfH = (Cutout.Bottom - Cutout.Top) * 0.5f;
			if (HalfW <= 0.0f || HalfH <= 0.0f)
			{
				continue;
			}
			const float CenterX = (Cutout.Left + Cutout.Right) * 0.5f;
			const float CenterY = (Cutout.Top + Cutout.Bottom) * 0.5f;
			const float CapR = FMath::Min(HalfW, HalfH);
			const FVector2f CapDir = HalfW >= HalfH ? FVector2f(1.0f, 0.0f) : FVector2f(0.0f, 1.0f);
			const float CapOffset = FMath::Max(HalfW, HalfH) - CapR;
			const int32 ArcSegments = FMath::Clamp(FMath::CeilToInt(UE_PI * CapR * AvgScale * PixelScale / 4.0f), 12, 64);
			const FVector2f CenterLocal = MapNorm(CenterX / GeomW, CenterY / GeomH);
			OpaqueRing.Reset();
			FadeRing.Reset();
			// Two semicircle caps; the straight sides fall out of the chord between consecutive cap endpoints.
			for (int32 Cap = 0; Cap < 2; ++Cap)
			{
				const float Sign = Cap == 0 ? 1.0f : -1.0f;
				const FVector2f CapCenter(CenterX + CapDir.X * CapOffset * Sign, CenterY + CapDir.Y * CapOffset * Sign);
				const float BaseDeg = (HalfW >= HalfH ? -90.0f : 0.0f) + (Cap == 0 ? 0.0f : 180.0f);
				for (int32 i = 0; i <= ArcSegments; ++i)
				{
					const float Theta = FMath::DegreesToRadians(BaseDeg + 180.0f * (float)i / (float)ArcSegments);
					const FVector2f NormDev(FMath::Cos(Theta), FMath::Sin(Theta));
					const FVector2f Dev(CapCenter.X + CapR * NormDev.X, CapCenter.Y + CapR * NormDev.Y);
					const FVector2f Local = MapNorm(Dev.X / GeomW, Dev.Y / GeomH);
					// Push the device-space outward normal through the same mapping so the feather width stays uniform.
					const FVector2f DirOut = (MapNorm((Dev.X + NormDev.X) / GeomW, (Dev.Y + NormDev.Y) / GeomH) - Local).GetSafeNormal();
					OpaqueRing.Add(Local - DirOut * HalfFeather);
					FadeRing.Add(Local + DirOut * HalfFeather);
				}
			}
			const FVector2f FirstOpaque = OpaqueRing[0];
			const FVector2f FirstFade = FadeRing[0];
			OpaqueRing.Add(FirstOpaque);
			FadeRing.Add(FirstFade);
			AddFeatheredFan(Verts, Indices, CenterLocal, OpaqueRing, FadeRing, Black);
		}

		if (Verts.Num() > 0)
		{
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, Layer, Handle, Verts, Indices, nullptr, 0, 0);
		}
	}
	++Layer;

#if !UE_BUILD_SHIPPING
	// Safe-area outline (insets are 0..1 fractions of the screen); debug-only, hidden by default.
	if (DrawSafeZoneOutline.Get() && CVarPreviewDeviceDebugSafeZoneOutline.GetValueOnGameThread())
	{
		const float SL = DeviceGeometry->InsetsLeft;
		const float ST = DeviceGeometry->InsetsTop;
		const float SR = 1.0f - DeviceGeometry->InsetsRight;
		const float SB = 1.0f - DeviceGeometry->InsetsBottom;
		const FVector2f Q0 = MapNorm(SL, ST);
		const FVector2f Q1 = MapNorm(SR, ST);
		const FVector2f Q2 = MapNorm(SR, SB);
		const FVector2f Q3 = MapNorm(SL, SB);
		TArray<FVector2f> Pts;
		Pts.Add(Q0);
		Pts.Add(Q1);
		Pts.Add(Q2);
		Pts.Add(Q3);
		Pts.Add(Q0);
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, FLinearColor(0.0f, 0.85f, 1.0f, 1.0f), true, 1.5f);
	}
#endif // !UE_BUILD_SHIPPING

	return Layer;
}

#if PLATFORM_DESKTOP

namespace
{
	class FPreviewDeviceRotateShortcut : public IInputProcessor
	{
	public:
		explicit FPreviewDeviceRotateShortcut(TFunction<bool()> InOnRotate)
			: OnRotate(MoveTemp(InOnRotate))
		{
		}

		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
		{
		}

		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			if (InKeyEvent.IsRepeat() || InKeyEvent.GetKey() != EKeys::R || !InKeyEvent.IsControlDown() || !InKeyEvent.IsShiftDown() || InKeyEvent.IsAltDown())
			{
				return false;
			}
			// Report not handled when nothing rotated, so other Ctrl+Shift+R shortcuts still work.
			bConsumedKeyDown = OnRotate();
			return bConsumedKeyDown;
		}

		virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			// Hide the release as well when we took the press, or the game sees a release with no press.
			if (!bConsumedKeyDown || InKeyEvent.GetKey() != EKeys::R)
			{
				return false;
			}
			bConsumedKeyDown = false;
			return true;
		}

		virtual const TCHAR* GetDebugName() const override
		{
			return TEXT("PreviewDeviceRotate");
		}

	private:
		TFunction<bool()> OnRotate;
		bool bConsumedKeyDown = false;
	};

	// Applies the previewed device's safe area and geometry overlay to a running game's viewport.
	class FPreviewDeviceOverlayBootstrap
	{
	public:
		void Activate(const FPreviewDeviceScreenGeometry& InGeometry, int32 InOrientation, bool bInShowGeometry, bool bInApplySafeZones, bool bInAllowRuntimeRotation)
		{
			if (bActive || (!bInShowGeometry && !bInApplySafeZones) || !InGeometry.IsSet())
			{
				return;
			}

			Geometry = InGeometry;
			// Quarter turns from landscape: 0=landscape, 1=portrait, 2=reverse landscape, 3=reverse portrait.
			Orientation = NormalizePreviewDeviceOrientation(InOrientation);
			bShowGeometry = bInShowGeometry;
			bSafeZonesEnabled = bInApplySafeZones;
			bAllowRuntimeRotation = bInAllowRuntimeRotation;
			bActive = true;

			UE_LOGF(LogDevicePreviewOverlay, Display, "Activated: orientation=%d res=%dx%d corners=%d cutouts=%d overlay=%d safezones=%d rotation=%d allowed=%d", Orientation, Geometry.ResolutionX, Geometry.ResolutionY, Geometry.RoundedCorners.Num(), Geometry.Cutouts.Num(), bShowGeometry ? 1 : 0, bSafeZonesEnabled ? 1 : 0, bAllowRuntimeRotation ? 1 : 0, (int32)FPlatformMisc::GetAllowedDeviceOrientation());

			// The corner inset applies either way.
			SWindowTitleBarArea::SetWindowButtonsPadding(TAttribute<FMargin>::CreateLambda([this]()
			{
				const TSharedPtr<SWidget> Overlay = GeometryOverlayWidget.Pin();
				if (!Overlay.IsValid())
				{
					return FMargin(0.0f);
				}
				const FMargin Margin = ComputePreviewDeviceOverlayContentMargin(Geometry, Orientation, 0.0f, FVector2f(Overlay->GetTickSpaceGeometry().GetLocalSize()));
				// Sideways only to stay out of the menu below, which costs the whole radius rather than the helper's diagonal clearance.
				constexpr float ArcClearance = 1.0f - UE_INV_SQRT_2;
				return FMargin(0.0f, 0.0f, Margin.Right / ArcClearance, 0.0f);
			}));

			if (bAllowRuntimeRotation)
			{
				SWindowTitleBarArea::SetLeadingContentProvider(SWindowTitleBarArea::FOnMakeLeadingContent::CreateRaw(this, &FPreviewDeviceOverlayBootstrap::MakeRotateButton));

				if (FSlateApplication::IsInitialized())
				{
					RotateShortcut = MakeShared<FPreviewDeviceRotateShortcut>([this]() { return RotateToNextAllowed(); });
					FSlateApplication::Get().RegisterInputPreProcessor(RotateShortcut);
				}

				AllowedOrientationChangedHandle = FCoreDelegates::OnAllowedDeviceOrientationChanged.AddRaw(this, &FPreviewDeviceOverlayBootstrap::OnAllowedOrientationChanged);
			}

			FPlatformMisc::SetSimulatedDeviceOrientation(QuarterTurnsToScreenOrientation(Orientation));

			ViewportCreatedHandle = UGameViewportClient::OnViewportCreated().AddRaw(this, &FPreviewDeviceOverlayBootstrap::OnViewportCreated);
			FCoreDelegates::OnEnginePreExit.AddRaw(this, &FPreviewDeviceOverlayBootstrap::Shutdown);

			// The viewport usually already exists by end of engine init.
			if (GEngine != nullptr && GEngine->GameViewport != nullptr)
			{
				OnViewportCreated();
			}

			// Runs last so the viewport bootstrap owns the first safe-zone apply.
			ApplyAllowedOrientation();
		}

#if !UE_BUILD_SHIPPING
		// The command-line path stays out of Shipping so shipped games cannot activate the overlay from the command line; game code must opt in through Activate.
		void InitFromCommandLine()
		{
			FString JsonPath;
			// The launch pipeline strips quotes from space-less values, so stop only at whitespace: the default separators would cut paths like "device(OS12).json" at ')'.
			const bool bHasArg = FParse::Value(FCommandLine::Get(), TEXT("PreviewDeviceGeometryJson="), JsonPath, false);
			if (!bHasArg || JsonPath.IsEmpty())
			{
				return;
			}
			FPreviewDeviceScreenGeometry ParsedGeometry;
			if (!ParsePreviewDeviceGeometryJson(JsonPath, ParsedGeometry) || !ParsedGeometry.IsSet())
			{
				UE_LOGF(LogDevicePreviewOverlay, Warning, "No usable geometry in Json '%ls'", *JsonPath);
				return;
			}

			int32 ParsedOrientation = 0;
			FParse::Value(FCommandLine::Get(), TEXT("PreviewDeviceOrientation="), ParsedOrientation);

			// Inset presence doubles as the safe-zones switch
			bool bParsedSafeZones = false;
			FString InsetsArg;
			if (FParse::Value(FCommandLine::Get(), TEXT("PreviewDeviceInsets="), InsetsArg, false))
			{
				TArray<FString> InsetValues;
				InsetsArg.ParseIntoArray(InsetValues, TEXT(","), true);
				if (InsetValues.Num() == 4)
				{
					ParsedGeometry.InsetsLeft = FCString::Atof(*InsetValues[0]);
					ParsedGeometry.InsetsTop = FCString::Atof(*InsetValues[1]);
					ParsedGeometry.InsetsRight = FCString::Atof(*InsetValues[2]);
					ParsedGeometry.InsetsBottom = FCString::Atof(*InsetValues[3]);
					bParsedSafeZones = true;
				}
			}

			// This path serves hosts that snapshot an editor viewport's orientation at launch, so the preview must not drift from it.
			Activate(ParsedGeometry, ParsedOrientation, /*bInShowGeometry*/ true, bParsedSafeZones, /*bInAllowRuntimeRotation*/ false);
		}
#endif // !UE_BUILD_SHIPPING

		void SetOrientation(int32 NewOrientation)
		{
			NewOrientation = NormalizePreviewDeviceOrientation(NewOrientation);
			if (!bActive || !bAllowRuntimeRotation || NewOrientation == Orientation)
			{
				return;
			}
			const bool bAxisFlip = ((NewOrientation ^ Orientation) & 1) != 0;
			Orientation = NewOrientation;
			// Ask for a repaint, or a turn that does not resize the window keeps the old corners and cutouts on screen.
			if (const TSharedPtr<SWidget> Overlay = GeometryOverlayWidget.Pin())
			{
				Overlay->Invalidate(EInvalidateWidgetReason::Paint);
			}
			UE_LOGF(LogDevicePreviewOverlay, Display, "Orientation set to %d, allowed=%d", Orientation, (int32)FPlatformMisc::GetAllowedDeviceOrientation());

			if (bAxisFlip)
			{
				TryReshapeWindowForOrientation();
			}
			// Notified after the reshape so orientation listeners never see the new orientation with the old window size.
			FPlatformMisc::SetSimulatedDeviceOrientation(QuarterTurnsToScreenOrientation(Orientation));

			if (bSafeZonesEnabled)
			{
				TryApplySafeZone();
			}
		}

		static bool IsQuarterTurnAllowed(int32 QuarterTurns, EDeviceScreenOrientation Allowed)
		{
			switch (Allowed)
			{
				case EDeviceScreenOrientation::Portrait: return QuarterTurns == 1;
				case EDeviceScreenOrientation::PortraitUpsideDown: return QuarterTurns == 3;
				case EDeviceScreenOrientation::PortraitSensor: return (QuarterTurns & 1) == 1;
				case EDeviceScreenOrientation::LandscapeLeft: return QuarterTurns == 0;
				case EDeviceScreenOrientation::LandscapeRight: return QuarterTurns == 2;
				case EDeviceScreenOrientation::LandscapeSensor: return (QuarterTurns & 1) == 0;
				default: return true;
			}
		}

	private:
		// Joins the game's window buttons rather than duplicating them, so it inherits their row, styles and visibility.
		TSharedPtr<SWidget> MakeRotateButton()
		{
			// Borderless, and a default-constructed brush paints solid white, so Normal has to be cleared explicitly.
			static const FButtonStyle RotateButtonStyle = FButtonStyle().SetNormal(FSlateNoResource()).SetHovered(FSlateColorBrush(FLinearColor(1.0f, 1.0f, 1.0f, 0.12f))).SetPressed(FSlateColorBrush(FLinearColor(1.0f, 1.0f, 1.0f, 0.22f)));

			TSharedRef<SButton> RotateButton = SNew(SButton)
				.ButtonStyle(&RotateButtonStyle)
				.ContentPadding(FMargin(6.0f, 0.0f))
				.IsFocusable(false)
				.Cursor(EMouseCursor::Default)
				.ToolTipText(NSLOCTEXT("PreviewDeviceOverlay", "RotateButtonTooltip", "Rotate the preview to the next orientation allowed by the game (Ctrl+Shift+R)"))
				.IsEnabled_Lambda([this]() { return GetNextAllowedOrientation() != Orientation; })
				.OnClicked_Lambda([this]() { RotateToNextAllowed(); return FReply::Handled(); });

			RotateButton->SetContent(
				SNew(SImage)
				.Image(FCoreStyle::Get().GetBrush(TEXT("Icons.Rotate90Clockwise")))
				.ColorAndOpacity(FSlateColor(FLinearColor(FColor(0xE8, 0xE8, 0xE8))))
				// The stock glyph is portrait; a quarter turn lands it landscape.
				.RenderTransform(FSlateRenderTransform(FQuat2D(FMath::DegreesToRadians(-90.0f))))
				.RenderTransformPivot(FVector2D(0.5f, 0.5f))
				.DesiredSizeOverride_Lambda([WeakRotateButton = TWeakPtr<SWidget>(RotateButton)]()
				{
					// The row sizes the button; match the glyph fraction the stock window buttons use.
					const TSharedPtr<SWidget> Button = WeakRotateButton.Pin();
					const double ButtonHeight = Button.IsValid() ? Button->GetTickSpaceGeometry().GetLocalSize().Y : 0.0;
					return TOptional<FVector2D>(FVector2D(0.55 * (ButtonHeight > 0.0 ? ButtonHeight : 18.0)));
				}));

			return RotateButton;
		}

		static EDeviceScreenOrientation QuarterTurnsToScreenOrientation(int32 QuarterTurns)
		{
			switch (NormalizePreviewDeviceOrientation(QuarterTurns))
			{
				case 1: return EDeviceScreenOrientation::Portrait;
				case 2: return EDeviceScreenOrientation::LandscapeRight;
				case 3: return EDeviceScreenOrientation::PortraitUpsideDown;
				default: return EDeviceScreenOrientation::LandscapeLeft;
			}
		}

		void Shutdown()
		{
			bActive = false;
			SWindowTitleBarArea::SetLeadingContentProvider(SWindowTitleBarArea::FOnMakeLeadingContent());
			SWindowTitleBarArea::SetWindowButtonsPadding(TAttribute<FMargin>());
			if (RotateShortcut.IsValid())
			{
				if (FSlateApplication::IsInitialized())
				{
					FSlateApplication::Get().UnregisterInputPreProcessor(RotateShortcut);
				}
				RotateShortcut.Reset();
			}
			if (ViewportCreatedHandle.IsValid())
			{
				UGameViewportClient::OnViewportCreated().Remove(ViewportCreatedHandle);
				ViewportCreatedHandle.Reset();
			}
			if (ViewportResizedHandle.IsValid())
			{
				FViewport::ViewportResizedEvent.Remove(ViewportResizedHandle);
				ViewportResizedHandle.Reset();
			}
			if (AllowedOrientationChangedHandle.IsValid())
			{
				FCoreDelegates::OnAllowedDeviceOrientationChanged.Remove(AllowedOrientationChangedHandle);
				AllowedOrientationChangedHandle.Reset();
			}
		}

		void OnAllowedOrientationChanged(EDeviceScreenOrientation)
		{
			// This can arrive on any thread and holds a lock, so do the work later on the game thread.
			AsyncTask(ENamedThreads::GameThread, [this]() { ApplyAllowedOrientation(); });
		}

		void ApplyAllowedOrientation()
		{
			// Read the current value; the one sent with the notification can be out of date by now.
			const EDeviceScreenOrientation Allowed = FPlatformMisc::GetAllowedDeviceOrientation();
			if (!bActive || !bAllowRuntimeRotation || IsQuarterTurnAllowed(Orientation, Allowed))
			{
				return;
			}
			SetOrientation(GetNextAllowedOrientation());
		}

		// The button and the shortcut both come through here so they cannot drift apart.
		bool RotateToNextAllowed()
		{
			const int32 NextOrientation = GetNextAllowedOrientation();
			if (NextOrientation == Orientation)
			{
				return false;
			}
			SetOrientation(NextOrientation);
			return true;
		}

		int32 GetNextAllowedOrientation() const
		{
			const EDeviceScreenOrientation Allowed = FPlatformMisc::GetAllowedDeviceOrientation();
			for (int32 Step = 1; Step < 4; ++Step)
			{
				const int32 Candidate = (Orientation + Step) % 4;
				if (IsQuarterTurnAllowed(Candidate, Allowed))
				{
					return Candidate;
				}
			}
			return Orientation;
		}

		void OnViewportCreated()
		{
			if (!bActive || GEngine == nullptr || GEngine->GameViewport == nullptr)
			{
				return;
			}
			if (!bAppliedToViewport)
			{
				if (bSafeZonesEnabled && !TryApplySafeZone())
				{
					// Cooked games need the viewport size for the display rescale, and it only arrives with the viewport's first ResizeFrame shortly after creation.
					ViewportResizedHandle = FViewport::ViewportResizedEvent.AddRaw(this, &FPreviewDeviceOverlayBootstrap::OnViewportResized);
				}

				if (bShowGeometry)
				{
					// No ScreenAspect: the game fills its window, so the overlay tracks the full viewport too.
					TSharedRef<SPreviewDeviceOverlay> Overlay = SNew(SPreviewDeviceOverlay)
						.Geometry(&Geometry)
						.ScreenOrientation_Lambda([this]() { return Orientation; })
						.DrawSafeZoneOutline(bSafeZonesEnabled);
					GEngine->GameViewport->AddViewportWidgetContent(Overlay, 30000);
					GeometryOverlayWidget = Overlay;
					UE_LOGF(LogDevicePreviewOverlay, Display, "Overlay added to game viewport");
				}
				bAppliedToViewport = true;
			}
			// Activate runs before the window exists, so this only lands on the delegate pass.
			TryReshapeWindowForOrientation();
		}

		void OnViewportResized(FViewport* Viewport, uint32 /*Unused*/)
		{
			if (bActive && bSafeZonesEnabled && GEngine != nullptr && GEngine->GameViewport != nullptr && Viewport == GEngine->GameViewport->Viewport && TryApplySafeZone())
			{
				// One-shot: retry until the first valid size, then stop tracking.
				FViewport::ViewportResizedEvent.Remove(ViewportResizedHandle);
				ViewportResizedHandle.Reset();
			}
		}

		bool TryReshapeWindowForOrientation()
		{
			if (GEngine == nullptr || GEngine->GameViewport == nullptr)
			{
				return false;
			}
			const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
			if (!Window.IsValid() || Window->GetWindowMode() != EWindowMode::Windowed)
			{
				return false;
			}
			const FVector2f ClientSize = Window->GetClientSizeInScreen();
			if (ClientSize.X <= 0.0f || ClientSize.Y <= 0.0f)
			{
				return false;
			}
			const bool bWantLandscape = (Orientation & 1) == 0;
			const bool bIsLandscape = ClientSize.X >= ClientSize.Y;
			if (bWantLandscape == bIsLandscape)
			{
				return false;
			}

			const FSlateRect WorkArea = FSlateApplication::Get().GetWorkArea(Window->GetRectInScreen());
			FVector2f FrameSize = Window->GetWindowSizeFromClientSize(FVector2f::ZeroVector);
			FVector2f FrameTopLeft = FVector2f::ZeroVector;
			if (Window->HasOSWindowBorder())
			{
				const TSharedPtr<FGenericWindow> NativeWindow = Window->GetNativeWindow();
				if (!NativeWindow.IsValid())
				{
					return false;
				}
				const float BorderSize = (float)NativeWindow->GetWindowBorderSize();
				FrameTopLeft = FVector2f(BorderSize, BorderSize + (float)NativeWindow->GetWindowTitleBarSize());
				FrameSize = FVector2f(2.0f * BorderSize, FrameTopLeft.Y + BorderSize);
			}
			const float AvailW = FMath::Max(0.0f, (WorkArea.Right - WorkArea.Left) - FrameSize.X);
			const float AvailH = FMath::Max(0.0f, (WorkArea.Bottom - WorkArea.Top) - FrameSize.Y);
			if (AvailW <= 0.0f || AvailH <= 0.0f)
			{
				return false;
			}

			const float Aspect = FMath::Max(ClientSize.X, ClientSize.Y) / FMath::Min(ClientSize.X, ClientSize.Y);
			const float CurrentLongSide = FMath::Max(ClientSize.X, ClientSize.Y);
			// Remember the size the user picked so a rotation that had to shrink the window is not permanent.
			if (!FMath::IsNearlyEqual(CurrentLongSide, LastReshapedLongSide))
			{
				DesiredLongSide = CurrentLongSide;
			}
			const float TargetLongSide = FMath::Max(CurrentLongSide, DesiredLongSide);
			const float LongSide = bWantLandscape ? FMath::Min3(TargetLongSide, AvailW, AvailH * Aspect) : FMath::Min3(TargetLongSide, AvailH, AvailW * Aspect);
			const float ShortSide = LongSide / Aspect;
			const FVector2f NewClientSize = bWantLandscape ? FVector2f(LongSide, ShortSide) : FVector2f(ShortSide, LongSide);
			const FVector2f NewWindowSize = Window->GetWindowSizeFromClientSize(NewClientSize);

			// ReshapeWindow positions the client origin, so the frame hangs outside it by these amounts.
			const FVector2f FrameBottomRight = FrameSize - FrameTopLeft;
			const FVector2f CurrentPosition = Window->GetPositionInScreen();
			const float MinX = WorkArea.Left + FrameTopLeft.X;
			const float MinY = WorkArea.Top + FrameTopLeft.Y;
			const float MaxX = FMath::Max(MinX, WorkArea.Right - NewClientSize.X - FrameBottomRight.X);
			const float MaxY = FMath::Max(MinY, WorkArea.Bottom - NewClientSize.Y - FrameBottomRight.Y);
			const FVector2f NewPosition(FMath::Clamp(CurrentPosition.X, MinX, MaxX), FMath::Clamp(CurrentPosition.Y, MinY, MaxY));

			if (bSafeZonesEnabled && !ViewportResizedHandle.IsValid())
			{
				// A borderless window broadcasts the viewport resize synchronously inside ReshapeWindow, so arm ahead of it.
				ViewportResizedHandle = FViewport::ViewportResizedEvent.AddRaw(this, &FPreviewDeviceOverlayBootstrap::OnViewportResized);
			}
			LastReshapedLongSide = LongSide;
			Window->ReshapeWindow(NewPosition, NewWindowSize);
			UE_LOGF(LogDevicePreviewOverlay, Display, "Window reshaped for orientation %d: %dx%d", Orientation, (int32)NewClientSize.X, (int32)NewClientSize.Y);
			return true;
		}

		bool TryApplySafeZone()
		{
			if (!FSlateApplication::IsInitialized())
			{
				return false;
			}

			FMargin SafeZone = ComputePreviewDeviceSafeZoneMargin(Geometry, Orientation);

#if !WITH_EDITOR
			// Cooked games resolve the custom safe zone ratio against the primary display, not the game window, so need to rescale the window.
			if (GEngine == nullptr || GEngine->GameViewport == nullptr || GEngine->GameViewport->Viewport == nullptr)
			{
				return false;
			}
			const FIntPoint WindowSize = GEngine->GameViewport->Viewport->GetSizeXY();
			FDisplayMetrics Metrics;
			FSlateApplication::Get().GetDisplayMetrics(Metrics);
			if (WindowSize.X <= 0 || WindowSize.Y <= 0 || Metrics.PrimaryDisplayWidth <= 0 || Metrics.PrimaryDisplayHeight <= 0)
			{
				return false;
			}
			SafeZone.Left *= (float)WindowSize.X / (float)Metrics.PrimaryDisplayWidth;
			SafeZone.Right *= (float)WindowSize.X / (float)Metrics.PrimaryDisplayWidth;
			SafeZone.Top *= (float)WindowSize.Y / (float)Metrics.PrimaryDisplayHeight;
			SafeZone.Bottom *= (float)WindowSize.Y / (float)Metrics.PrimaryDisplayHeight;
#endif // !WITH_EDITOR

			FSlateApplication::Get().SetCustomSafeZone(SafeZone);
			// SetCustomSafeZone does not notify widgets; SSafeZone only recomputes its margin on this event.
			FCoreDelegates::OnSafeFrameChangedEvent.Broadcast();

			UE_LOGF(LogDevicePreviewOverlay, Display, "Safe zones applied: margins L=%.3f T=%.3f R=%.3f B=%.3f", SafeZone.Left, SafeZone.Top, SafeZone.Right, SafeZone.Bottom);
			return true;
		}

		FPreviewDeviceScreenGeometry Geometry;
		int32 Orientation = 0;
		bool bShowGeometry = false;
		bool bSafeZonesEnabled = false;
		bool bAllowRuntimeRotation = false;
		float DesiredLongSide = 0.0f;
		float LastReshapedLongSide = 0.0f;
		bool bActive = false;
		bool bAppliedToViewport = false;
		TWeakPtr<SWidget> GeometryOverlayWidget;
		TSharedPtr<FPreviewDeviceRotateShortcut> RotateShortcut;
		FDelegateHandle ViewportCreatedHandle;
		FDelegateHandle ViewportResizedHandle;
		FDelegateHandle AllowedOrientationChangedHandle;
	};

	FPreviewDeviceOverlayBootstrap GPreviewDeviceOverlayBootstrap;

#if !UE_BUILD_SHIPPING
	FDelayedAutoRegisterHelper GPreviewDeviceOverlayBootstrapRegistrar(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		GPreviewDeviceOverlayBootstrap.InitFromCommandLine();
	});
#endif // !UE_BUILD_SHIPPING
}

namespace UE::PreviewDeviceOverlay
{
	void Activate(const FPreviewDeviceScreenGeometry& Geometry, int32 Orientation, bool bShowGeometryOverlay, bool bApplySafeZones, bool bAllowRuntimeRotation)
	{
		GPreviewDeviceOverlayBootstrap.Activate(Geometry, Orientation, bShowGeometryOverlay, bApplySafeZones, bAllowRuntimeRotation);
	}
}

#endif // PLATFORM_DESKTOP
