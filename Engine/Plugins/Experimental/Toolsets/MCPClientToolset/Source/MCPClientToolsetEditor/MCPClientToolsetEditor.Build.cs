// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MCPClientToolsetEditor : ModuleRules
{
	public MCPClientToolsetEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1");

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"EditorSubsystem",
				"MCPClientToolset",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"Json",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
			});
	}
}
