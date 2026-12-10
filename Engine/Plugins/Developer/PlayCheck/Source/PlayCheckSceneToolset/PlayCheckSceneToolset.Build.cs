// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
