// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolset.h"

#include "BlueprintEditor.h"
#include "EdGraphUtilities.h"
#include "IMaterialEditor.h"
#include "IPythonScriptPlugin.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "MaterialGraph/MaterialGraph.h"
#include "Materials/Material.h"
#include "UObject/ObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"

#include "AIAssistant.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantSlateQuerierUtils.h"
#include "AIAssistantSlateQuerierUtilsTypeSearch.h"
#include "AIAssistantWebBrowser.h"

using namespace UE::AIAssistant::SlateQuerier;

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIAssistantToolset)


FString UAIAssistantToolset::GetProjectContext()
{
	FString CombinedContext;
	const UAIAssistantContextProject* ProjectSettings = GetDefault<UAIAssistantContextProject>();
	if (ProjectSettings && !ProjectSettings->Prompt.IsEmpty())
	{
		CombinedContext += ProjectSettings->Prompt;		
	}
	const UAIAssistantContextUser* UserSettings = GetDefault<UAIAssistantContextUser>();
	if (UserSettings && !UserSettings->Prompt.IsEmpty())
	{
		if (!CombinedContext.IsEmpty())
		{			
			CombinedContext += FString(TEXT("\n"));
		}
		CombinedContext += UserSettings->Prompt;		
	}
	return CombinedContext;
}

FAIAssistantDockContext UAIAssistantToolset::GetDockedContext()
{
	TSharedPtr<SAIAssistantWebBrowser> BrowserWidget =
		UAIAssistantSubsystem::GetAIAssistantModule().GetAIAssistantWebBrowserWidget();
	if (!BrowserWidget)
	{
		return FAIAssistantDockContext();
	}

	// Walk up the widget hierarchy until we encounter an asset editor.
	TSharedPtr<SWidget> Current = BrowserWidget;
	TSharedPtr<SWidget> StandaloneAssetEditorHost;
	while (Current)
	{
		if (Current->GetTypeAsString() == "SStandaloneAssetEditorToolkitHost")
		{
			StandaloneAssetEditorHost = Current;
			break;
		}
		Current = Current->GetParentWidget();
	}

	// If we found an asset editor, we'll try drill down through the tab system to get the asset editor.
	if (StandaloneAssetEditorHost)
	{
		TArray<TSharedRef<SWidget>> TabStacks;
		Utility::FindChildWidgetsOfType(TabStacks, StandaloneAssetEditorHost, "SDockingTabStack");
		for (auto& ThisTabStack : TabStacks)
		{
			TArray<TSharedRef<SWidget>> DockTabs;
			Utility::FindChildWidgetsOfType(DockTabs, ThisTabStack.ToSharedPtr(), "SDockTab");

			for (auto& ThisTab : DockTabs)
			{
				TSharedRef<SDockTab> ThisTabCast = StaticCastSharedRef<SDockTab>(ThisTab);
				if (ThisTabCast->IsForeground())
				{
					TSharedPtr<FTabManager> PickedWidgetTabManager = ThisTabCast->GetTabManagerPtr();

					if (PickedWidgetTabManager.IsValid())
					{
						UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
						TArray<UObject*> AllEditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
						for (auto& ThisEditedAsset : AllEditedAssets)
						{
							IAssetEditorInstance* ThisEditor = AssetEditorSubsystem->FindEditorForAsset(ThisEditedAsset, false);
							if (ThisEditor && ThisEditor->GetAssociatedTabManager() == PickedWidgetTabManager)
							{
								// This per-asset logic is not ideal, but it's the best we can do with the current AssetEditorInterface.
								// If/when the asset editor interface is improved, we can simplify this logic.
								FAIAssistantDockContext AssetInfo;
								AssetInfo.Asset = ThisEditedAsset;
								FGraphPanelSelectionSet SelectedNodes;
								if (ThisEditedAsset->IsA<UBlueprint>())
								{
									FBlueprintEditor* BlueprintEditor = static_cast<FBlueprintEditor*>(ThisEditor);
									AssetInfo.Graph = BlueprintEditor->GetFocusedGraph();
									SelectedNodes = BlueprintEditor->GetSelectedNodes();
								}
								else if (UMaterial* Material = Cast<UMaterial>(ThisEditedAsset))
								{
									IMaterialEditor* MaterialEditor = static_cast<IMaterialEditor*>(ThisEditor);
									AssetInfo.Graph = Material->MaterialGraph.Get();
									SelectedNodes = MaterialEditor->GetSelectedNodes();
								}
								for (auto& Node : SelectedNodes)
								{
									if (UEdGraphNode* GraphNode = Cast<UEdGraphNode>(Node))
									{
										AssetInfo.SelectedNodes.Add(GraphNode);
									}
								}
								return AssetInfo;
							}
						}
					}
				}
			}
		}
	}

	return FAIAssistantDockContext();
}

FString UAIAssistantToolset::GraphToText(const FAIAssistantDockContext& DockContext)
{
	FString ExportedText;
	if (DockContext.Graph)
	{
		TArray<TObjectPtr<UEdGraphNode>> SelectedNodes = DockContext.SelectedNodes.Num() > 0 ? DockContext.SelectedNodes : DockContext.Graph->Nodes;

		TSet<UObject*> NodesToExport;
		for (const auto& Node : SelectedNodes)
		{
			NodesToExport.Add(Node.Get());
		}		
		FEdGraphUtilities::ExportNodesToText(NodesToExport, ExportedText);
	}
	return ExportedText;
}
