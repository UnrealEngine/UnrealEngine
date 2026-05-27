// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlainProps : ModuleRules
{
	public PlainProps(ReadOnlyTargetRules Target) : base(Target)
	{
		bDisableStaticAnalysis = true;
		bForceIncludeTestsFolder = true;

		CppStandard = CppStandardVersion.Cpp20;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CorePreciseFP",
		});
	}
}
