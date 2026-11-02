// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ToolsetCore : ModuleRules
{
	public ToolsetCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
			}
		);
	}
}
