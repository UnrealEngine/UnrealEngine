// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SymsLibDump : ModuleRules
{
	public SymsLibDump(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"MainLoop",
				"Projects",
				"SymsLib",
			}
		);
	}
}
