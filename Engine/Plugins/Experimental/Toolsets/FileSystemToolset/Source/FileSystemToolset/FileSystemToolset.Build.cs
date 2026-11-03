// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class FileSystemToolset : ModuleRules
{
	public FileSystemToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"DevHttp",
				"Json",
				"JsonUtilities",
				"Projects",
				"SourceControl",
				"Sockets",
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					"ToolsetRegistryEditor",
				}
			);
		}
	}
}
