// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class LiveLinkHubCaptureSourceWidgets : ModuleRules
{
	public LiveLinkHubCaptureSourceWidgets(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CaptureSourceFramework",
			"InputCore",
			"Slate",
			"SlateCore",
			"Sockets",
		});
	}
}
