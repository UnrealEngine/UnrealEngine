// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGManualEditPanelManager.h"

#include "PCGComponentBase.h"
#include "PCGEditor.h"
#include "PCGEditorGraph.h"
#include "PCGEditorModule.h"
#include "PCGGraph.h"
#include "PCGManualEditController.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "SPCGManualEditPanel.h"
#include "Graph/DataOverride/PCGDataOverride.h"
#include "Nodes/PCGEditorGraphNodeBase.h"

#include "Editor.h"
#include "LevelEditor.h"
#include "Selection.h"
#include "SLevelViewport.h"
#include "Modules/ModuleManager.h"

FPCGManualEditPanelManager::FPCGManualEditPanelManager()
{
	SelectionChangedDelegateHandle = USelection::SelectionChangedEvent.AddRaw(this, &FPCGManualEditPanelManager::OnEditorSelectionChanged);
}

FPCGManualEditPanelManager::~FPCGManualEditPanelManager()
{
	if (ManualEditPanel.IsValid())
	{
		ManualEditPanel->SetMode(EPCGManualEditPanelMode::UserControlled);
	}

	HideManualEditPanel();
	USelection::SelectionChangedEvent.Remove(SelectionChangedDelegateHandle);
}

void FPCGManualEditPanelManager::OnEditorSelectionChanged(UObject* Object)
{
	// While ExternallyControlled, an external owner controls lifetime and tracked component; ignore selection changes.
	if (ManualEditPanel.IsValid() && ManualEditPanel->GetMode() == EPCGManualEditPanelMode::ExternallyControlled)
	{
		return;
	}

	RefreshTrackedSource();
}

void FPCGManualEditPanelManager::SetExternalSource(IPCGGraphExecutionSource* InSource)
{
	ExternalSource = InSource;

	if (!ManualEditPanel.IsValid() || ManualEditPanel->GetMode() != EPCGManualEditPanelMode::ExternallyControlled)
	{
		RefreshTrackedSource();
	}
}

void FPCGManualEditPanelManager::ClearExternalSource(const IPCGGraphExecutionSource* InSource)
{
	// A source that died before its owner cleared it leaves a stale pointer, which any clear removes.
	if (ExternalSource.IsValid() && ExternalSource.Get() != InSource)
	{
		return;
	}

	ExternalSource.Reset();

	if (!ManualEditPanel.IsValid() || ManualEditPanel->GetMode() != EPCGManualEditPanelMode::ExternallyControlled)
	{
		RefreshTrackedSource();
	}
}

void FPCGManualEditPanelManager::RefreshTrackedSource()
{
	IPCGGraphExecutionSource* FoundSource = nullptr;

	IPCGGraphExecutionSource* External = ExternalSource.Get();
	if (External && IsValid(Cast<UObject>(External)) && External->GetExecutionState().GetGraph())
	{
		FoundSource = External;
	}
	else if (USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr)
	{
		for (FSelectionIterator It(*Selection); It; ++It)
		{
			const AActor* Actor = Cast<AActor>(*It);
			if (!Actor)
			{
				continue;
			}

			TArray<UPCGComponentBase*> PCGComponents;
			Actor->GetComponents<UPCGComponentBase>(PCGComponents, /*bIncludeFromChildActors=*/true);

			for (UPCGComponentBase* Component : PCGComponents)
			{
				if (Component && Component->GetGraph())
				{
					FoundSource = Component;
					break;
				}
			}

			if (FoundSource)
			{
				break;
			}
		}
	}

	if (!FoundSource)
	{
		HideManualEditPanel();
		return;
	}

	if (TrackedSource.Get() != FoundSource)
	{
		HideManualEditPanel();
		TrackedSource = FoundSource;
	}

	UpdateManualEditPanelVisibility();
}

void FPCGManualEditPanelManager::UpdateManualEditPanelVisibility()
{
	// While ExternallyControlled, an external owner controls lifetime; do not run any visibility-driven hide/dismiss paths.
	if (ManualEditPanel.IsValid() && ManualEditPanel->GetMode() == EPCGManualEditPanelMode::ExternallyControlled)
	{
		return;
	}

	IPCGGraphExecutionSource* Source = TrackedSource.Get();
	if (!Source || !IsValid(Cast<UObject>(Source)))
	{
		HideManualEditPanel();
		return;
	}

	UPCGGraph* Graph = Source->GetExecutionState().GetGraph();
	if (!Graph)
	{
		HideManualEditPanel();
		return;
	}

	// Check if any nodes are marked or actively editing, including nodes inside embedded or asset subgraphs.
	bool bPanelShouldBeVisible = false;
	Graph->ForEachNodeRecursively([&bPanelShouldBeVisible](const UPCGNode* Node)
	{
		const UPCGSettingsInterface* Settings = Node ? Node->GetSettingsInterface() : nullptr;
		// Skip disabled nodes so the panel hides when every marked node is disabled in the graph.
		if (Settings && Settings->bEnabled && (Settings->IsMarkedForManualEditing() || Settings->IsTemporaryManualEditingEnabled()))
		{
			bPanelShouldBeVisible = true;
			return false;
		}

		return true;
	});

	if (!bPanelShouldBeVisible)
	{
		// Dismiss the panel but preserve TrackedSource so the panel can reappear immediately when a new mark is added.
		DismissManualEditPanel();
		return;
	}

	// A graph executed before any node was marked has no inspection data yet.
	FPCGGraphExecutionInspection& Inspection = Source->GetExecutionState().GetInspection();
	if (!Inspection.IsInspecting())
	{
		Inspection.EnableInspection();

		IPCGGraphExecutionState::FGenerateParams GenerateParams;
		GenerateParams.bEvenIfAlreadyGenerated = true;
		Source->GetExecutionState().Generate(GenerateParams);
	}

	if (ManualEditPanel.IsValid())
	{
		ManualEditPanel->RefreshNodeList();
	}
	else
	{
		ShowManualEditPanel(Graph);
	}
}

void FPCGManualEditPanelManager::ShowManualEditPanel(UPCGGraph* InGraph)
{
	if (ManualEditPanel.IsValid())
	{
		return;
	}

	ManualEditPanel = SNew(SPCGManualEditPanel).Graph(InGraph);
	ManualEditOverlayWidget = ManualEditPanel->CreateOverlayWidget();

	TWeakPtr<SPCGManualEditPanel> WeakPanel = ManualEditPanel;

	FPCGDeltaViewportCallbacks ViewportCallbacks;

	ViewportCallbacks.RevertDelta = [](const FPCGDeltaKey& Key)
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->RestoreDelta(Key);
		}
	};

	ViewportCallbacks.RevertAllRestorableDeltas = []()
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->RestoreAllDeltas();
		}
	};

	ViewportCallbacks.ClearSelection = []()
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->ClearSelection();
		}
	};

	ViewportCallbacks.SelectElement = [](const FPCGDeltaKey& DeltaKey, int32 SubIndex)
	{
		if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
		{
			Controller->SelectDelta(DeltaKey, SubIndex);
		}
	};

	ViewportCallbacks.RequestListRefresh = [WeakPanel]()
	{
		if (TSharedPtr<SPCGManualEditPanel> Panel = WeakPanel.Pin())
		{
			Panel->RefreshActiveExtensionLists();
		}
	};

	ManualEditPanel->SetVisualizerActions(ViewportCallbacks);

	// When a node is selected in the panel, 'inspect' it in the graph editor's Attributes tab
	ManualEditPanel->OnNodeSelected.BindLambda([WeakGraph = TWeakObjectPtr<UPCGGraph>(InGraph)](const UPCGNode* SelectedNode)
	{
		const UPCGGraph* Graph = WeakGraph.Get();
		if (!SelectedNode || !Graph || !Graph->GetEditorGraph())
		{
			return;
		}

		const TSharedPtr<FPCGEditor> Editor = Graph->GetEditorGraph()->GetEditor().Pin();
		if (!Editor.IsValid())
		{
			return;
		}

		if (UPCGEditorGraphNodeBase* EditorNode = Graph->GetEditorGraph()->GetEditorNodeFromPCGNode(SelectedNode))
		{
			Editor->SetNodeInspected(EditorNode, /*bValue=*/true);
		}
	});

	// Jump-to-node: focus the graph editor on the selected node
	ManualEditPanel->OnJumpToNode.BindLambda([WeakGraph = TWeakObjectPtr<UPCGGraph>(InGraph)](const UPCGNode* Node)
	{
		const UPCGGraph* Graph = WeakGraph.Get();
		if (!Node || !Graph || !Graph->GetEditorGraph())
		{
			return;
		}

		TSharedPtr<FPCGEditor> Editor = Graph->GetEditorGraph()->GetEditor().Pin();
		if (Editor.IsValid())
		{
			Editor->JumpToNode(Node);
		}
	});

	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetFirstLevelEditor();
	if (LevelEditor.IsValid())
	{
		TSharedPtr<SLevelViewport> ActiveVP = LevelEditor->GetActiveViewportInterface();
		if (ActiveVP.IsValid())
		{
			ActiveVP->AddOverlayWidget(ManualEditOverlayWidget.ToSharedRef());
			OverlayViewport = ActiveVP;
		}
		else
		{
			UE_LOGF(LogPCGEditor, Warning, "[ManualEdit] ShowManualEditPanel: No active viewport");
		}
	}
	else
	{
		UE_LOGF(LogPCGEditor, Warning, "[ManualEdit] ShowManualEditPanel: No LevelEditor found");
	}
}

void FPCGManualEditPanelManager::HideManualEditPanel()
{
	if (!ensure(!ManualEditPanel.IsValid() || ManualEditPanel->GetMode() != EPCGManualEditPanelMode::ExternallyControlled))
	{
		return;
	}

	DismissManualEditPanel();
	TrackedSource.Reset();
}

void FPCGManualEditPanelManager::DismissManualEditPanel()
{
	if (!ensure(!ManualEditPanel.IsValid() || ManualEditPanel->GetMode() != EPCGManualEditPanelMode::ExternallyControlled))
	{
		return;
	}

	if (ManualEditOverlayWidget.IsValid())
	{
		TSharedPtr<SLevelViewport> Viewport = OverlayViewport.Pin();
		if (Viewport.IsValid())
		{
			Viewport->RemoveOverlayWidget(ManualEditOverlayWidget.ToSharedRef());
		}

		OverlayViewport.Reset();
	}

	IPCGGraphExecutionSource* Source = TrackedSource.Get();
	if (const UPCGGraph* PCGGraph = (Source && IsValid(Cast<UObject>(Source))) ? Source->GetExecutionState().GetGraph() : nullptr)
	{
		PCGGraph->ForEachNodeRecursively([](UPCGNode* Node)
		{
			if (UPCGSettingsInterface* Settings = Node ? Node->GetSettingsInterface() : nullptr)
			{
				if (Settings->IsTemporaryManualEditingEnabled())
				{
					Settings->SetTemporaryManualEditingEnabled(false);
					// Broadcast through the PCGNode to trigger a full node reconstruct. The editor graph node is not available here.
					Node->OnNodeChangedDelegate.Broadcast(Node, EPCGChangeType::Cosmetic);
				}
			}

			return true;
		});
	}

	if (FPCGManualEditController* Controller = FPCGManualEditController::Get())
	{
		Controller->ClearSelection();
	}

	ManualEditPanel.Reset();
	ManualEditOverlayWidget.Reset();
}
