// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolset.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "IPythonScriptPlugin.h"
#include "LevelEditor.h"
#include "Math/Axis.h"
#include "Misc/AxisDisplayInfo.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/ObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SWindow.h"

#include "AIAssistant.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantWebBrowser.h"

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

	if (AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward)
	{
		const IConsoleVariable* CVarEnableLUFSpatialConversion =
			IConsoleManager::Get().FindConsoleVariable(TEXT("ToolsetRegistry.EnableLUFSpatialConversion"));
		if (CVarEnableLUFSpatialConversion && CVarEnableLUFSpatialConversion->GetBool())
		{
			EngineTips.Add(TEXT(
				"The editor is in LUF (Left-Up-Forward, the Verse/UEFN coordinate convention) mode. "
				"Describe and expect positions and rotations in LUF terms, matching what the user "
				"sees -- tool calls already handle the conversion to and from the engine's native "
				"coordinates."));
		}
		else
		{
			EngineTips.Add(TEXT(
				"The editor is displaying positions and rotations to the user in LUF (Left-Up-Forward, "
				"the Verse/UEFN coordinate convention), but tool calls do not convert: they still take "
				"and return the engine's native XYZ (Forward-Right-Up) coordinates directly, so "
				"translate to/from LUF yourself when describing them to the user."));
		}
	}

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

	// Asset editors own a sub-tab-manager that we can find via the host window.
	const TSharedPtr<FTabManager> HostTabManager = FGlobalTabmanager::Get()->GetSubTabManagerForWindow(HostWindow);
	if (UAssetEditorSubsystem* AssetEditorSubsystem =
			HostTabManager.IsValid() ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr)
	{
		for (UObject* ThisEditedAsset : AssetEditorSubsystem->GetAllEditedAssets())
		{
			IAssetEditorInstance* ThisEditor = AssetEditorSubsystem->FindEditorForAsset(ThisEditedAsset, false);
			if (ThisEditor && ThisEditor->GetAssociatedTabManager() == HostTabManager)
			{
				FAIAssistantDockContext DockContext;
				DockContext.Asset = ThisEditedAsset;
				DockContext.ToolkitName = ThisEditor->GetEditorName().ToString();
				return DockContext;
			}
		}
	}

	// The level editor is a special case: its tab is not an asset editor, so match its window directly.
	if (FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
	{
		if (TSharedPtr<SDockTab> LevelEditorTab = LevelEditorModule->GetLevelEditorInstanceTab().Pin())
		{
			if (FSlateApplication::Get().FindWidgetWindow(LevelEditorTab.ToSharedRef()) == HostWindow)
			{
				if (UObject* World = GEditor->GetEditorWorldContext().World())
				{
					FAIAssistantDockContext DockContext;
					DockContext.Asset = World;
					DockContext.ToolkitName = TEXT("Level Editor");
					return DockContext;
				}
			}
		}
	}

	return FAIAssistantDockContext();
}
