// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestHub : ModuleRules
{
	public ModularTestHub(ReadOnlyTargetRules Target) : base(Target)
	{
		// LaunchEngineLoop dependencies
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AssetRegistry",
				"BuildSettings",
				"Core",
				"CoreUObject",
				"DesktopPlatform",
				"Engine",
				"MainLoop",
				"InputCore",
				"InstallBundleManager",
				"MediaUtils",
				"Messaging",
				"MoviePlayer",
				"MoviePlayerProxy",
				"Projects",
				"PreLoadScreen",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"TraceLog",
				"ProfileVisualizer"
			}
		);

		// LaunchEngineLoop IncludePath dependencies
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"Launch",
				"AutomationWorker",
				"AutomationController",
				"AutomationTest",
				"DerivedDataCache",
				"HeadMountedDisplay",
				"MRMesh",
				"SlateRHIRenderer",
				"SlateNullRenderer",
			}
		);

		// LaunchEngineLoop editor dependencies
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"PropertyEditor",
				"DerivedDataCache",
				"ToolWidgets",
				"UnrealEd"
			});

		// Main frame provider: the hub seeds the editor root window without spawning the LevelEditor tab.
		PrivateDependencyModuleNames.Add("MainFrame");

		// The hub opens projects without being their editor; build the editor-executable handoff out.
		PrivateDefinitions.Add("UE_ALLOW_EDITOR_EXECUTABLE_HANDOFF=0");
	}
}
