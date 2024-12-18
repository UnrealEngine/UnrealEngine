// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LiveLinkExampleDevice : ModuleRules
{
	public LiveLinkExampleDevice(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"InputCore",
				"LiveLinkDevice",
				"LiveLinkHub",
				"Networking",
				"OSC",
				"Projects",
				"Slate",
				"SlateCore",
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
