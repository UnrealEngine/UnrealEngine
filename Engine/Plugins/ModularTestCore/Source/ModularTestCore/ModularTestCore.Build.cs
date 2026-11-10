// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestCore : ModuleRules
{
	public ModularTestCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Every module that declares MTF tests depends on this one, so it must stay Core-only.
		PublicDependencyModuleNames.Add("Core");
	}
}
