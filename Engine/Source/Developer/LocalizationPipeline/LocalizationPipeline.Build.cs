// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

/**
 * The localization pipeline - everything a localization job does apart from gathering.
 *
 * Deliberately free of any dependency on Engine or UnrealEd, so Import, Export and Compile can run from a headless
 * program. Only Gather needs the editor, because it walks assets, and it stays in UnrealEd.
 */
public class LocalizationPipeline : ModuleRules
{
	public LocalizationPipeline(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Localization",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				// The localization vendor clients are HTTP APIs. Proven to work in a program built with
				// bCompileAgainstEngine=false by SubmitTool, BuildPatchTool and CrashReportClient.
				"HTTP",
				"Json",
				"Projects",
				"SourceControl",
			}
		);

		// Matches the Localization module this sits on top of, so a program target can precompile it.
		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrecompileForTargets = PrecompileTargetsType.Any;
		}
	}
}
