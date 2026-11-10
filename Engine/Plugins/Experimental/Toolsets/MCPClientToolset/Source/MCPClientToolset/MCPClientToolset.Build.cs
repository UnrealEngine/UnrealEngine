// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MCPClientToolset : ModuleRules
{
	public MCPClientToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1");

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"HTTP",
				"HTTPServer",
				"ToolsetRegistry",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Json",
				"Sockets",
			});
	}
}
