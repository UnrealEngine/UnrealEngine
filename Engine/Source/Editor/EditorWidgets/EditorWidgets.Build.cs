// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class EditorWidgets : ModuleRules
{
	public EditorWidgets(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PrivateIncludePathModuleNames.AddRange([
			"AssetRegistry",
			"AssetTools",
			"MainFrame",
			"UnrealEd",
		]);

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"CoreUObject",
				"ToolWidgets",
				"EditorConfig",
				"AssetDefinition",
			}
		);

		PrivateDependencyModuleNames.AddRange([
				"EditorFramework",
		]);

		DynamicallyLoadedModuleNames.Add("AssetRegistry");
	}
}
