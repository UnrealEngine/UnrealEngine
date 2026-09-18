// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanDepthGeneratorToolset : ModuleRules
{
	public MetaHumanDepthGeneratorToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"AsyncFunctionResult",     // UAsyncFunctionResult
			"ToolsetRegistry",         // UToolsetDefinition / UToolsetRegistry
			"ToolsetRegistryEditor",   // UToolsetLibrary::ValidateAssetPath
			"CaptureDataCore",         // UFootageCaptureData / UCameraCalibration
			"MetaHumanCaptureSource",  // EMetaHumanCaptureDepthPrecisionType / EMetaHumanCaptureDepthResolutionType
			"MetaHumanDepthGenerator", // Internal/MetaHumanDepthGenerationService.h - the dialog-free generation service
			"ImgMedia",                // UImgMediaSource, returned by the generation service
			"Slate",                   // FSlateNotificationManager / SNotificationItem - the progress toast
			"SlateCore",
			"OutputLog",               // FOutputLogModule::FocusOutputLog, from the failed toast's hyperlink
		});
	}
}
