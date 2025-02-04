// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LiveLinkHubDiscovery : ModuleRules
{
	public LiveLinkHubDiscovery(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] 
		{
			"CaptureSourceFramework",
			"Core",
			"CoreUObject",
			"CaptureUtils",
			"LiveLinkHubCaptureMessaging",
			"CaptureCommunicationManager",
			"CaptureManagerTakeMetadata",
			"Messaging",
			"Sockets",
		});
	}
}
