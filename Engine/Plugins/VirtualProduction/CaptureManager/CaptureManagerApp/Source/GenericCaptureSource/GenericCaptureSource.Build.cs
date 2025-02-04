// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class GenericCaptureSource : ModuleRules
{
	public GenericCaptureSource(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ShortName = "GenericCS";

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"CaptureUtils",
			"Core"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CaptureSourceFramework",
			"CaptureProtocolStack",
			"CaptureManagerPipeline",
			"CaptureDataConverter",
			"CaptureManagerMediaRW",
			"CaptureCommunicationManager",
			"DataIngestCore",
			"Json",
			"Media",
			"LiveLinkFaceMetadata",
			"LiveLinkHubCaptureMessaging",
			"LiveLinkHubCaptureSourceWidgets",
			"LiveLinkHubExportClient",
			"SlateCore",
			"StereoCameraMetadata",
			"CaptureManagerTakeMetadata",
			"CaptureManagerSettings",
			"CoreUObject"
		});
	}
}
