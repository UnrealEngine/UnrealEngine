// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TextureGraphToolset : ModuleRules
{
	public TextureGraphToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ToolsetRegistry",
			"TextureGraph",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"AssetTools",
			"AssetRegistry",
			"TextureGraphEditor",
			"TextureGraphEngine",
			"EditorScriptingUtilities",
			"ImageCore",
		});
	}
}
