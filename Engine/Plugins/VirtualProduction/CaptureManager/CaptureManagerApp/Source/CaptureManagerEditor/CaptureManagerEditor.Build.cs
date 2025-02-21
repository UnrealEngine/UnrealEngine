// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class CaptureManagerEditor : ModuleRules
{
	public CaptureManagerEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"EditorStyle"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"GenericLiveLinkDevice",
			"InputCore",
			"LiveLinkDevice",
			"LiveLinkCapabilities",
			"LiveLinkHub",
			"LiveLinkHubDiscovery",
			"Slate",
			"SlateCore",
			"ToolWidgets",
			"WorkspaceMenuStructure",
			"ContentBrowser",
			"UnrealEd",
			"Engine",
			"CaptureUtils",
			"CaptureManagerTakeMetadata",
			"OutputLog",			
			"CaptureCommunicationManager",
			"CaptureDataCore",
			"CaptureManagerSettings",
			"ImageCore",
			"NamingTokens",
			"Projects"
		});
	}
}
