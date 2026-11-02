// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class FileSystemToolsetTests : ModuleRules
{
	public FileSystemToolsetTests(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("FileSystemToolset"), "Private"));

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetTools",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"DevHttp",
				"Engine",
				"FileSystemToolset",
				"Projects",
				"Sockets",
				"ToolsetCore",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
			}
		);
	}
}
