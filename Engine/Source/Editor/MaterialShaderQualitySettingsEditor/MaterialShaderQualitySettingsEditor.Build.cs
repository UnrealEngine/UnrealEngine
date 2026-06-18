// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MaterialShaderQualitySettingsEditor : ModuleRules
{
	public MaterialShaderQualitySettingsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"InputCore",
				"Slate",
				"SlateCore",
				"PropertyEditor",
				"TargetPlatform",
				"MaterialShaderQualitySettings",
			}
		);
	}
}
