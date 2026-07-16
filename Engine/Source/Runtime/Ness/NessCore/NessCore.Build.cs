// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class NessCore : ModuleRules
{
	public NessCore(ReadOnlyTargetRules Target) : base(Target)
	{
		bForceIncludeTestsFolder = true;

		CppStandard = CppStandardVersion.Cpp20;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CorePreciseFP",
		});
	}
}
