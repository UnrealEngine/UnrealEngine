// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowStrokeCurveTool.h"

#include "DataflowStrokeFieldConversion.h"
#include "DataflowStrokeFieldDoodleContext.h"

#include "Algo/Reverse.h"
#include "BaseBehaviors/SingleClickBehavior.h"
#include "Dataflow/DataflowContextObject.h"
#include "Dataflow/DataflowMesh.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveProjection.h"
#include "Dataflow/StrokeField/DataflowStrokeCurvesNode.h"
#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "ContextObjectStore.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "InteractiveToolManager.h"
#include "Generators/RectangleMeshGenerator.h"
#include "LevelViewportType.h"
#include "Math/RotationMatrix.h"
#include "Modes/DoodleEditorDefaultMode.h"
#include "PreviewMesh.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "SEditorViewport.h"
#include "Templates/UnrealTemplate.h"
#include "ToolContextInterfaces.h"
#include "ToolSetupUtil.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UObject/ReflectedTypeAccessors.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/SWidget.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SDoodleEditorOverlay.h"

#define LOCTEXT_NAMESPACE "DataflowStrokeCurveTool"

namespace UE::Dataflow::StrokeCurves::Private
{
	/** Z order that puts the drawing surface above the viewport but below the tool accept/cancel bar. */
	constexpr int32 CurveOverlayZOrder = 10;

	/**
	* Slate units of clearance kept at the bottom of the viewport.
	*
	* Doodle anchors its toolbox to the bottom centre of the overlay, which is exactly where the tool's
	* accept/cancel bar sits, so the overlay is inset to lift the toolbox clear of it.
	*/
	constexpr float CurveBottomInset = 56.0f;

	/** Padding Doodle keeps between the bottom of its overlay and its toolbox. */
	constexpr float CurveToolboxBottomPadding = 16.0f;

	/**
	* Height the mode switch has to clear to sit above Doodle's toolbox.
	* The toolbox auto-sizes inside the overlay, which is private, so there is no handle on its real
	* height out here. This is the height its toolbar buttons come out at.
	*/
	constexpr float CurveToolboxHeight = 44.0f;

	/** Gap between the mode switch and the toolbox, so the two rows read as separate controls. */
	constexpr float CurveModeSwitchGap = 4.0f;

	/** Where the mode switch sits, measured from the bottom of the viewport. */
	constexpr float CurveModeSwitchBottomMargin =
		CurveBottomInset + CurveToolboxBottomPadding + CurveToolboxHeight + CurveModeSwitchGap;

	/**
	* Floor on a drawn curve's thickness, in centimetres.
	* A hairline brush would otherwise come out sub pixel and disappear from the reference entirely.
	*/
	constexpr float MinCurveLineThickness = 0.05f;

	/** How much the curves drawn at other angles are faded, so the current angle reads as the live one. */
	constexpr float InactiveCurveOpacity = 0.35f;

	/**
	* Brightness a curve fades to by its end, having started at full.
	* Low enough to read as a direction at a glance, high enough that the end is still visible.
	*/
	constexpr float StrokeEndBrightness = 0.25f;

	/** Width of the generated mirror plane mesh before it is scaled onto the surface bounds */
	constexpr double MirrorPlaneMeshSize = 100.0;

	/** How much bigger than the surface bounds the mirror plane is drawn */
	constexpr double MirrorPlaneMargin = 1.1;

	/** Floor on a restored orthographic zoom, since FEditorViewportClientBase asserts on zero. */
	constexpr float MinRestoredOrthoZoom = 0.001f;

	/**
	* Frames a reopened angle waits for the viewport before it gives up and restores anyway.
	* Generous, because arriving late is better than an angle that can never be edited again.
	*/
	constexpr int32 MaxCurveRestoreFrames = 30;

	/**
	* Point used to ask whether the viewport is yet rendering through a given angle's projection.
	*
	* The centre is the one place that survives a change of field of view or of viewport shape, so a
	* drawing made at another size still reads as the same angle, while a different camera does not.
	*/
	const FVector2f CameraProbePoint = FVector2f(0.5f, 0.5f);

	/** How far the probe may move, in normalized view space, and still count as the same angle. */
	constexpr float CameraProbeTolerance = 0.01f;

	/**
	* How close a click has to land to count as picking a curve, as a fraction of the view height.
	* A fraction rather than a world distance, so a curve is as easy to hit zoomed out as zoomed in,
	* and on a model of any size.
	*/
	constexpr double CurvePickViewHeightFraction = 0.015;

	/** Length the pick ray is treated as, since segment distance wants a segment rather than a ray. */
	constexpr double CurvePickRayLength = 1.0e7;

	/**
	* Walks from the tool manager out to the Slate viewport.
	* The construction viewport widget itself is private to DataflowEditor, so the only route from a
	* tool to it is through the mode manager that owns the tools context.
	*/
	TSharedPtr<SEditorViewport> FindCurveEditorViewport(UInteractiveToolManager* InToolManager)
	{
		const UEdModeInteractiveToolsContext* const ToolsContext = InToolManager
			? Cast<UEdModeInteractiveToolsContext>(InToolManager->GetOuter())
			: nullptr;
		if (!ToolsContext)
		{
			return nullptr;
		}

		const FEditorModeTools* const ModeTools = ToolsContext->GetParentEditorModeManager();
		if (!ModeTools)
		{
			return nullptr;
		}

		const FEditorViewportClient* const ViewportClient = ModeTools->GetFocusedViewportClient();

		return ViewportClient ? ViewportClient->GetEditorViewportWidget() : nullptr;
	}

	/**
	* The two directions of the viewport type mapping.
	*
	* Written against the engine's own semantic aliases rather than its axis pair names, because
	* LevelViewportType.h comments LVT_OrthoXZ as Right while aliasing it as LVT_OrthoLeft. Going
	* through the aliases means whichever one it really is, the artist sees the same label the viewport
	* does. The aliases cover every value, so no case is left over.
	*/
	EDataflowStrokeViewType ToStrokeViewType(ELevelViewportType InViewportType)
	{
		switch (InViewportType)
		{
		case LVT_OrthoTop:      return EDataflowStrokeViewType::Top;
		case LVT_OrthoBottom:   return EDataflowStrokeViewType::Bottom;
		case LVT_OrthoFront:    return EDataflowStrokeViewType::Front;
		case LVT_OrthoBack:     return EDataflowStrokeViewType::Back;
		case LVT_OrthoLeft:     return EDataflowStrokeViewType::Left;
		case LVT_OrthoRight:    return EDataflowStrokeViewType::Right;
		case LVT_OrthoFreelook: return EDataflowStrokeViewType::OrthoFreelook;
		default:                return EDataflowStrokeViewType::Perspective;
		}
	}

	ELevelViewportType ToLevelViewportType(EDataflowStrokeViewType InViewType)
	{
		switch (InViewType)
		{
		case EDataflowStrokeViewType::Top:           return LVT_OrthoTop;
		case EDataflowStrokeViewType::Bottom:        return LVT_OrthoBottom;
		case EDataflowStrokeViewType::Front:         return LVT_OrthoFront;
		case EDataflowStrokeViewType::Back:          return LVT_OrthoBack;
		case EDataflowStrokeViewType::Left:          return LVT_OrthoLeft;
		case EDataflowStrokeViewType::Right:         return LVT_OrthoRight;
		case EDataflowStrokeViewType::OrthoFreelook: return LVT_OrthoFreelook;
		default:                                     return LVT_Perspective;
		}
	}

	/** Where a deprojected ray meets the plane through Position facing the camera. */
	FVector IntersectViewPlane(const FVector& InOrigin, const FVector& InDirection,
		const FVector& InPlaneNormal, const FVector& InPlanePosition)
	{
		const double DirectionDotNormal = FVector::DotProduct(InDirection, InPlaneNormal);
		if (FMath::Abs(DirectionDotNormal) < UE_SMALL_NUMBER)
		{
			return InOrigin;
		}

		return InOrigin + InDirection * (FVector::DotProduct(InPlanePosition - InOrigin, InPlaneNormal) / DirectionDotNormal);
	}

	/**
	* World height the whole view covers at the depth of a given position.
	*
	* Brush sizes are a fraction of the view's height, which only becomes a width on the model once the
	* depth is known. Measuring it this way holds for an orthographic projection as well as a
	* perspective one, since both come back out of the deprojection correctly.
	*/
	float GetViewHeightAtPosition(const FMatrix& InInverseViewProjection, const FVector& InViewDirection,
		const FVector& InPosition)
	{
		FVector TopOrigin = FVector::ZeroVector;
		FVector TopDirection = FVector::ForwardVector;
		FVector BottomOrigin = FVector::ZeroVector;
		FVector BottomDirection = FVector::ForwardVector;

		UE::Dataflow::StrokeField::DeprojectFromViewSpace(InInverseViewProjection, FVector2f(0.0f, 0.0f), TopOrigin, TopDirection);
		UE::Dataflow::StrokeField::DeprojectFromViewSpace(InInverseViewProjection, FVector2f(0.0f, 1.0f), BottomOrigin, BottomDirection);

		const FVector Top = IntersectViewPlane(TopOrigin, TopDirection, InViewDirection, InPosition);
		const FVector Bottom = IntersectViewPlane(BottomOrigin, BottomDirection, InViewDirection, InPosition);

		return float(FVector::Distance(Top, Bottom));
	}

	/**
	* Screen right and up of a view in world space, as FEditorViewportClient::CalcSceneView sets them up
	* Orthographic views use fixed axes, the others are rotated from their direction with no roll
	*/
	void GetViewScreenAxes(EDataflowStrokeViewType InViewType, const FVector& InDirection, FVector& OutRight, FVector& OutUp)
	{
		switch (InViewType)
		{
		case EDataflowStrokeViewType::Top:    OutRight = FVector(0.0, -1.0, 0.0); OutUp = FVector(-1.0, 0.0, 0.0); break;
		case EDataflowStrokeViewType::Bottom: OutRight = FVector(0.0, 1.0, 0.0);  OutUp = FVector(-1.0, 0.0, 0.0); break;
		case EDataflowStrokeViewType::Left:   OutRight = FVector(1.0, 0.0, 0.0);  OutUp = FVector(0.0, 0.0, 1.0); break;
		case EDataflowStrokeViewType::Right:  OutRight = FVector(-1.0, 0.0, 0.0); OutUp = FVector(0.0, 0.0, 1.0); break;
		case EDataflowStrokeViewType::Back:   OutRight = FVector(0.0, 1.0, 0.0);  OutUp = FVector(0.0, 0.0, 1.0); break;
		case EDataflowStrokeViewType::Front:  OutRight = FVector(0.0, -1.0, 0.0); OutUp = FVector(0.0, 0.0, 1.0); break;
		default:
			{
				const FRotationMatrix Rotation(InDirection.Rotation());
				OutRight = Rotation.GetScaledAxis(EAxis::Y);
				OutUp = Rotation.GetScaledAxis(EAxis::Z);
				break;
			}
		}
	}

	/** An orthographic view looking along the mirror axis turns into the one looking the other way */
	EDataflowStrokeViewType MirrorViewType(EDataflowStrokeViewType InViewType, int32 InAxisIndex)
	{
		switch (InViewType)
		{
		case EDataflowStrokeViewType::Front:  return InAxisIndex == 0 ? EDataflowStrokeViewType::Back : InViewType;
		case EDataflowStrokeViewType::Back:   return InAxisIndex == 0 ? EDataflowStrokeViewType::Front : InViewType;
		case EDataflowStrokeViewType::Left:   return InAxisIndex == 1 ? EDataflowStrokeViewType::Right : InViewType;
		case EDataflowStrokeViewType::Right:  return InAxisIndex == 1 ? EDataflowStrokeViewType::Left : InViewType;
		case EDataflowStrokeViewType::Top:    return InAxisIndex == 2 ? EDataflowStrokeViewType::Bottom : InViewType;
		case EDataflowStrokeViewType::Bottom: return InAxisIndex == 2 ? EDataflowStrokeViewType::Top : InViewType;
		default:                              return InViewType;
		}
	}

	/**
	* The camera seeing the mirrored drawing the way the source camera sees the drawing
	*
	* A reflected camera is not one a viewport can have, since a reflection flips handedness. The viewport
	* restoring the reflected position and direction sees the same picture flipped along one screen axis,
	* so the projection is the source one composed with the reflection and that flip. This is what lets the
	* mirrored angle be reopened with its curves landing back under the strokes on the canvas.
	*/
	FDataflowStrokeCamera MirrorCamera(const FDataflowStrokeCamera& InCamera, const UE::Dataflow::StrokeCurves::FMirrorPlane& InPlane)
	{
		FDataflowStrokeCamera Mirrored = InCamera;
		Mirrored.Origin = InPlane.ReflectPosition(InCamera.Origin);
		Mirrored.Direction = InPlane.ReflectDirection(InCamera.Direction);
		Mirrored.LookAt = InPlane.ReflectPosition(InCamera.LookAt);
		Mirrored.ViewType = MirrorViewType(InCamera.ViewType, InPlane.GetAxisIndex());

		FVector SourceRight;
		FVector SourceUp;
		GetViewScreenAxes(InCamera.ViewType, InCamera.Direction, SourceRight, SourceUp);

		FVector MirroredRight;
		FVector MirroredUp;
		GetViewScreenAxes(Mirrored.ViewType, Mirrored.Direction, MirroredRight, MirroredUp);

		// a point seen at screen x by the source camera has its reflection seen at x times this by the mirrored one
		const double RightSign = FVector::DotProduct(InPlane.ReflectDirection(MirroredRight), SourceRight) >= 0.0 ? 1.0 : -1.0;
		const double UpSign = FVector::DotProduct(InPlane.ReflectDirection(MirroredUp), SourceUp) >= 0.0 ? 1.0 : -1.0;

		FMatrix ScreenFlip = FMatrix::Identity;
		ScreenFlip.M[0][0] = RightSign;
		ScreenFlip.M[1][1] = UpSign;

		Mirrored.ViewProjection = InPlane.GetReflectionMatrix() * InCamera.ViewProjection * ScreenFlip;

		return Mirrored;
	}

	/** How far apart two camera positions can be and still count as the same angle, in centimetres */
	constexpr double MatchingCameraPositionTolerance = 0.1;

	/** Least agreement between two view directions for the cameras to count as the same angle */
	constexpr double MatchingCameraDirectionTolerance = 0.9999;

	/** Index of the camera looking from the same place in the same way, or INDEX_NONE */
	int32 FindMatchingCamera(const TArray<FDataflowStrokeCamera>& InCameras, const FDataflowStrokeCamera& InCamera)
	{
		const FVector Direction = InCamera.Direction.GetSafeNormal();

		for (int32 CameraIdx = 0; CameraIdx < InCameras.Num(); ++CameraIdx)
		{
			const FDataflowStrokeCamera& Camera = InCameras[CameraIdx];

			// zoom and field of view are compared too, a camera framing more of the model would map the canvas differently
			if (Camera.ViewType == InCamera.ViewType
				&& FVector::DistSquared(Camera.Origin, InCamera.Origin) <= FMath::Square(MatchingCameraPositionTolerance)
				&& FVector::DotProduct(Camera.Direction.GetSafeNormal(), Direction) >= MatchingCameraDirectionTolerance
				&& FMath::IsNearlyEqual(Camera.FOVDegrees, InCamera.FOVDegrees, UE_KINDA_SMALL_NUMBER)
				&& FMath::IsNearlyEqual(Camera.OrthoZoom, InCamera.OrthoZoom, InCamera.OrthoZoom * UE_KINDA_SMALL_NUMBER))
			{
				return CameraIdx;
			}
		}

		return INDEX_NONE;
	}
}

void UDataflowStrokeCurveToolBuilder::GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject,
	TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const
{
	// Drawing only makes sense against the 3D surface.
	// Matches UE::Dataflow::FDataflowConstruction3DViewMode::Name, which lives in a module we cannot include from here.
	static const FName Construction3DViewModeName = TEXT("3DView");

	const UE::Dataflow::FRenderingViewModeFactory& Factory = UE::Dataflow::FRenderingViewModeFactory::GetInstance();
	if (const UE::Dataflow::IDataflowConstructionViewMode* const ViewMode = Factory.GetViewMode(Construction3DViewModeName))
	{
		Modes.Add(ViewMode);
	}
}

bool UDataflowStrokeCurveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UDataflowContextObject* const ContextObject =
		SceneState.ToolManager ? SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>() : nullptr;

	return ContextObject && ContextObject->GetSelectedNodeOfType<FDataflowStrokeCurvesNode>();
}

UInteractiveTool* UDataflowStrokeCurveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDataflowStrokeCurveTool* const Tool = NewObject<UDataflowStrokeCurveTool>(SceneState.ToolManager);
	Tool->Initialize(SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>(), SceneState.World);

	return Tool;
}

void UDataflowStrokeCurveTool::Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld)
{
	ContextObjectWeak = InContextObject;
	WorldWeak = InWorld;
}

FDataflowStrokeCurvesNode* UDataflowStrokeCurveTool::GetNode() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? ContextObject->GetSelectedNodeOfType<FDataflowStrokeCurvesNode>() : nullptr;
}

UE::Dataflow::FContext* UDataflowStrokeCurveTool::GetDataflowContext() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? (UE::Dataflow::FContext*)ContextObject->GetDataflowContext().Get() : nullptr;
}

void UDataflowStrokeCurveToolProperties::DeleteAngle()
{
	if (UDataflowStrokeCurveTool* const Tool = ToolWeak.Get())
	{
		Tool->DeleteActiveCamera();
	}
}

void UDataflowStrokeCurveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if (MirrorProperties && PropertySet == MirrorProperties)
	{
		UpdateMirrorPlaneMesh();

		// the construction viewport only redraws when asked to, make sure the plane follows the panel
		if (FEditorViewportClient* const ViewportClient = GetEditorViewportClient())
		{
			ViewportClient->Invalidate();
		}
		return;
	}

	if (!Properties || PropertySet != Properties || !Property)
	{
		return;
	}

	const FName PropertyName = Property->GetFName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowStrokeCurveToolProperties, Mode))
	{
		SetMode(Properties->Mode);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowStrokeCurveToolProperties, Angle))
	{
		// The entries are listed in camera order, so the position in the list is the camera index.
		ActivateCamera(Properties->AngleOptions.IndexOfByKey(Properties->Angle));
	}
}

bool UDataflowStrokeCurveTool::BuildSurfaceTree()
{
	const FDataflowStrokeCurvesNode* const Node = GetNode();
	UE::Dataflow::FContext* const DataflowContext = GetDataflowContext();
	if (!Node || !DataflowContext)
	{
		return false;
	}

	const UDataflowMesh* const SurfaceMesh = Node->GetSurface(*DataflowContext);
	const UE::Geometry::FDynamicMesh3* const Mesh = SurfaceMesh ? SurfaceMesh->GetDynamicMesh() : nullptr;
	if (!Mesh || Mesh->TriangleCount() == 0)
	{
		return false;
	}

	Surface = MakeShared<UE::Geometry::FDynamicMesh3>(*Mesh);
	SurfaceTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(Surface.Get());

	return true;
}

void UDataflowStrokeCurveTool::Setup()
{
	UInteractiveTool::Setup();

	const FDataflowStrokeCurvesNode* const Node = GetNode();
	const UE::Dataflow::FContext* const DataflowContext = GetDataflowContext();
	if (Node && DataflowContext)
	{
		// Opens on whichever snapshot the artist has made active, so the panel decides which drawing is
		// being added to. Leaves Curves empty when the node has no snapshot yet.
		Node->LoadCurves(*DataflowContext, Curves);
	}

	Properties = NewObject<UDataflowStrokeCurveToolProperties>(this);
	Properties->ToolWeak = this;
	AddToolPropertySource(Properties);

	CastProperties = NewObject<UDataflowStrokeCurveCastProperties>(this);
	CastProperties->RestoreProperties(this);
	AddToolPropertySource(CastProperties);

	// not restored, mirroring is meant to be turned on for the strokes about to be drawn rather than left on
	MirrorProperties = NewObject<UDataflowStrokeCurveMirrorProperties>(this);
	AddToolPropertySource(MirrorProperties);

	// Lets the artist reopen an angle by clicking one of its curves, rather than having to recognise
	// it in the list. Claims a click only when one is actually under the cursor, so framing keeps its
	// camera controls.
	USingleClickInputBehavior* const ClickBehavior = NewObject<USingleClickInputBehavior>(this);
	ClickBehavior->Initialize(this);
	AddInputBehavior(ClickBehavior);

	const bool bHasSurface = BuildSurfaceTree();

	CreateMirrorPlaneMesh();

	// Up for the whole session, so the toolbox stays on screen in both modes rather than appearing and
	// vanishing with the mode. Framing makes it inert instead of taking it away.
	if (!OpenOverlay())
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveNoViewport", "Could not open the drawing overlay on the construction viewport."),
			EToolMessageLevel::UserWarning);
	}

	OpenModeSwitch();
	RefreshSummary();

	if (!bHasSurface)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveNoSurface", "This node has no surface to draw on. Connect a mesh to its Surface input, then reopen the tool."),
			EToolMessageLevel::UserWarning);
		return;
	}

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeCurveFraming", "Orbit to the angle you want to draw from, then switch Mode to Drawing. Reframing keeps what you have already drawn."),
		EToolMessageLevel::UserNotification);
}

void UDataflowStrokeCurveTool::SetMode(EDataflowStrokeCurveToolMode InMode)
{
	if (InMode == Mode)
	{
		return;
	}

	if (InMode == EDataflowStrokeCurveToolMode::Drawing)
	{
		EnterDrawing();
	}
	else
	{
		EnterFraming();
	}

	// The details panel drove this in the usual case, but Setup and a refused transition do not, so the
	// shown mode is synced from the one that actually took effect.
	if (Properties)
	{
		Properties->Mode = Mode;
	}
}

void UDataflowStrokeCurveTool::EnterDrawing()
{
	if (!SurfaceTree)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveStillNoSurface", "There is no surface to cast the strokes onto, so there is nothing to draw against."),
			EToolMessageLevel::UserWarning);
		return;
	}

	if (!bHasLatestCamera)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveNoCamera", "The viewport has not drawn yet, so there is no camera to freeze."),
			EToolMessageLevel::UserWarning);
		return;
	}

	if (!OverlayContainer)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveNoOverlay", "There is no drawing overlay on the construction viewport to draw into."),
			EToolMessageLevel::UserWarning);
		return;
	}

	SetOverlayInteractive(true);

	Mode = EDataflowStrokeCurveToolMode::Drawing;

	// Every Drawing session gets its own camera, so a curve can say which angle it came from and the
	// viewport can be put back there later. An angle that ends up with no curves is dropped on commit.
	ActiveCameraIndex = CaptureCamera();

	// This is a fresh angle, so there is nothing of its own to bring back.
	bNeedsCurveRestore = false;

	// The canvas only ever holds the angle being worked on; everything else is already on the surface
	// and drawn as 3D curves behind it.
	ClearScratchScene();
	CaptureBaselineChangeId();
	RefreshSummary();

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeCurveDrawing", "Camera locked. Draw on the surface, then switch Mode to Framing to orbit and keep going, or Accept when you are done."),
		EToolMessageLevel::UserNotification);
}

void UDataflowStrokeCurveTool::EnterFraming()
{
	// Nothing is thrown away here, unlike the view based tool: the strokes go onto the surface first,
	// which is what frees the camera to move without taking the drawing's meaning with it.
	CommitCanvasToCurves();

	SetOverlayInteractive(false);

	Mode = EDataflowStrokeCurveToolMode::Framing;
	ActiveCameraIndex = INDEX_NONE;
	bNeedsCurveRestore = false;

	RefreshSummary();

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeCurveReframed", "Drawing kept and camera released. Orbit to the next angle, then switch Mode to Drawing."),
		EToolMessageLevel::UserNotification);
}

bool UDataflowStrokeCurveTool::CommitCanvasToCurves()
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();
	if (!Scene || !SurfaceTree || ActiveCameraIndex == INDEX_NONE)
	{
		return false;
	}

	// Reuses the view based conversion to get the strokes out of Doodle in normalized view space, and
	// then casts them. Only the 2D half is shared; what the node stores is the cast result.
	// The conversion already drops strokes too short to carry a direction, and a run that comes back
	// with fewer than two points on the surface is dropped as it is flushed, so there is nothing to
	// sanitize here.
	FDataflowStrokeView FlatView;
	TArray<FGuid> StrokePrimitiveIds;
	UE::Dataflow::StrokeField::ConvertSceneToView(*Scene, GetCanvasToField(), FlatView, &StrokePrimitiveIds);

	// make sure a stroke drawn since the last tick still gets the settings it was drawn with
	AssignCastSettingsToNewStrokes();

	if (FlatView.Strokes.IsEmpty())
	{
		// An angle the artist framed but never drew at would otherwise pile up empty cameras.
		if (Curves.Cameras.IsValidIndex(ActiveCameraIndex) && ActiveCameraIndex == Curves.Cameras.Num() - 1)
		{
			// through RemoveCamera rather than a pop so a reopened mirrored angle emptied out
			// is unhooked the same way as one deleted from the panel
			RemoveCamera(ActiveCameraIndex);
		}

		ClearScratchScene();

		return false;
	}

	// copied since mirroring can add cameras while the strokes are cast
	const FDataflowStrokeCamera Camera = Curves.Cameras[ActiveCameraIndex];
	const FMatrix InverseViewProjection = Camera.ViewProjection.Inverse();
	const FVector ViewDirection = Camera.Direction.GetSafeNormal();

	const FDataflowStrokeCastSettings DefaultCastSettings = CastProperties ? CastProperties->CastSettings : FDataflowStrokeCastSettings();

	int32 NumCommitted = 0;

	// kept apart until they are snapped onto the surface
	FDataflowStrokeCurves MirroredCurves;

	for (int32 StrokeIndex = 0; StrokeIndex < FlatView.Strokes.Num(); ++StrokeIndex)
	{
		const FDataflowStroke& Stroke = FlatView.Strokes[StrokeIndex];

		const FDataflowStrokeCastSettings* const FoundCastSettings = StrokePrimitiveIds.IsValidIndex(StrokeIndex)
			? CanvasCastSettings.Find(StrokePrimitiveIds[StrokeIndex])
			: nullptr;
		const FDataflowStrokeCastSettings& Settings = FoundCastSettings ? *FoundCastSettings : DefaultCastSettings;

		const UE::Dataflow::StrokeCurves::FMirrorPlane* const MirrorPlane = StrokePrimitiveIds.IsValidIndex(StrokeIndex)
			? CanvasMirrorPlanes.Find(StrokePrimitiveIds[StrokeIndex])
			: nullptr;

		// A stroke that runs off the silhouette becomes several curves rather than one that jumps the
		// gap, so the run is closed off whenever a point has no surface under it.
		FDataflowStrokeCurve Curve;
		Curve.Color = Stroke.Color;
		Curve.CameraIndex = ActiveCameraIndex;
		Curve.CastSettings = Settings;

		auto FlushCurve = [this, &Curve, &Stroke, &Settings, &NumCommitted, MirrorPlane, &MirroredCurves]()
			{
				if (!Curve.IsValid())
				{
					Curve.Points.Reset();
					return;
				}

				UE::Dataflow::StrokeCurves::SimplifyCurve(Settings.SimplifyTolerance, Curve);

				if (MirrorPlane)
				{
					FDataflowStrokeCurve& MirroredCurve = MirroredCurves.Curves.Add_GetRef(Curve);
					UE::Dataflow::StrokeCurves::MirrorCurve(*MirrorPlane, MirroredCurve);
					MirroredCurve.CameraIndex = FindOrAddMirrorCamera(ActiveCameraIndex, *MirrorPlane);
				}

				Curves.Curves.Add(MoveTemp(Curve));
				++NumCommitted;

				Curve = FDataflowStrokeCurve();
				Curve.Color = Stroke.Color;
				Curve.CameraIndex = ActiveCameraIndex;
				Curve.CastSettings = Settings;
			};

		// Depth of the last point that genuinely landed on the surface, measured along the view
		// direction, and the normal it had. Everything carried past a gap is placed against these.
		bool bHasAnchor = false;
		FVector AnchorPosition = FVector::ZeroVector;
		FVector3f AnchorNormal = FVector3f::UpVector;

		for (const FDataflowStrokePoint& Point : Stroke.Points)
		{
			FVector RayOrigin = FVector::ZeroVector;
			FVector RayDirection = FVector::ForwardVector;
			UE::Dataflow::StrokeField::DeprojectFromViewSpace(InverseViewProjection, Point.Position, RayOrigin, RayDirection);

			UE::Dataflow::StrokeCurves::FSurfacePoint Hit;
			bool bOnSurface = UE::Dataflow::StrokeCurves::ProjectRay(*SurfaceTree, RayOrigin, RayDirection, Hit);

			if (bOnSurface && bHasAnchor && Settings.MaxDepthStep > 0.0f)
			{
				// Measured along the view direction rather than as a straight distance, so a stroke
				// moving quickly across the model is not mistaken for one that fell off it.
				const double DepthStep = FVector::DotProduct(FVector(Hit.Position) - AnchorPosition, ViewDirection);
				bOnSurface = FMath::Abs(DepthStep) <= double(Settings.MaxDepthStep);
			}

			if (bOnSurface && bHasAnchor && Settings.MaxSurfaceAngle < 90.0f)
			{
				// Refuse a surface seen too close to edge on. Near the silhouette every ray still finds the
				// scalp, each a little deeper than the last, so the depth step never trips and the stroke is
				// laid along the surface. Held at the anchor depth instead, it keeps the line it was drawn with.
				const double Facing = FMath::Abs(FVector::DotProduct(FVector(Hit.Normal).GetSafeNormal(), RayDirection.GetSafeNormal()));
				bOnSurface = Facing >= FMath::Cos(FMath::DegreesToRadians(double(Settings.MaxSurfaceAngle)));
			}

			if (!bOnSurface)
			{
				// Nothing to carry forward yet: the stroke started off the model, so there is no depth
				// that would mean anything. Those leading points are the only ones still dropped.
				if (!bHasAnchor)
				{
					continue;
				}

				// Held at the anchor's depth under the pixel the artist drew, which keeps the shape of
				// the stroke instead of letting it snap to whatever was behind the model.
				Hit.Position = FVector3f(UE::Dataflow::StrokeCurves::Private::IntersectViewPlane(
					RayOrigin, RayDirection, ViewDirection, AnchorPosition));
				Hit.Normal = AnchorNormal;
			}

			FDataflowStrokeCurvePoint& CurvePoint = Curve.Points.AddDefaulted_GetRef();
			CurvePoint.Position = Hit.Position;
			CurvePoint.Normal = Hit.Normal;
			CurvePoint.Weight = Point.Weight;
			CurvePoint.bOnSurface = bOnSurface;

			if (bOnSurface)
			{
				bHasAnchor = true;
				AnchorPosition = FVector(Hit.Position);
				AnchorNormal = Hit.Normal;
			}

			if (Curve.Points.Num() == 1)
			{
				// Taken once per run at the first point's depth: a brush size is a fraction of the view
				// height, so it only becomes a width in centimetres once there is a depth to read it at.
				Curve.Width = FMath::Max(Stroke.BrushSize
					* UE::Dataflow::StrokeCurves::Private::GetViewHeightAtPosition(
						InverseViewProjection, ViewDirection, FVector(Hit.Position)),
					UE_KINDA_SMALL_NUMBER);
			}
		}

		// Only a stroke that survived whole can still wrap.
		Curve.bClosed = Stroke.bClosed && Curve.Points.Num() == Stroke.Points.Num();
		FlushCurve();
	}

	AddMirroredCurves(MoveTemp(MirroredCurves));

	ClearScratchScene();
	CaptureBaselineChangeId();

	if (NumCommitted > 0)
	{
		bHasCommittedAnything = true;
	}

	RefreshSummary();

	return NumCommitted > 0;
}

void UDataflowStrokeCurveTool::RefreshSummary()
{
	if (!Properties)
	{
		return;
	}

	// Counts the curves on the canvas too, since an open angle keeps its own there rather than in
	// Curves, and leaving them out reads as the drawing having just shrunk.
	Properties->Summary = FString::Format(TEXT("{0} curves from {1} angles"),
		{ FString::FormatAsNumber(Curves.Curves.Num() + ReopenedCurveCount), FString::FormatAsNumber(Curves.Cameras.Num()) });

	Properties->AngleOptions.Reset(Curves.Cameras.Num());
	for (int32 CameraIdx = 0; CameraIdx < Curves.Cameras.Num(); ++CameraIdx)
	{
		int32 NumCurves = 0;
		for (const FDataflowStrokeCurve& Curve : Curves.Curves)
		{
			NumCurves += Curve.CameraIndex == CameraIdx ? 1 : 0;
		}

		// The open angle's curves are on the canvas rather than in Curves, so it would otherwise read
		// as empty for as long as it is being worked on.
		const FString Counted = CameraIdx == ActiveCameraIndex
			? FString(TEXT("editing"))
			: FString::Format(TEXT("{0} curves"), { FString::FormatAsNumber(NumCurves) });

		// Naming the view is what makes a list of angles tellable apart at a glance, since a front and
		// a back orthographic view are otherwise only distinguishable by their numbers.
		const FDataflowStrokeCamera& Camera = Curves.Cameras[CameraIdx];
		FString ViewName = StaticEnum<EDataflowStrokeViewType>()
			->GetDisplayNameTextByValue(int64(Camera.ViewType)).ToString();

		// make sure a mirrored angle can be told apart from one that was drawn, and which one it mirrors
		// the source is found again by mirroring back, so it drops out of the label once it is deleted
		if (Camera.IsMirror())
		{
			const TCHAR* const AxisName = Camera.MirrorAxis == EAxis::Y ? TEXT("Y") : (Camera.MirrorAxis == EAxis::Z ? TEXT("Z") : TEXT("X"));

			UE::Dataflow::StrokeCurves::FMirrorPlane Plane;
			Plane.Axis = Camera.MirrorAxis;
			Plane.Offset = Camera.MirrorOffset;
			const int32 SourceIndex = UE::Dataflow::StrokeCurves::Private::FindMatchingCamera(Curves.Cameras,
				UE::Dataflow::StrokeCurves::Private::MirrorCamera(Camera, Plane));

			ViewName += SourceIndex != INDEX_NONE
				? FString::Format(TEXT(", mirror of Angle {0} across {1}"), { FString::FormatAsNumber(SourceIndex + 1), AxisName })
				: FString::Format(TEXT(", mirrored across {0}"), { AxisName });
		}

		Properties->AngleOptions.Add(FString::Format(TEXT("Angle {0} - {1} ({2})"),
			{ FString::FormatAsNumber(CameraIdx + 1), ViewName, Counted }));
	}

	Properties->Angle = Properties->AngleOptions.IsValidIndex(ActiveCameraIndex)
		? Properties->AngleOptions[ActiveCameraIndex]
		: FString();
}

void UDataflowStrokeCurveTool::RestoreCamera(int32 InCameraIndex)
{
	FEditorViewportClient* const ViewportClient = GetEditorViewportClient();
	if (!ViewportClient || !Curves.Cameras.IsValidIndex(InCameraIndex))
	{
		return;
	}

	const FDataflowStrokeCamera& Camera = Curves.Cameras[InCameraIndex];

	// Floored because the viewport divides by the zoom and asserts on zero, which data loaded from an
	// older snapshot has no reason to respect.
	const float OrthoZoom = FMath::Max(Camera.OrthoZoom, UE::Dataflow::StrokeCurves::Private::MinRestoredOrthoZoom);

	const ELevelViewportType ViewportType = UE::Dataflow::StrokeCurves::Private::ToLevelViewportType(Camera.ViewType);

	// SetInitialViewTransform picks which of the two stored transforms to write from its argument, but
	// leaves the viewport on whatever kind it already was, so the switch has to be asked for on its
	// own. Without it an orthographic angle comes back in a perspective viewport and the canvas is
	// mapped through a projection the viewport no longer has.
	ViewportClient->SetViewportType(ViewportType);
	ViewportClient->SetInitialViewTransform(ViewportType, Camera.Origin, Camera.Direction.Rotation(), OrthoZoom);

	// Carried separately because SetInitialViewTransform takes the ortho zoom but not the field of view.
	ViewportClient->ViewFOV = Camera.FOVDegrees;

	// A camera stored before the pivot was recorded comes back with nothing, and taking that at face
	// value orbits around the world origin. The middle of the surface is where the artist was looking
	// in every case that matters, so it stands in.
	FVector LookAt = Camera.LookAt;
	if (LookAt.IsNearlyZero() && Surface)
	{
		LookAt = FVector(Surface->GetBounds(true).Center());
	}

	// Put back after, because SetInitialViewTransform overwrites the pivot with a point a fixed 1024
	// units down the view direction. That is almost never on the model, and the next orbit swings
	// around it instead of around what the artist is drawing.
	// Not recalculating the view, since the location and rotation above are already the ones wanted.
	ViewportClient->SetLookAtLocation(LookAt, /*bRecalculateView*/ false);

	ViewportClient->Invalidate();
}

void UDataflowStrokeCurveTool::ActivateCamera(int32 InCameraIndex)
{
	if (!Curves.Cameras.IsValidIndex(InCameraIndex) || InCameraIndex == ActiveCameraIndex)
	{
		RefreshSummary();
		return;
	}

	if (!SurfaceTree || !OverlayContainer)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeCurveCannotReopen", "There is no surface or drawing overlay, so an angle cannot be reopened."),
			EToolMessageLevel::UserWarning);
		return;
	}

	// Whatever is on the canvas belongs to the angle being left, so it goes onto the surface first.
	CommitCanvasToCurves();

	ActiveCameraIndex = InCameraIndex;

	RestoreCamera(InCameraIndex);

	// Waits for the viewport to render at that camera: placing the strokes needs the projection it
	// ends up with, which moving the camera does not produce until the next frame.
	bNeedsCurveRestore = true;
	CurveRestoreFrames = 0;

	SetOverlayInteractive(true);
	Mode = EDataflowStrokeCurveToolMode::Drawing;
	if (Properties)
	{
		Properties->Mode = Mode;
	}

	RefreshSummary();

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeCurveReopened", "Angle reopened with its curves back on the canvas. Erase or draw over them, then switch Mode to Framing to put them back on the surface."),
		EToolMessageLevel::UserNotification);
}

bool UDataflowStrokeCurveTool::FindCameraUnderRay(const FRay& InRay, int32& OutCameraIndex, double& OutRayDistance) const
{
	if (!bHasLatestCamera || Curves.Curves.IsEmpty())
	{
		return false;
	}

	const float ShellOffset = CastProperties ? CastProperties->ShellOffset : 0.0f;

	// Measured against the camera on screen now, not the one any curve was drawn from, since the
	// question is what the artist is pointing at.
	const FMatrix InverseLive = LatestViewProjection.Inverse();
	const FVector RayEnd = InRay.Origin + InRay.Direction * UE::Dataflow::StrokeCurves::Private::CurvePickRayLength;

	bool bFound = false;
	OutRayDistance = TNumericLimits<double>::Max();

	for (const FDataflowStrokeCurve& Curve : Curves.Curves)
	{
		// A curve with no angle behind it has nothing to select, which is what an older drawing
		// loaded without camera indices looks like.
		if (!Curve.IsValid() || Curve.CameraIndex == INDEX_NONE)
		{
			continue;
		}

		const int32 NumPoints = Curve.Points.Num();
		const int32 NumSegments = Curve.bClosed ? NumPoints : NumPoints - 1;

		for (int32 PointIndex = 0; PointIndex < NumSegments; ++PointIndex)
		{
			const FDataflowStrokeCurvePoint& Start = Curve.Points[PointIndex];
			const FDataflowStrokeCurvePoint& End = Curve.Points[(PointIndex + 1) % NumPoints];

			// Picked against the shell, which is where the curve was drawn on screen.
			const FVector SegmentStart(Start.Position + Start.Normal * ShellOffset);
			const FVector SegmentEnd(End.Position + End.Normal * ShellOffset);

			FVector OnRay = FVector::ZeroVector;
			FVector OnSegment = FVector::ZeroVector;
			FMath::SegmentDistToSegment(InRay.Origin, RayEnd, SegmentStart, SegmentEnd, OnRay, OnSegment);

			const double ViewHeight = double(UE::Dataflow::StrokeCurves::Private::GetViewHeightAtPosition(
				InverseLive, LatestViewDirection, OnSegment));

			// Widened by the curve's own half width, so a heavy stroke is picked where it is drawn
			// rather than only along the line through its middle.
			const double PickRadius = ViewHeight * UE::Dataflow::StrokeCurves::Private::CurvePickViewHeightFraction
				+ double(Curve.Width) * 0.5;

			if (FVector::Distance(OnRay, OnSegment) > PickRadius)
			{
				continue;
			}

			const double RayDistance = FVector::DotProduct(OnRay - InRay.Origin, InRay.Direction);
			if (RayDistance < OutRayDistance)
			{
				OutRayDistance = RayDistance;
				OutCameraIndex = Curve.CameraIndex;
				bFound = true;
			}
		}
	}

	return bFound;
}

FInputRayHit UDataflowStrokeCurveTool::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	// Drawing hands every click to the canvas, so picking is a framing gesture. Returning no hit
	// where there is no curve is what leaves the viewport's own camera controls alone.
	if (Mode != EDataflowStrokeCurveToolMode::Framing)
	{
		return FInputRayHit();
	}

	int32 CameraIndex = INDEX_NONE;
	double RayDistance = 0.0;
	if (!FindCameraUnderRay(ClickPos.WorldRay, CameraIndex, RayDistance))
	{
		return FInputRayHit();
	}

	return FInputRayHit(RayDistance);
}

void UDataflowStrokeCurveTool::OnClicked(const FInputDeviceRay& ClickPos)
{
	int32 CameraIndex = INDEX_NONE;
	double RayDistance = 0.0;
	if (FindCameraUnderRay(ClickPos.WorldRay, CameraIndex, RayDistance))
	{
		ActivateCamera(CameraIndex);
	}
}

bool UDataflowStrokeCurveTool::IsViewportOnStoredProjection(int32 InCameraIndex) const
{
	if (!bHasLatestCamera || !Curves.Cameras.IsValidIndex(InCameraIndex))
	{
		return false;
	}

	// A point only reprojects back onto itself once the viewport is rendering through the projection
	// the angle was stored with. Asking the question this way, rather than comparing the camera's
	// position and direction, is what makes it work for an orthographic angle: that viewport sits far
	// down its own axis and never reports the origin the angle was captured at.
	const FMatrix InverseStored = Curves.Cameras[InCameraIndex].ViewProjection.Inverse();

	FVector2f Probe = FVector2f::ZeroVector;
	if (!UE::Dataflow::StrokeField::ReprojectViewPoint(InverseStored, LatestViewProjection,
		UE::Dataflow::StrokeCurves::Private::CameraProbePoint, Probe))
	{
		return false;
	}

	return (Probe - UE::Dataflow::StrokeCurves::Private::CameraProbePoint)
		.IsNearlyZero(UE::Dataflow::StrokeCurves::Private::CameraProbeTolerance);
}

bool UDataflowStrokeCurveTool::RestoreCameraCurvesToScene()
{
	const TSharedPtr<UE::Doodle::FDefaultMode> DefaultMode = Overlay ? Overlay->FindMode<UE::Doodle::FDefaultMode>() : nullptr;
	if (!DefaultMode || !Curves.Cameras.IsValidIndex(ActiveCameraIndex))
	{
		return false;
	}

	const UE::Dataflow::StrokeField::FCanvasToFieldTransform CanvasToField = GetCanvasToField();
	if (!CanvasToField.IsValid())
	{
		return false;
	}

	const FDataflowStrokeCamera& Camera = Curves.Cameras[ActiveCameraIndex];
	const FMatrix InverseViewProjection = Camera.ViewProjection.Inverse();
	const FVector ViewDirection = Camera.Direction.GetSafeNormal();

	// Moved out of the drawing rather than copied: from here the canvas owns them, and committing is
	// what puts them back. Anything the artist erases simply never returns.
	TArray<FDataflowStrokeCurve> Reopened;
	for (int32 CurveIndex = Curves.Curves.Num() - 1; CurveIndex >= 0; --CurveIndex)
	{
		if (Curves.Curves[CurveIndex].CameraIndex == ActiveCameraIndex)
		{
			Reopened.Add(MoveTemp(Curves.Curves[CurveIndex]));
			Curves.Curves.RemoveAt(CurveIndex);
		}
	}

	if (Reopened.IsEmpty())
	{
		// An angle with nothing on it is a successful restore of nothing, not a reason to keep trying.
		ReopenedCurveCount = 0;
		RefreshSummary();
		return true;
	}

	// Held so the count shown to the artist still covers the curves now living on the canvas.
	ReopenedCurveCount = Reopened.Num();

	// Taken back in drawing order, since the loop above walked the array backwards.
	Algo::Reverse(Reopened);

	int32 NumPlaced = 0;

	// so that the curves are cast again with the settings they were drawn with, not the panel ones
	TMap<FGuid, FDataflowStrokeCastSettings>& CastSettingsByPrimitiveId = CanvasCastSettings;
	auto AddPrimitiveCastSettings = [&CastSettingsByPrimitiveId](const UE::Doodle::FDoodlePrimitiveDescs& InDescs, int32 InIndex, const FDataflowStrokeCastSettings& InCastSettings)
		{
			const TConstArrayView<FGuid> PrimitiveIds = InDescs.GetPrimitiveIds();
			if (PrimitiveIds.IsValidIndex(InIndex))
			{
				CastSettingsByPrimitiveId.Add(PrimitiveIds[InIndex], InCastSettings);
			}
		};

	DefaultMode->ModifyScratchScene(
		LOCTEXT("StrokeCurveRestore", "Reopen Stroke Angle"),
		[&Reopened, &CanvasToField, &Camera, &InverseViewProjection, &ViewDirection, &NumPlaced, &AddPrimitiveCastSettings](UE::Doodle::FDoodleScene& Scene) -> bool
		{
			for (const FDataflowStrokeCurve& Curve : Reopened)
			{
				UE::Doodle::FStroke Stroke;
				Stroke.Points.Reserve(Curve.Points.Num());
				Stroke.Scales.Reserve(Curve.Points.Num());

				for (const FDataflowStrokeCurvePoint& Point : Curve.Points)
				{
					FVector2f ViewPoint = FVector2f::ZeroVector;
					if (!UE::Dataflow::StrokeField::ProjectToViewSpace(Camera.ViewProjection, FVector(Point.Position), ViewPoint))
					{
						continue;
					}

					Stroke.Points.Add(CanvasToField.InverseTransformPoint(ViewPoint));
					Stroke.Scales.Add(Point.Weight);
				}

				if (Stroke.Points.Num() < 2)
				{
					continue;
				}

				++NumPlaced;

				// Undoes the width conversion the commit did, reading the view height at the curve's
				// own depth so a stroke comes back the thickness it was drawn.
				const float ViewHeight = UE::Dataflow::StrokeCurves::Private::GetViewHeightAtPosition(
					InverseViewProjection, ViewDirection, FVector(Curve.Points[0].Position));

				UE::Doodle::FBrushStyle BrushStyle;
				BrushStyle.Size = CanvasToField.InverseTransformHeight(
					ViewHeight > UE_KINDA_SMALL_NUMBER ? Curve.Width / ViewHeight : FDataflowStroke::DefaultBrushSize);
				BrushStyle.Color = Curve.Color;

				if (Curve.bClosed)
				{
					UE::Doodle::FLasso Lasso;
					Lasso.Stroke = MoveTemp(Stroke);
					Lasso.BrushStyle = BrushStyle;
					const int32 LassoIndex = Scene.Lassos.AddLasso(MoveTemp(Lasso));
					AddPrimitiveCastSettings(Scene.Lassos.GetDescs(), LassoIndex, Curve.CastSettings);
				}
				else
				{
					UE::Doodle::FFreeLine FreeLine;
					FreeLine.Stroke = MoveTemp(Stroke);
					FreeLine.BrushStyle = BrushStyle;
					const int32 FreeLineIndex = Scene.FreeLines.AddFreeLine(MoveTemp(FreeLine));
					AddPrimitiveCastSettings(Scene.FreeLines.GetDescs(), FreeLineIndex, Curve.CastSettings);
				}
			}

			if (NumPlaced == 0)
			{
				return false;
			}

			// Adding a primitive does not move the scene's change id on its own, and the canvas keeps
			// its primitive indices cached against the geometry one, so without this the strokes are
			// in the scene and simply never drawn. Clearing the canvas works precisely because
			// ResetPrimitives marks the scene for us.
			Scene.MarkDirty(UE::Doodle::ESceneChangeType::Geometry);

			return true;
		},
		// Reopening is setup, not an edit the artist should be able to undo past.
		/*bInTransact*/ false);

	// Doodle's scene edit marks the scene object but never the widget showing it, and the canvas
	// reads its scenes live as it paints, so without this the strokes sit in the scene correctly and
	// are simply never drawn. The drawing tools get away with it because the canvas is already
	// repainting under the artist's cursor.
	if (OverlayContainer)
	{
		OverlayContainer->Invalidate(EInvalidateWidgetReason::Paint);
	}
	if (Overlay)
	{
		Overlay->Invalidate(EInvalidateWidgetReason::Paint);
	}

	CaptureBaselineChangeId();
	RefreshSummary();

	return true;
}

void UDataflowStrokeCurveTool::RemoveCamera(int32 InCameraIndex)
{
	if (!Curves.Cameras.IsValidIndex(InCameraIndex))
	{
		return;
	}

	Curves.Curves.RemoveAll([InCameraIndex](const FDataflowStrokeCurve& Curve)
		{
			return Curve.CameraIndex == InCameraIndex;
		});

	Curves.Cameras.RemoveAt(InCameraIndex);

	// Everything after the hole shifts down, so the curves that pointed past it have to follow.
	for (FDataflowStrokeCurve& Curve : Curves.Curves)
	{
		if (Curve.CameraIndex > InCameraIndex)
		{
			--Curve.CameraIndex;
		}
	}
}

void UDataflowStrokeCurveTool::DeleteActiveCamera()
{
	if (!Curves.Cameras.IsValidIndex(ActiveCameraIndex))
	{
		return;
	}

	const int32 DeletedIndex = ActiveCameraIndex;

	// Clearing first stops the canvas contents being committed back onto the angle being removed.
	ClearScratchScene();
	ActiveCameraIndex = INDEX_NONE;
	bNeedsCurveRestore = false;

	RemoveCamera(DeletedIndex);

	bHasCommittedAnything = true;

	SetOverlayInteractive(false);
	Mode = EDataflowStrokeCurveToolMode::Framing;
	if (Properties)
	{
		Properties->Mode = Mode;
	}

	CaptureBaselineChangeId();
	RefreshSummary();

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeCurveAngleDeleted", "Angle deleted along with its curves. Orbit to a new angle, or pick another one to carry on from."),
		EToolMessageLevel::UserNotification);
}

void UDataflowStrokeCurveTool::CaptureBaselineChangeId()
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();
	BaselineChangeId = Scene ? Scene->GetChangeId() : FGuid();
}

bool UDataflowStrokeCurveTool::HasPendingChanges() const
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();

	return Scene && Scene->GetChangeId() != BaselineChangeId;
}

TSharedRef<SWidget> UDataflowStrokeCurveTool::MakeModeSwitch()
{
	// Weak because Slate outlives us: the menu keeps its entry widget after the tool is torn down.
	TWeakObjectPtr<UDataflowStrokeCurveTool> WeakThis(this);

	return SNew(SSegmentedControl<EDataflowStrokeCurveToolMode>)
			.Value_Lambda([WeakThis]()
				{
					const UDataflowStrokeCurveTool* const Tool = WeakThis.Get();
					return Tool ? Tool->Mode : EDataflowStrokeCurveToolMode::Framing;
				})
			.OnValueChanged_Lambda([WeakThis](EDataflowStrokeCurveToolMode NewMode)
				{
					if (UDataflowStrokeCurveTool* const Tool = WeakThis.Get())
					{
						Tool->SetMode(NewMode);
					}
				})
			+ SSegmentedControl<EDataflowStrokeCurveToolMode>::Slot(EDataflowStrokeCurveToolMode::Framing)
				.Text(LOCTEXT("CurveModeSwitchFraming", "Frame"))
				.ToolTip(LOCTEXT("CurveModeSwitchFramingTooltip", "Keep what you have drawn and release the camera so you can orbit to the next angle."))
		+ SSegmentedControl<EDataflowStrokeCurveToolMode>::Slot(EDataflowStrokeCurveToolMode::Drawing)
			.Text(LOCTEXT("CurveModeSwitchDrawing", "Draw"))
			.ToolTip(LOCTEXT("CurveModeSwitchDrawingTooltip", "Lock the camera at this angle and raise the drawing tools."));
}

void UDataflowStrokeCurveTool::OpenModeSwitch()
{
	const TSharedPtr<SEditorViewport> Viewport = UE::Dataflow::StrokeCurves::Private::FindCurveEditorViewport(GetToolManager());
	if (!Viewport)
	{
		return;
	}

	ViewportWeak = Viewport;

	ModeSwitch = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 0.0f, UE::Dataflow::StrokeCurves::Private::CurveModeSwitchBottomMargin))
		[
			MakeModeSwitch()
		];

	Viewport->AddOverlayWidget(ModeSwitch.ToSharedRef(), UE::Dataflow::StrokeCurves::Private::CurveOverlayZOrder);
}

void UDataflowStrokeCurveTool::CloseModeSwitch()
{
	if (const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		if (ModeSwitch)
		{
			Viewport->RemoveOverlayWidget(ModeSwitch.ToSharedRef());
		}
	}

	ModeSwitch.Reset();
}

void UDataflowStrokeCurveTool::SetOverlayInteractive(bool bInInteractive)
{
	if (!OverlayContainer)
	{
		return;
	}

	// Hit test invisibility is what frees the camera, and it covers the whole subtree: a merely disabled
	// widget still wins the hit test, and the click dies in it instead of falling through to the
	// viewport. Disabling on top of that is what greys the toolbox out.
	OverlayContainer->SetVisibility(bInInteractive ? EVisibility::Visible : EVisibility::HitTestInvisible);
	OverlayContainer->SetEnabled(bInInteractive);
}

void UDataflowStrokeCurveTool::ClearScratchScene()
{
	const TSharedPtr<UE::Doodle::FDefaultMode> DefaultMode = Overlay ? Overlay->FindMode<UE::Doodle::FDefaultMode>() : nullptr;
	if (!DefaultMode)
	{
		return;
	}

	DefaultMode->ModifyScratchScene(
		LOCTEXT("StrokeCurveClear", "Clear Stroke Canvas"),
		[](UE::Doodle::FDoodleScene& Scene) -> bool
		{
			if (Scene.FreeLines.Num() == 0 && Scene.Lassos.Num() == 0)
			{
				return false;
			}

			UE::Doodle::ResetPrimitives(Scene);

			return true;
		},
		// Emptying the canvas after a commit is bookkeeping, not an edit to step back through.
		/*bInTransact*/ false);

	// Whatever had been reopened onto the canvas has gone with it.
	ReopenedCurveCount = 0;
	CanvasCastSettings.Reset();
	CanvasMirrorPlanes.Reset();
}

void UDataflowStrokeCurveTool::AssignCastSettingsToNewStrokes()
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();
	if (!Scene || !CastProperties || Scene->GetChangeId() == CastSettingsChangeId)
	{
		return;
	}

	CastSettingsChangeId = Scene->GetChangeId();

	auto AssignToNewPrimitives = [this](const UE::Doodle::FDoodlePrimitiveDescs& InDescs)
		{
			for (const FGuid& PrimitiveId : InDescs.GetPrimitiveIds())
			{
				if (!CanvasCastSettings.Contains(PrimitiveId))
				{
					CanvasCastSettings.Add(PrimitiveId, CastProperties->CastSettings);

					if (MirrorProperties && MirrorProperties->bMirrorStrokes)
					{
						CanvasMirrorPlanes.Add(PrimitiveId, MirrorProperties->GetMirrorPlane());
					}
				}
			}
		};

	AssignToNewPrimitives(Scene->FreeLines.GetDescs());
	AssignToNewPrimitives(Scene->Lassos.GetDescs());
}

bool UDataflowStrokeCurveTool::OpenOverlay()
{
	const TSharedPtr<SEditorViewport> Viewport = UE::Dataflow::StrokeCurves::Private::FindCurveEditorViewport(GetToolManager());
	if (!Viewport)
	{
		return false;
	}

	ViewportWeak = Viewport;

	DoodleContext = MakeShared<FDataflowStrokeFieldDoodleContext>(WorldWeak.Get(), ViewportWeak);

	// SNew needs the widget name unqualified, since it pastes it as both a type and a ::New() call.
	using UE::Doodle::SEditorOverlay;
	Overlay = SNew(SEditorOverlay).Context(DoodleContext);
	Overlay->ActivateMode(UE::Doodle::TModeTraits<UE::Doodle::FDefaultMode>::GetModeName());

	OverlayContainer = SNew(SBox)
		.Padding(FMargin(0.0f, 0.0f, 0.0f, UE::Dataflow::StrokeCurves::Private::CurveBottomInset))
		[
			Overlay.ToSharedRef()
		];

	Viewport->AddOverlayWidget(OverlayContainer.ToSharedRef(), UE::Dataflow::StrokeCurves::Private::CurveOverlayZOrder);

	// Opens inert, since the tool starts in Framing. Drawing is what wakes it up.
	SetOverlayInteractive(false);

	return true;
}

void UDataflowStrokeCurveTool::CloseOverlay()
{
	if (const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin())
	{
		if (OverlayContainer)
		{
			Viewport->RemoveOverlayWidget(OverlayContainer.ToSharedRef());
		}
	}

	OverlayContainer.Reset();
	Overlay.Reset();
	DoodleContext.Reset();
}

const UE::Doodle::FDoodleScene* UDataflowStrokeCurveTool::GetScratchScene() const
{
	if (!Overlay)
	{
		return nullptr;
	}

	const TSharedPtr<const UE::Doodle::FDefaultMode> DefaultMode = Overlay->FindMode<UE::Doodle::FDefaultMode>();

	return DefaultMode ? DefaultMode->GetScratchScene() : nullptr;
}

void UDataflowStrokeCurveTool::RenderCurves(IToolsContextRenderAPI* RenderAPI) const
{
	FPrimitiveDrawInterface* const PDI = RenderAPI ? RenderAPI->GetPrimitiveDrawInterface() : nullptr;
	if (!PDI || Curves.Curves.IsEmpty())
	{
		return;
	}

	const float ShellOffset = CastProperties ? CastProperties->ShellOffset : 0.0f;

	auto DrawCurve = [PDI, ShellOffset](const FDataflowStrokeCurve& Curve, float Fade)
	{
		const int32 NumPoints = Curve.Points.Num();
		const int32 NumSegments = Curve.bClosed ? NumPoints : NumPoints - 1;

		// Lifted onto the shell so nothing is buried in the surface it was cast onto.
		auto ShellPosition = [ShellOffset](const FDataflowStrokeCurvePoint& InPoint)
			{
				return FVector(InPoint.Position + InPoint.Normal * ShellOffset);
			};

		auto SegmentThickness = [&Curve](float InStartWeight, float InEndWeight)
			{
				// Drawn at the width the stroke was actually made, which is what the canvas shows and
				// what the sampler weighs curves by. PDI thickness is a world distance here rather
				// than a screen one, so anything constant reads as a different weight at every zoom
				// and model scale. Weight is the pressure the brush size was scaled by, so a tapered
				// end thins out too.
				return FMath::Max(Curve.Width * 0.5f * (InStartWeight + InEndWeight),
					UE::Dataflow::StrokeCurves::Private::MinCurveLineThickness);
			};

		for (int32 PointIndex = 0; PointIndex < NumSegments; ++PointIndex)
		{
			const FDataflowStrokeCurvePoint& Start = Curve.Points[PointIndex];
			const FDataflowStrokeCurvePoint& End = Curve.Points[(PointIndex + 1) % NumPoints];

			// Ramped from full down to dim along the curve, which is what tells the artist which way
			// the stroke runs. Spaced arrow heads would say it more loudly but turn to noise at the
			// density a groom is drawn at.
			const float Along = NumSegments > 1 ? float(PointIndex) / float(NumSegments - 1) : 0.0f;

			FLinearColor Color = Curve.Color * FMath::Lerp(
				1.0f, UE::Dataflow::StrokeCurves::Private::StrokeEndBrightness, Along);
			Color.A = Curve.Color.A * Fade;

			PDI->DrawLine(ShellPosition(Start), ShellPosition(End), Color, SDPG_World,
				SegmentThickness(Start.Weight, End.Weight));
		}
	};

	for (const FDataflowStrokeCurve& Curve : Curves.Curves)
	{
		if (!Curve.IsValid())
		{
			continue;
		}

		// Curves from the angle being worked on stay solid; the rest fade back so they read as
		// reference for drawing with continuity rather than competing with the live strokes.
		const float Fade = Curve.CameraIndex == ActiveCameraIndex
			? 1.0f
			: UE::Dataflow::StrokeCurves::Private::InactiveCurveOpacity;

		DrawCurve(Curve, Fade);
	}
}

void UDataflowStrokeCurveTool::CreateMirrorPlaneMesh()
{
	UWorld* const World = WorldWeak.Get();
	if (!World)
	{
		return;
	}

	// same rounded plane and material as UMeshVertexAttributePaintToolBase, so mirroring reads the same in both tools
	UE::Geometry::FRoundedRectangleMeshGenerator Generator;
	Generator.Origin = FVector3d::ZeroVector;
	Generator.Normal = FVector3f::UnitZ();
	Generator.Width = UE::Dataflow::StrokeCurves::Private::MirrorPlaneMeshSize;
	Generator.Height = UE::Dataflow::StrokeCurves::Private::MirrorPlaneMeshSize;
	Generator.WidthVertexCount = 10;
	Generator.HeightVertexCount = 10;
	Generator.bScaleUVByAspectRatio = false;
	Generator.Radius = 10.0;
	Generator.AngleSamples = 8;
	Generator.SharpCorners = UE::Geometry::ERoundedRectangleCorner::None;
	Generator.Generate();
	const UE::Geometry::FDynamicMesh3 PlaneMesh(&Generator);

	MirrorPlaneMesh = NewObject<UPreviewMesh>(this);
	MirrorPlaneMesh->CreateInWorld(World, FTransform::Identity);
	MirrorPlaneMesh->UpdatePreview(&PlaneMesh);
	MirrorPlaneMesh->SetShadowsEnabled(false);

	if (UMaterialInterface* const PlaneMaterial = ToolSetupUtil::GetDefaultBrushVolumeMaterial(GetToolManager()))
	{
		MirrorPlaneMesh->SetMaterial(PlaneMaterial);
		MirrorPlaneMesh->SetOverrideWireframeRenderMaterial(PlaneMaterial);
	}

	UpdateMirrorPlaneMesh();
}

void UDataflowStrokeCurveTool::UpdateMirrorPlaneMesh()
{
	if (!MirrorPlaneMesh)
	{
		return;
	}

	const bool bIsVisible = Surface && MirrorProperties && MirrorProperties->bMirrorStrokes && MirrorProperties->bShowMirrorPlane;
	MirrorPlaneMesh->SetVisible(bIsVisible);
	if (!bIsVisible)
	{
		return;
	}

	const UE::Dataflow::StrokeCurves::FMirrorPlane Plane = MirrorProperties->GetMirrorPlane();
	const UE::Geometry::FAxisAlignedBox3d Bounds = Surface->GetBounds(true);
	const FVector Extents = Bounds.Extents();

	// the plane is generated facing Z, rotate it to face the mirror axis
	// and scale it to cover the surface with 10% to spare, the generated mesh being MirrorPlaneMeshSize wide
	FRotator Rotation = FRotator::ZeroRotator;
	FVector PlaneScale = FVector::OneVector;
	switch (Plane.GetAxisIndex())
	{
	case 0:
		Rotation = FRotator(90.0, 0.0, 0.0);
		PlaneScale = FVector(Extents.Z, Extents.Y, 1.0);
		break;
	case 1:
		Rotation = FRotator(0.0, 0.0, 90.0);
		PlaneScale = FVector(Extents.X, Extents.Z, 1.0);
		break;
	default:
		PlaneScale = FVector(Extents.X, Extents.Y, 1.0);
		break;
	}

	const double ScaleAdjustment = 2.0 * UE::Dataflow::StrokeCurves::Private::MirrorPlaneMargin / UE::Dataflow::StrokeCurves::Private::MirrorPlaneMeshSize;
	PlaneScale.X *= ScaleAdjustment;
	PlaneScale.Y *= ScaleAdjustment;

	FVector Position = FVector(Bounds.Center());
	Position[Plane.GetAxisIndex()] = Plane.Offset;

	MirrorPlaneMesh->SetTransform(FTransform(Rotation, Position, PlaneScale));
}

int32 UDataflowStrokeCurveTool::FindOrAddMirrorCamera(int32 InSourceCameraIndex, const UE::Dataflow::StrokeCurves::FMirrorPlane& InPlane)
{
	if (!Curves.Cameras.IsValidIndex(InSourceCameraIndex))
	{
		return INDEX_NONE;
	}

	FDataflowStrokeCamera MirroredCamera = UE::Dataflow::StrokeCurves::Private::MirrorCamera(Curves.Cameras[InSourceCameraIndex], InPlane);

	// searched rather than remembered, there are only a handful of angles and this way nothing goes stale when one is deleted
	// mirroring a mirrored angle gives back its source this way too
	const int32 MatchingCameraIndex = UE::Dataflow::StrokeCurves::Private::FindMatchingCamera(Curves.Cameras, MirroredCamera);
	if (MatchingCameraIndex != INDEX_NONE)
	{
		return MatchingCameraIndex;
	}

	MirroredCamera.MirrorAxis = InPlane.Axis;
	MirroredCamera.MirrorOffset = float(InPlane.Offset);

	return Curves.Cameras.Add(MoveTemp(MirroredCamera));
}

void UDataflowStrokeCurveTool::AddMirroredCurves(FDataflowStrokeCurves&& InMirroredCurves)
{
	if (InMirroredCurves.Curves.IsEmpty())
	{
		return;
	}

	// a model is rarely perfectly symmetric, so snap the copies the same way the node does
	// to make sure they sit on the surface like the curves they were mirrored from
	const FDataflowStrokeCurvesNode* const Node = GetNode();
	if (Node && SurfaceTree)
	{
		const FDataflowStrokeCurvesSettings& Settings = Node->GetSettings();
		UE::Dataflow::StrokeCurves::ReprojectCurves(*SurfaceTree, Settings.SearchRadius, Settings.NormalThreshold, InMirroredCurves);
		InMirroredCurves.Sanitize();
	}

	// not using FDataflowStrokeCurves::Append, the camera indices already point into Curves.Cameras
	Curves.Curves.Append(MoveTemp(InMirroredCurves.Curves));
}

void UDataflowStrokeCurveTool::OnTick(float DeltaTime)
{
	// done on tick rather than at commit so that a stroke keeps the settings the panel had when it was drawn
	AssignCastSettingsToNewStrokes();
}

void UDataflowStrokeCurveTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	const FViewCameraState CameraState = RenderAPI->GetCameraState();
	LatestViewOrigin = CameraState.Position;
	LatestViewDirection = CameraState.Forward();

	if (const FSceneView* const SceneView = RenderAPI->GetSceneView())
	{
		LatestViewProjection = SceneView->ViewMatrices.GetWorldToClip();
		bHasLatestCamera = true;
	}

	if (bNeedsCurveRestore && bHasLatestCamera)
	{
		++CurveRestoreFrames;

		// Held back until the viewport has actually arrived, because the canvas mapping is built from
		// the projection of the frame being rendered. Restoring a frame early lays the strokes out
		// against the camera being left, which is what made a reopened angle come back empty.
		// Held until the viewport is drawing through the angle's own projection. Setting the camera
		// does not change the projection this frame is already being rendered with, and the canvas
		// mapping is built from that, so restoring too early lays every stroke out against the camera
		// being left and puts them somewhere off screen.
		const bool bOutOfPatience = CurveRestoreFrames >= UE::Dataflow::StrokeCurves::Private::MaxCurveRestoreFrames;
		if (IsViewportOnStoredProjection(ActiveCameraIndex) || bOutOfPatience)
		{
			// Cleared on success only, so a mapping that was not ready yet is tried again rather than
			// losing the angle's curves off the canvas for the rest of the session.
			if (RestoreCameraCurvesToScene() || bOutOfPatience)
			{
				bNeedsCurveRestore = false;
				CurveRestoreFrames = 0;
			}
		}

		// The construction viewport only draws when something asks it to, so waiting for another frame
		// means asking for one. Without this the restore gets a single attempt on the frame the camera
		// was moved, and an attempt made before the viewport has arrived leaves the angle looking empty
		// until some unrelated redraw comes along. It also covers the frame the restore succeeds on,
		// which has already been laid out by the time the strokes reach the canvas.
		if (FEditorViewportClient* const ViewportClient = GetEditorViewportClient())
		{
			ViewportClient->Invalidate();
		}
	}

	RenderCurves(RenderAPI);
}

int32 UDataflowStrokeCurveTool::CaptureCamera()
{
	FDataflowStrokeCamera Camera;
	Camera.ViewProjection = LatestViewProjection;
	Camera.Origin = LatestViewOrigin;
	Camera.Direction = LatestViewDirection;

	if (const FEditorViewportClient* const ViewportClient = GetEditorViewportClient())
	{
		Camera.FOVDegrees = ViewportClient->ViewFOV;
		Camera.ViewType = UE::Dataflow::StrokeCurves::Private::ToStrokeViewType(ViewportClient->GetViewportType());
		Camera.OrthoZoom = ViewportClient->GetOrthoZoom();
		Camera.LookAt = ViewportClient->GetLookAtLocation();
	}

	return Curves.Cameras.Add(Camera);
}

FEditorViewportClient* UDataflowStrokeCurveTool::GetEditorViewportClient() const
{
	const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin();

	return Viewport ? Viewport->GetViewportClient().Get() : nullptr;
}

UE::Dataflow::StrokeField::FCanvasToFieldTransform UDataflowStrokeCurveTool::GetCanvasToField() const
{
	const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin();
	if (!Viewport)
	{
		return {};
	}

	// Derived rather than measured off the overlay so it reads the same before the overlay has ticked
	// as it does after, which is when the strokes are read back out.
	const FVector2f ViewportSize = FVector2f(Viewport->GetTickSpaceGeometry().GetLocalSize());
	if (ViewportSize.Y <= UE::Dataflow::StrokeCurves::Private::CurveBottomInset)
	{
		return {};
	}

	// The overlay stops short of the bottom of the viewport while a projection covers all of it, so the
	// stretched view box only reaches as far down as the canvas does.
	const float InsetFraction = (ViewportSize.Y - UE::Dataflow::StrokeCurves::Private::CurveBottomInset) / ViewportSize.Y;

	// The canvas is read against the camera the session froze, which is also the one the strokes are
	// cast through. Before a session has started the live camera stands in.
	const FMatrix StoredViewProjection = Curves.Cameras.IsValidIndex(ActiveCameraIndex)
		? Curves.Cameras[ActiveCameraIndex].ViewProjection
		: LatestViewProjection;

	return UE::Dataflow::StrokeField::FCanvasToFieldTransform(
		FDataflowStrokeFieldDoodleContext::ViewBoxSize, InsetFraction, StoredViewProjection, LatestViewProjection);
}

bool UDataflowStrokeCurveTool::CanAccept() const
{
	// Accepting writes a snapshot, which needs the context the snapshots are stored against.
	if (!GetNode() || !GetDataflowContext())
	{
		return false;
	}

	// Either something is already committed, or there is ink on the canvas that accepting would commit.
	return bHasCommittedAnything || HasPendingChanges();
}

void UDataflowStrokeCurveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Accept)
	{
		CommitCanvasToCurves();

		FDataflowStrokeCurvesNode* const Node = GetNode();
		UE::Dataflow::FContext* const DataflowContext = GetDataflowContext();
		if (Node && DataflowContext)
		{
			const FScopedTransaction Transaction(LOCTEXT("StrokeCurveAccept", "Draw Stroke Curves"));
			Node->SaveCurves(*DataflowContext, Curves);
		}
	}

	if (CastProperties)
	{
		CastProperties->SaveProperties(this);
	}
	if (MirrorPlaneMesh)
	{
		MirrorPlaneMesh->Disconnect();
		MirrorPlaneMesh = nullptr;
	}

	CloseOverlay();
	CloseModeSwitch();

	// Held until both are off the viewport, since removing either needs it.
	ViewportWeak.Reset();

	SurfaceTree.Reset();
	Surface.Reset();

	UInteractiveTool::Shutdown(ShutdownType);
}

#undef LOCTEXT_NAMESPACE
