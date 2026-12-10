// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowStrokeFieldTool.h"

#include "DataflowStrokeFieldConversion.h"
#include "DataflowStrokeFieldDoodleContext.h"

#include "Dataflow/DataflowContextObject.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#include "Dataflow/StrokeField/DataflowStrokeViewNode.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "InteractiveToolManager.h"
#include "Modes/DoodleEditorDefaultMode.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "SEditorViewport.h"
#include "ToolContextInterfaces.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Misc/MessageDialog.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SDoodleEditorOverlay.h"
#include "ContextObjectStore.h"

#define LOCTEXT_NAMESPACE "DataflowStrokeFieldTool"

namespace UE::Dataflow::StrokeField::Private
{
	/** Z order that puts the drawing surface above the viewport but below the tool accept/cancel bar. */
	constexpr int32 OverlayZOrder = 10;

	/**
	* Slate units of clearance kept at the bottom of the viewport.
	*
	* Doodle anchors its toolbox to the bottom centre of the overlay, which is exactly where the
	* tool's accept/cancel bar sits, so the overlay is inset to lift the toolbox clear of it.
	*/
	constexpr float BottomInset = 56.0f;

	/** Padding Doodle keeps between the bottom of its overlay and its toolbox. */
	constexpr float ToolboxBottomPadding = 16.0f;

	/**
	* Height the mode switch has to clear to sit above Doodle's toolbox.
	*
	* The toolbox auto-sizes inside the overlay, which is private, so there is no handle on its real
	* height out here. This is the height its toolbar buttons come out at.
	*/
	constexpr float ToolboxHeight = 44.0f;

	/** Gap between the mode switch and the toolbox, so the two rows read as separate controls. */
	constexpr float ModeSwitchGap = 4.0f;

	/** Where the mode switch sits, measured from the bottom of the viewport. */
	constexpr float ModeSwitchBottomMargin = BottomInset + ToolboxBottomPadding + ToolboxHeight + ModeSwitchGap;

	/**
	* Walks from the tool manager out to the Slate viewport.
	* The construction viewport widget itself is private to DataflowEditor, so the only route from a tool to it is through the mode manager that owns the tools context.
	*/
	TSharedPtr<SEditorViewport> FindEditorViewport(UInteractiveToolManager* InToolManager)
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
}

void UDataflowStrokeFieldToolBuilder::GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject, TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const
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

bool UDataflowStrokeFieldToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UDataflowContextObject* const ContextObject =
		SceneState.ToolManager ? SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>() : nullptr;

	return ContextObject && ContextObject->GetSelectedNodeOfType<FDataflowStrokeViewNode>();
}

UInteractiveTool* UDataflowStrokeFieldToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDataflowStrokeFieldTool* const Tool = NewObject<UDataflowStrokeFieldTool>(SceneState.ToolManager);
	Tool->Initialize(SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>(), SceneState.World);

	return Tool;
}

void UDataflowStrokeFieldTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if (Properties && PropertySet == Properties)
	{
		SetMode(Properties->Mode);
	}
}

void UDataflowStrokeFieldTool::Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld)
{
	ContextObjectWeak = InContextObject;
	WorldWeak = InWorld;
}

FDataflowStrokeViewNode* UDataflowStrokeFieldTool::GetNode() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? ContextObject->GetSelectedNodeOfType<FDataflowStrokeViewNode>() : nullptr;
}

UE::Dataflow::FContext* UDataflowStrokeFieldTool::GetDataflowContext() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? (UE::Dataflow::FContext*)ContextObject->GetDataflowContext().Get() : nullptr;
}

void UDataflowStrokeFieldTool::Setup()
{
	UInteractiveTool::Setup();

	const FDataflowStrokeViewNode* const Node = GetNode();
	const UE::Dataflow::FContext* const DataflowContext = GetDataflowContext();
	if (Node && DataflowContext)
	{
		// Opens on whichever snapshot the artist has made active, so the panel decides which drawing
		// is being refined. Leaves PendingView empty when the node has no snapshot yet.
		Node->LoadView(*DataflowContext, PendingView);
	}

	Properties = NewObject<UDataflowStrokeFieldToolProperties>(this);
	Properties->ToolWeak = this;
	AddToolPropertySource(Properties);

	// Up for the whole session, so the toolbox stays on screen in both modes rather than appearing
	// and vanishing with the mode. Framing makes it inert instead of taking it away.
	if (!OpenOverlay())
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeFieldNoViewport", "Could not open the drawing overlay on the construction viewport."),
			EToolMessageLevel::UserWarning);
	}

	OpenModeSwitch();

	// A node that already holds a drawing opens straight into Drawing: its camera is decided by the
	// stored view, so there is nothing left to frame.
	if (PendingView.Strokes.Num() > 0)
	{
		SetMode(EDataflowStrokeToolMode::Drawing);
		return;
	}

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeFieldFraming", "Orbit to the angle you want to draw from, then switch Mode to Drawing."),
		EToolMessageLevel::UserNotification);
}

void UDataflowStrokeFieldTool::SetMode(EDataflowStrokeToolMode InMode)
{
	if (InMode == Mode)
	{
		return;
	}

	if (InMode == EDataflowStrokeToolMode::Drawing)
	{
		EnterDrawing();
	}
	else
	{
		EnterFraming();
	}

	// The details panel drove this in the usual case, but Setup and a refused transition do not, so
	// the shown mode is synced from the one that actually took effect.
	if (Properties)
	{
		Properties->Mode = Mode;
	}
}

void UDataflowStrokeFieldTool::EnterDrawing()
{
	const bool bHasExistingDrawing = PendingView.Strokes.Num() > 0;

	// A fresh drawing freezes the camera the artist framed, so there has to be one to freeze.
	// A restored drawing brings its own, and is entered before the viewport has rendered.
	if (!bHasExistingDrawing && !bHasLatestCamera)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeFieldNoCamera", "The viewport has not drawn yet, so there is no camera to freeze."),
			EToolMessageLevel::UserWarning);
		return;
	}

	if (!OverlayContainer)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeFieldNoOverlay", "There is no drawing overlay on the construction viewport to draw into."),
			EToolMessageLevel::UserWarning);
		return;
	}

	SetOverlayInteractive(true);

	Mode = EDataflowStrokeToolMode::Drawing;
	bCameraCaptured = true;

	if (bHasExistingDrawing)
	{
		// The stored camera is kept rather than replaced with the current one: the restored points
		// only mean anything against the camera they were made from. The viewport is moved to match
		// it rather than the other way round.
		RestoreCamera();

		// Putting the strokes back waits for the viewport to render at that camera. Placing them
		// needs the projection it ends up with, and moving the camera does not produce one until the
		// next frame.
		bNeedsStrokeRestore = true;

		// Verified on the next render rather than trusted: if the snap did not take, the strokes are
		// sitting over the wrong geometry and the artist needs to know before refining them.
		bNeedsCameraCheck = true;

		GetToolManager()->DisplayMessage(
			LOCTEXT("StrokeFieldEditing", "Editing the existing drawing, with the camera put back where it was made. Accept to keep the changes, or switch Mode to Framing to start over."),
			EToolMessageLevel::UserNotification);
		return;
	}

	CaptureCamera();
	CaptureBaselineChangeId();

	// Nothing drawn yet, but the mapping has to be on record from here so a resize can tell what
	// the drawing is currently laid out against.
	CanvasLayout = GetCanvasToField();
	bHasCanvasLayout = true;

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeFieldDrawing", "Camera locked. Draw on the surface, then Accept."),
		EToolMessageLevel::UserNotification);
}

void UDataflowStrokeFieldTool::CaptureBaselineChangeId()
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();
	BaselineChangeId = Scene ? Scene->GetChangeId() : FGuid();
}

bool UDataflowStrokeFieldTool::IsViewportOnStoredCamera() const
{
	if (!bHasLatestCamera)
	{
		return false;
	}

	// Loose enough that nudging the viewport does not nag, tight enough that an orbit does.
	constexpr double OriginTolerance = 1.0;
	constexpr double DirectionTolerance = 0.999;

	return LatestViewOrigin.Equals(PendingView.ViewOrigin, OriginTolerance)
		&& FVector::DotProduct(LatestViewDirection, PendingView.ViewDirection) >= DirectionTolerance;
}

void UDataflowStrokeFieldTool::EnterFraming()
{
	// Asked before anything is dropped, so declining leaves the drawing exactly as it was. SetMode
	// syncs the shown mode back from the one that took effect, which puts the switch back to Drawing.
	if (!ConfirmDiscardDrawing())
	{
		return;
	}

	// The overlay stays up, so the strokes have to be taken out of it by hand.
	ClearScratchScene();
	SetOverlayInteractive(false);

	Mode = EDataflowStrokeToolMode::Framing;
	bHasCanvasLayout = false;
	bCameraCaptured = false;
	bNeedsCameraCheck = false;
	bNeedsStrokeRestore = false;

	// Clear the drawing carried in from the node as well, or returning to Drawing would restore the
	// very strokes the artist just asked to start over from.
	PendingView.Strokes.Reset();

	GetToolManager()->DisplayMessage(
		LOCTEXT("StrokeFieldReframed", "Drawing discarded and camera released. Orbit to a new angle, then switch Mode to Drawing."),
		EToolMessageLevel::UserNotification);
}

TSharedRef<SWidget> UDataflowStrokeFieldTool::MakeModeSwitch()
{
	// Weak because Slate outlives us: the menu keeps its entry widget after the tool is torn down.
	TWeakObjectPtr<UDataflowStrokeFieldTool> WeakThis(this);

	return SNew(SSegmentedControl<EDataflowStrokeToolMode>)
			.Value_Lambda([WeakThis]()
				{
					const UDataflowStrokeFieldTool* const Tool = WeakThis.Get();
					return Tool ? Tool->Mode : EDataflowStrokeToolMode::Framing;
				})
			.OnValueChanged_Lambda([WeakThis](EDataflowStrokeToolMode NewMode)
				{
					if (UDataflowStrokeFieldTool* const Tool = WeakThis.Get())
					{
						Tool->SetMode(NewMode);
					}
				})
			+ SSegmentedControl<EDataflowStrokeToolMode>::Slot(EDataflowStrokeToolMode::Framing)
				.Text(LOCTEXT("ModeSwitchFraming", "Frame"))
				.ToolTip(LOCTEXT("ModeSwitchFramingTooltip", "Release the camera so you can orbit to the angle you want to draw from."))
		+ SSegmentedControl<EDataflowStrokeToolMode>::Slot(EDataflowStrokeToolMode::Drawing)
			.Text(LOCTEXT("ModeSwitchDrawing", "Draw"))
			.ToolTip(LOCTEXT("ModeSwitchDrawingTooltip", "Lock the camera at this angle and raise the drawing tools."));
}

void UDataflowStrokeFieldTool::OpenModeSwitch()
{
	const TSharedPtr<SEditorViewport> Viewport = UE::Dataflow::StrokeField::Private::FindEditorViewport(GetToolManager());
	if (!Viewport)
	{
		return;
	}

	ViewportWeak = Viewport;

	ModeSwitch = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 0.0f, UE::Dataflow::StrokeField::Private::ModeSwitchBottomMargin))
		[
			MakeModeSwitch()
		];

	Viewport->AddOverlayWidget(ModeSwitch.ToSharedRef(), UE::Dataflow::StrokeField::Private::OverlayZOrder);
}

void UDataflowStrokeFieldTool::SetOverlayInteractive(bool bInInteractive)
{
	if (!OverlayContainer)
	{
		return;
	}

	// Hit test invisibility is what frees the camera, and it covers the whole subtree: a merely
	// disabled widget still wins the hit test, and the click dies in it instead of falling through to
	// the viewport. Disabling on top of that is what greys the toolbox out.
	OverlayContainer->SetVisibility(bInInteractive ? EVisibility::Visible : EVisibility::HitTestInvisible);
	OverlayContainer->SetEnabled(bInInteractive);
}

void UDataflowStrokeFieldTool::ClearScratchScene()
{
	const TSharedPtr<UE::Doodle::FDefaultMode> DefaultMode = Overlay ? Overlay->FindMode<UE::Doodle::FDefaultMode>() : nullptr;
	if (!DefaultMode)
	{
		return;
	}

	DefaultMode->ModifyScratchScene(
		LOCTEXT("StrokeFieldDiscard", "Discard Stroke View"),
		[](UE::Doodle::FDoodleScene& Scene) -> bool
		{
			if (Scene.FreeLines.Num() == 0 && Scene.Lassos.Num() == 0)
			{
				return false;
			}

			UE::Doodle::ResetPrimitives(Scene);

			return true;
		},
		// Discarding is the artist starting over, not an edit to step back through.
		/*bInTransact*/ false);
}

void UDataflowStrokeFieldTool::CloseModeSwitch()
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

bool UDataflowStrokeFieldTool::HasPendingChanges() const
{
	const UE::Doodle::FDoodleScene* const Scene = GetScratchScene();

	return Scene && Scene->GetChangeId() != BaselineChangeId;
}

bool UDataflowStrokeFieldTool::ConfirmDiscardDrawing() const
{
	if (!HasPendingChanges())
	{
		return true;
	}

	return FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No,
		LOCTEXT("DiscardDrawingMessage", "Framing releases the camera, which throws this drawing away because its strokes only mean anything against the camera they were made from.\n\nDiscard the drawing?"),
		LOCTEXT("DiscardDrawingTitle", "Discard drawing?")) == EAppReturnType::Yes;
}

bool UDataflowStrokeFieldTool::OpenOverlay()
{
	const TSharedPtr<SEditorViewport> Viewport = UE::Dataflow::StrokeField::Private::FindEditorViewport(GetToolManager());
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
		.Padding(FMargin(0.0f, 0.0f, 0.0f, UE::Dataflow::StrokeField::Private::BottomInset))
		[
			Overlay.ToSharedRef()
		];

	Viewport->AddOverlayWidget(OverlayContainer.ToSharedRef(), UE::Dataflow::StrokeField::Private::OverlayZOrder);

	// Opens inert, since the tool starts in Framing. Drawing is what wakes it up.
	SetOverlayInteractive(false);

	return true;
}

void UDataflowStrokeFieldTool::CloseOverlay()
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

void UDataflowStrokeFieldTool::RestoreStrokesToScene()
{
	const TSharedPtr<UE::Doodle::FDefaultMode> DefaultMode = Overlay ? Overlay->FindMode<UE::Doodle::FDefaultMode>() : nullptr;
	if (!DefaultMode || PendingView.Strokes.IsEmpty())
	{
		return;
	}

	const UE::Dataflow::StrokeField::FCanvasToFieldTransform CanvasToField = GetCanvasToField();
	if (!CanvasToField.IsValid())
	{
		return;
	}

	DefaultMode->ModifyScratchScene(
		LOCTEXT("StrokeFieldRestore", "Restore Stroke View"),
		[this, &CanvasToField](UE::Doodle::FDoodleScene& Scene) -> bool
		{
			for (const FDataflowStroke& ViewStroke : PendingView.Strokes)
			{
				UE::Doodle::FStroke Stroke;
				Stroke.Points.Reserve(ViewStroke.Points.Num());
				Stroke.Scales.Reserve(ViewStroke.Points.Num());
				for (const FDataflowStrokePoint& Point : ViewStroke.Points)
				{
					Stroke.Points.Add(CanvasToField.InverseTransformPoint(Point.Position));
					Stroke.Scales.Add(Point.Weight);
				}

				UE::Doodle::FBrushStyle BrushStyle;
				BrushStyle.Size = CanvasToField.InverseTransformHeight(ViewStroke.BrushSize);
				BrushStyle.Color = ViewStroke.Color;

				if (ViewStroke.bClosed)
				{
					UE::Doodle::FLasso Lasso;
					Lasso.Stroke = MoveTemp(Stroke);
					Lasso.BrushStyle = BrushStyle;
					Scene.Lassos.AddLasso(MoveTemp(Lasso));
				}
				else
				{
					UE::Doodle::FFreeLine FreeLine;
					FreeLine.Stroke = MoveTemp(Stroke);
					FreeLine.BrushStyle = BrushStyle;
					Scene.FreeLines.AddFreeLine(MoveTemp(FreeLine));
				}
			}

			return true;
		},
		// Restoring is setup, not an edit the artist should be able to undo past.
		/*bInTransact*/ false);

	CanvasLayout = CanvasToField;
	bHasCanvasLayout = true;
}

void UDataflowStrokeFieldTool::RebaseStrokesToViewport(const UE::Dataflow::StrokeField::FCanvasToFieldTransform& InCanvasToField)
{
	const TSharedPtr<UE::Doodle::FDefaultMode> DefaultMode = Overlay ? Overlay->FindMode<UE::Doodle::FDefaultMode>() : nullptr;
	if (!DefaultMode)
	{
		return;
	}

	// Moving the drawing to keep it where it was is not the artist editing it, so an untouched
	// drawing has to still read as untouched afterwards.
	const bool bHadPendingChanges = HasPendingChanges();

	const UE::Dataflow::StrokeField::FCanvasToFieldTransform OldCanvasToField = CanvasLayout;

	DefaultMode->ModifyScratchScene(
		LOCTEXT("StrokeFieldReshape", "Reshape Stroke View"),
		[&OldCanvasToField, &InCanvasToField](UE::Doodle::FDoodleScene& Scene) -> bool
		{
			auto RebasePoints = [&OldCanvasToField, &InCanvasToField](TArrayView<FVector2f> InPoints)
				{
					for (FVector2f& Point : InPoints)
					{
						Point = InCanvasToField.InverseTransformPoint(OldCanvasToField.TransformPoint(Point));
					}
				};

			RebasePoints(Scene.FreeLines.GetAllPointsMutable());
			RebasePoints(Scene.Lassos.GetAllPointsMutable());

			return true;
		},
		// Reshaping the viewport is not an edit to step back through.
		/*bInTransact*/ false);

	CanvasLayout = InCanvasToField;

	if (!bHadPendingChanges)
	{
		CaptureBaselineChangeId();
	}
}

const UE::Doodle::FDoodleScene* UDataflowStrokeFieldTool::GetScratchScene() const
{
	if (!Overlay)
	{
		return nullptr;
	}

	const TSharedPtr<const UE::Doodle::FDefaultMode> DefaultMode = Overlay->FindMode<UE::Doodle::FDefaultMode>();

	return DefaultMode ? DefaultMode->GetScratchScene() : nullptr;
}

void UDataflowStrokeFieldTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	const FViewCameraState CameraState = RenderAPI->GetCameraState();
	LatestViewOrigin = CameraState.Position;
	LatestViewDirection = CameraState.Forward();

	if (const FSceneView* const SceneView = RenderAPI->GetSceneView())
	{
		LatestViewProjection = SceneView->ViewMatrices.GetWorldToClip();
		bHasLatestCamera = true;
	}

	if (bNeedsStrokeRestore && bHasLatestCamera)
	{
		bNeedsStrokeRestore = false;

		RestoreStrokesToScene();

		// Taken after the restore, so putting the drawing back does not itself count as an edit.
		CaptureBaselineChangeId();
	}

	// A resize moves where the geometry lands without moving the drawing with it, so the drawing is
	// re-placed to follow. Catching it here rather than at accept matters because the strokes already
	// down and the ones drawn afterwards would otherwise be measured against two different viewports.
	if (Mode == EDataflowStrokeToolMode::Drawing && bHasCanvasLayout)
	{
		const UE::Dataflow::StrokeField::FCanvasToFieldTransform CanvasToField = GetCanvasToField();
		if (CanvasToField.IsValid() && !CanvasToField.HasSameProjections(CanvasLayout))
		{
			RebaseStrokesToViewport(CanvasToField);
		}
	}

	if (bNeedsCameraCheck && bHasLatestCamera)
	{
		bNeedsCameraCheck = false;

		if (!IsViewportOnStoredCamera())
		{
			GetToolManager()->DisplayMessage(
				LOCTEXT("StrokeFieldCameraMoved", "The viewport could not be put back where this drawing was made, so the strokes do not sit on the surface they were drawn against. Switch Mode to Framing to start the drawing over from here."),
				EToolMessageLevel::UserWarning);
		}
	}
}

void UDataflowStrokeFieldTool::CaptureCamera()
{
	PendingView.ViewProjection = LatestViewProjection;
	PendingView.ViewOrigin = LatestViewOrigin;
	PendingView.ViewDirection = LatestViewDirection;

	if (const FEditorViewportClient* const ViewportClient = GetEditorViewportClient())
	{
		PendingView.ViewFOVDegrees = ViewportClient->ViewFOV;
	}

	bCameraCaptured = true;
}

FEditorViewportClient* UDataflowStrokeFieldTool::GetEditorViewportClient() const
{
	const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin();

	return Viewport ? Viewport->GetViewportClient().Get() : nullptr;
}

void UDataflowStrokeFieldTool::RestoreCamera()
{
	FEditorViewportClient* const ViewportClient = GetEditorViewportClient();
	if (!ViewportClient)
	{
		return;
	}

	// The drawing's points are screen positions under its own camera, so the viewport has to be put
	// back where it was made or the strokes land on the wrong part of the surface. With several
	// drawings in a chain this is the only thing keeping each one tied to its own angle.
	ViewportClient->SetViewLocation(PendingView.ViewOrigin);
	ViewportClient->SetViewRotation(PendingView.ViewDirection.Rotation());
	ViewportClient->ViewFOV = PendingView.ViewFOVDegrees;

	ViewportClient->Invalidate();
}

UE::Dataflow::StrokeField::FCanvasToFieldTransform UDataflowStrokeFieldTool::GetCanvasToField() const
{
	const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin();
	if (!Viewport)
	{
		return {};
	}

	// Derived rather than measured off the overlay so it reads the same before the overlay has
	// ticked, which is when strokes are restored, as it does after, which is when they are read back out.
	const FVector2f ViewportSize = FVector2f(Viewport->GetTickSpaceGeometry().GetLocalSize());
	if (ViewportSize.Y <= UE::Dataflow::StrokeField::Private::BottomInset)
	{
		return {};
	}

	// The overlay stops short of the bottom of the viewport while a projection covers all of it, so
	// the stretched view box only reaches as far down as the canvas does.
	const float InsetFraction = (ViewportSize.Y - UE::Dataflow::StrokeField::Private::BottomInset) / ViewportSize.Y;

	// The pending view's projection is the one its points are stored against. Before a camera has
	// been frozen there is nothing to reproject through, so the live one stands in and the mapping
	// reduces to the view box and the inset.
	const FMatrix StoredViewProjection = bCameraCaptured ? PendingView.ViewProjection : LatestViewProjection;

	return UE::Dataflow::StrokeField::FCanvasToFieldTransform(
		FDataflowStrokeFieldDoodleContext::ViewBoxSize, InsetFraction, StoredViewProjection, LatestViewProjection);
}

bool UDataflowStrokeFieldTool::CanAccept() const
{
	// Accepting writes a snapshot, which needs the context the snapshots are stored against.
	if (Mode != EDataflowStrokeToolMode::Drawing || !GetNode() || !GetDataflowContext())
	{
		return false;
	}

	return HasPendingChanges();
}

void UDataflowStrokeFieldTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Accept)
	{
		if (const UE::Doodle::FDoodleScene* const Scene = GetScratchScene())
		{
			UE::Dataflow::StrokeField::ConvertSceneToView(*Scene, GetCanvasToField(), PendingView);
		}

		FDataflowStrokeViewNode* const Node = GetNode();
		UE::Dataflow::FContext* const DataflowContext = GetDataflowContext();
		if (Node && DataflowContext)
		{
			const FScopedTransaction Transaction(LOCTEXT("StrokeFieldAccept", "Draw Stroke Field"));
			Node->SaveView(*DataflowContext, PendingView);
		}
	}

	CloseOverlay();
	CloseModeSwitch();

	// Held until both are off the viewport, since removing either needs it.
	ViewportWeak.Reset();

	UInteractiveTool::Shutdown(ShutdownType);
}

#undef LOCTEXT_NAMESPACE
