// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGManualEditController.h"

#include "ComponentVisualizer.h"
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "HitProxies.h"
#include "InputCoreTypes.h"
#include "BaseGizmos/CombinedTransformGizmo.h"
#include "Templates/SharedPointer.h"

class FUICommandList;
class UInteractiveGizmoManager;
class UPCGComponentBase;

struct HPCGComponentVisualizerHitProxy : public HComponentVisProxy
{
	DECLARE_HIT_PROXY(PCGEDITOR_API);

	/** Regular point constructor. */
	HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, int32 InDataIndex, int32 InPointIndex);

	/** Inserted element constructor. */
	HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, const FPCGDeltaKey& InInsertedDeltaKey, int32 InInsertedElementIndex);

	FPCGStack PinStack;
	int32 DataIndex = INDEX_NONE;
	int32 PointIndex = INDEX_NONE;

	// Inserted element fields
	bool bIsInsertedElement = false;
	int32 InsertedElementIndex = INDEX_NONE;
	FPCGDeltaKey InsertedDeltaKey;
};

/** Manual Edit front end for PCG actor components. The edit logic lives in FPCGManualEditController. */
class FPCGComponentVisualizer : public FComponentVisualizer
{
public:
	PCGEDITOR_API FPCGComponentVisualizer();
	PCGEDITOR_API virtual ~FPCGComponentVisualizer() override;

	//~ Begin FComponentVisualizer Interface
	PCGEDITOR_API virtual void OnRegister() override;
	PCGEDITOR_API virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
	PCGEDITOR_API virtual void DrawVisualizationHUD(const UActorComponent* Component, const FViewport* Viewport, const FSceneView* View, FCanvas* Canvas) override;
	PCGEDITOR_API virtual bool VisProxyHandleClick(FEditorViewportClient* InViewportClient, HComponentVisProxy* VisProxy, const FViewportClick& Click) override;
	PCGEDITOR_API virtual void EndEditing() override;
	PCGEDITOR_API virtual bool GetWidgetLocation(const FEditorViewportClient* ViewportClient, FVector& OutLocation) const override;
	PCGEDITOR_API virtual bool GetCustomInputCoordinateSystem(const FEditorViewportClient* ViewportClient, FMatrix& OutMatrix) const override;
	PCGEDITOR_API virtual bool HandleInputDelta(FEditorViewportClient* ViewportClient, FViewport* Viewport, FVector& DeltaTranslate, FRotator& DeltaRotate, FVector& DeltaScale) override;
	PCGEDITOR_API virtual bool HandleInputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event) override;
	PCGEDITOR_API virtual TSharedPtr<SWidget> GenerateContextMenu() const override;
	//~ End FComponentVisualizer Interface

protected:
	/** Returns true if the controller's selection belongs to an actor component, which this front end moves with its own gizmo. */
	bool HasActorSelection() const;

	/** Rebuilds the gizmo for the controller's new selection. */
	void OnControllerSelectionChanged();

	/** Hides and destroys the active TRS gizmo. */
	void ResetGizmo();

	/** Creates a TRS gizmo at the given transform with drag and release callbacks that forward to the controller. */
	void SetupGizmo(UInteractiveGizmoManager* GizmoManager, const FTransform& InitialTransform);

	/** Registered Menu commands */
	TSharedPtr<FUICommandList> ComponentVisualizerActions;

	TWeakObjectPtr<UCombinedTransformGizmo> Gizmo;

	/** Gizmo manager of the viewport that took the last click, so the gizmo appears where the user is working. */
	TWeakObjectPtr<UInteractiveGizmoManager> ActiveGizmoManager;

	/** True if PCG registered the shared transform gizmo context object. */
	bool bRegisteredGizmoContextObject = false;

	/** Last component that drew editable elements, so EndEditing ends only its own source. */
	TWeakObjectPtr<UPCGComponentBase> LastPCGComponent;

	/** Reused every frame to avoid reallocating the draw list. */
	TArray<FPCGManualEditDrawBatch> DrawBatches;
};
