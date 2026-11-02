// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaToolset : ModuleRules
{
	public MediaToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"AsyncFunctionResult",
			"Core",
			"CoreUObject",
			"FileSystemToolset",
			"ToolsetCore",
			"ToolsetRegistry",
			"ImageCore",
			"ImageWrapper",
			"MediaToolsetVideo"
		});
	}
}
