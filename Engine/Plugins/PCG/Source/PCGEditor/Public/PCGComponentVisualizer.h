// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/DataOverride/PCGDataOverride.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Graph/PCGStackContext.h"

#include "ComponentVisualizer.h"
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "HitProxies.h"
#include "InputCoreTypes.h"
#include "BaseGizmos/CombinedTransformGizmo.h"
#include "Templates/SharedPointer.h"

class FUICommandList;

struct HPCGComponentVisualizerHitProxy : public HComponentVisProxy
{
	DECLARE_HIT_PROXY(PCGEDITOR_API);

	HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, int InDataIndex, int InPointIndex);

	FPCGStack PinStack;
	int DataIndex;
	int PointIndex;
};

struct HPCGManualEditHitProxy : public HComponentVisProxy
{
	DECLARE_HIT_PROXY(PCGEDITOR_API);

	HPCGManualEditHitProxy(const UActorComponent* InComponent);
};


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
	void SetSelectedTransform(const FTransform& Transform);
	void RemoveAllDeltas();
	void RemoveSelectedDeltas();
	bool HasSelection() const;
	void ResetGizmo();

	PCGEDITOR_API void EndCurrentElementManualEditing();

	/** Registered Menu commands*/
	TSharedPtr<FUICommandList> ComponentVisualizerActions;

	bool bManualEditMode = false;

	TWeakObjectPtr<UPCGComponent> LastPCGComponent;

	struct FEditState
	{
		TWeakObjectPtr<UPCGComponent> PCGComponent;
		FPCGStack Stack;
		FPCGSourceDataStorageKey StorageKey;
		FPCGDeltaKey DeltaKey;
		bool bWasInDelta;
		FTransform Transform;

		bool bModified = false;
	};

	TOptional<FEditState> EditTarget = {};

	UCombinedTransformGizmo* Gizmo = nullptr;
};
