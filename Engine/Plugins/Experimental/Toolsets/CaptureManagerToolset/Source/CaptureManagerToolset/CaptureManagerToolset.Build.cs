// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CaptureManagerToolset : ModuleRules
{
	public CaptureManagerToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"AsyncFunctionResult",
			"ToolsetRegistry",
			"CaptureManagerIngestBlueprint", // async IngestXxx / IngestCalibrationSync / FindTakeDirectories + ingest delegates
			"CaptureDataCore",               // UFootageCaptureData reflection (FCaptureManagerIngestResult member)
			"CaptureDataUtils",
			"CaptureDataConverter",          // ECaptureManagerPixelFormat / ECaptureManagerRotation (FCaptureManagerConversionParams members)
			"CaptureMetadataExtraction",
			"DataIngestCore",
			"CaptureManagerTakeMetadata",
			"ImgMedia",
			"ImageCore",
			"ImageWrapper",
			"CaptureManagerEditorSettings",
			"CaptureManagerDeviceBlueprint", // UCaptureManagerDeviceSession (Internal/) for ListDeviceTakes / DownloadDeviceTakes
			"CaptureUtils",
			"CaptureProtocolStack",          // FDiscoveryMessenger for DiscoverDevices (re-exports CaptureUtils -> Networking/Sockets)
			"MetaHumanToolsetCore",          // FMetaHumanToolsetNotifier download progress toast
			"Networking"                     // FIPv4Address::Parse validation of Endpoint.IpAddress
		});
	}
}
