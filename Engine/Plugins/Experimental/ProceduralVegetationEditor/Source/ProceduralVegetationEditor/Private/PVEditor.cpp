// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditor.h"

#include "EngineAnalytics.h"
#include "PCGDefaultExecutionSource.h"
#include "PCGEditorCommands.h"
#include "ProceduralVegetation.h"
#include "PVEditorCommands.h"
#include "PVEditorSchema.h"
#include "PVEditorSettings.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "Misc/UObjectToken.h"

#include "Dataflow/DataflowCollectionSpreadSheetWidget.h"

#include "DataTypes/PVData.h"

#include "Helpers/PVUtilities.h"

#include "Nodes/PCGEditorGraphNodeBase.h"
#include "Nodes/PVOutputSettings.h"

#include "PCGEditor/Private/PCGEditorGraph.h"

#include "Subsystems/PCGEngineSubsystem.h"

#include "Widgets/SPVExportSelectionDialog.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "PVEditor"

const FName FPVEditor::CollectionSpreadSheetTabId (TEXT("PVEditor_CollectionSpreadSheet"));

FPVEditor::FPVEditor()
{
}

void FPVEditor::Initialize(const EToolkitMode::Type InMode, const TSharedPtr<class IToolkitHost>& InToolkitHost, UProceduralVegetation* InProceduralVegetation)
{
	check(InProceduralVegetation);

	ProceduralVegetationBeingEdited = InProceduralVegetation;
	
	UProceduralVegetationGraph* ProceduralVegetationGraph = InProceduralVegetation->GetGraph();

	check(ProceduralVegetationGraph);

	// Initialize widgets before calling base

	if (PV::Utilities::DebugModeEnabled())
	{
		CollectionSpreadSheetWidget = CreateCollectionSpreadSheetWidget();
	}
	
	FPCGEditor::Initialize(InMode, InToolkitHost, ProceduralVegetationGraph, InProceduralVegetation);

	check(GEngine);
	
	UPCGEngineSubsystem* Subsystem = GEngine->GetEngineSubsystem<UPCGEngineSubsystem>();

	check(Subsystem);
	
	const FPCGDefaultExecutionSourceParams Params
	{
		.GraphInterface = ProceduralVegetationGraph
	};
	
	ExecutionSource = Subsystem->CreateExecutionSource(Params);

	// Set the stack
	FPCGStack Stack;
	Stack.PushFrame(ExecutionSource.Get());
	Stack.PushFrame(ProceduralVegetationGraph);
	SetStackBeingInspected(Stack);

	// Ask for generation
	ExecutionSource->Generate();

	// Select the first available output
	for (auto EdNode : GetPCGEditorGraph()->Nodes)
	{
		if (const UPCGEditorGraphNodeBase* PCGEdNode = Cast<UPCGEditorGraphNodeBase>(EdNode))
		{
			if (const UPCGNode* PCGNode = PCGEdNode->GetPCGNode())
			{
				if(PCGNode->GetSettings()->IsA<UPVOutputSettings>())
				{
					GetPCGEditorGraph()->SelectNodeSet({PCGEdNode}, true);
					break;
				}
			}
		}
	}

	SessionStartTime = FDateTime::Now();

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.PVE.SessionStarted"));
	}
}

TSubclassOf<UPCGEditorGraphSchema> FPVEditor::GetSchemaClass() const
{
	return UPVEditorSchema::StaticClass();
}

void FPVEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	FPCGEditor::AddReferencedObjects(Collector);

	Collector.AddReferencedObject(ExecutionSource);
}

FText FPVEditor::GetToolkitName() const
{
	return GetLabelForObject(ProceduralVegetationBeingEdited);
}

FName FPVEditor::GetToolkitFName() const
{
	return TEXT("ProceduralVegetationEditor");
}

FText FPVEditor::GetBaseToolkitName() const
{
	return LOCTEXT("PVEditorToolkitName", "Procedural Vegetation Editor");
}

FText FPVEditor::GetToolkitToolTipText() const
{
	return GetToolTipTextForObject(ProceduralVegetationBeingEdited);
}

FLinearColor FPVEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor::Blue;
}

FString FPVEditor::GetWorldCentricTabPrefix() const
{
	return TEXT("Procedural Vegetation Editor ");
}

void FPVEditor::OnClose()
{
	if (FEngineAnalytics::IsAvailable())
	{
		TArray<FAnalyticsEventAttribute> Attributes;
		Attributes.Add(FAnalyticsEventAttribute(TEXT("TimeActive.Seconds"),  (FDateTime::Now() - SessionStartTime).GetTotalSeconds()));
				
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.PVE.SessionEnded"), Attributes);
	}
	
	FPCGEditor::OnClose();

	if (ExecutionSource)
	{
		ExecutionSource->Sunset();
		ExecutionSource = nullptr;
	}
}

void FPVEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FPCGEditor::RegisterTabSpawners(InTabManager);

	if (CollectionSpreadSheetWidget.IsValid())
	{
		InTabManager->RegisterTabSpawner(CollectionSpreadSheetTabId, FOnSpawnTab::CreateSP(this, &FPVEditor::SpawnTab_CollectionSpreadSheet))
			.SetDisplayName(LOCTEXT("CollectionSpreadsheetTab", "Collection Spreadsheet"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef());
	}
}

void FPVEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FPCGEditor::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(CollectionSpreadSheetTabId);
}

IPCGBaseSubsystem* FPVEditor::GetSubsystem() const
{
	return UPCGEngineSubsystem::Get();
}

TAttribute<FGraphAppearanceInfo> FPVEditor::GetAppearanceInfo() const
{
	FGraphAppearanceInfo AppearanceInfo;
	AppearanceInfo.CornerText = LOCTEXT("PVEditorCornerText", "Procedural Vegetation");

	return AppearanceInfo;
}

TSharedRef<FTabManager::FLayout> FPVEditor::GetDefaultLayout() const
{
	return FTabManager::NewLayout("Standalone_PVGraphEditor_DefaultLayout_v1.0.4")
	->AddArea // Main PCG Graph Editor Area
	(
		FTabManager::NewPrimaryArea()->SetOrientation(Orient_Vertical)
		->Split // Top Section - Graph, Data Viewport, HLSL Source Editor, and Details View
		(
			FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)->SetSizeCoefficient(0.9f)
			->SetSizeCoefficient(0.40f)
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.1f)
				->Split // Viewport and AVL
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.95f)
					->AddTab(GetPanelID(EPCGEditorPanel::Viewport1), ETabState::OpenedTab)
					->SetForegroundTab(GetPanelID(EPCGEditorPanel::Viewport1))
					->SetHideTabWell(true)
				)
				->Split // Bottom Section - ALV
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.05f)
					->SetHideTabWell(false)
					->AddTab(GetPanelID(EPCGEditorPanel::Attributes1), ETabState::ClosedTab)
				)
			)
			->Split // Graph and details panel
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.25f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.6f)
					->AddTab(GetPanelID(EPCGEditorPanel::GraphEditor), ETabState::OpenedTab)
					->SetHideTabWell(true)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.4f)
					->AddTab(GetPanelID(EPCGEditorPanel::PropertyDetails1), ETabState::OpenedTab)
				)
			)
		)
	);
}

bool FPVEditor::IsPanelAvailable(const FName PanelID) const
{
	static TSet<FName> SupportedIDs = {
		GetPanelID(EPCGEditorPanel::Find),
		GetPanelID(EPCGEditorPanel::GraphEditor),
		GetPanelID(EPCGEditorPanel::Log),
		GetPanelID(EPCGEditorPanel::PropertyDetails1),
		GetPanelID(EPCGEditorPanel::UserParams),
		GetPanelID(EPCGEditorPanel::Viewport1),
		GetPanelID(EPCGEditorPanel::Attributes1)
	};
	return SupportedIDs.Contains(PanelID);
}

void FPVEditor::RegisterToolbarInternal(FToolMenuSection& PCGSection) const
{
	RegisterToolbarButton(PCGSection, EPCGToolbarButtons::Find);
	RegisterToolbarButton(PCGSection, EPCGToolbarButtons::ForceRegen);
	
	const FPVEditorCommands& Commands = FPVEditorCommands::Get();
	PCGSection.AddEntry(FToolMenuEntry::InitToolBarButton(
			Commands.Export,
			TAttribute<FText>(),
			TAttribute<FText>(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Export")));

	PCGSection.AddSeparator("Debug Settings");

	PCGSection.AddEntry(FToolMenuEntry::InitToolBarButton(
		Commands.ShowMannequin,
		TAttribute<FText>(),
		TAttribute<FText>(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.PoseAsset")));
}

void FPVEditor::BindCommands()
{
	FPCGEditor::BindCommands();

	const FPVEditorCommands& EditorCommands = FPVEditorCommands::Get();

	ToolkitCommands->MapAction(
		EditorCommands.Export,
		FExecuteAction::CreateSP(this, &FPVEditor::OnExport_Clicked));

	ToolkitCommands->MapAction(
		EditorCommands.ShowMannequin,
		FExecuteAction::CreateLambda(
			[this]
				{
					UPVEditorSettings* Settings = GetMutableDefault<UPVEditorSettings>();
					Settings->bShowMannequin = !Settings->bShowMannequin;
					GetPCGEditorGraph()->GetPCGGraph()->ForceNotificationForEditor(EPCGChangeType::Settings);
				}
		),
		FCanExecuteAction(),
		FIsActionChecked::CreateLambda([]
			{
				return GetDefault<UPVEditorSettings>()->bShowMannequin;
			}
		)
	);
}

void FPVEditor::OnSelectedNodesChanged(const TSet<UObject*>& InNewSelection)
{
	FPCGEditor::OnSelectedNodesChanged(InNewSelection);

	const UPCGNode* PCGNode = nullptr;
	
	if (!InNewSelection.IsEmpty())
	{
		UPCGEditorGraphNodeBase* Node = Cast<UPCGEditorGraphNodeBase>(*InNewSelection.CreateConstIterator());

		if (Node && Node->GetPCGNode())
		{
			PCGNode = Node->GetPCGNode();

			UpdateCollectionSpreadSheet(PCGNode);

			if (UPVBaseSettings* Settings = Cast<UPVBaseSettings>(PCGNode->GetSettings()))
			{
				Settings->bAutoFocusViewport = bFocusViewportOnSelection;
				bFocusViewportOnSelection = false;
			}
			
			SetNodeInspected(Node, true);
		}
	}
}

void FPVEditor::OnExport_Clicked()
{
	ExportInternal();
}

FReply FPVEditor::ExportInternal()
{
	const UProceduralVegetationGraph* ProceduralVegetationGraph = Cast<UProceduralVegetationGraph>(GetPCGGraph());
	
	TSharedPtr<SPVExportSelectionDialog> ExportSelectionWidget =
		SNew(SPVExportSelectionDialog)
		.Title(LOCTEXT("Export Selection", "Choose outputs to export"))
		.Graph(ProceduralVegetationGraph);

	if (ExportSelectionWidget->ShowModal() != EAppReturnType::Ok)
	{
		return FReply::Handled();
	}

	const TArray<UPCGNode*> NodesToExport = ProceduralVegetationGraph->GetNodes().FilterByPredicate(
		[](UPCGNode* Node) 
		{
			const UPVOutputSettings* OutputSettings = Cast<UPVOutputSettings>(Node->GetSettings());
			return OutputSettings && OutputSettings->ExportSettings.bShouldExport;
		}
	);

	TArray<TSharedRef<FTokenizedMessage>> ErrorMessages;
	const auto AddError = [&](const FText& ErrorMsg)->TSharedRef<FTokenizedMessage>
	{
		TSharedRef<FTokenizedMessage> Error = FTokenizedMessage::Create(EMessageSeverity::Error, ErrorMsg);
		ErrorMessages.Add(Error);
		return Error;
	};

	FScopedSlowTask Progress(NodesToExport.Num(), LOCTEXT("ExportAsset_SlowTask", "Exporting Asset(s) ..."));
	Progress.MakeDialog();

	for (int32 i = 0; i < NodesToExport.Num(); ++i)
	{
		UPCGNode* Node = NodesToExport[i];
		const UPVOutputSettings* OutputSettings = Cast<UPVOutputSettings>(Node->GetSettings());
		check(OutputSettings != nullptr);

		const FText AssetCountText = NodesToExport.Num() > 1
			? FText::FromString(FString::Printf(TEXT(" [%d/%d]"), i + 1, NodesToExport.Num()))
			: FText::FromString("");

		Progress.EnterProgressFrame(1.f, FText::Format(LOCTEXT("ExportingAsset", "Exporting \"{0}\"{1}"), FText::FromName(OutputSettings->ExportSettings.MeshName), AssetCountText));

		FManagedArrayCollection OutCollection;
		FName PinName = NAME_None;
		if (!GetCollectionFromNode(Node, PinName, OutCollection))
		{
			TSharedRef<FTokenizedMessage> Error = AddError(
				FText::Format(
					LOCTEXT("ExportFailed_NodeErrors", "Export failed for output node \"{0}\", Invalid output please fix the errors on the node."), 
					Node->GetAuthoredTitleLine()
				)
			);
			Error->AddToken(FUObjectToken::Create(Node));
			continue;
		}

		FString PathError;
		UClass* MeshClass = OutputSettings->ExportSettings.ExportMeshType == EPVExportMeshType::StaticMesh ? UStaticMesh::StaticClass() : USkeletalMesh::StaticClass();
		if (!PV::Utilities::ValidateMeshPathAndName(OutputSettings->ExportSettings.MeshName.ToString(), OutputSettings->ExportSettings.ContentBrowserFolder.Path,
			MeshClass, PathError))
		{
			TSharedRef<FTokenizedMessage> Error = AddError(
				FText::Format(
					LOCTEXT("ExportFailed_InvalidPath", "Export failed for mesh \"{0}\" with error \"{1}\""),
					Node->GetAuthoredTitleLine(),
					FText::FromString(PathError)
				)
			);
			Error->AddToken(FUObjectToken::Create(Node));
			continue;
		}
		
		FScopedSlowTask ExportCollectionSlowTask(1.f,LOCTEXT("GeneratingMesh", "Generating Mesh ..."));
		ExportCollectionSlowTask.MakeDialog();
		float PrevFrameWork = 0.f;
		const auto OnStatusUpdated = [&](float ExpectedWorkThisFrame, const FText& StatusText)
		{
			ExportCollectionSlowTask.EnterProgressFrame(PrevFrameWork, StatusText);

			// Since our frames are so slow it does not make sense for the progress bar to progress as we start the frame, but rather as the frame finishes,
			// hence why we repport the previours frame's work.
			PrevFrameWork = ExpectedWorkThisFrame;
		};
		PV::Export::ExportCollectionAsMesh(ProceduralVegetationBeingEdited, OutCollection, OutCollection, OutputSettings->ExportSettings, OnStatusUpdated);
		
		ExportCollectionSlowTask.EnterProgressFrame(PrevFrameWork); // Let the slow task know all work has been completed.
	}

	if (ErrorMessages.Num() > 0)
	{
		FMessageLog EditorErrors("EditorErrors");
		EditorErrors.AddMessages(ErrorMessages);
		EditorErrors.Notify(LOCTEXT("PVE Mesh Export Failed", "PVE Mesh Export Failed"));
	}
	
	return FReply::Handled();
}

bool FPVEditor::GetCollectionFromNode(const UPCGNode* InNode, FName& OutPinName, FManagedArrayCollection& OutCollection) const
{
	const UPCGPin* Pin = nullptr;
		
	const TArray<TObjectPtr<UPCGPin>>& Pins = InNode->GetOutputPins();

	if (Pins.IsValidIndex(0))
	{
		Pin = Pins[0];
	}
	
	const FPCGStack* PCGStack = GetStackBeingInspected();
	check(PCGStack)
		
	// Create a temporary stack with Node + valid Pin to query the exact DataCollection
	FPCGStack Stack = *PCGStack;
	TArray<FPCGStackFrame>& StackFrames = Stack.GetStackFramesMutable();
	StackFrames.Reserve(StackFrames.Num() + 2);
	StackFrames.Emplace(InNode);
	if (Pin)
	{
		StackFrames.Emplace(Pin);
	}
		
	const FPCGDataCollection* Data = ExecutionSource->GetExecutionState().GetInspection().GetInspectionData(Stack);
		
	if(Data != nullptr)
	{
		const FPCGTaggedData* TaggedData = Data->TaggedData.GetData();
		
		if(TaggedData != nullptr)
		{
			const UPVData* ProceduralVegetationData = Cast<UPVData>(TaggedData->Data);
		
			if(ProceduralVegetationData != nullptr && Pin)
			{
				OutPinName = Pin->Properties.Label;
				OutCollection = ProceduralVegetationData->GetCollection();
				return true;
			}
		}
	}

	return false;
}

TSharedRef<SCollectionSpreadSheetWidget> FPVEditor::CreateCollectionSpreadSheetWidget()
{
	return SNew(SCollectionSpreadSheetWidget);
}

TSharedRef<SDockTab> FPVEditor::SpawnTab_CollectionSpreadSheet(const FSpawnTabArgs& SpawnTabArgs)
{
	check(SpawnTabArgs.GetTabId() == FPVEditor::CollectionSpreadSheetTabId);

	TSharedRef<SDockTab> DockableTab = SNew(SDockTab)
		[
			CollectionSpreadSheetWidget.ToSharedRef()
		];

	CollectionSpreadSheetTab = DockableTab;

	return DockableTab;
}

void FPVEditor::UpdateCollectionSpreadSheet(const UPCGNode* InSelectedNode) const
{
	if (CollectionSpreadSheetTab.IsValid() && CollectionSpreadSheetTab.Pin()->GetVisibility().IsVisible() && CollectionSpreadSheetWidget)
	{
		if (InSelectedNode)
		{
			FManagedArrayCollection OutCollection;
			FName OutputName;
			GetCollectionFromNode(InSelectedNode, OutputName, OutCollection);
			
			TSharedPtr<const FManagedArrayCollection> CopiedCollectionPtr = MakeShared<const FManagedArrayCollection>(OutCollection);
			CollectionSpreadSheetWidget->GetCollectionTable()->GetCollectionInfoMap().Empty();
			CollectionSpreadSheetWidget->GetCollectionTable()->GetCollectionInfoMap().Add(OutputName.ToString(), { CopiedCollectionPtr });
			CollectionSpreadSheetWidget->SetData(InSelectedNode->GetNodeTitle(EPCGNodeTitleType::FullTitle).ToString());
		}
		else
		{
			CollectionSpreadSheetWidget->SetData(FString());
		}

		CollectionSpreadSheetWidget->RefreshWidget();	
	}
}

#undef LOCTEXT_NAMESPACE
