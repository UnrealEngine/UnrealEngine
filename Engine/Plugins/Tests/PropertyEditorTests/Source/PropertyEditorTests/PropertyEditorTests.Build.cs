// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PropertyEditorTests : ModuleRules
{
	public PropertyEditorTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"CQTest",
				"Engine",
				"InputCore",
				"PropertyEditor",
				"Slate",
				"SlateCore",
			}
		);

		PrivateIncludePathModuleNames.AddRange([
			"ClassViewer",
		]);
	}
}
