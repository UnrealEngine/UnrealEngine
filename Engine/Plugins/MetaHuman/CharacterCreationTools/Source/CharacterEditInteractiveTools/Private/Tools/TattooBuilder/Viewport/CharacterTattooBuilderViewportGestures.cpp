// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportGestures.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "InteractiveToolManager.h"
#include "Layout/Geometry.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "ToolContextInterfaces.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderGizmo.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderHoverGhost.h"
#include "UnrealClient.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderViewportGestures"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderViewport, Log, All);

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	/** Defined in CharacterTattooBuilderGizmo.cpp. */
	bool MakePosedStampFrame(TNotNull<const UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer, FCharacterTattooBuilderGizmo::FFrame& OutFrame);

	/** Modifier id the tool registers for the gesture-cancelling modifiers (Alt/Ctrl/Cmd that are not a configured gesture modifier). */
	static constexpr int32 CancelModifierId = 3;

	/** The view-model is the tool's protected state; the gestures are its private helper (same module). */
	struct FTattooToolAccess : public UCharacterTattooBuilderInteractiveTool
	{
		static FCharacterTattooBuilderViewModel* GetViewModel(TNotNull<const UCharacterTattooBuilderInteractiveTool*> InTool)
		{
			return ((*InTool).*(&FTattooToolAccess::ViewModel)).Get();
		}
	};

	/**
	 * An IToolsContextRenderAPI over a view rebuilt from the last rendered frame: gives the gizmo hit test a projection while input
	 * arrives between frames. No PDI.
	 */
	class FCachedViewRenderAPI : public IToolsContextRenderAPI
	{
	public:
		FCachedViewRenderAPI(const FSceneView* InView, const FViewCameraState& InCamera)
			: View(InView)
			, Camera(InCamera)
		{
		}
		virtual FPrimitiveDrawInterface* GetPrimitiveDrawInterface() override
		{
			return nullptr;
		}
		virtual const FSceneView* GetSceneView() override
		{
			return View;
		}
		virtual FViewCameraState GetCameraState() override
		{
			return Camera;
		}
		virtual EViewInteractionState GetViewInteractionState() override
		{
			return EViewInteractionState::Focused;
		}
	private:
		const FSceneView* View;
		FViewCameraState Camera;
	};

	/** A family-less view with InView's projection (WorldToPixel only). */
	static TUniquePtr<FSceneView> MakeProjectionView(const FSceneView& InView)
	{
		FSceneViewInitOptions Options;
		Options.ViewOrigin = InView.ViewMatrices.GetViewOrigin();
		Options.ViewRotationMatrix = InView.ViewMatrices.GetTranslatedViewMatrix().RemoveTranslation();
		Options.ProjectionMatrix = InView.ViewMatrices.GetViewToClip();
		Options.SetViewRectangle(InView.UnscaledViewRect);
		return MakeUnique<FSceneView>(Options);
	}

	static bool IsModifierDown(ECharacterTattooBuilderModifierKey InModifier, const FInputDeviceState& InInput)
	{
		switch (InModifier)
		{
			case ECharacterTattooBuilderModifierKey::Shift:
				return InInput.bShiftKeyDown;
			case ECharacterTattooBuilderModifierKey::Control:
				return InInput.bCtrlKeyDown;
			case ECharacterTattooBuilderModifierKey::Alt:
				return InInput.bAltKeyDown;
			case ECharacterTattooBuilderModifierKey::Command:
				return InInput.bCmdKeyDown;
			default:
				return false;
		}
	}

	/** Clamp a stamp-size scale factor to the configured range. */
	static FVector2D ClampRatio(const FVector2D& InSize, double InFactor, const FVector2f& InRange)
	{
		const double MinSide = FMath::Max(InSize.GetMin(), UE_DOUBLE_SMALL_NUMBER);
		const double MaxSide = FMath::Max(InSize.GetMax(), UE_DOUBLE_SMALL_NUMBER);
		return InSize * FMath::Clamp(InFactor, double(InRange.X) / MinSide, double(InRange.Y) / MaxSide);
	}

	/** Clamp depth using the larger stamp dimension and configured ratio and range. */
	static float DepthForSize(TNotNull<const UCharacterTattooBuilderConfig*> InConfig, const FVector2D& InSizeCm)
	{
		return FMath::Clamp(float(InSizeCm.GetMax()) * InConfig->Limits.DepthRatio, InConfig->Limits.DepthClampCm.X, InConfig->Limits.DepthClampCm.Y);
	}

	/** Point of InRay on the frozen gizmo plane, in cm along (Right, Down) from the centre. */
	static bool RayToFramePoint(const FCharacterTattooBuilderGizmo::FFrame& InFrame, const FRay& InRay, FVector2D& OutPoint)
	{
		const FVector Down = -InFrame.Up;
		const FVector Normal = FVector::CrossProduct(InFrame.Right, Down).GetSafeNormal();
		const double Denominator = FVector::DotProduct(Normal, InRay.Direction);
		if (!InFrame.bValid || FMath::Abs(Denominator) < 1.e-8)
		{
			return false;
		}
		const double T = FVector::DotProduct(Normal, InFrame.Center - InRay.Origin) / Denominator;
		if (!FMath::IsFinite(T) || T < 0.0)
		{
			return false;
		}
		const FVector Delta = InRay.Origin + InRay.Direction * T - InFrame.Center;
		const double A = InFrame.Right.SizeSquared();
		const double B = FVector::DotProduct(InFrame.Right, Down);
		const double C = Down.SizeSquared();
		const double D = A * C - B * B;
		if (D <= UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}
		const double X = FVector::DotProduct(Delta, InFrame.Right);
		const double Y = FVector::DotProduct(Delta, Down);
		OutPoint = FVector2D((C * X - B * Y) / D, (A * Y - B * X) / D);
		return !OutPoint.ContainsNaN();
	}

	/** World ray through InPixel (pixel centre) of a InViewportSize viewport seen by InCamera. */
	static FRay MakeRayThroughPixel(const FViewCameraState& InCamera, const FVector2D& InPixel, const FIntPoint& InViewportSize)
	{
		const double Width = FMath::Max(1, InViewportSize.X);
		const double Height = FMath::Max(1, InViewportSize.Y);
		const double NdcX = 2.0 * (FMath::FloorToDouble(InPixel.X) + 0.5) / Width - 1.0;
		const double NdcY = 1.0 - 2.0 * (FMath::FloorToDouble(InPixel.Y) + 0.5) / Height;
		const double Aspect = Width / Height;
		if (InCamera.bIsOrthographic)
		{
			const double HalfWidth = InCamera.OrthoWorldCoordinateWidth * 0.5;
			const FVector Origin = InCamera.Position + InCamera.Right() * (NdcX * HalfWidth) + InCamera.Up() * (NdcY * HalfWidth / Aspect);
			return FRay(Origin, InCamera.Forward(), /*bDirectionIsNormalized*/ true);
		}
		const double TanHalf = FMath::Tan(FMath::DegreesToRadians(double(InCamera.HorizontalFOVDegrees)) * 0.5);
		const FVector Direction = InCamera.Forward() + InCamera.Right() * (NdcX * TanHalf) + InCamera.Up() * (NdcY * TanHalf / Aspect);
		return FRay(InCamera.Position, Direction.GetSafeNormal(), /*bDirectionIsNormalized*/ true);
	}

	static bool CameraEquals(const FViewCameraState& InA, const FViewCameraState& InB)
	{
		return InA.Position.Equals(InB.Position, 1.e-5) && InA.Orientation.Equals(InB.Orientation, 1.e-6) && InA.bIsOrthographic == InB.bIsOrthographic
			&& FMath::IsNearlyEqual(InA.HorizontalFOVDegrees, InB.HorizontalFOVDegrees, 1.e-4f);
	}
}

struct FCharacterTattooBuilderViewportGestures::FImpl
{
	using EHandle = FCharacterTattooBuilderGizmo::EHandle;
	using FFrame = FCharacterTattooBuilderGizmo::FFrame;

	enum class EState : uint8
	{
		Idle,
		/** Press on skin with artwork armed; a release within ClickMoveTolerancePixels places a stamp. */
		PressPlace,
		/** Press on a stamp (centre handle, selection point or covered pixel) or a UV layer; a drag past DragStartPixels moves it. */
		PressLayer,
		/** Press on a rotate/resize handle; a drag past DragStartPixels starts the transform. */
		PressHandle,
		/** Press on visible bare skin with nothing armed; a click clears the selection. */
		PressEmpty,
		Move,
		MoveUV,
		Rotate,
		Resize,
	};

	/** What the press will do (decided in CanBeginClickDrag, used by OnPress). */
	struct FPendingPress
	{
		EState State = EState::Idle;
		EHandle Handle = EHandle::None;
		FGuid LayerId;
		FCharacterTattooBuilderSurfaceHit Hit;
	};

	TWeakObjectPtr<UCharacterTattooBuilderInteractiveTool> Tool;
	FCharacterTattooBuilderGizmo Gizmo;
	TUniquePtr<FCharacterTattooBuilderHoverGhost> Ghost;

	/** Hover. */
	bool bHovering = false;
	FInputDeviceRay HoverRay;
	uint64 NextRequestId = 1;
	FCharacterTattooBuilderSurfaceHit HoverHit;
	bool bHoverOnVisibleSkin = false;
	FCharacterTattooBuilderSurfaceAnchor HoverAnchor;
	bool bHoverAnchorValid = false;
	FGuid HoverGhostId = FGuid::NewGuid();
	EHandle HoverHandle = EHandle::None;
	/** Drop feedback (ViewportDropHandler with bInCommit false): artwork shown under the drag, expires without calls. */
	TWeakObjectPtr<UTexture2D> DropArtwork;
	FName DropPreset;
	double DropHoverSeconds = 0.0;

	/** Visibility gate: hover reads the proxy at most every VisibilityCheckSeconds; presses read it fresh. */
	double LastHoverGateSeconds = -1.e9;
	bool bLastHoverGate = false;
	double LastCenterGateSeconds = -1.e9;
	bool bLastCenterGate = false;
	/** Layer the centre gate answer is for (a new selection waits for the next tick's answer). */
	FGuid CenterGateLayer;

	/** The last rendered view (gizmo hit test between frames). */
	TUniquePtr<FSceneView> ProjectionView;
	FViewCameraState RenderedCamera;
	bool bHasRenderedView = false;
	double RenderedSeconds = 0.0;
	float DpiScale = 1.f;
	bool bGizmoCenterVisible = false;
	/** Selection points (stamp centres) of the last frame, screen pixels, topmost last. */
	TArray<TPair<FGuid, FVector2D>> SelectionPoints;

	/** Gesture. */
	EState State = EState::Idle;
	FPendingPress Pending;
	FVector2D PressPixel = FVector2D::ZeroVector;
	FCharacterTattooBuilderSurfaceHit PressHit;
	FCharacterTattooBuilderLayer PressLayer;
	EHandle ActiveHandle = EHandle::None;
	FFrame PressFrame;
	FVector2D PressPlanePoint = FVector2D::ZeroVector;
	bool bPreviewApplied = false;
	/** First picker request of the current stamp move: older results (hover, an earlier gesture) never move the stamp. */
	uint64 MoveFirstRequestId = 0;
	bool bRotateSnap = false;
	bool bAspectLockInvert = false;

	/** Host state changed while the tool runs (restored on Shutdown). */
	TMap<TWeakObjectPtr<USkinnedMeshComponent>, int32> SavedForcedLODs;

	UCharacterTattooBuilderInteractiveTool* GetTool() const { return Tool.Get(); }

	UCharacterEditTattooBuilderTool* GetModel() const
	{
		const UCharacterTattooBuilderInteractiveTool* InteractiveTool = GetTool();
		UCharacterEditTattooBuilderTool* Model = InteractiveTool ? InteractiveTool->GetHostTool() : nullptr;
		return IsValid(Model) ? Model : nullptr;
	}

	const UCharacterTattooBuilderConfig* GetConfig() const
	{
		const UCharacterEditTattooBuilderTool* Model = GetModel();
		return Model ? Model->GetConfig() : nullptr;
	}

	FCharacterTattooBuilderViewModel* GetViewModel() const
	{
		const UCharacterTattooBuilderInteractiveTool* InteractiveTool = GetTool();
		return InteractiveTool ? UE::CharacterEditInteractiveTools::Tattoo::Private::FTattooToolAccess::GetViewModel(InteractiveTool) : nullptr;
	}

	TArray<TWeakObjectPtr<USkinnedMeshComponent>> GetSkinComponents() const
	{
		TArray<TWeakObjectPtr<USkinnedMeshComponent>> Result;
		if (const UCharacterEditTattooBuilderTool* Model = GetModel())
		{
			for (const TPair<FName, TWeakObjectPtr<USkinnedMeshComponent>>& Pair : Model->GetSkinComponents())
			{
				if (Pair.Value.IsValid())
				{
					Result.AddUnique(Pair.Value);
				}
			}
		}
		return Result;
	}

	IToolsContextQueriesAPI* GetQueries() const
	{
		UCharacterTattooBuilderInteractiveTool* InteractiveTool = GetTool();
		UInteractiveToolManager* Manager = InteractiveTool ? InteractiveTool->GetToolManager() : nullptr;
		return Manager ? Manager->GetContextQueriesAPI() : nullptr;
	}

	FViewport* GetViewport() const
	{
		IToolsContextQueriesAPI* Queries = GetQueries();
		if (!Queries)
		{
			return nullptr;
		}
		FViewport* Viewport = Queries->GetHoveredViewport();
		return Viewport ? Viewport : Queries->GetFocusedViewport();
	}

	void ReportStatus(const FText& InMessage) const
	{
		if (FCharacterTattooBuilderViewModel* ViewModel = GetViewModel())
		{
			ViewModel->ReportError(InMessage);
		}
		if (UCharacterTattooBuilderInteractiveTool* InteractiveTool = GetTool())
		{
			InteractiveTool->GetToolManager()->DisplayMessage(InMessage, EToolMessageLevel::UserWarning);
		}
	}

	/** Artwork and preset to stamp: a drop in progress, else the view-model's armed artwork in Viewport placement mode. */
	bool GetArmed(UTexture2D*& OutArtwork, FName& OutPreset) const
	{
		if (UTexture2D* Dropped = DropArtwork.Get(); Dropped && FPlatformTime::Seconds() - DropHoverSeconds < 0.25)
		{
			OutArtwork = Dropped;
			OutPreset = DropPreset;
			return true;
		}
		const FCharacterTattooBuilderViewModel* ViewModel = GetViewModel();
		if (!ViewModel || ViewModel->GetPlacementMode() != FCharacterTattooBuilderViewModel::EPlacementMode::Viewport || !ViewModel->GetArmedArtwork())
		{
			return false;
		}
		OutArtwork = ViewModel->GetArmedArtwork();
		OutPreset = ViewModel->GetArmedPreset();
		return true;
	}

	/** The stamp placement creates: preset width scaled by texture aspect, preset rotation, and configured depth. */
	FCharacterTattooBuilderLayer MakePlacementLayer(UTexture2D* InArtwork, FName InPreset, const FCharacterTattooBuilderSurfaceAnchor& InAnchor) const
	{
		using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

		const UCharacterTattooBuilderConfig* Config = GetConfig();
		const FCharacterTattooBuilderPreset* Preset = Config && !InPreset.IsNone() ? Config->FindPreset(InPreset) : nullptr;
		const FCharacterTattooBuilderPreset Defaults;
		const float Width = Preset ? Preset->DefaultStampWidthCm : Defaults.DefaultStampWidthCm;
		// The source size (editor: the imported size, known while the texture compiles; runtime: the platform size).
		const FIntPoint TextureSize = InArtwork ? InArtwork->GetImportedSize() : FIntPoint::ZeroValue;
		const int32 TextureWidth = TextureSize.X;
		const int32 TextureHeight = TextureSize.Y;
		const double Aspect = TextureWidth > 0 && TextureHeight > 0 ? double(TextureHeight) / double(TextureWidth) : 1.0;

		FCharacterTattooBuilderLayer Layer;
		Layer.Id = HoverGhostId;
		Layer.Name = InArtwork ? InArtwork->GetName() : FString();
		Layer.Kind = ECharacterTattooBuilderLayerKind::Stamp;
		Layer.Artwork = InArtwork;
		Layer.Opacity = Preset ? Preset->DefaultOpacity : 1.f;
		Layer.Stamp.Anchor = InAnchor;
		Layer.Stamp.SizeCm = FVector2D(Width, Width * Aspect);
		Layer.Stamp.RotationDegrees = Preset ? Preset->DefaultRotationDegrees : Defaults.DefaultRotationDegrees;
		Layer.Stamp.DepthCm = Config ? DepthForSize(Config, Layer.Stamp.SizeCm) : Layer.Stamp.DepthCm;
		Layer.Stamp.MinFacing = Config ? Config->Limits.DefaultMinFacing : Layer.Stamp.MinFacing;
		return Layer;
	}

	/**
	 * Visibility gate: the hit proxy at InPixel is one of the host's skin components. Hover reuses the last answer for
	 * VisibilityCheckSeconds; presses read the proxy fresh. Passes without a viewport (scripts, tests) or registered components.
	 * bInInvalidate (fresh reads only): redraw the viewport's hit proxies first; false reads the map a previous fresh read of the same
	 * press already redrew.
	 */
	bool PassesGate(const FVector2D& InPixel, bool bInFresh, bool bInInvalidate, double& InOutLastSeconds, bool& InOutLastResult) const
	{
		const UCharacterTattooBuilderConfig* Config = GetConfig();
		if (!Config || !Config->Viewport.bRequireVisibleSkin)
		{
			return true;
		}
		FViewport* Viewport = GetViewport();
		const TArray<TWeakObjectPtr<USkinnedMeshComponent>> SkinComponents = GetSkinComponents();
		if (!Viewport || SkinComponents.IsEmpty())
		{
			return true;
		}
		const double Now = FPlatformTime::Seconds();
		if (!bInFresh && Now - InOutLastSeconds < Config->Viewport.VisibilityCheckSeconds)
		{
			return InOutLastResult;
		}
		if (bInFresh && bInInvalidate)
		{
			Viewport->InvalidateHitProxy();
		}
		const FIntPoint Size = Viewport->GetSizeXY();
		const int32 X = FMath::Clamp(FMath::FloorToInt32(InPixel.X), 0, FMath::Max(0, Size.X - 1));
		const int32 Y = FMath::Clamp(FMath::FloorToInt32(InPixel.Y), 0, FMath::Max(0, Size.Y - 1));
		bool bVisible = false;
		if (HHitProxy* Proxy = Viewport->GetHitProxy(X, Y))
		{
			if (Proxy->IsA(HActor::StaticGetType()))
			{
				const UPrimitiveComponent* Component = static_cast<HActor*>(Proxy)->PrimComponent;
				bVisible = Component && SkinComponents.ContainsByPredicate([Component](const TWeakObjectPtr<USkinnedMeshComponent>& InSkin)
				{
					return InSkin.Get() == Component;
				});
			}
		}
		InOutLastSeconds = Now;
		InOutLastResult = bVisible;
		return bVisible;
	}

	bool PassesHoverGate(const FVector2D& InPixel)
	{
		return PassesGate(InPixel, /*bInFresh*/ false, /*bInInvalidate*/ false, LastHoverGateSeconds, bLastHoverGate);
	}

	/**
	 * Fresh gate for a committing press or drop. InOutProxiesRedrawn: false redraws the hit proxies and sets it, so one press that asks
	 * twice (the gizmo centre, then the cursor) redraws them once.
	 */
	bool PassesPressGate(const FVector2D& InPixel, bool& InOutProxiesRedrawn)
	{
		double Seconds = 0.0;
		bool bResult = false;
		const bool bVisible = PassesGate(InPixel, /*bInFresh*/ true, /*bInInvalidate*/ !InOutProxiesRedrawn, Seconds, bResult);
		InOutProxiesRedrawn = true;
		// A fresh answer is also the newest hover answer.
		LastHoverGateSeconds = FPlatformTime::Seconds();
		bLastHoverGate = bVisible;
		return bVisible;
	}

	/**
	 * Trace for this very ray without waiting for the GPU: the newest published posed positions (authoring UV and layer
	 * under the hit filled by the model). Only when nothing is published yet (the first query after the surfaces changed) does it
	 * fall back to the blocking TraceSkin once.
	 */
	FCharacterTattooBuilderSurfaceHit Trace(const FRay& InRay) const
	{
		const UCharacterEditTattooBuilderTool* Model = GetModel();
		if (!Model)
		{
			return FCharacterTattooBuilderSurfaceHit();
		}
		FCharacterTattooBuilderSurfaceHit Hit;
		if (Model->TraceSkinLatest(InRay.Origin, InRay.Direction, Hit))
		{
			return Hit;
		}
		return Model->TraceSkin(InRay.Origin, InRay.Direction);
	}

	/** Latest-result query (hover, stamp drag): the newest finished pick, never blocking. False when nothing finished yet. */
	bool PickLatest(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit)
	{
		uint64 RequestId = 0;
		uint64 ResultId = 0;
		return PickLatest(InRay, OutHit, RequestId, ResultId);
	}

	/**
	 * As above, with the id of this ray's request and the id of the request the returned hit answers. An asynchronous picker
	 * returns the newest finished result, which can be the answer to an earlier ray (OutResultId < OutRequestId).
	 */
	bool PickLatest(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit, uint64& OutRequestId, uint64& OutResultId)
	{
		UCharacterEditTattooBuilderTool* Model = GetModel();
		ICharacterTattooBuilderPicker* Picker = Model ? Model->GetPicker() : nullptr;
		OutRequestId = NextRequestId++;
		if (!Picker)
		{
			OutHit = Trace(InRay);
			OutResultId = OutRequestId;
			return true;
		}
		OutResultId = 0;
		return Picker->Pick(OutRequestId, InRay, OutHit, OutResultId);
	}

	// ---------------- Host state ----------------

	void ForceSkinLOD()
	{
		// Picking and the ghost use LOD0 positions; keep LOD0 visible while the tool runs.
		for (const TWeakObjectPtr<USkinnedMeshComponent>& WeakComponent : GetSkinComponents())
		{
			USkinnedMeshComponent* Component = WeakComponent.Get();
			if (Component && !SavedForcedLODs.Contains(WeakComponent))
			{
				SavedForcedLODs.Add(WeakComponent, Component->GetForcedLOD());
				Component->SetForcedLOD(1);
			}
		}
	}

	void RestoreSkinLOD()
	{
		for (const TPair<TWeakObjectPtr<USkinnedMeshComponent>, int32>& Pair : SavedForcedLODs)
		{
			if (USkinnedMeshComponent* Component = Pair.Key.Get())
			{
				Component->SetForcedLOD(Pair.Value);
			}
		}
		SavedForcedLODs.Reset();
	}

	// ---------------- Gestures ----------------

	bool IsGestureActive() const
	{
		return State != EState::Idle;
	}

	bool IsHandleUsable() const
	{
		if (!bHasRenderedView || !Gizmo.GetFrame().bValid || !bGizmoCenterVisible || FPlatformTime::Seconds() - RenderedSeconds > 0.5)
		{
			return false;
		}
		// The handles were drawn for the previous frame's camera; do not hit-test them after the view moves.
		if (IToolsContextQueriesAPI* Queries = GetQueries())
		{
			FViewCameraState Camera;
			Queries->GetCurrentViewState(Camera);
			if (!UE::CharacterEditInteractiveTools::Tattoo::Private::CameraEquals(Camera, RenderedCamera))
			{
				return false;
			}
		}
		const UCharacterEditTattooBuilderTool* Model = GetModel();
		return Model && Model->GetSelectedLayer() == Gizmo.GetFrame().LayerId;
	}

	EHandle HitTestHandle(const FVector2D& InPixel) const
	{
		const UCharacterTattooBuilderConfig* Config = GetConfig();
		if (!Config || !IsHandleUsable())
		{
			return EHandle::None;
		}
		UE::CharacterEditInteractiveTools::Tattoo::Private::FCachedViewRenderAPI RenderAPI(ProjectionView.Get(), RenderedCamera);
		return Gizmo.HitTest(InPixel, DpiScale, Config, &RenderAPI);
	}

	FGuid HitTestSelectionPoint(const FVector2D& InPixel) const
	{
		const UCharacterTattooBuilderConfig* Config = GetConfig();
		if (!Config || !bHasRenderedView)
		{
			return FGuid();
		}
		const double Radius = Config->Viewport.GizmoHandlePickRadiusPixels * DpiScale;
		double Best = Radius * Radius;
		FGuid BestId;
		// Topmost last: on equal distance the later (upper) layer wins.
		for (const TPair<FGuid, FVector2D>& Point : SelectionPoints)
		{
			const double DistanceSquared = FVector2D::DistSquared(Point.Value, InPixel);
			if (DistanceSquared <= Best)
			{
				Best = DistanceSquared;
				BestId = Point.Key;
			}
		}
		return BestId;
	}

	FPendingPress DecidePress(const FInputDeviceRay& InPressPos)
	{
		FPendingPress Press;
		UCharacterEditTattooBuilderTool* Model = GetModel();
		if (!Model || !GetConfig())
		{
			return Press;
		}
		const FVector2D Pixel = InPressPos.bHas2D ? InPressPos.ScreenPosition : FVector2D::ZeroVector;
		bool bProxiesRedrawn = false;

		// 1. A handle of the selected layer's gizmo (nearest; beats everything under it).
		if (InPressPos.bHas2D)
		{
			const EHandle Handle = HitTestHandle(Pixel);
			if (Handle != EHandle::None && PassesPressGate(ProjectedCenterPixel(), bProxiesRedrawn))
			{
				Press.State = Handle == EHandle::Center ? EState::PressLayer : EState::PressHandle;
				Press.Handle = Handle;
				Press.LayerId = Gizmo.GetFrame().LayerId;
				return Press;
			}
		}

		// 2. Visible skin under the cursor.
		const FCharacterTattooBuilderSurfaceHit Hit = Trace(InPressPos.WorldRay);
		const bool bOnSkin = Hit.bHit && (!InPressPos.bHas2D || PassesPressGate(Pixel, bProxiesRedrawn));
		UTexture2D* Artwork = nullptr;
		FName Preset;
		if (bOnSkin && GetArmed(Artwork, Preset))
		{
			Press.State = EState::PressPlace;
			Press.Hit = Hit;
			return Press;
		}

		// 3. A stamp's selection point, else the layer whose coverage the hit is in.
		if (InPressPos.bHas2D)
		{
			const FGuid PointLayer = HitTestSelectionPoint(Pixel);
			if (PointLayer.IsValid())
			{
				Press.State = EState::PressLayer;
				Press.LayerId = PointLayer;
				Press.Hit = Hit;
				return Press;
			}
		}
		if (bOnSkin && Hit.LayerId.IsValid())
		{
			Press.State = EState::PressLayer;
			Press.LayerId = Hit.LayerId;
			Press.Hit = Hit;
		}
		else if (bOnSkin)
		{
			// Visible bare skin: the press is the tool's (a click clears the selection, as on the canvas).
			Press.State = EState::PressEmpty;
			Press.Hit = Hit;
		}
		return Press;
	}

	FVector2D ProjectedCenterPixel() const
	{
		FVector2D Pixel = FVector2D::ZeroVector;
		if (ProjectionView.IsValid() && Gizmo.GetFrame().bValid)
		{
			ProjectionView->WorldToPixel(Gizmo.GetFrame().Center, Pixel);
		}
		return Pixel;
	}

	void BeginPress(const FInputDeviceRay& InPressPos)
	{
		UCharacterEditTattooBuilderTool* Model = GetModel();
		const FPendingPress Press = Pending;
		Pending = FPendingPress();
		State = EState::Idle;
		bPreviewApplied = false;
		ActiveHandle = EHandle::None;
		if (!Model || Press.State == EState::Idle)
		{
			return;
		}
		PressPixel = InPressPos.bHas2D ? InPressPos.ScreenPosition : FVector2D::ZeroVector;
		PressHit = Press.Hit;

		if (Press.State == EState::PressPlace || Press.State == EState::PressEmpty)
		{
			State = Press.State;
			return;
		}

		FText Error;
		if (Model->GetSelectedLayer() != Press.LayerId && !Model->SetSelectedLayer(Press.LayerId, Error))
		{
			ReportStatus(Error);
			return;
		}
		if (!Model->GetLayer(Press.LayerId, PressLayer))
		{
			return;
		}
		// The press snapshot: every sample is computed from it (no drift); the history continues from the stamp's anchor.
		if (PressLayer.Kind == ECharacterTattooBuilderLayerKind::Stamp)
		{
			Model->ResetAnchorFrame(PressLayer.Stamp.Anchor);
			UE::CharacterEditInteractiveTools::Tattoo::Private::MakePosedStampFrame(Model, PressLayer, PressFrame);
		}
		else
		{
			PressFrame = FFrame();
		}
		ActiveHandle = Press.Handle;
		if (Press.State == EState::PressHandle)
		{
			if (!PressFrame.bValid || !UE::CharacterEditInteractiveTools::Tattoo::Private::RayToFramePoint(PressFrame, InPressPos.WorldRay, PressPlanePoint))
			{
				return;
			}
		}
		State = Press.State;
	}

	void UpdateDrag(const FInputDeviceRay& InDragPos)
	{
		using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

		const UCharacterTattooBuilderConfig* Config = GetConfig();
		UCharacterEditTattooBuilderTool* Model = GetModel();
		if (!Config || !Model || State == EState::Idle)
		{
			return;
		}
		const double Distance = InDragPos.bHas2D ? FVector2D::Distance(InDragPos.ScreenPosition, PressPixel) : TNumericLimits<double>::Max();

		if (State == EState::PressLayer || State == EState::PressHandle)
		{
			if (Distance <= Config->Viewport.DragStartPixels)
			{
				return;
			}
			if (State == EState::PressHandle)
			{
				State = ActiveHandle == EHandle::Rotate ? EState::Rotate : EState::Resize;
			}
			else
			{
				State = PressLayer.Kind == ECharacterTattooBuilderLayerKind::Stamp ? EState::Move : EState::MoveUV;
				MoveFirstRequestId = NextRequestId;
			}
		}

		FCharacterTattooBuilderLayer Layer = PressLayer;
		switch (State)
		{
			case EState::Move:
			{
				FCharacterTattooBuilderSurfaceHit Hit;
				uint64 RequestId = 0;
				uint64 ResultId = 0;
				if (!PickLatest(InDragPos.WorldRay, Hit, RequestId, ResultId) || !Hit.bHit || ResultId < MoveFirstRequestId)
				{
					return;   // Off-skin samples and answers to rays from before this move are ignored.
				}
				if (ResultId != RequestId)
				{
					// The newest finished pick answers an earlier ray of this drag. Apply it only while this sample's own ray is on the skin
					// (newest CPU posed positions, no GPU wait): once the cursor has left the skin, an in-flight answer must not move the stamp.
					FCharacterTattooBuilderSurfaceHit Own;
					if (Model->TraceSkinLatest(InDragPos.WorldRay.Origin, InDragPos.WorldRay.Direction, Own) && !Own.bHit)
					{
						return;
					}
				}
				FCharacterTattooBuilderSurfaceAnchor Anchor;
				FText Error;
				if (!Model->MakeAnchorFromHit(Hit, /*bInContinueFrame*/ true, Anchor, Error))
				{
					return;
				}
				Layer.Stamp.Anchor = MoveTemp(Anchor);
				break;
		}
		case EState::MoveUV:
		{
			const FCharacterTattooBuilderSurfaceHit Hit = Trace(InDragPos.WorldRay);
			if (!Hit.bHit || Hit.Surface != PressLayer.UV.Surface || Hit.Surface != PressHit.Surface || Hit.UV.X < 0.0 || PressHit.UV.X < 0.0)
			{
				return;
			}
			const FVector2D Center = PressLayer.UV.Center + (Hit.UV - PressHit.UV);
			Layer.UV.Center = FVector2D(FMath::Clamp(Center.X, -0.5, 1.5), FMath::Clamp(Center.Y, -0.5, 1.5));
			break;
		}
		case EState::Rotate:
		{
			FVector2D Now;
			if (!RayToFramePoint(PressFrame, InDragPos.WorldRay, Now) || PressPlanePoint.SizeSquared() < 1.e-12 || Now.SizeSquared() < 1.e-12)
			{
				return;
			}
			// Stamp rotation is counter-clockwise in the projector frame, with Y down.
			const double Angle = FMath::RadiansToDegrees(FMath::Atan2(PressPlanePoint.Y * Now.X - PressPlanePoint.X * Now.Y, FVector2D::DotProduct(PressPlanePoint, Now)));
			double Next = PressLayer.Stamp.RotationDegrees + Angle;
			if (bRotateSnap && Config->Input.RotateSnapDegrees > 0.f)
			{
				Next = FMath::RoundToDouble(Next / Config->Input.RotateSnapDegrees) * Config->Input.RotateSnapDegrees;
			}
			Layer.Stamp.RotationDegrees = static_cast<float>(Next);
			break;
		}
		case EState::Resize:
		{
			FVector2D Now;
			if (!RayToFramePoint(PressFrame, InDragPos.WorldRay, Now))
			{
				return;
			}
			const FVector2D Handle = HandleOffset(ActiveHandle);
			const FVector2D Size = PressLayer.Stamp.SizeCm;
			const FVector2D Effective = Handle * Size + (Now - PressPlanePoint);
			FVector2D Next(Handle.X != 0.0 ? FMath::Abs(Effective.X) * 2.0 : Size.X, Handle.Y != 0.0 ? FMath::Abs(Effective.Y) * 2.0 : Size.Y);
			const FVector2f& Range = Config->Limits.HandleStampSizeRangeCm;
			if (PressLayer.bAspectLocked != bAspectLockInvert)
			{
				// The axis whose ratio deviates more from 1 drives both dimensions.
				const double X = Next.X / FMath::Max(Size.X, UE_DOUBLE_SMALL_NUMBER);
				const double Y = Next.Y / FMath::Max(Size.Y, UE_DOUBLE_SMALL_NUMBER);
				const double Factor = Handle.X == 0.0 ? Y : Handle.Y == 0.0 ? X : (FMath::Abs(X - 1.0) >= FMath::Abs(Y - 1.0) ? X : Y);
				Next = ClampRatio(Size, Factor, Range);
			}
			else
			{
				Next = FVector2D(FMath::Clamp(Next.X, double(Range.X), double(Range.Y)), FMath::Clamp(Next.Y, double(Range.X), double(Range.Y)));
			}
			Layer.Stamp.SizeCm = Next;
			Layer.Stamp.DepthCm = DepthForSize(Config, Next);
			break;
		}
		default:
			return;
		}

		FText Error;
		if (Model->PreviewLayer(Layer, Error))
		{
			bPreviewApplied = true;
		}
	}

	static FVector2D HandleOffset(EHandle InHandle)
	{
		switch (InHandle)
		{
			case EHandle::ResizeTopLeft:
				return FVector2D(-0.5, -0.5);
			case EHandle::ResizeTop:
				return FVector2D(0.0, -0.5);
			case EHandle::ResizeTopRight:
				return FVector2D(0.5, -0.5);
			case EHandle::ResizeRight:
				return FVector2D(0.5, 0.0);
			case EHandle::ResizeBottomRight:
				return FVector2D(0.5, 0.5);
			case EHandle::ResizeBottom:
				return FVector2D(0.0, 0.5);
			case EHandle::ResizeBottomLeft:
				return FVector2D(-0.5, 0.5);
			case EHandle::ResizeLeft:
				return FVector2D(-0.5, 0.0);
			default:
				return FVector2D::ZeroVector;
		}
	}

	/**
	 * True when two anchors name the same skin point up to float noise: the GPU and CPU pickers hit the same triangle at
	 * barycentrics a few ULPs apart. The release then commits the last preview (what the user saw) instead of previewing a
	 * sub-micrometre move, which costs a new projection and composite.
	 */
	static bool IsSameAnchorPoint(const FCharacterTattooBuilderSurfaceAnchor& InA, const FCharacterTattooBuilderSurfaceAnchor& InB)
	{
		constexpr double BarycentricTolerance = 1.e-4;
		return InA.Surface == InB.Surface && InA.SurfaceRevision == InB.SurfaceRevision && InA.Triangle == InB.Triangle
			&& InA.Barycentric.Equals(InB.Barycentric, BarycentricTolerance);
	}

	void EndPress(const FInputDeviceRay& InReleasePos)
	{
		const UCharacterTattooBuilderConfig* Config = GetConfig();
		UCharacterEditTattooBuilderTool* Model = GetModel();
		const EState Ended = State;
		State = EState::Idle;
		if (!Config || !Model)
		{
			return;
		}
		switch (Ended)
		{
			case EState::PressPlace:
			{
				const double Distance = InReleasePos.bHas2D ? FVector2D::Distance(InReleasePos.ScreenPosition, PressPixel) : 0.0;
				if (Distance <= Config->Viewport.ClickMoveTolerancePixels)
				{
					UTexture2D* Artwork = nullptr;
					FName Preset;
					if (GetArmed(Artwork, Preset))
					{
						Place(PressHit, Artwork, Preset);
					}
				}
				break;
		}
		case EState::PressEmpty:
		{
			const double Distance = InReleasePos.bHas2D ? FVector2D::Distance(InReleasePos.ScreenPosition, PressPixel) : 0.0;
			if (Distance <= Config->Viewport.ClickMoveTolerancePixels && Model->GetSelectedLayer().IsValid())
			{
				FText Error;
				Model->SetSelectedLayer(FGuid(), Error);
			}
			break;
		}
		case EState::Move:
			// The drag samples preview the newest finished async pick, a frame or two behind the cursor. The release
			// traces its own ray (non-blocking, latest posed positions) so the stamp lands where the button went up.
			if (bPreviewApplied)
			{
				const FCharacterTattooBuilderSurfaceHit Hit = Trace(InReleasePos.WorldRay);
				FCharacterTattooBuilderLayer Layer;
				FCharacterTattooBuilderSurfaceAnchor Anchor;
				FText Error;
				if (Hit.bHit && Model->GetLayer(PressLayer.Id, Layer) && Layer.Kind == ECharacterTattooBuilderLayerKind::Stamp
					&& Model->MakeAnchorFromHit(Hit, /*bInContinueFrame*/ true, Anchor, Error) && !IsSameAnchorPoint(Layer.Stamp.Anchor, Anchor))
				{
					Layer.Stamp.Anchor = MoveTemp(Anchor);
					Model->PreviewLayer(Layer, Error);
				}
			}
			[[fallthrough]];
		case EState::MoveUV:
		case EState::Rotate:
		case EState::Resize:
			if (bPreviewApplied)
			{
				const FText Description = Ended == EState::Rotate ? LOCTEXT("RotateTattoo", "Rotate Tattoo")
					: Ended == EState::Resize ? LOCTEXT("ResizeTattoo", "Resize Tattoo") : LOCTEXT("MoveTattoo", "Move Tattoo");
				Model->Commit(Description);
			}
			break;
		default:
			break;
		}
		bPreviewApplied = false;
		ActiveHandle = EHandle::None;
	}

	bool CancelGesture()
	{
		if (State == EState::Idle)
		{
			return false;
		}
		State = EState::Idle;
		ActiveHandle = EHandle::None;
		if (bPreviewApplied)
		{
			if (UCharacterEditTattooBuilderTool* Model = GetModel())
			{
				Model->CancelPreview();
			}
		}
		bPreviewApplied = false;
		return true;
	}

	/** Click to place: one AddStamp (one undo entry), the stamp selected, the artwork stays armed. */
	FGuid Place(const FCharacterTattooBuilderSurfaceHit& InHit, UTexture2D* InArtwork, FName InPreset) const
	{
		UCharacterEditTattooBuilderTool* Model = GetModel();
		const UCharacterTattooBuilderConfig* Config = GetConfig();
		if (!Model || !Config || !InArtwork)
		{
			return FGuid();
		}
		const double Start = FPlatformTime::Seconds();
		if (!InHit.bHit)
		{
			ReportStatus(LOCTEXT("PlaceOffSkin", "Place the tattoo on visible skin."));
			return FGuid();
		}
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		if (!Model->MakeAnchorFromHit(InHit, /*bInContinueFrame*/ true, Anchor, Error))
		{
			ReportStatus(FText::Format(LOCTEXT("PlaceNoAnchor", "The tattoo can't be placed here: {0}"), Error));
			return FGuid();
		}
		const FCharacterTattooBuilderLayer Layer = MakePlacementLayer(InArtwork, InPreset, Anchor);
		const FGuid Id = Model->AddStamp(InArtwork, Anchor, Layer.Stamp.SizeCm, Layer.Stamp.RotationDegrees, Layer.Stamp.DepthCm, Error);
		if (!Id.IsValid())
		{
			ReportStatus(FText::Format(LOCTEXT("PlaceFailed", "The tattoo can't be placed here: {0}"), Error));
			return FGuid();
		}
		if (Model->GetSelectedLayer() != Id)
		{
			Model->SetSelectedLayer(Id, Error);
		}
		if (FCharacterTattooBuilderViewModel* ViewModel = GetViewModel())
		{
			ViewModel->ReportError(FText::GetEmpty());
		}
		UE_LOGF(LogCharacterTattooBuilderViewport, Verbose, "Placed stamp %ls on %ls in %.2f ms.", *Id.ToString(), *InHit.Surface.ToString(), (FPlatformTime::Seconds() - Start) * 1000.0);
		return Id;
	}

	// ---------------- Hover ----------------

	void TickHover()
	{
		UCharacterEditTattooBuilderTool* Model = GetModel();
		UTexture2D* Artwork = nullptr;
		FName Preset;
		const bool bArmed = Model && GetArmed(Artwork, Preset);
		if (!bArmed || !bHovering || IsGestureActive())
		{
			if (Ghost.IsValid())
			{
				Ghost->Clear();
			}
			bHoverOnVisibleSkin = false;
			if (!bArmed)
			{
				bHoverAnchorValid = false;
			}
			return;
		}

		FCharacterTattooBuilderSurfaceHit Hit;
		if (PickLatest(HoverRay.WorldRay, Hit))
		{
			HoverHit = Hit;
		}
		const bool bVisible = HoverHit.bHit && (!HoverRay.bHas2D || PassesHoverGate(HoverRay.ScreenPosition));
		bHoverOnVisibleSkin = bVisible;
		if (!bVisible)
		{
			Ghost->Clear();
			return;
		}
		// Hover feeds the same upright-frame history as the click, so a click places exactly the ghost.
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		if (!Model->MakeAnchorFromHit(HoverHit, /*bInContinueFrame*/ true, Anchor, Error))
		{
			Ghost->Clear();
			return;
		}
		HoverAnchor = Anchor;
		bHoverAnchorValid = true;
		Ghost->Update(MakePlacementLayer(Artwork, Preset, Anchor), GetSkinComponents());
	}

	/** Gizmo centre visibility (hit proxy at the projected centre), at most every VisibilityCheckSeconds; game thread, outside drawing. */
	void TickGizmoGate()
	{
		// The frame follows the model (a click or a key just changed it); the projection is the last frame's.
		UpdateGizmoFrame();
		const FFrame& Frame = Gizmo.GetFrame();
		FVector2D CenterPixel;
		if (!Frame.bValid || !ProjectionView.IsValid() || !ProjectionView->WorldToPixel(Frame.Center, CenterPixel))
		{
			bLastCenterGate = false;
			return;
		}
		if (Frame.LayerId != CenterGateLayer)
		{
			// New selection: answer now rather than after the period.
			LastCenterGateSeconds = -1.e9;
			CenterGateLayer = Frame.LayerId;
		}
		// The return value, not only the cache: the gate's early passes (no viewport, off, no host components) don't touch the cache.
		bLastCenterGate = PassesGate(CenterPixel, /*bInFresh*/ false, /*bInInvalidate*/ false, LastCenterGateSeconds, bLastCenterGate);
	}

	// ---------------- Drawing ----------------

	void UpdateGizmoFrame()
	{
		UCharacterEditTattooBuilderTool* Model = GetModel();
		FFrame Frame;
		FCharacterTattooBuilderLayer Selected;
		if (Model && Model->GetLayer(Model->GetSelectedLayer(), Selected) && Selected.bVisible && Selected.Kind == ECharacterTattooBuilderLayerKind::Stamp)
		{
			UE::CharacterEditInteractiveTools::Tattoo::Private::MakePosedStampFrame(Model, Selected, Frame);
		}
		Gizmo.SetFrame(Frame);
	}

	void UpdateSelectionPoints(const FSceneView& InView)
	{
		SelectionPoints.Reset();
		UCharacterEditTattooBuilderTool* Model = GetModel();
		ICharacterTattooBuilderPicker* Picker = Model ? Model->GetPicker() : nullptr;
		if (!Picker)
		{
			return;
		}
		const FGuid Selected = Model->GetSelectedLayer();
		const FVector ViewOrigin = InView.ViewMatrices.GetViewOrigin();
		for (const FCharacterTattooBuilderLayer& Layer : Model->GetLayers())
		{
			if (Layer.Kind != ECharacterTattooBuilderLayerKind::Stamp || !Layer.bVisible || Layer.Id == Selected)
			{
				continue;
			}
			ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
			FVector2D Pixel;
			if (Picker->GetPosedPoint({ Layer.Stamp.Anchor.Surface, Layer.Stamp.Anchor.Triangle, Layer.Stamp.Anchor.Barycentric }, PosedPoint)
				&& (!InView.IsPerspectiveProjection() || FVector::DotProduct(ViewOrigin - PosedPoint.Position, PosedPoint.Normal) > 0.0)
				&& InView.WorldToPixel(PosedPoint.Position, Pixel))
			{
				SelectionPoints.Emplace(Layer.Id, Pixel);
			}
		}
	}
};

FCharacterTattooBuilderViewportGestures::FCharacterTattooBuilderViewportGestures(TNotNull<UCharacterTattooBuilderInteractiveTool*> InTool)
	: Impl(MakePimpl<FImpl>())
{
	Impl->Tool = InTool;
	if (UCharacterEditTattooBuilderTool* Model = InTool->GetHostTool())
	{
		Impl->Ghost = MakeUnique<FCharacterTattooBuilderHoverGhost>(Model);
	}
	Impl->ForceSkinLOD();
}

FCharacterTattooBuilderViewportGestures::~FCharacterTattooBuilderViewportGestures()
{
	Shutdown();
}

FInputRayHit FCharacterTattooBuilderViewportGestures::CanBeginClickDrag(const FInputDeviceRay& InPressPos)
{
	Impl->Pending = Impl->DecidePress(InPressPos);
	if (Impl->Pending.State == FImpl::EState::Idle)
	{
		return FInputRayHit();
	}
	return FInputRayHit(Impl->Pending.Hit.bHit ? Impl->Pending.Hit.Distance : 0.0);
}

void FCharacterTattooBuilderViewportGestures::OnPress(const FInputDeviceRay& InPressPos)
{
	if (Impl->Ghost.IsValid())
	{
		Impl->Ghost->Clear();
	}
	Impl->BeginPress(InPressPos);
}

void FCharacterTattooBuilderViewportGestures::OnDrag(const FInputDeviceRay& InDragPos)
{
	Impl->UpdateDrag(InDragPos);
}

void FCharacterTattooBuilderViewportGestures::OnRelease(const FInputDeviceRay& InReleasePos)
{
	Impl->EndPress(InReleasePos);
}

void FCharacterTattooBuilderViewportGestures::OnTerminate()
{
	Impl->CancelGesture();
}

FInputRayHit FCharacterTattooBuilderViewportGestures::BeginHoverHitTest(const FInputDeviceRay& InPos)
{
	// Hover starts on visible skin (ghost, selection feedback) or on a handle / selection point; once started it follows the cursor
	// every frame and the ghost clears off-skin in Tick.
	if (!Impl->GetModel())
	{
		return FInputRayHit();
	}
	if (InPos.bHas2D && (Impl->HitTestHandle(InPos.ScreenPosition) != FImpl::EHandle::None || Impl->HitTestSelectionPoint(InPos.ScreenPosition).IsValid()))
	{
		return FInputRayHit(0.0);
	}
	const FCharacterTattooBuilderSurfaceHit Hit = Impl->Trace(InPos.WorldRay);
	return Hit.bHit && (!InPos.bHas2D || Impl->PassesHoverGate(InPos.ScreenPosition)) ? FInputRayHit(Hit.Distance) : FInputRayHit();
}

void FCharacterTattooBuilderViewportGestures::OnBeginHover(const FInputDeviceRay& InPos)
{
	Impl->bHovering = true;
	Impl->HoverRay = InPos;
}

bool FCharacterTattooBuilderViewportGestures::OnUpdateHover(const FInputDeviceRay& InPos)
{
	Impl->bHovering = true;
	Impl->HoverRay = InPos;
	return true;
}

void FCharacterTattooBuilderViewportGestures::OnEndHover()
{
	Impl->bHovering = false;
	Impl->HoverHandle = FImpl::EHandle::None;
	if (Impl->Ghost.IsValid())
	{
		Impl->Ghost->Clear();
	}
}

void FCharacterTattooBuilderViewportGestures::OnModifier(int32 InModifierId, bool bInIsOn)
{
	if (InModifierId == RotateSnapModifierId)
	{
		Impl->bRotateSnap = bInIsOn;
	}
	else if (InModifierId == AspectLockInvertModifierId)
	{
		Impl->bAspectLockInvert = bInIsOn;
	}
	else if (InModifierId == UE::CharacterEditInteractiveTools::Tattoo::Private::CancelModifierId && bInIsOn)
	{
		// Alt/Ctrl/Cmd with the select button belong to the camera and selection, so cancel the gesture.
		Impl->CancelGesture();
	}
}

void FCharacterTattooBuilderViewportGestures::Tick(float InDeltaTime)
{
	UCharacterEditTattooBuilderTool* Model = Impl->GetModel();
	if (!Model)
	{
		return;
	}
	if (ICharacterTattooBuilderPicker* Picker = Model->GetPicker())
	{
		Picker->Tick();
	}
	Impl->ForceSkinLOD();
	Impl->TickHover();
	Impl->TickGizmoGate();
}

void FCharacterTattooBuilderViewportGestures::Render(IToolsContextRenderAPI* InRenderAPI)
{
	const UCharacterTattooBuilderConfig* Config = Impl->GetConfig();
	const FSceneView* View = InRenderAPI ? InRenderAPI->GetSceneView() : nullptr;
	if (!Config || !View)
	{
		return;
	}
	Impl->ProjectionView = UE::CharacterEditInteractiveTools::Tattoo::Private::MakeProjectionView(*View);
	Impl->RenderedCamera = InRenderAPI->GetCameraState();
	Impl->DpiScale = static_cast<float>(FMath::Max(Impl->RenderedCamera.DPIScale, 0.01));
	Impl->RenderedSeconds = FPlatformTime::Seconds();
	Impl->bHasRenderedView = true;

	if (Impl->Ghost.IsValid())
	{
		Impl->Ghost->Render(InRenderAPI);
	}

	Impl->UpdateGizmoFrame();
	Impl->UpdateSelectionPoints(*View);
	// The centre's visibility comes from Tick: reading hit proxies here would redraw the viewport's hit proxies from inside its draw.
	const FCharacterTattooBuilderGizmo::FFrame& Frame = Impl->Gizmo.GetFrame();
	FVector2D CenterPixel;
	Impl->bGizmoCenterVisible = Frame.bValid && Impl->bLastCenterGate && Frame.LayerId == Impl->CenterGateLayer && View->WorldToPixel(Frame.Center, CenterPixel);
	Impl->HoverHandle = Impl->bHovering && !Impl->IsGestureActive() && Impl->bGizmoCenterVisible && Impl->HoverRay.bHas2D
		? Impl->Gizmo.HitTest(Impl->HoverRay.ScreenPosition, Impl->DpiScale, Config, InRenderAPI) : FImpl::EHandle::None;
	if (Impl->bGizmoCenterVisible)
	{
		Impl->Gizmo.Render(InRenderAPI, Config, Impl->IsGestureActive() ? Impl->ActiveHandle : Impl->HoverHandle);
	}
}

void FCharacterTattooBuilderViewportGestures::DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI)
{
	const UCharacterTattooBuilderConfig* Config = Impl->GetConfig();
	if (!Config || !InCanvas)
	{
		return;
	}
	if (Impl->bGizmoCenterVisible)
	{
		Impl->Gizmo.DrawHUD(InCanvas, InRenderAPI, Config, Impl->IsGestureActive() ? Impl->ActiveHandle : Impl->HoverHandle);
	}
	// Selection points of the other stamps: 8 px, or 14 px under the cursor.
	const float DpiScale = FMath::Max(InCanvas->GetDPIScale(), 0.01f);
	const FVector2D HoverPixel = Impl->HoverRay.ScreenPosition;
	const double PickRadius = Config->Viewport.GizmoHandlePickRadiusPixels * Impl->DpiScale;
	for (const TPair<FGuid, FVector2D>& Point : Impl->SelectionPoints)
	{
		const bool bHot = Impl->bHovering && FVector2D::DistSquared(Point.Value, HoverPixel) <= PickRadius * PickRadius;
		const float Radius = (bHot ? 14.f : 8.f) * 0.5f;
		FCanvasNGonItem Rim(Point.Value / DpiScale, FVector2D(Radius + 1.f), 16, FLinearColor(0.f, 0.f, 0.f, 0.6f));
		InCanvas->DrawItem(Rim);
		FCanvasNGonItem Disc(Point.Value / DpiScale, FVector2D(Radius), 16, Config->Viewport.GizmoCenterColor);
		InCanvas->DrawItem(Disc);
	}
}

bool FCharacterTattooBuilderViewportGestures::IsGestureActive() const
{
	return Impl->IsGestureActive();
}

bool FCharacterTattooBuilderViewportGestures::Cancel()
{
	if (Impl->CancelGesture())
	{
		return true;
	}
	FCharacterTattooBuilderViewModel* ViewModel = Impl->GetViewModel();
	if (ViewModel && ViewModel->GetArmedArtwork())
	{
		ViewModel->SetArmedArtwork(nullptr, NAME_None);
		ViewModel->SetPlacementMode(FCharacterTattooBuilderViewModel::EPlacementMode::UV);
		if (Impl->Ghost.IsValid())
		{
			Impl->Ghost->Clear();
		}
		return true;
	}
	UCharacterEditTattooBuilderTool* Model = Impl->GetModel();
	if (Model && Model->GetSelectedLayer().IsValid())
	{
		FText Error;
		return Model->SetSelectedLayer(FGuid(), Error);
	}
	return false;
}

bool FCharacterTattooBuilderViewportGestures::HandleViewportDrop(const FVector2D& InScreenPosition, UTexture2D* InArtwork, FName InPresetId, bool bInCommit)
{
	FViewport* Viewport = Impl->GetViewport();
	FSceneViewport* SceneViewport = Viewport ? Viewport->AsSceneViewport() : nullptr;
	IToolsContextQueriesAPI* Queries = Impl->GetQueries();
	if (!SceneViewport || !Queries || !InArtwork || !Impl->GetModel())
	{
		return false;
	}
	// Screen (desktop) position -> viewport pixel through the viewport widget's geometry.
	const FGeometry& Geometry = SceneViewport->GetCachedGeometry();
	const FVector2D LocalSize(Geometry.GetLocalSize());
	const FIntPoint ViewportSize = Viewport->GetSizeXY();
	if (LocalSize.X <= 0.0 || LocalSize.Y <= 0.0 || ViewportSize.X <= 0 || ViewportSize.Y <= 0)
	{
		return false;
	}
	const FVector2D Local(Geometry.AbsoluteToLocal(FVector2f(InScreenPosition)));
	if (Local.X < 0.0 || Local.Y < 0.0 || Local.X > LocalSize.X || Local.Y > LocalSize.Y)
	{
		return false;
	}
	const FVector2D Pixel = Local * FVector2D(ViewportSize) / LocalSize;
	FViewCameraState Camera;
	Queries->GetCurrentViewState(Camera);
	const FInputDeviceRay Ray(UE::CharacterEditInteractiveTools::Tattoo::Private::MakeRayThroughPixel(Camera, Pixel, ViewportSize), Pixel);

	const FCharacterTattooBuilderSurfaceHit Hit = Impl->Trace(Ray.WorldRay);
	// Hover feedback runs on every drag move: the throttled hover gate (the drop itself reads fresh hit proxies once).
	bool bProxiesRedrawn = false;
	if (!Hit.bHit || !(bInCommit ? Impl->PassesPressGate(Pixel, bProxiesRedrawn) : Impl->PassesHoverGate(Pixel)))
	{
		return false;
	}
	if (bInCommit)
	{
		Impl->DropArtwork.Reset();
		return Impl->Place(Hit, InArtwork, InPresetId).IsValid();
	}
	// Hover feedback: the ghost of the dragged artwork follows the drop position.
	Impl->DropArtwork = InArtwork;
	Impl->DropPreset = InPresetId;
	Impl->DropHoverSeconds = FPlatformTime::Seconds();
	Impl->bHovering = true;
	Impl->HoverRay = Ray;
	return true;
}

void FCharacterTattooBuilderViewportGestures::Shutdown()
{
	Impl->CancelGesture();
	if (Impl->Ghost.IsValid())
	{
		Impl->Ghost->Clear();
	}
	Impl->RestoreSkinLOD();
	Impl->DropArtwork.Reset();
	Impl->bHovering = false;
}

#undef LOCTEXT_NAMESPACE
