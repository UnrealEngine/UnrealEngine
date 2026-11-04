// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsGeometryDoubleClickSelection.h"

#include "Commands/ModifyGeometrySelectionCommand.h"
#include "Components/SKMBackedDynaMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicSubmesh3.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "GroupTopology.h"
#include "Selection/DynamicMeshElementLoopSelection.h"
#include "Selection/GeometrySelectionManager.h"
#include "Selections/GeometrySelection.h"
#include "SkeletalMeshEditingCache.h"
#include "ToolContextInterfaces.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

#define LOCTEXT_NAMESPACE "SKMModelingToolsGeometryDoubleClickSelection"

TOptional<FInputCapturePriority> USkeletalMeshModelingToolsGeometryDoubleClickBehavior::GetCapturePriority(
	UE::Editor::ViewportInteractions::EInputStage Stage,
	const FInputDeviceState& InputState) const
{
	if (InputState.Mouse.Left.bDoubleClicked)
	{
		return FInputCapturePriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY - 1);
	}
	return TOptional<FInputCapturePriority>();
}


USkeletalMeshModelingToolsGeometryDoubleClickSelection::USkeletalMeshModelingToolsGeometryDoubleClickSelection()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Geometry Double Click Selection");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void USkeletalMeshModelingToolsGeometryDoubleClickSelection::BuildBehaviors()
{
	using namespace UE::Editor::ViewportInteractions;

	USkeletalMeshModelingToolsGeometryDoubleClickBehavior* ClickBehavior =
		NewObject<USkeletalMeshModelingToolsGeometryDoubleClickBehavior>();
	ClickBehavior->Initialize(this);
	ClickBehavior->SetAllowsCaptureStealing(true);
	ClickBehavior->SetBindings({
		FButtonBinding(EKeys::LeftMouseButton).TriggersStart(true),
		FButtonBinding(EKeys::LeftControl).Required(false),
		FButtonBinding(EKeys::LeftShift).Required(false)
	});

	RegisterInputBehavior(ClickBehavior);
	ClickBehaviorWeak = ClickBehavior;
}

void USkeletalMeshModelingToolsGeometryDoubleClickSelection::OnClickUp(const FInputDeviceRay& InClickPos)
{
	if (UViewportInteractionsBehaviorSource* const ViewportInteractionBehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		ViewportInteractionBehaviorSource->ClearMouseCursorOverride();
	}

	if (!SelectionManager.IsValid())
	{
		return;
	}

	// Same gestures as UDynamicMeshElementSelectionMechanic, which handles element selection inside tools.
	// Ctrl+double-click is left to the first click, which already deselected the clicked element.
	if (IsCtrlDown())
	{
		return;
	}

	if (IsShiftDown())
	{
		SelectLoop(InClickPos);
	}
	else
	{
		SelectIsland(InClickPos);
	}
}

void USkeletalMeshModelingToolsGeometryDoubleClickSelection::SelectIsland(const FInputDeviceRay& InClickPos)
{
	IToolsContextTransactionsAPI* TransactionsAPI = SelectionManager->GetTransactionsAPI();

	UE::Geometry::FGeometrySelectionUpdateConfig UpdateConfig;
	UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Replace;

	if (TransactionsAPI)
	{
		TransactionsAPI->BeginUndoTransaction(LOCTEXT("SelectConnectedIslandTransaction", "Select Connected Island"));
	}

	UE::Geometry::FGeometrySelectionUpdateResult Result;
	SelectionManager->UpdateSelectionViaRaycast(InClickPos, UpdateConfig, Result);

	UModifyGeometrySelectionCommand_ExpandToConnected* ExpandCommand =
		NewObject<UModifyGeometrySelectionCommand_ExpandToConnected>(SelectionManager.Get());
	SelectionManager->ExecuteSelectionCommand(ExpandCommand);

	if (TransactionsAPI)
	{
		TransactionsAPI->EndUndoTransaction();
	}
}

void USkeletalMeshModelingToolsGeometryDoubleClickSelection::SelectLoop(const FInputDeviceRay& InClickPos)
{
	using namespace UE::Geometry;

	USkeletalMeshEditingCache* const EditingCache = GetEditingCache ? GetEditingCache() : nullptr;
	USkeletalMeshBackedDynamicMeshComponent* const EditingComponent = EditingCache ? EditingCache->GetEditingMeshComponent() : nullptr;
	UDynamicMeshComponent* const PreviewComponent = EditingCache ? Cast<UDynamicMeshComponent>(EditingCache->GetPreviewMeshComponent()) : nullptr;
	if (!EditingComponent || !PreviewComponent)
	{
		return;
	}

	FGeometrySelection PriorSelection;
	PriorSelection.InitializeTypes(SelectionManager->GetSelectionElementType(), SelectionManager->GetSelectionTopologyType());
	SelectionManager->GetSelectionForComponent(EditingComponent, PriorSelection);

	IToolsContextTransactionsAPI* TransactionsAPI = SelectionManager->GetTransactionsAPI();
	if (TransactionsAPI)
	{
		TransactionsAPI->BeginUndoTransaction(LOCTEXT("SelectLoopTransaction", "Select Loop"));
	}

	// Picking goes through the selector, which hits the posed preview mesh and returns editing mesh IDs,
	// so pick by replacing the selection with the clicked element and then restore the prior selection plus the loop
	FGeometrySelectionUpdateConfig ReplaceConfig;
	ReplaceConfig.ChangeType = EGeometrySelectionChangeType::Replace;
	FGeometrySelectionUpdateResult Result;
	SelectionManager->UpdateSelectionViaRaycast(InClickPos, ReplaceConfig, Result);

	FGeometrySelection ClickedSelection;
	SelectionManager->GetSelectionForComponent(EditingComponent, ClickedSelection);

	FGeometrySelection NewSelection = PriorSelection;
	if (ClickedSelection.IsEmpty() == false && ClickedSelection.IsSameType(PriorSelection))
	{
		// An interior triangle edge is picked as both of its tri-edge IDs, which name the same edge
		const uint64 ClickedElement = *ClickedSelection.Selection.CreateConstIterator();
		const FTransform MeshToWorld = EditingCache->GetTransform();
		const FDynamicSubmesh3* IsolationSubmesh = EditingCache->GetIsolationSubmesh();
		const FGroupTopology& Topology = EditingComponent->GetGroupTopology();

		EditingComponent->ProcessMesh([&](const FDynamicMesh3& InEditingMesh)
		{
			PreviewComponent->ProcessMesh([&](const FDynamicMesh3& InPreviewMesh)
			{
				// The loop direction follows the posed preview mesh the user clicked, which shares vertex IDs with the
				// editing mesh unless geometry isolation maps them to a submesh
				const auto GetVertexPosition = [&InEditingMesh, &InPreviewMesh, IsolationSubmesh, &MeshToWorld](int32 InVertexID)
				{
					const int32 PreviewVertexID = IsolationSubmesh ? IsolationSubmesh->MapVertexToSubmesh(InVertexID) : InVertexID;
					if (PreviewVertexID != IndexConstants::InvalidID && InPreviewMesh.IsVertex(PreviewVertexID))
					{
						return MeshToWorld.TransformPosition(InPreviewMesh.GetVertex(PreviewVertexID));
					}
					return MeshToWorld.TransformPosition(InEditingMesh.GetVertex(InVertexID));
				};

				AddElementLoopToSelection(InEditingMesh, Topology, ClickedElement, TOptional<uint64>(), InClickPos.WorldRay,
					GetVertexPosition, NewSelection);
			});
		});
	}

	SelectionManager->SetSelectionForComponent(EditingComponent, NewSelection);

	if (TransactionsAPI)
	{
		TransactionsAPI->EndUndoTransaction();
	}
}

void USkeletalMeshModelingToolsGeometryDoubleClickSelection::BindSelection(
	UGeometrySelectionManager* InSelectionManager,
	TFunction<USkeletalMeshEditingCache*()> InGetEditingCache)
{
	SelectionManager = InSelectionManager;
	GetEditingCache = MoveTemp(InGetEditingCache);
}

#undef LOCTEXT_NAMESPACE
