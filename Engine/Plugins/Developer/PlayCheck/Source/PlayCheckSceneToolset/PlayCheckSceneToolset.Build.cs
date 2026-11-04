// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlayCheckSceneToolset : ModuleRules
{
	public PlayCheckSceneToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
			}
		);

		// Only PlayCheckScene and the registry: no capture module, so these tools load on Win64 dedicated servers,
		// where the capture, camera and drive toolsets cannot.
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"PlayCheckScene",
				"ToolsetCore",
				"ToolsetRegistry",
			}
		);
	}
}
