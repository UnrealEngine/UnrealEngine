// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorDataStorageToolset : ModuleRules
{
	public EditorDataStorageToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Json",
			"JsonUtilities",
			"RenderCore",
			"Slate",
			"SlateCore",
			"ToolsetRegistry",
			"ToolsetRegistryEditor",
			"TypedElementFramework",
			"UMG",
		});
	}
}
