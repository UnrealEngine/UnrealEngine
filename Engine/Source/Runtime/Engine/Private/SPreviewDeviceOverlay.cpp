// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPreviewDeviceOverlay.h"

#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Layout/Margin.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"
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

	// The previewed screen is letterboxed to ScreenAspect; when absent, fill the widget.
	const float TargetAspect = ScreenAspect.Get();
	FVector2f ScreenSize = Win;
	FVector2f ScreenOrigin = FVector2f::ZeroVector;
	if (TargetAspect > 0.0f)
	{
		float RectW = Win.X;
		float RectH = RectW / TargetAspect;
		if (RectH > Win.Y)
		{
			RectH = Win.Y;
			RectW = RectH * TargetAspect;
		}
		ScreenSize = FVector2f(RectW, RectH);
		ScreenOrigin = (Win - ScreenSize) * 0.5f;
	}

	// Rotate the geometry from the device's native orientation to the on-screen one, in quarter turns.
	const int32 DeviceNativeOrientation = GeomH >= GeomW ? 1 : 0;
	const int32 RotationSteps = ((ScreenOrientation.Get() - DeviceNativeOrientation) % 4 + 4) % 4;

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
	// Odd rotations swap which device axis maps to each screen axis.
	const bool bOddRotation = (RotationSteps & 1) != 0;
	const float AvgScale = 0.5f * (ScreenSize.X / (bOddRotation ? GeomH : GeomW) + ScreenSize.Y / (bOddRotation ? GeomW : GeomH));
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
		TArray<FVector2D> Pts;
		Pts.Add(FVector2D(Q0.X, Q0.Y));
		Pts.Add(FVector2D(Q1.X, Q1.Y));
		Pts.Add(FVector2D(Q2.X, Q2.Y));
		Pts.Add(FVector2D(Q3.X, Q3.Y));
		Pts.Add(FVector2D(Q0.X, Q0.Y));
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, FLinearColor(0.0f, 0.85f, 1.0f, 1.0f), true, 1.5f);
	}
#endif // !UE_BUILD_SHIPPING

	return Layer;
}

namespace
{
	// Applies the previewed device's safe area and geometry overlay to a running game's viewport.
	class FPreviewDeviceOverlayBootstrap
	{
	public:
		void Activate(const FPreviewDeviceScreenGeometry& InGeometry, int32 InOrientation, bool bInShowGeometry, bool bInApplySafeZones)
		{
			if (bActive || (!bInShowGeometry && !bInApplySafeZones) || !InGeometry.IsSet())
			{
				return;
			}

			Geometry = InGeometry;
			// Quarter turns from landscape: 0=landscape, 1=portrait, 2=reverse landscape, 3=reverse portrait.
			Orientation = ((InOrientation % 4) + 4) % 4;
			bShowGeometry = bInShowGeometry;
			bSafeZonesEnabled = bInApplySafeZones;
			bActive = true;

			UE_LOG(LogDevicePreviewOverlay, Display, TEXT("Activated: orientation=%d res=%dx%d corners=%d cutouts=%d overlay=%d safezones=%d"), Orientation, Geometry.ResolutionX, Geometry.ResolutionY, Geometry.RoundedCorners.Num(), Geometry.Cutouts.Num(), bShowGeometry ? 1 : 0, bSafeZonesEnabled ? 1 : 0);

			ViewportCreatedHandle = UGameViewportClient::OnViewportCreated().AddRaw(this, &FPreviewDeviceOverlayBootstrap::OnViewportCreated);
			FCoreDelegates::OnEnginePreExit.AddRaw(this, &FPreviewDeviceOverlayBootstrap::Shutdown);

			// The viewport usually already exists by end of engine init.
			if (GEngine != nullptr && GEngine->GameViewport != nullptr)
			{
				OnViewportCreated();
			}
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
				UE_LOG(LogDevicePreviewOverlay, Warning, TEXT("No usable geometry in Json '%s'"), *JsonPath);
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

			Activate(ParsedGeometry, ParsedOrientation, /*bInShowGeometry*/ true, bParsedSafeZones);
		}
#endif // !UE_BUILD_SHIPPING

	private:
		void Shutdown()
		{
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
		}

		void OnViewportCreated()
		{
			if (!bActive || bAppliedToViewport || GEngine == nullptr || GEngine->GameViewport == nullptr)
			{
				return;
			}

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
					.ScreenOrientation(Orientation)
					.DrawSafeZoneOutline(bSafeZonesEnabled);
				GEngine->GameViewport->AddViewportWidgetContent(Overlay, 30000);
				UE_LOG(LogDevicePreviewOverlay, Display, TEXT("Overlay added to game viewport"));
			}
			bAppliedToViewport = true;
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

			UE_LOG(LogDevicePreviewOverlay, Display, TEXT("Safe zones applied: margins L=%.3f T=%.3f R=%.3f B=%.3f"), SafeZone.Left, SafeZone.Top, SafeZone.Right, SafeZone.Bottom);
			return true;
		}

		FPreviewDeviceScreenGeometry Geometry;
		int32 Orientation = 0;
		bool bShowGeometry = false;
		bool bSafeZonesEnabled = false;
		bool bActive = false;
		bool bAppliedToViewport = false;
		FDelegateHandle ViewportCreatedHandle;
		FDelegateHandle ViewportResizedHandle;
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
	void Activate(const FPreviewDeviceScreenGeometry& Geometry, int32 Orientation, bool bShowGeometryOverlay, bool bApplySafeZones)
	{
		GPreviewDeviceOverlayBootstrap.Activate(Geometry, Orientation, bShowGeometryOverlay, bApplySafeZones);
	}
}
