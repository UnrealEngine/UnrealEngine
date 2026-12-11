// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentVisualizer.h"

#include "PCGComponentBase.h"
#include "PCGManualEditController.h"

#include "EditorModeManager.h"
#include "EditorModes.h"
#include "EditorViewportClient.h"
#include "PrimitiveDrawInterface.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ScopeExit.h"
#include "Styling/AppStyle.h"
#include "Tools/EdModeInteractiveToolsContext.h"

IMPLEMENT_HIT_PROXY(HPCGComponentVisualizerHitProxy, HComponentVisProxy);

#define LOCTEXT_NAMESPACE "PCGComponentVisualizer"

HPCGComponentVisualizerHitProxy::HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, const int32 InDataIndex, const int32 InPointIndex)
	: HComponentVisProxy(InComponent)
	, PinStack(InPinStack)
	, DataIndex(InDataIndex)
	, PointIndex(InPointIndex)
{}

HPCGComponentVisualizerHitProxy::HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, const FPCGDeltaKey& InInsertedDeltaKey, const int32 InInsertedElementIndex)
	: HComponentVisProxy(InComponent)
	, PinStack(InPinStack)
	, bIsInsertedElement(true)
	, InsertedElementIndex(InInsertedElementIndex)
	, InsertedDeltaKey(InInsertedDeltaKey)
{}

/** Define commands for the PCG component visualizer */
class FPCGComponentVisualizerCommands : public TCommands<FPCGComponentVisualizerCommands>
{
public:
	FPCGComponentVisualizerCommands() : TCommands<FPCGComponentVisualizerCommands>
		(
			"PCGComponentVisualizer",                                      // Context name for fast lookup
			LOCTEXT("PCGComponentVisualizer", "PCG Component Visualizer"), // Localized context name for displaying
			NAME_None,                                                     // Parent
			FAppStyle::GetAppStyleSetName()
			)
	{}

	virtual void RegisterCommands() override
	{
		UI_COMMAND(RemoveAllOverrides, "Remove All Overrides", "Removes all data overrides from the active collection.", EUserInterfaceActionType::Button, FInputChord());
		UI_COMMAND(RemoveSelectedOverride, "Remove Selected Override", "Removes the currently selected data override.", EUserInterfaceActionType::Button, FInputChord());
	}

	TSharedPtr<FUICommandInfo> RemoveAllOverrides;
	TSharedPtr<FUICommandInfo> RemoveSelectedOverride;
};

FPCGComponentVisualizer::FPCGComponentVisualizer()
{
	FPCGComponentVisualizerCommands::Register();

	ComponentVisualizerActions = MakeShareable(new FUICommandList);
}

FPCGComponentVisualizer::~FPCGComponentVisualizer()
{
	ResetGizmo();
}

void FPCGComponentVisualizer::OnRegister()
{
	FComponentVisualizer::OnRegister();

	const FPCGComponentVisualizerCommands& Commands = FPCGComponentVisualizerCommands::Get();

	ComponentVisualizerActions->MapAction(
		Commands.RemoveAllOverrides,
		FExecuteAction::CreateLambda([]()
		{
			if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
			{
				Controller->RemoveAllDeltas();
			}
		}));
	ComponentVisualizerActions->MapAction(
		Commands.RemoveSelectedOverride,
		FExecuteAction::CreateLambda([]()
		{
			if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
			{
				Controller->RemoveSelectedDeltas();
			}
		}),
		FCanExecuteAction::CreateSP(this, &FPCGComponentVisualizer::HasActorSelection));

	if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
	{
		Controller->OnSelectionChanged().AddSP(this, &FPCGComponentVisualizer::OnControllerSelectionChanged);
	}
}

void FPCGComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGComponentVisualizer::DrawVisualization);

	ON_SCOPE_EXIT { FComponentVisualizer::DrawVisualization(Component, View, PDI); };

	UPCGComponentBase* PCGComponent = const_cast<UPCGComponentBase*>(Cast<const UPCGComponentBase>(Component));
	FPCGManualEditController* Controller = FPCGManualEditController::Get();
	if (!PCGComponent || !Controller || !View || !PDI)
	{
		return;
	}

	if (Controller->BuildDrawList(*PCGComponent, *View, DrawBatches))
	{
		LastPCGComponent = PCGComponent;
	}

	for (const FPCGManualEditDrawBatch& Batch : DrawBatches)
	{
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGComponentVisualizer::DrawVisualization::Allocate);
			PDI->AddReserveLines(SDPG_World, Batch.Wireframe->Indices.Num() * Batch.Elements.Num());
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGComponentVisualizer::DrawVisualization::Draw);
		for (const FPCGManualEditDrawElement& Element : Batch.Elements)
		{
			HPCGComponentVisualizerHitProxy* HitProxy = nullptr;
			if (Element.bPickable)
			{
				HitProxy = Element.bIsInsertedElement
					? new HPCGComponentVisualizerHitProxy(Component, Batch.PinStack, Element.InsertedDeltaKey, Element.InsertedElementIndex)
					: new HPCGComponentVisualizerHitProxy(Component, Batch.PinStack, Element.DataIndex, Element.PointIndex);
			}

			PDI->SetHitProxy(HitProxy);
			PCG::ManualEdit::DrawMeshWireframe(*PDI, Element.Transform, *Batch.Wireframe, Element.Color);
			PDI->SetHitProxy(nullptr);
		}
	}
}

void FPCGComponentVisualizer::DrawVisualizationHUD(const UActorComponent* Component, const FViewport* Viewport, const FSceneView* View, FCanvas* Canvas)
{
	FComponentVisualizer::DrawVisualizationHUD(Component, Viewport, View, Canvas);
}

bool FPCGComponentVisualizer::VisProxyHandleClick(FEditorViewportClient* InViewportClient, HComponentVisProxy* VisProxy, const FViewportClick& Click)
{
	HPCGComponentVisualizerHitProxy* HitProxy = HitProxyCast<HPCGComponentVisualizerHitProxy>(VisProxy);
	FPCGManualEditController* Controller = FPCGManualEditController::Get();
	if (!HitProxy || !Controller)
	{
		return false;
	}

	UModeManagerInteractiveToolsContext* ToolsContext = InViewportClient->GetModeTools() ? InViewportClient->GetModeTools()->GetInteractiveToolsContext() : nullptr;
	UInteractiveGizmoManager* GizmoManager = ToolsContext ? ToolsContext->GizmoManager.Get() : nullptr;
	if (!GizmoManager)
	{
		return false;
	}

	ActiveGizmoManager = GizmoManager;

	UPCGComponentBase* PCGComponent = const_cast<UPCGComponentBase*>(CastChecked<const UPCGComponentBase>(HitProxy->Component));

	FPCGManualEditElementId ElementId;
	ElementId.PinStack = HitProxy->PinStack;
	ElementId.DataIndex = HitProxy->DataIndex;
	ElementId.PointIndex = HitProxy->PointIndex;
	ElementId.bIsInsertedElement = HitProxy->bIsInsertedElement;
	ElementId.InsertedDeltaKey = HitProxy->InsertedDeltaKey;
	ElementId.InsertedElementIndex = HitProxy->InsertedElementIndex;

	return Controller->SelectElement(*PCGComponent, ElementId, Click.IsAltDown());
}

bool FPCGComponentVisualizer::HasActorSelection() const
{
	const FPCGManualEditController* Controller = FPCGManualEditController::Get();
	const IPCGGraphExecutionSource* Source = Controller ? Controller->GetSelectedSource() : nullptr;
	return Cast<UPCGComponentBase>(Source) != nullptr;
}

void FPCGComponentVisualizer::OnControllerSelectionChanged()
{
	ResetGizmo();

	const FPCGManualEditController* Controller = FPCGManualEditController::Get();
	if (!Controller || !Controller->IsSelectionUsingGizmo() || !HasActorSelection())
	{
		return;
	}

	UInteractiveGizmoManager* GizmoManager = ActiveGizmoManager.Get();
	if (!GizmoManager)
	{
		UModeManagerInteractiveToolsContext* ToolsContext = GLevelEditorModeTools().GetInteractiveToolsContext();
		GizmoManager = ToolsContext ? ToolsContext->GizmoManager.Get() : nullptr;
	}

	if (GizmoManager)
	{
		SetupGizmo(GizmoManager, Controller->GetSelectionTransform());
	}
}

void FPCGComponentVisualizer::ResetGizmo()
{
	if (Gizmo.IsValid())
	{
		Gizmo->SetVisibility(false);
		Gizmo->ClearActiveTarget();

		if (UInteractiveGizmoManager* GizmoManager = Gizmo->GetGizmoManager())
		{
			GizmoManager->DestroyGizmo(Gizmo.Get());
		}
		Gizmo.Reset();
	}
}

void FPCGComponentVisualizer::SetupGizmo(UInteractiveGizmoManager* GizmoManager, const FTransform& InitialTransform)
{
	ResetGizmo();

	if (!bRegisteredGizmoContextObject)
	{
		if (UModeManagerInteractiveToolsContext* ToolsContext = GLevelEditorModeTools().GetInteractiveToolsContext())
		{
			UE::TransformGizmoUtil::RegisterTransformGizmoContextObject(ToolsContext);
			bRegisteredGizmoContextObject = true;
		}
	}

	const ETransformGizmoSubElements TransformElements = ETransformGizmoSubElements::FullTranslateRotateScale;
	Gizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(GizmoManager, TransformElements, this, FString());
	if (!Gizmo.IsValid())
	{
		return;
	}

	UTransformProxy* Proxy = NewObject<UTransformProxy>(Gizmo.Get());
	Proxy->SetTransform(InitialTransform);
	Gizmo->SetActiveTarget(Proxy, GizmoManager);
	Gizmo->ReinitializeGizmoTransform(InitialTransform);
	Gizmo->SetVisibility(true);

	Proxy->OnTransformChanged.AddLambda([](UTransformProxy* InProxy, const FTransform& NewTransform)
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->UpdateTransform(NewTransform);
		}
	});

	Proxy->OnEndTransformEdit.AddLambda([](UTransformProxy* InProxy)
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->EndTransform(InProxy->GetTransform());
		}
	});
}

void FPCGComponentVisualizer::EndEditing()
{
	// A null source would end the editing of an entity too, so only the component this front end drew is ended.
	FPCGManualEditController* Controller = FPCGManualEditController::Get();
	UPCGComponentBase* PCGComponent = LastPCGComponent.Get();
	if (Controller && PCGComponent)
	{
		Controller->EndEditing(PCGComponent);
	}

	// With several PCG actors selected, the selection can be on a component that did not draw last.
	UPCGComponentBase* SelectedComponent = Controller ? Cast<UPCGComponentBase>(Controller->GetSelectedSource()) : nullptr;
	if (SelectedComponent && SelectedComponent != PCGComponent)
	{
		Controller->EndEditing(SelectedComponent);
	}

	LastPCGComponent.Reset();
	ResetGizmo();

	// Deregister here guaranteeing the context object is not left orphaned in the shared store.
	if (bRegisteredGizmoContextObject)
	{
		if (UModeManagerInteractiveToolsContext* ToolsContext = GLevelEditorModeTools().GetInteractiveToolsContext())
		{
			UE::TransformGizmoUtil::DeregisterTransformGizmoContextObject(ToolsContext);
		}

		bRegisteredGizmoContextObject = false;
	}

	FComponentVisualizer::EndEditing();
}

bool FPCGComponentVisualizer::GetWidgetLocation(const FEditorViewportClient* ViewportClient, FVector& OutLocation) const
{
	if (!HasActorSelection())
	{
		return false;
	}

	OutLocation = FPCGManualEditController::Get()->GetSelectionTransform().GetLocation();
	return true;
}

bool FPCGComponentVisualizer::GetCustomInputCoordinateSystem(const FEditorViewportClient* ViewportClient, FMatrix& OutMatrix) const
{
	return FComponentVisualizer::GetCustomInputCoordinateSystem(ViewportClient, OutMatrix);
}

bool FPCGComponentVisualizer::HandleInputDelta(FEditorViewportClient* ViewportClient, FViewport* Viewport, FVector& DeltaTranslate, FRotator& DeltaRotate, FVector& DeltaScale)
{
	return FComponentVisualizer::HandleInputDelta(ViewportClient, Viewport, DeltaTranslate, DeltaRotate, DeltaScale);
}

bool FPCGComponentVisualizer::HandleInputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, const FKey Key, const EInputEvent Event)
{
	FPCGManualEditController* Controller = FPCGManualEditController::Get();
	if (Event == IE_Pressed && Controller && HasActorSelection() && Controller->HandleKey(Key))
	{
		return true;
	}

	return FComponentVisualizer::HandleInputKey(ViewportClient, Viewport, Key, Event);
}

TSharedPtr<SWidget> FPCGComponentVisualizer::GenerateContextMenu() const
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, ComponentVisualizerActions);

	MenuBuilder.AddMenuEntry(FPCGComponentVisualizerCommands::Get().RemoveAllOverrides);
	MenuBuilder.AddMenuEntry(FPCGComponentVisualizerCommands::Get().RemoveSelectedOverride);

	TSharedPtr<SWidget> MenuWidget = MenuBuilder.MakeWidget();
	return MenuWidget;
}

#undef LOCTEXT_NAMESPACE
