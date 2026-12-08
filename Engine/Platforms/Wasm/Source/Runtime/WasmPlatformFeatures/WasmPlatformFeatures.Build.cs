// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WasmPlatformFeatures : ModuleRules
{
	public WasmPlatformFeatures(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
			{
				"Core",
				"Engine",
				"WasmJS"
			});
	}
}
