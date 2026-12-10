// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
