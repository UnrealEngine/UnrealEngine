// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DataDrivenConsoleVariablesTests : ModuleRules
{
	public DataDrivenConsoleVariablesTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"CQTest",
				"Core",
				"CoreUObject",
				"DataDrivenConsoleVariables",
				"Engine",
			}
		);
	}
}
