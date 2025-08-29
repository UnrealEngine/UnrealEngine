// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantEditor.h"
#include "EngineAnalytics.h"
#include "MegaPlantEditorCommands.h"
#include "Editor/PCGEditorDefaultExecutionSource.h"
#include "Subsystems/PCGEditorSubsystem.h"
#include "MegaPlantEditorSchema.h"
#include "MegaPlant.h"
#include "PCGMegaPlantData.h"
#include "Nodes/PCGMegaPlantOutput.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "Dataflow/DataflowCollectionSpreadSheetWidget.h"
#include "PCGEditor/Private/Nodes/PCGEditorGraphNodeBase.h"
#include "Widgets/SMegaPlantCreateDialog.h"
#include "Widgets/SMegaPlantExportSelectionDialog.h"

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
#include "Widgets/Docking/SDockTab.h"
#endif

#define LOCTEXT_NAMESPACE "MegaPlantEditor"

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
const FName FMegaPlantEditor::CollectionSpreadSheetTabId (TEXT("MegaPlantEditor_CollectionSpreadSheet"));
#endif

FMegaPlantEditor::FMegaPlantEditor()
{
}

void FMegaPlantEditor::Initialize(const EToolkitMode::Type InMode, const TSharedPtr<class IToolkitHost>& InToolkitHost, UMegaPlant* InMegaPlant)
{
	check(InMegaPlant);

	MegaPlantBeingEdited = InMegaPlant;
	
	UMegaPlantGraph* MegaPlantGraph = InMegaPlant->GetGraph();

	check(MegaPlantGraph);

	// Initialize widgets before calling base

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
	CollectionSpreadSheetWidget = CreateCollectionSpreadSheetWidget();
#endif
	
	FPCGEditor::Initialize(InMode, InToolkitHost, MegaPlantGraph);

	AddEditingObject(InMegaPlant);

	check(GEditor);
	
	UPCGEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UPCGEditorSubsystem>();

	check(Subsystem);
	
	const FPCGEditorDefaultExecutionSourceParams Params
	{
		.Graph = MegaPlantGraph
	};
	
	ExecutionSource = Subsystem->CreateEditorExecutionSource(Params);

	// Set the stack
	FPCGStack Stack;
	Stack.PushFrame(ExecutionSource.Get());
	Stack.PushFrame(MegaPlantGraph);
	SetStackBeingInspected(Stack);

	// Ask for generation
	ExecutionSource->Generate();

	SessionStartTime = FDateTime::Now();

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.MegaPlants.SessionStarted"));
	}
}

TSubclassOf<UPCGEditorGraphSchema> FMegaPlantEditor::GetSchemaClass() const
{
	return UMegaPlantEditorSchema::StaticClass();
}

void FMegaPlantEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	FPCGEditor::AddReferencedObjects(Collector);

	Collector.AddReferencedObject(ExecutionSource);
}

FText FMegaPlantEditor::GetToolkitName() const
{
	return GetLabelForObject(MegaPlantBeingEdited);
}

FName FMegaPlantEditor::GetToolkitFName() const
{
	return TEXT("MegaPlantEditor");
}

FText FMegaPlantEditor::GetBaseToolkitName() const
{
	return INVTEXT("MegaPlant Editor");
}

FText FMegaPlantEditor::GetToolkitToolTipText() const
{
	return GetToolTipTextForObject(MegaPlantBeingEdited);
}

FLinearColor FMegaPlantEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor::Blue;
}

FString FMegaPlantEditor::GetWorldCentricTabPrefix() const
{
	return TEXT("MegaPlant Editor ");
}

void FMegaPlantEditor::OnClose()
{
	if (FEngineAnalytics::IsAvailable())
	{
		TArray<FAnalyticsEventAttribute> Attributes;
		Attributes.Add(FAnalyticsEventAttribute(TEXT("TimeActive.Seconds"),  (FDateTime::Now() - SessionStartTime).GetTotalSeconds()));
				
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.MegaPlants.SessionEnded"), Attributes);
	}
	
	FPCGEditor::OnClose();

	if (ExecutionSource)
	{
		ExecutionSource->Sunset();
		ExecutionSource = nullptr;
	}
}

void FMegaPlantEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FPCGEditor::RegisterTabSpawners(InTabManager);

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
	InTabManager->RegisterTabSpawner(CollectionSpreadSheetTabId, FOnSpawnTab::CreateSP(this, &FMegaPlantEditor::SpawnTab_CollectionSpreadSheet))
		.SetDisplayName(LOCTEXT("CollectionSpreadsheetTab", "Collection Spreadsheet"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
#endif
}

void FMegaPlantEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FPCGEditor::UnregisterTabSpawners(InTabManager);

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
	InTabManager->UnregisterTabSpawner(CollectionSpreadSheetTabId);
#endif
}

IPCGBaseSubsystem* FMegaPlantEditor::GetSubsystem() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UPCGEditorSubsystem>() : nullptr;
}

TAttribute<FGraphAppearanceInfo> FMegaPlantEditor::GetAppearanceInfo() const
{
	FGraphAppearanceInfo AppearanceInfo;
	AppearanceInfo.CornerText = INVTEXT("Megaseed");

	return AppearanceInfo;
}

TSharedRef<FTabManager::FLayout> FMegaPlantEditor::GetDefaultLayout() const
{
	return FTabManager::NewLayout("Standalone_MegaPlantPCGGraphEditor_DefaultLayout_v1.0.4")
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
				(FTabManager::NewStack()
					->SetSizeCoefficient(0.05f)
					->SetHideTabWell(false)
					->AddTab(GetPanelID(EPCGEditorPanel::Attributes1), ETabState::ClosedTab)

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
					->AddTab(CollectionSpreadSheetTabId, ETabState::ClosedTab)
#endif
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

void FMegaPlantEditor::RegisterToolbar() const
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	FName ParentName;
	const FName ToolbarName = GetToolMenuToolbarName(ParentName);

	UToolMenu* const AssetToolbar = UToolMenus::Get()->ExtendMenu(ToolbarName);
	FToolMenuSection& Section = AssetToolbar->FindOrAddSection("MegaPlantTools");

	const FMegaPlantEditorCommands& Commands = FMegaPlantEditorCommands::Get();
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(
			Commands.Export,
			TAttribute<FText>(),
			TAttribute<FText>(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Export")));
}

void FMegaPlantEditor::BindCommands()
{
	FPCGEditor::BindCommands();

	const FMegaPlantEditorCommands& EditorCommands = FMegaPlantEditorCommands::Get();

	ToolkitCommands->MapAction(
		EditorCommands.Export,
		FExecuteAction::CreateSP(this, &FMegaPlantEditor::OnExport_Clicked));
}

void FMegaPlantEditor::OnSelectedNodesChanged(const TSet<UObject*>& InNewSelection)
{
	FPCGEditor::OnSelectedNodesChanged(InNewSelection);

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
	const UPCGNode* PCGNode = nullptr;
	
	if (!InNewSelection.IsEmpty())
	{
		const UPCGEditorGraphNodeBase* Node = Cast<UPCGEditorGraphNodeBase>(*InNewSelection.CreateConstIterator());
		const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(UPCGEditorGraphNodeBase::StaticClass()->FindPropertyByName(TEXT("PCGNode")));
		if (Node && ObjectProperty)
		{
			PCGNode = Cast<UPCGNode>(ObjectProperty->GetObjectPropertyValue_InContainer(Node));
		}
	}

	UpdateCollectionSpreadSheet(PCGNode);
#endif
}

void FMegaPlantEditor::OnExport_Clicked()
{
	ExportInternal();
}

FReply FMegaPlantEditor::ExportInternal()
{
	const UMegaPlantGraph* MegaPlantGraph = Cast<UMegaPlantGraph>(GetPCGGraph());
	
	TSharedPtr<SMegaPlantExportSelectionDialog> ExportSelectionWidget =
		SNew(SMegaPlantExportSelectionDialog)
		.Title(LOCTEXT("Export Selection", "Choose outputs to export"))
		.Graph(MegaPlantGraph);

	if (ExportSelectionWidget->ShowModal() == EAppReturnType::Ok)
	{
		const TArray<UPCGNode*>& Nodes = MegaPlantGraph->GetNodes();

		TArray<const UPCGNode*> NodesToExport;
		
		for (const UPCGNode* Node : Nodes)
		{
			if(const UPCGMegaPlantOutputSettings* OutputSettings = Cast<UPCGMegaPlantOutputSettings>(Node->GetSettings()))
			{
				if(OutputSettings->ExportSettings.bShouldExport)
				{
					NodesToExport.Add(Node);
				}
			}
		}

		FScopedSlowTask Progress(NodesToExport.Num(), NSLOCTEXT("ExportAsset", "ExportAsset_SlowTask", "Exporting Asset(s) ..."));
		Progress.MakeDialog();
		
		for(auto Node : NodesToExport)
		{
			if(const UPCGMegaPlantOutputSettings* OutputSettings = Cast<UPCGMegaPlantOutputSettings>(Node->GetSettings()))
			{
				FManagedArrayCollection OutCollection;
				FName PinName = NAME_None;
				if (GetCollectionFromNode(Node, PinName, OutCollection))
				{
					MegaPlants::Export::ExportCollectionAsMesh(MegaPlantBeingEdited, OutCollection, OutCollection, OutputSettings->ExportSettings);
					Progress.EnterProgressFrame();
				}
			}
		}
	}
	
	return FReply::Handled();
}

bool FMegaPlantEditor::GetCollectionFromNode(const UPCGNode* InNode, FName& OutPinName, FManagedArrayCollection& OutCollection) const
{
	const UPCGPin* Pin = nullptr;
		
	const TArray<TObjectPtr<UPCGPin>>& Pins = InNode->GetOutputPins();

	if (Pins.IsValidIndex(0))
	{
		Pin = Pins[0];
	}
		
	check(Pin)
		
	const FPCGStack* PCGStack = GetStackBeingInspected();
	check(PCGStack)
		
	// Create a temporary stack with Node+Pin to query the exact DataCollection
	FPCGStack Stack = *PCGStack;
	TArray<FPCGStackFrame>& StackFrames = Stack.GetStackFramesMutable();
	StackFrames.Reserve(StackFrames.Num() + 2);
	StackFrames.Emplace(InNode);
	StackFrames.Emplace(Pin);
		
	const FPCGDataCollection* Data = ExecutionSource->GetExecutionState().GetInspection().GetInspectionData(Stack);
		
	if(Data != nullptr)
	{
		const FPCGTaggedData* TaggedData = Data->TaggedData.GetData();
		
		if(TaggedData != nullptr)
		{
			const UPCGMegaPlantData* MegaPlantData = Cast<UPCGMegaPlantData>(TaggedData->Data);
		
			if(MegaPlantData != nullptr)
			{
				OutPinName = Pin->Properties.Label;
				OutCollection = MegaPlantData->GetCollection();
				return true;
			}
		}
	}

	return false;
}

#if MEGAPLANT_DEBUG_SHOW_COLLECTION_TAB
TSharedRef<SCollectionSpreadSheetWidget> FMegaPlantEditor::CreateCollectionSpreadSheetWidget()
{
	return SNew(SCollectionSpreadSheetWidget);
}

TSharedRef<SDockTab> FMegaPlantEditor::SpawnTab_CollectionSpreadSheet(const FSpawnTabArgs& SpawnTabArgs)
{
	check(SpawnTabArgs.GetTabId() == FMegaPlantEditor::CollectionSpreadSheetTabId);

	TSharedRef<SDockTab> DockableTab = SNew(SDockTab)
		[
			CollectionSpreadSheetWidget.ToSharedRef()
		];

	CollectionSpreadSheetTab = DockableTab;

	return DockableTab;
}

void FMegaPlantEditor::UpdateCollectionSpreadSheet(const UPCGNode* InSelectedNode) const
{
	if (CollectionSpreadSheetTab.IsValid() && CollectionSpreadSheetTab.Pin()->GetVisibility().IsVisible() && CollectionSpreadSheetWidget)
	{
		if (InSelectedNode)
		{
			FManagedArrayCollection OutCollection;
			FName OutputName;
			GetCollectionFromNode(InSelectedNode, OutputName, OutCollection);
			
			CollectionSpreadSheetWidget->GetCollectionTable()->GetCollectionInfoMap().Empty();
			CollectionSpreadSheetWidget->GetCollectionTable()->GetCollectionInfoMap().Add(OutputName.ToString(), { OutCollection });
			CollectionSpreadSheetWidget->SetData(InSelectedNode->GetNodeTitle(EPCGNodeTitleType::FullTitle).ToString());
		}
		else
		{
			CollectionSpreadSheetWidget->SetData(FString());
		}

		CollectionSpreadSheetWidget->RefreshWidget();	
	}
}
#endif

#undef LOCTEXT_NAMESPACE
