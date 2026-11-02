// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class KnowledgeBaseToolset : ModuleRules
{
	public KnowledgeBaseToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"ToolsetRegistry",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Engine",
			"Json",
			"KnowledgeBase",
			"ToolsetRegistryEditor",
		});
	}
}
