// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealPak : ModuleRules
{
	public UnrealPak(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore",
			"AssetRegistry",
			"Core", 
			"CoreUObject",
			"MainLoop",
			"Json",
			"PakFile",
			"PakFileUtilities",
			"Projects", 
			"RSA",
			"StudioTelemetry",
			"TargetPlatform",
		});

		if (Target.bBuildWithEditorOnlyData)
		{
			DynamicallyLoadedModuleNames.AddRange([
				"PerforceSourceControl",
				"Virtualization",
			]);
		}
	}
}
