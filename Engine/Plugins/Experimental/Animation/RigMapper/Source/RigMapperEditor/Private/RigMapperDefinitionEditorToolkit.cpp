// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperDefinitionEditorToolkit.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperGraph/SRigMapperDefinitionGraphEditor.h"
#include "RigMapperEditorModule.h"

#include "DetailsViewObjectFilter.h"
#include "IStructureDetailsView.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "RigMapperGraph/SRigMapperDefinitionStructureView.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "RigMapperDefinitionEditorToolkit"

const FName FRigMapperDefinitionEditorToolkit::DefinitionEditorGraphTabId("RigMapperEditor_DefinitionGraphView");
const FName FRigMapperDefinitionEditorToolkit::DefinitionEditorStructureTabId("RigMapperEditor_DefinitionStructureView");
const FName FRigMapperDefinitionEditorToolkit::DefinitionEditorDetailsTabId("RigMapperEditor_DefinitionDetailsView");

const TMap<FName, ERigMapperFeatureType> FRigMapperDefinitionEditorToolkit::PropertyNameToNodeTypeMapping = {
	{ GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Inputs), ERigMapperFeatureType::Input },
	{ GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Features), ERigMapperFeatureType::Invalid },
	{ GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, Multiply), ERigMapperFeatureType::Multiply },
	{ GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, WeightedSums), ERigMapperFeatureType::WeightedSum },
	{ GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, SDKs), ERigMapperFeatureType::SDK },
	{ GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Outputs), ERigMapperFeatureType::Output },
	{ GET_MEMBER_NAME_CHECKED(URigMapperDefinition, NullOutputs), ERigMapperFeatureType::NullOutput },
};

void FRigMapperDefinitionEditorToolkit::Initialize(URigMapperDefinition* InDefinition, EToolkitMode::Type InMode, TSharedPtr<IToolkitHost> InToolkitHost)
{
	Definition = InDefinition;
	for (FRigMapperFeature& Feature : Definition->Features.WeightedSums)
	{
		Feature.InitializeDetails();
	}	
	// todo
	// GEditor->GetEditorSubsystem<UImportSubsystem>()->OnAssetPostImport.AddSP(this, &FSimpleAssetEditor::HandleAssetPostImport);
	// FCoreUObjectDelegates::OnObjectsReplaced.AddSP(this, &FSimpleAssetEditor::OnObjectsReplaced);
	
	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_RigMapperDefinitionEditor_Layout_v1")
	->AddArea
	(
		FTabManager::NewPrimaryArea()->SetOrientation(Orient_Vertical)
		->Split
		(
			FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->AddTab(DefinitionEditorStructureTabId, ETabState::OpenedTab)
				->SetSizeCoefficient(0.2)
			)
			->Split
			(
				FTabManager::NewStack() 
				->SetHideTabWell(true)
				->AddTab(DefinitionEditorGraphTabId, ETabState::OpenedTab)
				->SetSizeCoefficient(0.6)
			)
			->Split
			(
				FTabManager::NewStack() 
				->AddTab(DefinitionEditorDetailsTabId, ETabState::OpenedTab)
				->SetSizeCoefficient(0.2)
			)
		)
	);

	InitAssetEditor(
		InMode,
		InToolkitHost,
		FRigMapperEditorModule::AppIdentifier,
		Layout,
		true /*bCreateDefaultStandaloneMenu*/,
		true /*bCreateDefaultToolbar*/,
		InDefinition
	);

	FRigMapperEditorModule::RegisterRigMapperDefinitionToolbarEntries();
}

void FRigMapperDefinitionEditorToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("RigMapperDefinitionEditorTabGroup", "Rig Mapper Definition Editor"));

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	
	InTabManager->RegisterTabSpawner(DefinitionEditorGraphTabId, FOnSpawnTab::CreateSP(this, &FRigMapperDefinitionEditorToolkit::SpawnGraphTab))
		.SetDisplayName(LOCTEXT("RigMapperDefinitionEditorGraphViewName","Graph"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x"));

	InTabManager->RegisterTabSpawner(DefinitionEditorStructureTabId, FOnSpawnTab::CreateSP(this, &FRigMapperDefinitionEditorToolkit::SpawnStructureTab))
		.SetDisplayName(LOCTEXT("RigMapperDefinitionEditorStructureViewName", "Structure"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Tabs.Palette"));

	InTabManager->RegisterTabSpawner(DefinitionEditorDetailsTabId, FOnSpawnTab::CreateSP(this, &FRigMapperDefinitionEditorToolkit::SpawnDetailsTab))
		.SetDisplayName(LOCTEXT("RigMapperDefinitionEditorDetailsViewName", "Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
}

void FRigMapperDefinitionEditorToolkit::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	InTabManager->UnregisterTabSpawner(DefinitionEditorGraphTabId);
	InTabManager->UnregisterTabSpawner(DefinitionEditorStructureTabId);
	InTabManager->UnregisterTabSpawner(DefinitionEditorDetailsTabId);
}

FName FRigMapperDefinitionEditorToolkit::GetToolkitFName() const
{
	return FName("RigMapperDefinitionEditor");
}

FText FRigMapperDefinitionEditorToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("RigMapperDefinitionEditorToolkitBaseToolkitName", "Rig Mapper Definition Editor");
}

FString FRigMapperDefinitionEditorToolkit::GetWorldCentricTabPrefix() const
{
	return "Rig Mapper Definition ";
}

FLinearColor FRigMapperDefinitionEditorToolkit::GetWorldCentricTabColorScale() const
{
	return FLinearColor( 0.0f, 0.1f, 0.2f, 0.5f );
}

TSharedRef<SDockTab> FRigMapperDefinitionEditorToolkit::SpawnGraphTab(const FSpawnTabArgs& SpawnTabArgs)
{
	// todo: search and replace (easy rename inputs, outputs and features)
	// todo: error log
	GraphEditor = SNew(SRigMapperDefinitionGraphEditor, Definition);

	GraphEditor->OnSelectionChanged.BindRaw(this, &FRigMapperDefinitionEditorToolkit::HandleGraphSelectionChanged);

	Definition->OnRigMapperDefinitionUpdated.AddRaw(this, &FRigMapperDefinitionEditorToolkit::HandleRigMapperDefinitionLoaded);
	
	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
	.TabColorScale(GetTabColorScale())
	.Label(LOCTEXT("RigMapperDefinitionEditorToolkitGraphTab", "Graph"))
	[
		GraphEditor.ToSharedRef()
	];
	
	return DockTab;
}

void FRigMapperDefinitionEditorToolkit::HandleRigMapperDefinitionLoaded()
{
	if (GraphEditor)
	{
		GraphEditor->RebuildGraph();
	}
	if (StructureView)
	{
		StructureView->RebuildTree();
	}
	if (FeatureDetailsView)
	{
		FeatureDetailsView->SetStructureData(nullptr);
	}
	for (FRigMapperFeature& Feature : Definition->Features.WeightedSums)
	{
		Feature.InitializeDetails();
	}	
}

TSharedRef<IDetailCustomization> FRigMapperDefinitionEditorToolkit::FDetailsViewCustomization::MakeInstance()
{
	return MakeShared<FDetailsViewCustomization>();
}

void FRigMapperDefinitionEditorToolkit::FDetailsViewCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayout.GetObjectsBeingCustomized(Objects);
	
	DetailLayout.EditCategory("Animation|Rig Mapper", LOCTEXT("RigMapperDefinitionElements", "Elements"));
	DetailLayout.HideCategory("Animation");
	DetailLayout.HideCategory("Rig Mapper");
}

TSharedRef<SDockTab> FRigMapperDefinitionEditorToolkit::SpawnDetailsTab(const FSpawnTabArgs& SpawnTabArgs)
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	
	FDetailsViewArgs DetailsViewArgs;
	{
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
		DetailsViewArgs.bShowOptions = false;
		DetailsViewArgs.bAllowMultipleTopLevelObjects = true;
		DetailsViewArgs.bShowKeyablePropertiesOption = false;
		DetailsViewArgs.bShowModifiedPropertiesOption = false;
		DetailsViewArgs.bAllowFavoriteSystem = false;
		DetailsViewArgs.bShowAnimatedPropertiesOption = false;
	}

	FStructureDetailsViewArgs StructureViewArgs;
	{
		StructureViewArgs.bShowObjects = true;
		StructureViewArgs.bShowAssets = true;
		StructureViewArgs.bShowClasses = true;
		StructureViewArgs.bShowInterfaces = true;
	}

	FeatureDetailsView = PropertyModule.CreateStructureDetailView(DetailsViewArgs, StructureViewArgs, nullptr);

	if (Definition)
	{
		Definition->SetFlags(RF_Transactional);
	}

	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
	.TabColorScale(GetTabColorScale())
	.Label(LOCTEXT("RigMapperDefinitionEditorToolkitDetailsTab", "Details"))
	[
		FeatureDetailsView->GetWidget().ToSharedRef()
	];
		
	return DockTab;
}

TSharedRef<SDockTab> FRigMapperDefinitionEditorToolkit::SpawnStructureTab(const FSpawnTabArgs& SpawnTabArgs)
{
	StructureView = SNew(SRigMapperDefinitionStructureView, Definition);
	StructureView->OnSelectionChanged.BindRaw(this, &FRigMapperDefinitionEditorToolkit::HandleStructureSelectionChanged);
		
	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
	.TabColorScale(GetTabColorScale())
	.Label(LOCTEXT("RigMapperDefinitionEditorToolkitStructureTab", "Structure"))
	[
		StructureView.ToSharedRef()
	];

	return DockTab;
}


bool FRigMapperDefinitionEditorToolkit::HandleIsPropertyVisible(const FPropertyAndParent& PropertyAndParent)
{
	const int32 ArrayIndex = PropertyAndParent.ArrayIndex;
	const FName PropertyName = PropertyAndParent.Property.GetFName();
	
	if (StructureView->IsSelectionEmpty())
	{
		return true;
	}
	
	if (PropertyAndParent.ParentProperties.Num() > 2)
	{
		return true;
	}
	
	// TODO: turn off visibility logic in the Details Panel for now (MH-13360) as considered confusing to users; we may revisit this
	//if (PropertyNameToNodeTypeMapping.Contains(PropertyName))
	//{
	//	return StructureView->IsNodeOrChildSelected(PropertyNameToNodeTypeMapping[PropertyName], ArrayIndex);
	//}
	return true;
}

void FRigMapperDefinitionEditorToolkit::HandleFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent)
{
	FPropertyChangedEvent Event = PropertyChangedEvent;
	Event.ObjectIteratorIndex = 0;
	
	const EPropertyChangeType::Type ChangeType = Event.ChangeType;
	const FName PropertyName = Event.GetPropertyName();
	const FName ParentName = Event.GetMemberPropertyName();
	const FName InputName = GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Inputs);
	const FName OutputName = GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Outputs);
	const FName FeaturesName = GET_MEMBER_NAME_CHECKED(URigMapperDefinition, Features);
	
	const FName NullOutputName = GET_MEMBER_NAME_CHECKED(URigMapperDefinition, NullOutputs);

	const bool bInput = PropertyName == InputName && ParentName == InputName;
	const bool bOutput = !bInput && (PropertyName == OutputName || PropertyName == OutputName.ToString() + TEXT("_Key")) && ParentName == OutputName; // PropertyName will be Outputs_Key if renaming an output
	const bool bName = !bInput && !bOutput && PropertyName == GET_MEMBER_NAME_CHECKED(FRigMapperFeature, Name);
	const bool bFeaturesChildProperty = ParentName == FeaturesName;
	const bool bSelectNew = (ChangeType == EPropertyChangeType::Duplicate || ChangeType == EPropertyChangeType::ArrayAdd);
	const bool bNullOutput = PropertyName == NullOutputName && ParentName == NullOutputName;
	const bool bRename = ChangeType == EPropertyChangeType::ValueSet && (bInput || bOutput || bName || bFeaturesChildProperty || bNullOutput);
	
	//GraphEditor->RebuildGraph();
	StructureView->RebuildTree();	
	if (bSelectNew || bRename)
	{
		if (bInput)
		{
			int32 InputIndex = Event.GetArrayIndex(PropertyName.ToString());
			if (Definition->Inputs.IsValidIndex(InputIndex))
			{
				StructureView->SelectNode(Definition->Inputs[InputIndex], ERigMapperFeatureType::Input, true);
				GraphEditor->SelectNodes({ Definition->Inputs[InputIndex] }, {}, {}, {});
			}
		}
		else if (bOutput)
		{
			int32 OutputIndex = Event.GetArrayIndex(PropertyName.ToString());
			TArray<FString> OutputsInOrder;
			Definition->Outputs.GenerateKeyArray(OutputsInOrder);
			if (OutputsInOrder.IsValidIndex(OutputIndex))
			{
				StructureView->SelectNode(OutputsInOrder[OutputIndex], ERigMapperFeatureType::Output, true);
				GraphEditor->SelectNodes({}, {}, { OutputsInOrder[OutputIndex] }, {});
			}
		}
		if (bNullOutput)
		{
			int32 NullOutputIndex = Event.GetArrayIndex(PropertyName.ToString());
			if (Definition->NullOutputs.IsValidIndex(NullOutputIndex))
			{
				StructureView->SelectNode(Definition->NullOutputs[NullOutputIndex], ERigMapperFeatureType::NullOutput, true);
				GraphEditor->SelectNodes({ Definition->NullOutputs[NullOutputIndex] }, {}, {}, {});
			}
		}
		else if (bFeaturesChildProperty)
		{
			if (const int32 MultiplyIndex = Event.GetArrayIndex(GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, Multiply).ToString()); MultiplyIndex != INDEX_NONE)
			{
				StructureView->SelectNode(Definition->Features.Multiply[MultiplyIndex].Name, ERigMapperFeatureType::Multiply, true);
				GraphEditor->SelectNodes({}, { Definition->Features.Multiply[MultiplyIndex].Name }, {}, {});
			}
			else if (const int32 WsIndex = Event.GetArrayIndex(GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, WeightedSums).ToString()); WsIndex != INDEX_NONE)
			{
				StructureView->SelectNode(Definition->Features.WeightedSums[WsIndex].Name, ERigMapperFeatureType::WeightedSum, true);
				GraphEditor->SelectNodes({}, { Definition->Features.WeightedSums[WsIndex].Name }, { }, {});
			}
			else if (const int32 SdkIndex = Event.GetArrayIndex(GET_MEMBER_NAME_CHECKED(FRigMapperFeatureDefinitions, SDKs).ToString()); SdkIndex != INDEX_NONE)
			{
				StructureView->SelectNode(Definition->Features.SDKs[SdkIndex].Name, ERigMapperFeatureType::SDK, true);
				GraphEditor->SelectNodes({}, { Definition->Features.SDKs[SdkIndex].Name }, {}, {});
			}
		}
	}

	// todo: restore selection
	
	// todo: remove from selection if even remove / clear
}

void FRigMapperDefinitionEditorToolkit::HandleGraphSelectionChanged(const TSet<UObject*>& Nodes)
{
	if (!StructureView || !FeatureDetailsView)
	{
		return;
	}

	StructureView->ClearSelection();
	FeatureDetailsView->SetStructureData(nullptr);
	for (const UObject* ObjectNode : Nodes)
	{
		if (const URigMapperDefinitionEditorGraphNode* Node = Cast<URigMapperDefinitionEditorGraphNode>(ObjectNode))
		{
			StructureView->SelectNode(Node->GetNodeName(), Node->GetNodeType(), true /*Is selected*/);
			if (Nodes.Num() == 1)
			{
				SetFeatureDetailsView(Node);
			}					
		}
	}
	
	//DetailsView->ForceRefresh();
}

void FRigMapperDefinitionEditorToolkit::HandleStructureSelectionChanged(ESelectInfo::Type SelectInfo, TArray<FString> SelectedInputs, TArray<FString> SelectedFeatures, TArray<FString> SelectedOutputs, TArray<FString> SelectedNullOutputs)
{
	//DetailsView->ForceRefresh();

	if (SelectInfo != ESelectInfo::Direct)
	{
		GraphEditor->SelectNodes(SelectedInputs, SelectedFeatures, SelectedOutputs, SelectedNullOutputs);
	};
}

void FRigMapperDefinitionEditorToolkit::SetFeatureDetailsView(const URigMapperDefinitionEditorGraphNode* InNode)
{
	TObjectPtr<URigMapperDefinitionEditorGraphNode> Node = ConstCast<const URigMapperDefinitionEditorGraphNode>(InNode);
	if (!Node || !Node->GetNodeFeature())
	{
		return;
	}

	if (Node->GetNodeType() == ERigMapperFeatureType::SDK)
	{
		const TSharedPtr<FStructOnScope> SdkStructure = MakeShared<FStructOnScope>(FRigMapperSdkFeature::StaticStruct(), reinterpret_cast<uint8*>(Node->GetNodeFeature()));
		FeatureDetailsView->SetStructureData(SdkStructure);
	}
	else if (Node->GetNodeType() == ERigMapperFeatureType::WeightedSum)
	{
		const TSharedPtr<FStructOnScope> WsStructure = MakeShared<FStructOnScope>(FRigMapperWsFeature::StaticStruct(), reinterpret_cast<uint8*>(Node->GetNodeFeature()));
		FeatureDetailsView->SetStructureData(WsStructure);
	}
	else if (Node->GetNodeType() == ERigMapperFeatureType::Multiply)
	{
		const TSharedPtr<FStructOnScope> MultiplyStructure = MakeShared<FStructOnScope>(FRigMapperMultiplyFeature::StaticStruct(), reinterpret_cast<uint8*>(Node->GetNodeFeature()));
		FeatureDetailsView->SetStructureData(MultiplyStructure);
	}
	else if (Node->GetNodeType() == ERigMapperFeatureType::Output)
	{
		const TSharedPtr<FStructOnScope> OutputStructure = MakeShared<FStructOnScope>(FRigMapperOutputFeature::StaticStruct(), reinterpret_cast<uint8*>(Node->GetNodeFeature()));
		FeatureDetailsView->SetStructureData(OutputStructure);
	}
	else if (Node->GetNodeType() == ERigMapperFeatureType::Input || Node->GetNodeType() == ERigMapperFeatureType::NullOutput)
	{
		const TSharedPtr<FStructOnScope> FeatureStructure = MakeShared<FStructOnScope>(FRigMapperFeature::StaticStruct(), reinterpret_cast<uint8*>(Node->GetNodeFeature()));
		FeatureDetailsView->SetStructureData(FeatureStructure);
	}			
	FeatureDetailsView->GetOnFinishedChangingPropertiesDelegate().Clear();
	FeatureDetailsView->GetOnFinishedChangingPropertiesDelegate().AddRaw(this, &FRigMapperDefinitionEditorToolkit::HandleFinishedChangingFeatureProperties, TWeakObjectPtr<URigMapperDefinitionEditorGraphNode>(Node.Get()));	
}

void FRigMapperDefinitionEditorToolkit::HandleFinishedChangingFeatureProperties(const FPropertyChangedEvent& InPropertyChangedEvent, TWeakObjectPtr<URigMapperDefinitionEditorGraphNode> InNode)
{
	if (InNode.IsValid())
	{
		InNode->UpdateNodeFromFeature(InPropertyChangedEvent);
		GraphEditor->RefreshGraphNode(InNode.Get());
	}	

}

#undef LOCTEXT_NAMESPACE