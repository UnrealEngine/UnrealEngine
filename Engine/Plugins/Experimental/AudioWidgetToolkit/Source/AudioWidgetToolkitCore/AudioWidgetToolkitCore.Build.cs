// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class AudioWidgetToolkitCore : ModuleRules
{
	public AudioWidgetToolkitCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Core",
				"CoreUObject",
				"SignalProcessing",
				"Slate",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AppFramework",
				"InputCore",
			}
		);

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
	}
}
