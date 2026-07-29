// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DataDrivenConsoleVariablesEditor : ModuleRules
{
	public DataDrivenConsoleVariablesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"EditorSubsystem",
				"AssetRegistry",
				"DataDrivenConsoleVariables",
			}
		);
	}
}
