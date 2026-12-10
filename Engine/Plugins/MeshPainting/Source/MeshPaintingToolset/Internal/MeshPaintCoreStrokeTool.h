// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Ray.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "MeshPaintDabPlacement.h"
#include "MeshPaintStrokeToolBase.h"
#include "MeshPaintToolTypes.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshPaintCoreStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class IMeshPaintComponentAdapter;
class UMeshComponent;
enum class EToolShutdownType : uint8;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
}

namespace UE::MeshPaintingToolset
{
	class FMeshPaintSelection;
}

/**
 * Base of the paint tools that paint through the paint core, which differ in what they paint and in their settings.
 * A drag is one stroke: dabs are spaced by distance along the surface, the stroke is shown while it is painted
 * and it is committed as one undo step when the drag ends.
 * The tool holds no settings of its own. A derived tool says what a stroke paints (MakeStroke), with which brush
 * (MakeBrush), and which components of the selection it takes (IsMeshAdapterSupported).
 */
UCLASS(MinimalAPI, Abstract)
class UMeshPaintCoreStrokeToolBase : public UMeshPaintStrokeToolBase, public IMeshPaintSelectionInterface
{
	GENERATED_BODY()

public:
	// Begin UMeshPaintStrokeToolBase Interface.
	virtual bool CanSwapColors() const override { return true; }
	UE_API virtual void SwapColors() override;
	virtual bool CanFill() const override { return true; }
	virtual void Fill() override { FillSelection(); }
	// End UMeshPaintStrokeToolBase Interface.

	/** Fills what the tool paints on the selection with the paint color at the brush strength, as one undo step. Does nothing during a drag. */
	UE_API void FillSelection();

	/** Called after a stroke or a fill was committed. */
	FSimpleMulticastDelegate& OnStrokeCommitted() { return StrokeCommittedDelegate; }

protected:
	/**
	 * Starts the stroke of a drag or a fill on the tool's kind of target. Null when there is nothing to paint.
	 * An override may cancel the running stroke and release a preview, so callers must not hold a stroke across the call.
	 */
	virtual TPimplPtr<FMeshPaintStroke> MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription) PURE_VIRTUAL(UMeshPaintCoreStrokeToolBase::MakeStroke, return TPimplPtr<FMeshPaintStroke>(););

	/** The brush of the tool's settings. Read when a stroke starts, and again for every batch of dabs. */
	virtual FMeshPaintBrush MakeBrush() const PURE_VIRTUAL(UMeshPaintCoreStrokeToolBase::MakeBrush, return FMeshPaintBrush(););

	/** Distance between two dabs of a stroke, as a fraction of the brush radius. */
	UE_API virtual float GetDabSpacingFraction() const;

	/** Whether the dabs turn to follow the direction of the stroke. */
	UE_API virtual bool ShouldFollowPath() const;

	/** Whether paint keeps building up while the brush is held still. */
	UE_API virtual bool IsAirbrushEnabled() const;

	/** What a stroke or fill does once its paint is written, inside its undo step. Null for nothing. It may run after the tool shut down, so it must not capture the tool. */
	UE_API virtual FMeshPaintCommitAction MakeCommitAction() const;

	/** The LOD the tool paints, which the selection is cached at, the cursor is traced against, and a stroke is made for. */
	UE_API virtual int32 GetPaintLODIndex() const;

	/** Whether a paintable component of the selection is a target of the tool. */
	UE_API virtual bool IsTargetComponent(UMeshComponent* InComponent, TSharedPtr<IMeshPaintComponentAdapter> const& InAdapter) const;

	/** Called on every tick before the targets are looked at. Returns true when the selection has to be cached again. */
	UE_API virtual bool TickTargets();

	/** Called before the targets are rebuilt from the selection, and before any paint geometry is built for them. */
	UE_API virtual void OnTargetsRecaching(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection);

	/** Called after the targets were rebuilt from the selection. */
	UE_API virtual void OnTargetsRecached();

	/** Called before a stroke or a fill is made, for what the session needs set by then. */
	UE_API virtual void OnStrokeStarting();

	/** Called after dabs were applied, with the surface hits they were placed from. */
	UE_API virtual void OnDabsApplied(TConstArrayView<FMeshPaintTraceHit> InHits);

	/** Called at shutdown once the session is gone, for what its paint geometry was built from. */
	UE_API virtual void OnSessionReleased();

	/** Shown when the tool starts. */
	UE_API virtual FText GetStartMessage() const;

	/** The names of the undo steps of a stroke and of a fill. */
	UE_API virtual FText GetStrokeDescription() const;
	UE_API virtual FText GetFillDescription() const;

	UE_API TArray<UMeshComponent*> GetTargetComponents() const;
	/** Drops the paint of the running stroke, if there is one. */
	UE_API void CancelStroke();

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void OnTick(float DeltaTime) override;
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	// End UInteractiveTool Interface.

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	UE_API virtual void OnBeginDrag(const FRay& Ray) override;
	UE_API virtual void OnUpdateDrag(const FRay& Ray) override;
	UE_API virtual void OnEndDrag(const FRay& Ray) override;
	UE_API virtual void OnCancelDrag() override;
	UE_API virtual void OnUpdateModifierState(int ModifierID, bool bIsOn) override;
	UE_API virtual bool HitTest(const FRay& Ray, FHitResult& OutHit) override;
	UE_API virtual double EstimateMaximumTargetDimension() override;
	// End UMeshPaintStrokeToolBase Interface.

	// Begin IMeshPaintSelectionInterface Interface.
	virtual bool AllowsMultiselect() const override { return true; }
	// End IMeshPaintSelectionInterface Interface.

	/** The mesh paint mode's selection, or OwnSelection when the tool runs without the mode. Set from Setup to Shutdown. */
	UE::MeshPaintingToolset::FMeshPaintSelection* Selection = nullptr;

	/** The selection's session: paint adapters and preview state shared by the strokes, the hover trace and the selection. Set from Setup to Shutdown, reset in Shutdown. */
	UE::MeshPaintingCore::FMeshPaintSession* Session = nullptr;

	/** The stroke of the current drag. */
	TPimplPtr<FMeshPaintStroke> Stroke;

	/** Components of the selection that can be painted by the tool. */
	TArray<TWeakObjectPtr<UMeshComponent>> TargetComponents;

private:
	/** Rebuilds the list of paint targets from the selection and drops the paint geometry built for the old one. */
	void RecacheTargets(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection);

	/** The selection of a tool that runs without the mesh paint mode. */
	TPimplPtr<UE::MeshPaintingToolset::FMeshPaintSelection> OwnSelection;

	double GetDabSpacing() const;
	/** Reads the view up from the current view state, so it follows the camera during a drag. */
	UE::MeshPaintingToolset::FMeshPaintDabOrientation GetDabOrientation() const;

	/** Traces the rays against the paint targets. Returns one hit per ray. */
	TArray<FMeshPaintTraceHit> TraceRays(TConstArrayView<FRay> InRays);

	/** Turns the cursor move since the last call into dabs of the running stroke. At the end of the stroke the dab still waiting for a direction is applied too. */
	void ApplyPendingInput(const bool bInEndOfStroke = false, const double InDeltaSeconds = 0.0);
	/** A dab at the cursor's surface hit, for the airbrush. Unset while the cursor is off the surface. */
	TOptional<FMeshPaintDab> MakeCursorDab(UE::MeshPaintingToolset::FMeshPaintDabOrientation const& InOrientation) const;
	void EndStroke();

	FSimpleMulticastDelegate StrokeCommittedDelegate;

	UE::MeshPaintingToolset::FMeshPaintStrokeTracer Tracer;
	UE::MeshPaintingToolset::FMeshPaintDabPlacer DabPlacer;
	UE::MeshPaintingToolset::FMeshPaintAirbrush Airbrush;
	/** The latest surface hit of the cursor during a drag, unset after a miss. */
	TOptional<FMeshPaintTraceHit> CursorHit;
	/** Tangent of the last dab applied in the drag, for airbrush dabs that follow the path. */
	TOptional<FVector> LastDabTangent;

	/** Cursor rays of the drag since the last tick, in order. Using all of them keeps the stroke on the path of the cursor at any frame rate. */
	TArray<FRay> PendingRays;
	/** A drag is running, even after Escape dropped its stroke. Escape is captured while this is set. */
	bool bInDrag = false;
	/** Shift was held when the drag started. */
	bool bStrokeErases = false;
	/** The cursor is over a paint target. */
	bool bBrushOnSurface = false;
};

#undef UE_API
