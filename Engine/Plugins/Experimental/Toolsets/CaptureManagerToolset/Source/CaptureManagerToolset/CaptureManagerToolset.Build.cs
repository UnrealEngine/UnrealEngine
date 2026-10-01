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
			"CaptureManagerEditorSettings"
		});
	}
}
