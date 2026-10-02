// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class LiveLinkFaceSourceEditor : ModuleRules
{
	public LiveLinkFaceSourceEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePathModuleNames.AddRange(new string[] {
			"Settings",
		});

		PublicDependencyModuleNames.AddRange(new string[] {
			"LiveLinkFaceDiscovery",
		});
			
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"LiveLinkInterface",
			"Slate",
			"SlateCore",
			"InputCore",
			"PropertyEditor",
			"Sockets",
			"Networking",
			"LiveLinkFaceSource",
			"CaptureProtocolStack",
			"CaptureUtils"
		});
	}
}
