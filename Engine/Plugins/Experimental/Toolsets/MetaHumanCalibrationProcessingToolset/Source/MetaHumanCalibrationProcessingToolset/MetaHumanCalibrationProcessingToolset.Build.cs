// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanCalibrationProcessingToolset : ModuleRules
{
	public MetaHumanCalibrationProcessingToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		ShortName = "MHCalibToolset";

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"ToolsetRegistry",
			"MetaHumanCalibrationGenerator",
			"MetaHumanCalibrationCore",
			"CaptureDataCore",
			"ImgMedia",
		});
	}
}
