// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class FileSystemToolsetTests : ModuleRules
{
	public FileSystemToolsetTests(ReadOnlyTargetRules Target) : base(Target)
	{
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
