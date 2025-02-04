// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class GenericLiveLinkDevice : ModuleRules
{
	public GenericLiveLinkDevice(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ShortName = "GenericLLD";

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"CaptureUtils",
			"Core"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CaptureProtocolStack",
			"CaptureDataConverter",
			"CaptureCommunicationManager",
			"Engine",
			"Json",
			"LiveLinkDevice",
			"LiveLinkCapabilities",
			"Media",
			"LiveLinkFaceMetadata",
			"LiveLinkHubCaptureMessaging",
			"LiveLinkHubExportClient",
			"LiveLinkHub",
			"ToolWidgets",
			"Slate",
			"SlateCore",
			"StereoCameraMetadata",
			"CaptureManagerTakeMetadata",
			"CaptureManagerSettings",
			"CoreUObject",
			"UnrealEd"
		});

		PrivateIncludePaths.AddRange(new string[]
		{
			Path.Combine(ModuleDirectory, "Private/Archive"),
			Path.Combine(ModuleDirectory, "Private/Tests")
		});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
