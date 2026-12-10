// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class DNA3Editor : ModuleRules
	{
		public DNA3Editor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"UnrealEd",
					"EditorSubsystem",
					"AsyncFunctionResult",
					"DNA3Module",
					"RL5Module",
					"DNA3Lib"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					"EditorFramework",
					"AssetDefinition",
					"PropertyEditor",
					"DetailCustomizations",
					"EditorWidgets",
					"DeveloperSettings",
					"AssetRegistry",
					"AssetTools",
					"ContentBrowserData",
					"SharedSettingsWidgets",
					"Slate",
					"SlateCore",
					"MainFrame",
					"RigLogicLib",
					"RL5Lib",
					"InputCore"
				}
			);

			PrivateIncludePathModuleNames.Add("TargetPlatform");
		}
	}
}
