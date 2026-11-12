// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseTelemetry : ModuleRules
{
	public VerseTelemetry(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		SetupVerse("/UnrealEngine.com/Telemetry", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange([
			"Core",
			"DeveloperSettings",
			"Engine",
			"Verse",
			"VerseNative",
			"UnrealEngineExperimental",
			"Json",
		]);

		PrivateDependencyModuleNames.AddRange([
			"CoreUObject",
			"EntitySimulation",
			"VerseColors",
			"VerseSimulation",
		]);
	}
}
