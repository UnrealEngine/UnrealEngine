// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class BlueprintGraph : ModuleRules
{
	public BlueprintGraph(ReadOnlyTargetRules Target) : base(Target)
	{
		OverridePackageType = PackageOverrideType.EngineDeveloper;
		 
		PublicDependencyModuleNames.AddRange(
			new string[] { 
				"Core", 
				"CoreUObject", 
				"Engine",
                "InputCore",
				"Slate",
				"DeveloperSettings",
				"EditorFramework",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {

				"EditorStyle",
				"UnrealEd",
				"DeveloperToolSettings",
				"SlateCore",
                "PropertyEditor",
				"ToolMenus",
				"ToolWidgets",
				"EditorSubsystem",
				"UMG",
				"JsonObjectGraph",
				"AssetRegistry",
				"EngineSettings",
				"FieldNotification",
				"TypedElementFramework",
				"TypedElementRuntime",
				"HotReload",
				"Projects",
				"ScriptDisassembler",
			}
		);

		// we only 'need' live coding so that we can clear cached
		// native visibility information when a live coding event
		// occurs:
		if (Target.bWithLiveCoding)
		{
			PrivateDependencyModuleNames.Add("LiveCoding");
		}

		PublicIncludePathModuleNames.AddRange(
			[
				"ClassViewer",
			]
		);

		PrivateIncludePathModuleNames.AddRange(
			[
				"AssetTools",
				"Analytics",
				"Blutility",
				"LevelEditor",
			]
		);

		DynamicallyLoadedModuleNames.AddRange(
			[
				"AssetTools",
				"Blutility",
				"ClassViewer",
				"LevelEditor",
			]
		);
		
		// This module needs AutoRTFM so disable the auto-disable since its an editor module.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
