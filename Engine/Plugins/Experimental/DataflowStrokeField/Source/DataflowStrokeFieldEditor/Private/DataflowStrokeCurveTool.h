// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "Containers/Map.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveMirror.h"
#include "Dataflow/StrokeField/DataflowStrokeCurves.h"
#include "DataflowStrokeFieldConversion.h"
#include "DataflowEditorTools/DataflowEditorToolBuilder.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

#include "DataflowStrokeCurveTool.generated.h"

class FDataflowStrokeFieldDoodleContext;
class FEditorViewportClient;
class SEditorViewport;
class UDataflowContextObject;
class UDataflowStrokeCurveTool;
class UPreviewMesh;
struct FDataflowStrokeCurvesNode;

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
* They are exclusive because the drawing canvas takes the viewport's mouse input: while it is live the
* artist cannot orbit, so the camera has to be settled before drawing starts.
*
* Unlike the view based tool, leaving Drawing keeps the work: the strokes are put onto the surface as
* they are committed, so they no longer depend on the camera that made them.
*/
UENUM()
enum class EDataflowStrokeCurveToolMode : uint8
{
	/** The camera is free. Orbit to the angle you want to draw from. */
	Framing,

	/** The camera is locked and the overlay is up. */
	Drawing,
};

UCLASS()
class UDataflowStrokeCurveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/**
	* Framing leaves the camera free but gives you nothing to draw on.
	* Drawing locks the camera and enables the overlay.
	* Switching between them keeps what you have drawn, so you can work round a model one angle at a time.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke Curves")
	EDataflowStrokeCurveToolMode Mode = EDataflowStrokeCurveToolMode::Framing;

	/**
	* Angle whose curves are open for editing.
	*
	* Picking one puts the viewport back where it was drawn and brings its curves onto the canvas, so
	* they can be erased and redrawn. Every other angle stays on the surface as reference.
	*/
	UPROPERTY(EditAnywhere, Category = "Angles", meta = (GetOptions = "GetAngleOptions"))
	FString Angle;

	/** How many curves the drawing holds, and how many angles they were drawn from. */
	UPROPERTY(VisibleAnywhere, Category = "Angles", meta = (NoResetToDefault))
	FString Summary;

	/** One entry per camera, in the order they were drawn. Rebuilt whenever the drawing changes. */
	UPROPERTY(Transient)
	TArray<FString> AngleOptions;

	UFUNCTION()
	TArray<FString> GetAngleOptions() const
	{
		return AngleOptions;
	}

	/** Throw away the selected angle and every curve drawn from it. */
	UFUNCTION(CallInEditor, Category = "Angles")
	void DeleteAngle();

	TWeakObjectPtr<UDataflowStrokeCurveTool> ToolWeak;
};

/**
* How new strokes are cast onto the surface, and how the curves are shown while drawing
* Kept on the tool rather than the node because nothing reads them once a stroke has landed,
* so they are saved between tool sessions instead of per asset
*/
UCLASS()
class UDataflowStrokeCurveCastProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/**
	* Applied to each stroke as it is drawn, so changing them only affects the strokes that come after.
	* Every curve keeps the values it was drawn with, including when its angle is reopened.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke Casting", meta = (ShowOnlyInnerProperties))
	FDataflowStrokeCastSettings CastSettings;

	/**
	* How far above the surface curves are displayed in the viewport, in centimetres.
	* Only keeps a curve clear of the geometry it sits on, the stored points stay on the surface.
	*/
	UPROPERTY(EditAnywhere, Category = "Display", meta = (ClampMin = "0.0", UIMax = "5.0", Units = "cm"))
	float ShellOffset = 0.25f;
};

/**
* Mirroring of the strokes as they are drawn
* Only applies to the strokes drawn while it is on and is not stored with the curves,
* the mirrored copies become curves of their own once committed
*/
UCLASS()
class UDataflowStrokeCurveMirrorProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/**
	* Add a mirrored copy of every stroke drawn from now on to the mirrored angle of the one being drawn from
	* The mirrored angle is created the first time and reused after that, its curves can then be edited on their own
	*/
	UPROPERTY(EditAnywhere, Transient, Category = "Mirror")
	bool bMirrorStrokes = false;

	/** Axis the mirror plane is perpendicular to */
	UPROPERTY(EditAnywhere, Transient, Category = "Mirror", meta = (InvalidEnumValues = "None"))
	TEnumAsByte<EAxis::Type> MirrorAxis = EAxis::X;

	/** Position of the mirror plane along the axis, in centimetres */
	UPROPERTY(EditAnywhere, Transient, Category = "Mirror", meta = (Units = "cm"))
	float MirrorOffset = 0.0f;

	/** Show the mirror plane in the viewport while mirroring is on */
	UPROPERTY(EditAnywhere, Transient, Category = "Mirror", meta = (EditCondition = "bMirrorStrokes"))
	bool bShowMirrorPlane = true;

	UE::Dataflow::StrokeCurves::FMirrorPlane GetMirrorPlane() const
	{
		UE::Dataflow::StrokeCurves::FMirrorPlane Plane;
		Plane.Axis = MirrorAxis;
		Plane.Offset = MirrorOffset;
		return Plane;
	}
};

UCLASS()
class UDataflowStrokeCurveToolBuilder : public UInteractiveToolBuilder, public IDataflowEditorToolBuilder
{
	GENERATED_BODY()

protected:
	//~ Begin IDataflowEditorToolBuilder
	virtual void GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject,
		TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const override;

	/** Curves are drawn over the shaded surface, so wireframe would only get in the way. */
	virtual bool CanSetConstructionViewWireframeActive() const override { return false; }
	//~ End IDataflowEditorToolBuilder

	//~ Begin UInteractiveToolBuilder
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~ End UInteractiveToolBuilder
};

/**
* Draws curves onto a surface over the Dataflow construction viewport.
*
* Hosts Doodle's editor overlay the same way the view based tool does, but each stroke is cast onto the
* Surface input as it is committed, so what the node stores is a set of world space curves rather than
* points in one camera. That is what lets the artist reframe without losing the drawing, and see the
* angles already drawn while working on the next one.
*/
UCLASS()
class UDataflowStrokeCurveTool : public UInteractiveTool, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	void Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld);

	//~ Begin IClickBehaviorTarget
	/** Only answers while framing, and only over a curve, so an empty click still reaches the camera. */
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;
	//~ End IClickBehaviorTarget

	/** Move to the given mode, doing nothing if already there. */
	void SetMode(EDataflowStrokeCurveToolMode InMode);

	/**
	* Reopen an angle already drawn: put the viewport back on it and bring its curves onto the canvas.
	* Whatever is on the canvas now is committed first, so switching never costs work.
	*/
	void ActivateCamera(int32 InCameraIndex);

	/** Drop the open angle and every curve drawn from it. */
	void DeleteActiveCamera();

	/** Remove a camera and its curves, and shift the curve camera indices that pointed past it */
	void RemoveCamera(int32 InCameraIndex);

private:
	//~ Begin UInteractiveTool
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void OnTick(float DeltaTime) override;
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
	* The canvas and Doodle's toolbox are siblings inside the overlay, which exposes no way to suspend
	* one without the other, so Framing stands the whole thing down: it stays on screen, greyed, and
	* lets every click through to the camera.
	*/
	void SetOverlayInteractive(bool bInInteractive);

	/** Empty the canvas. The overlay outlives the mode, so its scene is not cleared for us. */
	void ClearScratchScene();

	/** Give every stroke drawn since the last call the cast settings currently in the panel */
	void AssignCastSettingsToNewStrokes();

	/** The Frame/Draw switch itself. */
	TSharedRef<SWidget> MakeModeSwitch();

	/**
	* Show the switch directly above Doodle's toolbox, for the life of the tool.
	* It cannot go inside the toolbox: Framing disables that subtree, which would take the switch down
	* with it and leave no way back to Drawing.
	*/
	void OpenModeSwitch();
	void CloseModeSwitch();

	/** Whether the artist has drawn anything since the canvas was last emptied. */
	bool HasPendingChanges() const;

	/** The drawing the overlay's default mode is accumulating, or null if the overlay is not up. */
	const UE::Doodle::FDoodleScene* GetScratchScene() const;

	/**
	* Cast whatever is on the canvas onto the surface and add it to Curves, then empty the canvas.
	*
	* Called on leaving Drawing and on accept, so a stroke stops depending on its camera as soon as the
	* artist stops working at that angle. Returns false when nothing was committed, which is what tells
	* the caller the camera it opened can be dropped again.
	*/
	bool CommitCanvasToCurves();

	/** Build the AABB tree for the node's Surface input. False when nothing is connected. */
	bool BuildSurfaceTree();

	/** Draw the committed curves in the viewport, lifted off the surface by the node's shell offset. */
	void RenderCurves(IToolsContextRenderAPI* RenderAPI) const;

	/** Same plane widget as the vertex attribute paint tool, sized on the surface bounds */
	void CreateMirrorPlaneMesh();
	void UpdateMirrorPlaneMesh();

	/**
	* The angle a stroke drawn from the given one is mirrored into, created if there is none yet
	* Found by matching the mirrored camera against the existing ones, so a mirrored angle mirrored again gives back its source
	*/
	int32 FindOrAddMirrorCamera(int32 InSourceCameraIndex, const UE::Dataflow::StrokeCurves::FMirrorPlane& InPlane);

	/** Snap the mirrored copies of the committed strokes onto the surface and add them to the drawing */
	void AddMirroredCurves(FDataflowStrokeCurves&& InMirroredCurves);

	/**
	* Take the open angle's curves off the surface and put them back on the canvas as 2D strokes.
	*
	* Casting is frontmost hit, so a curve drawn from this camera projects back and re-casts onto the
	* same surface: nothing it covers can be hidden from the camera that drew it.
	*/
	bool RestoreCameraCurvesToScene();

	/**
	* Whether the viewport is yet drawing through the given angle's projection.
	* Tested by reprojecting a point rather than by comparing the camera, so a change of viewport
	* shape does not read as a different angle and an orthographic one is not permanently rejected.
	*/
	bool IsViewportOnStoredProjection(int32 InCameraIndex) const;

	/**
	* The angle owning the nearest curve under a world ray, if one is close enough to count as picked.
	* OutRayDistance is how far along the ray it sits, so the frontmost curve wins where several
	* overlap on screen.
	*/
	bool FindCameraUnderRay(const FRay& InRay, int32& OutCameraIndex, double& OutRayDistance) const;

	void RefreshSummary();

	/** Put the viewport back on the given camera. */
	void RestoreCamera(int32 InCameraIndex);


	FEditorViewportClient* GetEditorViewportClient() const;

	void EnterDrawing();
	void EnterFraming();

	/** Record what the canvas looked like on entry, so a commit can tell whether anything was added. */
	void CaptureBaselineChangeId();

	/** Freezes the camera of the most recent render, and returns the index it was added at. */
	int32 CaptureCamera();

	/** Factor taking a point out of Doodle's view box space and into normalized viewport space. */
	UE::Dataflow::StrokeField::FCanvasToFieldTransform GetCanvasToField() const;

	FDataflowStrokeCurvesNode* GetNode() const;

	/** Needed to reach the node's snapshots, which are stored per bound asset rather than on the node. */
	UE::Dataflow::FContext* GetDataflowContext() const;

	EDataflowStrokeCurveToolMode Mode = EDataflowStrokeCurveToolMode::Framing;

	/** Change id of the scratch scene as the artist found it. */
	FGuid BaselineChangeId;

	/**
	* Cast settings of each stroke on the canvas, by Doodle primitive id
	* Filled as the strokes are drawn or reopened, so the panel can change between two strokes of the same angle
	*/
	TMap<FGuid, FDataflowStrokeCastSettings> CanvasCastSettings;

	/** Change id of the scratch scene when its strokes were last given their cast settings */
	FGuid CastSettingsChangeId;

	/** Everything drawn so far, across every angle. Written back to the node on accept. */
	FDataflowStrokeCurves Curves;

	/** Camera the current Drawing session is working at, or INDEX_NONE while framing. */
	int32 ActiveCameraIndex = INDEX_NONE;

	/**
	* Set when an existing angle is reopened, and cleared once its curves are back on the canvas.
	* Placing them needs the projection the viewport settles on, which moving the camera does not
	* produce until the next frame, so the restore cannot run at the point of activation.
	*/
	bool bNeedsCurveRestore = false;

	/**
	* Frames spent waiting for the viewport to settle on a reopened angle.
	*
	* The camera is moved by request and does not arrive until a later frame, so restoring against the
	* projection of whichever frame comes next places the strokes under the old camera. Counted so a
	* viewport that never gets there gives up rather than leaving the angle permanently uneditable.
	*/
	int32 CurveRestoreFrames = 0;

	/**
	* Curves currently sitting on the canvas rather than in Curves, because their angle is open.
	*
	* Only there so the count shown to the artist stays the size of their drawing. Without it,
	* reopening an angle reads as having just deleted everything drawn from it.
	*/
	int32 ReopenedCurveCount = 0;

	/** Set once anything has been committed, so cancelling an untouched tool does not write a snapshot. */
	bool bHasCommittedAnything = false;

	TWeakObjectPtr<UDataflowContextObject> ContextObjectWeak;

	/** Scope the drawings are kept under. Comes from the tool builder state, not the context object. */
	TWeakObjectPtr<UWorld> WorldWeak;

	UPROPERTY()
	TObjectPtr<UDataflowStrokeCurveToolProperties> Properties;

	/** Separate from Properties so that only these are saved and restored, not the mode or the open angle */
	UPROPERTY()
	TObjectPtr<UDataflowStrokeCurveCastProperties> CastProperties;

	UPROPERTY()
	TObjectPtr<UDataflowStrokeCurveMirrorProperties> MirrorProperties;

	UPROPERTY()
	TObjectPtr<UPreviewMesh> MirrorPlaneMesh;

	/**
	* Mirror plane of each stroke on the canvas drawn while mirroring was on, by Doodle primitive id
	* Taken when the stroke is drawn, so turning mirroring on or off only affects the strokes that come after
	*/
	TMap<FGuid, UE::Dataflow::StrokeCurves::FMirrorPlane> CanvasMirrorPlanes;

	TSharedPtr<UE::Doodle::SEditorOverlay> Overlay;

	/**
	* Insets the overlay from the bottom of the viewport so Doodle's toolbox clears the tool's own
	* accept/cancel bar. It shrinks the drawing canvas too, which the converted points are rescaled for.
	*/
	TSharedPtr<SWidget> OverlayContainer;

	/** Mode switch, kept out of the overlay so Framing cannot disable the way back to Drawing. */
	TSharedPtr<SWidget> ModeSwitch;

	TSharedPtr<FDataflowStrokeFieldDoodleContext> DoodleContext;
	TWeakPtr<SEditorViewport> ViewportWeak;

	/**
	* Copied rather than referenced: UDataflowMesh owns its mesh by TUniquePtr, and the graph can be
	* re-evaluated out from under the tool while the artist is still drawing against it.
	*/
	TSharedPtr<const UE::Geometry::FDynamicMesh3> Surface;
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> SurfaceTree;

	/** Camera of the last render. Only meaningful between a render and the next tick. */
	FMatrix LatestViewProjection = FMatrix::Identity;
	FVector LatestViewOrigin = FVector::ZeroVector;
	FVector LatestViewDirection = FVector::ForwardVector;
	bool bHasLatestCamera = false;
};
