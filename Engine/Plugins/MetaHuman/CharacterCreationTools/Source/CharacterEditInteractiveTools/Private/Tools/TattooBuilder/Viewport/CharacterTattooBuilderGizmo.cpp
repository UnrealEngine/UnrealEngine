// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderGizmo.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "ToolContextInterfaces.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	using EHandle = FCharacterTattooBuilderGizmo::EHandle;

	/** Handle positions in layer-box coordinates, where (0, 0) is the top-left corner and Y increases downward. */
	static FVector2D GetHandlePoint(EHandle InHandle)
	{
		switch (InHandle)
		{
			case EHandle::Rotate:
				return FVector2D(0.5, -0.18);
			case EHandle::ResizeTopLeft:
				return FVector2D(0.0, 0.0);
			case EHandle::ResizeTop:
				return FVector2D(0.5, 0.0);
			case EHandle::ResizeTopRight:
				return FVector2D(1.0, 0.0);
			case EHandle::ResizeRight:
				return FVector2D(1.0, 0.5);
			case EHandle::ResizeBottomRight:
				return FVector2D(1.0, 1.0);
			case EHandle::ResizeBottom:
				return FVector2D(0.5, 1.0);
			case EHandle::ResizeBottomLeft:
				return FVector2D(0.0, 1.0);
			case EHandle::ResizeLeft:
				return FVector2D(0.0, 0.5);
			default:
				return FVector2D(0.5, 0.5);
		}
	}

	static constexpr EHandle AllHandles[] = { EHandle::Rotate, EHandle::ResizeTopLeft, EHandle::ResizeTop, EHandle::ResizeTopRight, EHandle::ResizeRight,
		EHandle::ResizeBottomRight, EHandle::ResizeBottom, EHandle::ResizeBottomLeft, EHandle::ResizeLeft, EHandle::Center };

	/** World position of InBoxPoint (box coordinates, Y down) on InFrame, lifted by InOffsetCm along the normal. */
	static FVector GetFramePoint(const FCharacterTattooBuilderGizmo::FFrame& InFrame, const FVector2D& InBoxPoint, float InOffsetCm)
	{
		const FVector2D Local = (InBoxPoint - FVector2D(0.5, 0.5)) * InFrame.HalfSizeCm * 2.0;
		return InFrame.Center + InFrame.Right * Local.X - InFrame.Up * Local.Y + InFrame.Normal * InOffsetCm;
	}

	static bool IsInFrontOfView(const FVector& InPosition, const FSceneView& InView)
	{
		return !InView.IsPerspectiveProjection()
			|| FVector::DotProduct(InPosition - InView.ViewMatrices.GetViewOrigin(), InView.GetViewDirection()) > 0.0;
	}

	/** The gizmo faces the camera and stays in front of it (WorldToPixel also projects negative clip-space W). */
	static bool IsFacingView(const FCharacterTattooBuilderGizmo::FFrame& InFrame, const FSceneView& InView)
	{
		const FVector ViewOrigin = InView.ViewMatrices.GetViewOrigin();
		const FVector ToEye = InView.IsPerspectiveProjection() ? (ViewOrigin - InFrame.Center) : -InView.GetViewDirection();
		return IsInFrontOfView(InFrame.Center, InView) && FVector::DotProduct(ToEye, InFrame.Normal) > 0.0;
	}

	static FLinearColor Highlight(const FLinearColor& InColor, bool bInHighlighted)
	{
		return bInHighlighted ? FMath::Lerp(InColor, FLinearColor::White, 0.5f) : InColor;
	}
}

void FCharacterTattooBuilderGizmo::SetFrame(const FFrame& InFrame)
{
	Frame = InFrame;
}

const FCharacterTattooBuilderGizmo::FFrame& FCharacterTattooBuilderGizmo::GetFrame() const
{
	return Frame;
}

FCharacterTattooBuilderGizmo::EHandle FCharacterTattooBuilderGizmo::HitTest(const FVector2D& InPixel, float InDpiScale, TNotNull<const UCharacterTattooBuilderConfig*> InConfig,
	IToolsContextRenderAPI* InRenderAPI) const
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	const FSceneView* View = InRenderAPI ? InRenderAPI->GetSceneView() : nullptr;
	if (!Frame.bValid || !View || !IsFacingView(Frame, *View))
	{
		return EHandle::None;
	}

	const double Radius = FMath::Max(0.0, double(InConfig->Viewport.GizmoHandlePickRadiusPixels) * FMath::Max(InDpiScale, 0.01f));
	double BestDistanceSquared = Radius * Radius;
	EHandle Best = EHandle::None;
	for (const EHandle Handle : AllHandles)
	{
		FVector2D Pixel;
		const FVector HandlePosition = GetFramePoint(Frame, GetHandlePoint(Handle), InConfig->Viewport.GizmoSurfaceOffsetCm);
		if (!IsInFrontOfView(HandlePosition, *View) || !View->WorldToPixel(HandlePosition, Pixel))
		{
			continue;
		}
		// Nearest wins; on a tie the earlier handle in AllHandles (rotate, corners, edges, then centre) is kept.
		const double DistanceSquared = FVector2D::DistSquared(Pixel, InPixel);
		if (DistanceSquared <= BestDistanceSquared && (Best == EHandle::None || DistanceSquared < BestDistanceSquared))
		{
			BestDistanceSquared = DistanceSquared;
			Best = Handle;
		}
	}
	return Best;
}

void FCharacterTattooBuilderGizmo::Render(IToolsContextRenderAPI* InRenderAPI, TNotNull<const UCharacterTattooBuilderConfig*> InConfig, EHandle InHighlighted) const
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	FPrimitiveDrawInterface* PDI = InRenderAPI ? InRenderAPI->GetPrimitiveDrawInterface() : nullptr;
	const FSceneView* View = InRenderAPI ? InRenderAPI->GetSceneView() : nullptr;
	// Not in the hit-proxy pass (the lines would cover the skin's proxy under them; handles are hit-tested in screen space).
	if (!Frame.bValid || !PDI || !View || PDI->IsHitTesting() || !IsFacingView(Frame, *View))
	{
		return;
	}

	const float Offset = InConfig->Viewport.GizmoSurfaceOffsetCm;
	const float DpiScale = static_cast<float>(InRenderAPI->GetCameraState().DPIScale);
	const float Thickness = FMath::Max(0.f, InConfig->Viewport.GizmoLineThickness) * FMath::Max(DpiScale, 0.01f);
	const FLinearColor FrameColor = InConfig->Viewport.GizmoFrameColor;

	const FVector Corners[4] = {
		GetFramePoint(Frame, FVector2D(0.0, 0.0), Offset),
		GetFramePoint(Frame, FVector2D(1.0, 0.0), Offset),
		GetFramePoint(Frame, FVector2D(1.0, 1.0), Offset),
		GetFramePoint(Frame, FVector2D(0.0, 1.0), Offset),
	};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		PDI->DrawLine(Corners[Index], Corners[(Index + 1) % 4], FrameColor, SDPG_Foreground, Thickness, 0.f, /*bScreenSpace*/ true);
	}
	// Connect the top-edge midpoint to the rotate handle.
	PDI->DrawLine(GetFramePoint(Frame, FVector2D(0.5, 0.0), Offset), GetFramePoint(Frame, GetHandlePoint(EHandle::Rotate), Offset),
		Highlight(FrameColor, InHighlighted == EHandle::Rotate), SDPG_Foreground, Thickness, 0.f, /*bScreenSpace*/ true);
}

void FCharacterTattooBuilderGizmo::DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI, TNotNull<const UCharacterTattooBuilderConfig*> InConfig, EHandle InHighlighted) const
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	const FSceneView* View = InRenderAPI ? InRenderAPI->GetSceneView() : nullptr;
	if (!Frame.bValid || !InCanvas || InCanvas->IsHitTesting() || !View || !IsFacingView(Frame, *View))
	{
		return;
	}

	// The HUD canvas is in DPI-scaled units: pixel / DPI, and the configured sizes are already DPI-independent.
	const float DpiScale = FMath::Max(InCanvas->GetDPIScale(), 0.01f);
	for (const EHandle Handle : AllHandles)
	{
		FVector2D Pixel;
		const FVector HandlePosition = GetFramePoint(Frame, GetHandlePoint(Handle), InConfig->Viewport.GizmoSurfaceOffsetCm);
		if (!IsInFrontOfView(HandlePosition, *View) || !View->WorldToPixel(HandlePosition, Pixel))
		{
			continue;
		}
		const float Size = Handle == EHandle::Rotate ? InConfig->Viewport.GizmoRotateHandleSizePixels : InConfig->Viewport.GizmoHandleSizePixels;
		const float Radius = FMath::Max(1.f, Size * 0.5f) * (Handle == InHighlighted ? 1.4f : 1.f);
		const FLinearColor Color = Highlight(Handle == EHandle::Center ? InConfig->Viewport.GizmoCenterColor : InConfig->Viewport.GizmoHandleColor, Handle == InHighlighted);
		// Dark rim first so the disc reads on light skin.
		FCanvasNGonItem Rim(Pixel / DpiScale, FVector2D(Radius + 1.f), 16, FLinearColor(0.f, 0.f, 0.f, 0.6f));
		Rim.BlendMode = SE_BLEND_Translucent;
		InCanvas->DrawItem(Rim);
		FCanvasNGonItem Disc(Pixel / DpiScale, FVector2D(Radius), 16, Color);
		Disc.BlendMode = SE_BLEND_Translucent;
		InCanvas->DrawItem(Disc);
	}
}

// ---------------- Posed stamp frames (shared with the gestures and the hover ghost of this folder) ----------------

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	const UCharacterTattooBuilderSurfaceData* FindSurfaceData(TNotNull<const UCharacterEditTattooBuilderTool*> InModel, FName InSurface)
	{
		const UCharacterTattooBuilderConfig* Config = InModel->GetConfig();
		const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
		if (!Surface)
		{
			return nullptr;
		}
		const FName BodyId = InModel->GetBodyId();
		for (const FName Key : { BodyId, FName(NAME_None) })
		{
			if (const UCharacterTattooBuilderSurfaceData* Data = Surface->SurfaceData.FindRef(Key))
			{
				return Data;
			}
		}
		return nullptr;
	}

	/**
	 * Express InDirection in the reference triangle basis (InE1, InE2), then rebuild it on the posed edges (InW1, InW2); carry its
	 * normal component along the posed normal, scaled by the area change.
	 */
	bool TransportDirection(const FVector& InE1, const FVector& InE2, const FVector& InW1, const FVector& InW2, const FVector& InDirection, FVector& OutDirection)
	{
		const double A = InE1.SizeSquared();
		const double B = FVector::DotProduct(InE1, InE2);
		const double C = InE2.SizeSquared();
		const double Det = A * C - B * B;
		const FVector N = FVector::CrossProduct(InE1, InE2);
		const FVector WN = FVector::CrossProduct(InW1, InW2);
		if (Det <= 1.e-12 * A * C || N.SizeSquared() < 1.e-16 || WN.SizeSquared() < 1.e-16)
		{
			return false;
		}
		const double X = FVector::DotProduct(InDirection, InE1);
		const double Y = FVector::DotProduct(InDirection, InE2);
		OutDirection = InW1 * ((C * X - B * Y) / Det) + InW2 * ((A * Y - B * X) / Det)
			+ WN.GetSafeNormal() * FVector::DotProduct(InDirection, N.GetSafeNormal()) * FMath::Sqrt(WN.Size() / N.Size());
		return !OutDirection.ContainsNaN() && !OutDirection.IsNearlyZero();
	}

	/**
	 * The posed frame of a stamp layer (gizmo, projector ghost): centre and normal from the picker's posed anchor point, right/up =
	 * the anchor's reference frame rotated by the stamp rotation and transported onto the posed anchor triangle. Without reference
	 * positions, project the rotated axes onto the posed tangent plane.
	 */
	bool MakePosedStampFrame(TNotNull<const UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer, FCharacterTattooBuilderGizmo::FFrame& OutFrame)
	{
		OutFrame = FCharacterTattooBuilderGizmo::FFrame();
		const ICharacterTattooBuilderPicker* Picker = InModel->GetPicker();
		const FCharacterTattooBuilderSurfaceAnchor& Anchor = InLayer.Stamp.Anchor;
		if (!Picker || InLayer.Kind != ECharacterTattooBuilderLayerKind::Stamp || Anchor.Triangle == INDEX_NONE)
		{
			return false;
		}
		ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
		if (!Picker->GetPosedPoint({ Anchor.Surface, Anchor.Triangle, Anchor.Barycentric }, PosedPoint))
		{
			return false;
		}
		FVector Center = PosedPoint.Position;
		FVector Normal = PosedPoint.Normal;
		if (!Normal.Normalize())
		{
			return false;
		}

		const double Radians = FMath::DegreesToRadians(double(InLayer.Stamp.RotationDegrees));
		const double Cos = FMath::Cos(Radians);
		const double Sin = FMath::Sin(Radians);
		const FVector ReferenceRight = Cos * Anchor.Right + Sin * Anchor.Up;
		const FVector ReferenceUp = -Sin * Anchor.Right + Cos * Anchor.Up;

		FVector Right = ReferenceRight;
		FVector Down = -ReferenceUp;
		TStaticArray<FVector, 3> Posed;
		const UCharacterTattooBuilderSurfaceData* Data = FindSurfaceData(InModel, Anchor.Surface);
		const int32 Base = Anchor.Triangle * 3;
		if (Data && Data->Indices.IsValidIndex(Base + 2) && Picker->GetPosedTriangle(Anchor.Surface, Anchor.Triangle, Posed))
		{
			const FVector P0(Data->Positions[Data->Indices[Base]]);
			const FVector P1(Data->Positions[Data->Indices[Base + 1]]);
			const FVector P2(Data->Positions[Data->Indices[Base + 2]]);
			// The posed normal points the way the anchor's normal does relative to the triangle winding (a picker whose recomputed
			// normals come out inverted would otherwise hide the gizmo and sink the ghost).
			const FVector ReferenceCross = FVector::CrossProduct(P1 - P0, P2 - P0);
			const FVector PosedCross = FVector::CrossProduct(Posed[1] - Posed[0], Posed[2] - Posed[0]);
			const double Winding = FVector::DotProduct(ReferenceCross, Anchor.Normal);
			if (Winding != 0.0 && FVector::DotProduct(PosedCross, Normal) * Winding < 0.0)
			{
				Normal = -Normal;
			}
			FVector TransportedRight;
			FVector TransportedDown;
			if (TransportDirection(P1 - P0, P2 - P0, Posed[1] - Posed[0], Posed[2] - Posed[0], ReferenceRight, TransportedRight)
				&& TransportDirection(P1 - P0, P2 - P0, Posed[1] - Posed[0], Posed[2] - Posed[0], -ReferenceUp, TransportedDown))
			{
				Right = TransportedRight;
				Down = TransportedDown;
			}
		}
		// Tangent-plane basis: right first, then down orthogonal to it (keeps the handedness of the transported pair).
		Right -= Normal * FVector::DotProduct(Normal, Right);
		if (!Right.Normalize())
		{
			return false;
		}
		Down -= Normal * FVector::DotProduct(Normal, Down) + Right * FVector::DotProduct(Right, Down);
		if (!Down.Normalize())
		{
			return false;
		}
		OutFrame.LayerId = InLayer.Id;
		OutFrame.Center = Center;
		OutFrame.Right = Right;
		OutFrame.Up = -Down;
		OutFrame.Normal = Normal;
		OutFrame.HalfSizeCm = InLayer.Stamp.SizeCm * 0.5;
		OutFrame.bValid = true;
		return true;
	}
}
