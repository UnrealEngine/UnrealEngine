// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PhysicsToolsets : ModuleRules
{
	public PhysicsToolsets(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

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
				"AutomationUtils",
				"CoreUObject",
				"EditorScriptingUtilities",
				"Engine",
				"PhysicsUtilities",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
			}
		);
	}
}
