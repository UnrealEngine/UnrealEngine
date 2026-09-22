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
				// ToolsetImage.h includes IImageWrapper.h, so consumers need this public include path.
				"ImageWrapper",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"DevHttp",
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
