// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "DataflowStrokeFieldConversion.h"
#include "DataflowEditorTools/DataflowEditorToolBuilder.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#include "DataflowStrokeFieldTool.generated.h"

class FDataflowStrokeFieldDoodleContext;
class FEditorViewportClient;
class SEditorViewport;
class UDataflowContextObject;
class UDataflowStrokeFieldTool;
struct FDataflowStrokeViewNode;

namespace UE::Dataflow
{
	class FContext;
}

namespace UE::Doodle
{
	class SEditorOverlay;
	struct FDoodleScene;
}

/**
* The two states the tool can be in.
*
* They are exclusive because the drawing canvas takes the viewport's mouse input: while it is live
* the artist cannot orbit, so the camera has to be settled before drawing starts.
*/
UENUM()
enum class EDataflowStrokeToolMode : uint8
{
	/** The camera is free. Orbit to the angle you want to draw from. */
	Framing,

	/** The camera is locked to the drawing and the overlay is up. */
	Drawing,
};

UCLASS()
class UDataflowStrokeFieldToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/**
	* Framing leaves the camera free but gives you nothing to draw on. 
	* Drawing locks the camera and enables the overlay.
	* Going back to Framing discards the drawing, because its points only mean anything against the camera they were made from.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke View")
	EDataflowStrokeToolMode Mode = EDataflowStrokeToolMode::Framing;

	TWeakObjectPtr<UDataflowStrokeFieldTool> ToolWeak;
};

UCLASS()
class UDataflowStrokeFieldToolBuilder : public UInteractiveToolBuilder, public IDataflowEditorToolBuilder
{
	GENERATED_BODY()

protected:
	//~ Begin IDataflowEditorToolBuilder
	virtual void GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject,
		TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const override;

	/** Strokes are drawn over the shaded surface, so wireframe would only get in the way. */
	virtual bool CanSetConstructionViewWireframeActive() const override { return false; }
	//~ End IDataflowEditorToolBuilder

	//~ Begin UInteractiveToolBuilder
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~ End UInteractiveToolBuilder
};

/**
* Draws one stroke view over the Dataflow construction viewport.
*
* Hosts Doodle's editor overlay on the viewport and, on accept, converts whatever was drawn into
* the selected node's view.
*/
UCLASS()
class UDataflowStrokeFieldTool : public UInteractiveTool
{
	GENERATED_BODY()

public:
	void Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld);

	/** Move to the given mode, doing nothing if already there. */
	void SetMode(EDataflowStrokeToolMode InMode);

private:
	//~ Begin UInteractiveTool
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	//~ End UInteractiveTool

	/** Resolves the construction viewport, builds the doodle context and adds the overlay to it. */
	bool OpenOverlay();
	void CloseOverlay();

	/**
	* Hand the viewport's input to the drawing canvas, or give it back to the camera.
	*
	* The canvas and Doodle's toolbox are siblings inside the overlay, which exposes no way to suspend one without the other, 
	* so Framing stands the whole thing down: it stays on screen, greyed, and lets every click through to the camera.
	*/
	void SetOverlayInteractive(bool bInInteractive);

	/** Throw away whatever has been drawn. The overlay outlives the mode, so its scene is not cleared for us. */
	void ClearScratchScene();

	/** The Frame/Draw switch itself. */
	TSharedRef<SWidget> MakeModeSwitch();

	/**
	* Show the switch directly above Doodle's toolbox, for the life of the tool.
	* It cannot go inside the toolbox: Framing disables that subtree, which would take the switch down with it and leave no way back to Drawing.
	*/
	void OpenModeSwitch();
	void CloseModeSwitch();

	/** Whether the artist has touched the drawing since it was put in front of them. */
	bool HasPendingChanges() const;

	/** Ask before leaving Drawing when that would throw the drawing away. Returns false to stay put. */
	bool ConfirmDiscardDrawing() const;

	/** The drawing the overlay's default mode is accumulating, or null if the overlay is not up. */
	const UE::Doodle::FDoodleScene* GetScratchScene() const;

	/** Put the node's existing strokes back into the overlay so the artist can refine them. */
	void RestoreStrokesToScene();

	/**
	* Move the drawing so it keeps sitting over the geometry after the viewport changes shape.
	* The overlay stretches with the viewport while the projection does not, so without this the strokes already down and the ones drawn after a resize would mean different things.
	*/
	void RebaseStrokesToViewport(const UE::Dataflow::StrokeField::FCanvasToFieldTransform& InCanvasToField);

	/** Move the viewport back to the camera the pending view was drawn from. */
	void RestoreCamera();

	FEditorViewportClient* GetEditorViewportClient() const;

	/** Whether the viewport still sits where the pending view's strokes were drawn from. */
	bool IsViewportOnStoredCamera() const;

	void EnterDrawing();
	void EnterFraming();

	/** Record what the drawing looked like on entry, so Accept can tell whether it has changed. */
	void CaptureBaselineChangeId();

	EDataflowStrokeToolMode Mode = EDataflowStrokeToolMode::Framing;

	/** Change id of the scratch scene as the artist found it. */
	FGuid BaselineChangeId;

	/** Canvas mapping the drawing in the overlay is currently placed under. Stale once the viewport is resized. */
	UE::Dataflow::StrokeField::FCanvasToFieldTransform CanvasLayout;
	bool bHasCanvasLayout = false;

	/**
	* Set when drawing is entered on a restored view. The check needs a camera from the viewport,
	* which is not available until the first render, so it cannot run at the point of entry.
	*/
	bool bNeedsCameraCheck = false;

	/**
	* Set when drawing is entered on a restored view, and cleared once the strokes are back.
	* Placing them needs the projection the viewport settles on, which moving the camera does not
	* produce until the next frame, so the restore cannot run at the point of entry either.
	*/
	bool bNeedsStrokeRestore = false;

	/** Freezes the camera of the most recent render into the pending view. */
	void CaptureCamera();

	/** Factor taking a point out of Doodle's view box space and into normalized viewport space. */
	UE::Dataflow::StrokeField::FCanvasToFieldTransform GetCanvasToField() const;

	FDataflowStrokeViewNode* GetNode() const;

	/** Needed to reach the node's snapshots, which are stored per bound asset rather than on the node. */
	UE::Dataflow::FContext* GetDataflowContext() const;

	TWeakObjectPtr<UDataflowContextObject> ContextObjectWeak;

	/** Scope the drawings are kept under. Comes from the tool builder state, not the context object. */
	TWeakObjectPtr<UWorld> WorldWeak;

	UPROPERTY()
	TObjectPtr<UDataflowStrokeFieldToolProperties> Properties;

	TSharedPtr<UE::Doodle::SEditorOverlay> Overlay;

	/**
	* Insets the overlay from the bottom of the viewport so Doodle's toolbox clears the tool's own accept/cancel bar.
	* It shrinks the drawing canvas too, which the converted points are rescaled for.
	*/
	TSharedPtr<SWidget> OverlayContainer;

	/** Mode switch, kept out of the overlay so Framing cannot disable the way back to Drawing. */
	TSharedPtr<SWidget> ModeSwitch;

	TSharedPtr<FDataflowStrokeFieldDoodleContext> DoodleContext;
	TWeakPtr<SEditorViewport> ViewportWeak;

	/** Camera of the last render. Only meaningful between a render and the next tick. */
	FMatrix LatestViewProjection = FMatrix::Identity;
	FVector LatestViewOrigin = FVector::ZeroVector;
	FVector LatestViewDirection = FVector::ForwardVector;
	bool bHasLatestCamera = false;

	/**
	* The view being authored. Holds the frozen camera from the moment the first stroke lands; 
	* the strokes themselves are only read out of the doodle scene on accept.
	*/
	FDataflowStrokeView PendingView;
	bool bCameraCaptured = false;
};
