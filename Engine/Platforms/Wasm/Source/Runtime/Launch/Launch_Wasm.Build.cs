// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Launch_Wasm : Launch
{
	public Launch_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] {
			//"ALAudio",
			//"AudioMixerSDL",
			"Analytics",
			"AnalyticsET"
		});
	}
}
