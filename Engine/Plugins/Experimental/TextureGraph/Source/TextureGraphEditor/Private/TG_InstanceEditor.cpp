// Copyright Epic Games, Inc. All Rights Reserved.
#include "TG_InstanceEditor.h"
#include "Misc/MessageDialog.h"

#include "TextureGraphEditorModule.h"
#include "TextureGraph.h"
#include "TG_EditorTabs.h"
#include "STG_EditorViewport.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DetailsViewArgs.h"
#include "Editor.h"

#include "Framework/Application/SlateApplication.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include <Toolkits/AssetEditorToolkit.h>

#include "EdGraph/TG_EditorErrorReporter.h"
#include "Model/Mix/MixInterface.h"
#include "UObject/MetaData.h"
#include "UObject/ObjectSaveContext.h"
#include "TG_Exporter.h"
DEFINE_LOG_CATEGORY(LogTextureGraphInstanceEditor);
#define LOCTEXT_NAMESPACE "TG_InstanceEditor"

void FTG_InstanceEditor::RefreshViewport()
{
	InstanceImpl->RefreshViewport();
}

void FTG_InstanceEditor::RefreshTool()
{
	RefreshViewport();
}
void FTG_InstanceEditor::SetMesh(class UMeshComponent* InPreviewMesh, class UWorld* InWorld)
{
	// TextureGraphInstance->SetEditorMesh(Cast<UStaticMeshComponent>(InPreviewMesh), InWorld).then([this]()
	// 	{
	// 		InstanceImpl->GetEditorViewport()->InitRenderModes(TextureGraphInstance);
	// 	});
}

void FTG_InstanceEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_TG_Editor", "Texture Graph Instance Editor"));
	auto WorkspaceMenuCategoryRef = WorkspaceMenuCategory.ToSharedRef();

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(FTG_EditorTabs::PropertiesTabId, FOnSpawnTab::CreateSP(this, &FTG_InstanceEditor::SpawnTab_TG_Properties))
		.SetDisplayName(LOCTEXT("DetailsTab", "Details"))
		.SetGroup( WorkspaceMenuCategoryRef )
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
	
	InstanceImpl->RegisterTabSpawners(InTabManager);
}

void FTG_InstanceEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	InstanceImpl->UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner(FTG_EditorTabs::PropertiesTabId);
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
}
TSharedRef<SDockTab> FTG_InstanceEditor::SpawnTab_TG_Properties(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == FTG_EditorTabs::PropertiesTabId);

	TSharedPtr<SDockTab> DetailsTab = SNew(SDockTab)
		[
			DetailsView.ToSharedRef()
		];
	return DetailsTab.ToSharedRef();
}

void FTG_InstanceEditor::OnTextureGraphPreSave(UObject* Object, FObjectPreSaveContext SaveContext)
{
	if (TextureGraphInstance == Object)
		TextureGraphInstance->TriggerUpdate(false);
}

void FTG_InstanceEditor::InitEditor(const EToolkitMode::Type Mode, const TSharedPtr< class IToolkitHost >& InitToolkitHost, UTextureGraphInstance* InTextureGraph)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	// Initialize the TextureGraphInstance to create the runtime graph
	if (InTextureGraph)
	{
		InTextureGraph->Initialize();
	}
	
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bShowObjectLabel = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = this;
	DetailsViewArgs.ColumnWidth = 0.70;
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	
	InstanceImpl = MakeUnique<FTG_InstanceImpl>();
	InstanceImpl->Initialize();

	TextureGraphInstance = InTextureGraph;
	FAssetEditorToolkit::InitAssetEditor(Mode, InitToolkitHost, TG_EditorAppIdentifier, InstanceImpl->GetDefaultLayout(), /*bCreateDefaultToolbar*/ true, /*bCreateDefaultStandaloneMenu*/ true, InTextureGraph);
    
	InstanceImpl->SetTextureGraphToExport(InTextureGraph);
	
	DetailsView->SetObject(TextureGraphInstance, true);

// 	// Add analytics tag
// 	if (FEngineAnalytics::IsAvailable())
// 	{
// 		SessionStartTime = FDateTime::Now();
// 		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.TextureGraph.SessionStarted"));
// 	}
}

FTG_InstanceEditor::FTG_InstanceEditor()
{
}

FTG_InstanceEditor::~FTG_InstanceEditor()
{
	DetailsView.Reset();
	InstanceImpl.Reset();
	TextureGraphInstance = nullptr;
}

void FTG_InstanceEditor::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	if(PropertyThatChanged->GetName() == GET_MEMBER_NAME_CHECKED(UTextureGraphInstance, ParentTextureGraph))
	{
		TextureGraphInstance->SetParent(TextureGraphInstance->ParentTextureGraph);
		InstanceImpl->SetTextureGraphToExport(TextureGraphInstance);
	}
}

FLinearColor FTG_InstanceEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor(0.3f, 0.2f, 0.5f, 0.5f);
}

FName FTG_InstanceEditor::GetToolkitFName() const
{
	return FName("TG_Editor");
}

FText FTG_InstanceEditor::GetBaseToolkitName() const
{
	return LOCTEXT("AppLabel", "TG_ Editor");
}

FString FTG_InstanceEditor::GetWorldCentricTabPrefix() const
{
	return LOCTEXT("WorldCentricTabPrefix", "TG_ ").ToString();
}

void FTG_InstanceEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(TextureGraphInstance);
}

class UMixInterface* FTG_InstanceEditor::GetTextureGraphInterface() const
{
	return TextureGraphInstance;
}

void FTG_InstanceEditor::Tick(float DeltaTime)
{
	RefreshViewport();
}

TStatId FTG_InstanceEditor::GetStatId() const
{
	return TStatId();
}

FText FTG_InstanceEditor::GetOriginalObjectName() const
{
	return FText::FromString(GetEditingObjects()[0]->GetName());
}

void FTG_InstanceEditor::OnClose()
{
	// // Add analytics tag
	// if (FEngineAnalytics::IsAvailable())
	// {
	// 	TArray<FAnalyticsEventAttribute> Attributes;
	// 	Attributes.Add(FAnalyticsEventAttribute(TEXT("TimeActive.Seconds"),  (FDateTime::Now() - SessionStartTime).GetTotalSeconds()));
	// 			
	// 	// Send Analytics event 
	// 	FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.TextureGraph.SessionEnded"), Attributes);
	// 			
	// }
	if (TextureGraphInstance)
	{
		/// We need to flush any invalidations coming for this graph. This is because if the user decided to save
		/// graph on exit then this queues a mix update that never gets finished as the engine is being shutdown
		/// and results in a cleanup assertion in Device.cpp
		TextureGraphInstance->FlushInvalidations();
	}
	
	InstanceImpl = nullptr;
}

#undef LOCTEXT_NAMESPACE
