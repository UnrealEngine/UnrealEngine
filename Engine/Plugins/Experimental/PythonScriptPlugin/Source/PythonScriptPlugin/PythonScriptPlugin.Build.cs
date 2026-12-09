// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class PythonScriptPlugin : ModuleRules
	{
		public PythonScriptPlugin(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FPackageName::OnContentPathMounted and FPackageName::OnMountPointDismounted. Both events can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"AsyncFunctionResult",
					"Core",
					"CoreUObject",
					"Engine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Analytics",
					"AssetRegistry",
					"Projects",
					"Python3",
					"Slate",
					"SlateCore",
					"InputCore",
					"Sockets",
					"Networking",
					"Json",
					"DeveloperSettings"
				}
			);

			if (Target.bBuildEditor == true)
			{
				PrivateIncludePathModuleNames.AddRange([
					"MainFrame", // IMainFrameModule
				]);

				PublicDependencyModuleNames.AddRange(
					new string[] {
						"ToolMenus"
					}
				);

				PrivateDependencyModuleNames.AddRange(
					new string[] {
						"DesktopPlatform",
						"LevelEditor",
						"EditorFramework",
						"UnrealEd",
						"PropertyEditor",
						"EditorSubsystem",
						"BlueprintGraph",
						"AssetTools",
						"ContentBrowserData",
						"ContentBrowserFileDataSource",
						"SourceControl",
					}
				);
			}
		}
	}
}
