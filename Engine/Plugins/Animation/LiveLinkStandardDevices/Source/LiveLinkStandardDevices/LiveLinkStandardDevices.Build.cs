// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LiveLinkStandardDevices : ModuleRules
{
	public LiveLinkStandardDevices(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"LiveLink",
				"LiveLinkDevice",
				"LiveLinkHub",
				"LiveLinkHubMessaging",
				"LiveLinkSequencer",
				"Messaging",
				"Networking",
				"Projects",
				"Slate",
				"SlateCore",
				"TakeRecorder",
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
