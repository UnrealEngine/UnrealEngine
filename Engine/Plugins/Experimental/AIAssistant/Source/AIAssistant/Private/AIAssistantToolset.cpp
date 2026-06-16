// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolset.h"

#include "BlueprintEditor.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "EdGraphUtilities.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "IContentBrowserSingleton.h"
#include "IDetailsView.h"
#include "IMaterialEditor.h"
#include "IPythonScriptPlugin.h"
#include "LevelEditor.h"
#include "MaterialGraph/MaterialGraph.h"
#include "Materials/Material.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "UObject/ObjectPtr.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SWindow.h"

#include "AIAssistant.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantSlateQuerierUtils.h"
#include "AIAssistantSlateQuerierUtilsTypeSearch.h"
#include "AIAssistantWebBrowser.h"

using namespace UE::AIAssistant::SlateQuerier;

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIAssistantToolset)


FAIAssistantContext UAIAssistantToolset::GetProjectContext()
{
	FAIAssistantContext CombinedContext;

	TArray<FString> EngineTips({
		TEXT("Folder paths always need to end in /"),
		TEXT("100 units is 1 meter"),
		TEXT("Screen space coordinates are normalized coordinates where 0, 0 is the upper left corner "
			 "and 1, 1 is the lower right corner."),
		TEXT("Colors with a max of 1 are LDR. No max means HDR."),
		TEXT("If you aren't sure what the user is referring to, try to see what they have selected."),
		TEXT("Class refPath is the full soft class path e.g. /Script/Engine.Actor."),
	});

	CombinedContext.UnrealContext = FString::Join(EngineTips, TEXT("\n"));

	const UAIAssistantContextProject* ProjectSettings = GetDefault<UAIAssistantContextProject>();
	if (ProjectSettings)
	{
		CombinedContext.ProjectContext = ProjectSettings->Prompt;		
	}
	const UAIAssistantContextUser* UserSettings = GetDefault<UAIAssistantContextUser>();
	if (UserSettings)
	{
		CombinedContext.UserContext = UserSettings->Prompt;		
	}
	return CombinedContext;
}

FAIAssistantDockContext UAIAssistantToolset::GetDockedContext()
{
	TSharedPtr<SAIAssistantWebBrowser> BrowserWidget =
		UAIAssistantSubsystem::GetAIAssistantModule().GetAIAssistantWebBrowserWidget();
	if (!BrowserWidget || !GEditor)
	{
		return FAIAssistantDockContext();
	}

	// The assistant lives in a panel drawer that each docking area builds and owns. FindWidgetWindow
	// returns null when the drawer is closed (the browser is detached), i.e. the assistant isn't docked.
	TSharedPtr<SWindow> HostWindow = FSlateApplication::Get().FindWidgetWindow(BrowserWidget.ToSharedRef());
	if (!HostWindow)
	{
		return FAIAssistantDockContext();
	}

	return GetDockedContextForWindow(HostWindow.ToSharedRef());
}

FAIAssistantDockContext UAIAssistantToolset::GetDockedContextForWindow(const TSharedRef<SWindow>& HostWindow)
{
	if (!GEditor)
	{
		return FAIAssistantDockContext();
	}

	FAIAssistantDockContext DockContext;
	bool bDocked = false;

	// Asset editors use sub-tab-manager which we can find via the window
	const TSharedPtr<FTabManager> HostTabManager = FGlobalTabmanager::Get()->GetSubTabManagerForWindow(HostWindow);
	UAssetEditorSubsystem* AssetEditorSubsystem = HostTabManager.IsValid() ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (AssetEditorSubsystem)
	{
		for (UObject* ThisEditedAsset : AssetEditorSubsystem->GetAllEditedAssets())
		{
			IAssetEditorInstance* ThisEditor = AssetEditorSubsystem->FindEditorForAsset(ThisEditedAsset, false);
			if (!ThisEditor || ThisEditor->GetAssociatedTabManager() != HostTabManager)
			{
				continue;
			}

			// This per-asset logic is not ideal, but it's the best we can do with the current AssetEditorInterface.
			// If/when the asset editor interface is improved, we can simplify this logic.
			DockContext.Asset = ThisEditedAsset;
			FGraphPanelSelectionSet SelectedNodes;
			if (UWidgetBlueprint* WidgetBP = Cast<UWidgetBlueprint>(ThisEditedAsset))
			{
				FWidgetBlueprintEditor* WidgetEditor = static_cast<FWidgetBlueprintEditor*>(ThisEditor);
				DockContext.Graph = WidgetEditor->GetFocusedGraph();
				SelectedNodes = WidgetEditor->GetSelectedNodes();
				for (const FWidgetReference& Ref : WidgetEditor->GetSelectedWidgets())
				{
					if (Ref.IsValid())
					{
						if (UWidget* Template = Ref.GetTemplate())
						{
							DockContext.SelectedObjects.Add(Template);
						}
					}
				}
			}
			else if (ThisEditedAsset->IsA<UBlueprint>())
			{
				FBlueprintEditor* BlueprintEditor = static_cast<FBlueprintEditor*>(ThisEditor);
				DockContext.Graph = BlueprintEditor->GetFocusedGraph();
				SelectedNodes = BlueprintEditor->GetSelectedNodes();
			}
			else if (UMaterial* Material = Cast<UMaterial>(ThisEditedAsset))
			{
				IMaterialEditor* MaterialEditor = static_cast<IMaterialEditor*>(ThisEditor);
				DockContext.Graph = Material->MaterialGraph.Get();
				SelectedNodes = MaterialEditor->GetSelectedNodes();
			}
			for (auto& Node : SelectedNodes)
			{
				if (UEdGraphNode* GraphNode = Cast<UEdGraphNode>(Node))
				{
					DockContext.SelectedObjects.Add(GraphNode);
				}
			}

			bDocked = true;
			break;
		}
	}

	// The level editor is a special case which we handle here
	if (!bDocked)
	{
		if (FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			if (TSharedPtr<SDockTab> LevelEditorTab = LevelEditorModule->GetLevelEditorInstanceTab().Pin())
			{
				if (FSlateApplication::Get().FindWidgetWindow(LevelEditorTab.ToSharedRef()) == HostWindow)
				{

					DockContext.Asset = GEditor->GetEditorWorldContext().World();
					bDocked = DockContext.Asset != nullptr;
				}
			}
		}
	}

	if (!bDocked)
	{
		return FAIAssistantDockContext();
	}

	// Selection context shared by every docked editor: the details panels shown in the assistant's window, plus the global level-actor and content-browser selections.
	TArray<TSharedRef<SWidget>> DetailsViewWidgets;
	Utility::FindChildWidgetsOfType(DetailsViewWidgets, HostWindow, "SDetailsView");
	for (const TSharedRef<SWidget>& DetailsWidget : DetailsViewWidgets)
	{
		TSharedRef<IDetailsView> DetailsView = StaticCastSharedRef<IDetailsView>(DetailsWidget);
		for (const TWeakObjectPtr<UObject>& WeakObj : DetailsView->GetSelectedObjects())
		{
			if (UObject* Obj = WeakObj.Get())
			{
				DockContext.SelectedObjects.Add(Obj);
			}
		}
	}

	if (UEditorActorSubsystem* EditorActorSubsystem = GEditor->GetEditorSubsystem<UEditorActorSubsystem>())
	{
		for (AActor* Actor : EditorActorSubsystem->GetSelectedLevelActors())
		{
			DockContext.SelectedObjects.Add(Actor);
		}
	}

	TArray<FAssetData> SelectedAssets;
	IContentBrowserSingleton::Get().GetSelectedAssets(SelectedAssets);
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (UObject* LoadedAsset = AssetData.FastGetAsset(/*bLoad=*/false))
		{
			DockContext.SelectedObjects.Add(LoadedAsset);
		}
	}

	return DockContext;
}
