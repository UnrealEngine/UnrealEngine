// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GameFeaturesToolset : ModuleRules
{
	public GameFeaturesToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"AsyncFunctionResult",
				"CoreUObject",
				"Engine",
				"GameFeatures",
				"Json",
				"JsonUtilities",
				"Kismet",
				"PluginUtils",
				"Projects",
				"SourceControl",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
			}
			);
	}
}
