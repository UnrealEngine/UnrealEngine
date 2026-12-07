// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class VerseSpatialMathTests : TestModuleRules
{
	public VerseSpatialMathTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		TestMetadata = new Metadata()
		{
			TestName = "VerseSpatialMath",
			TestShortName = "VerseSpatialMath",
			ReportType = "xml",
			SupportedPlatforms = {
				UnrealTargetPlatform.Win64,
				UnrealTargetPlatform.Linux,
				UnrealTargetPlatform.Mac,
			}
		};

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"VerseSpatialMath",
			});

		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.Add("VerseCompiler");
		}

		// The test target links monolithically, so the module's unexported internals are reachable
		PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("VerseSpatialMath"), "Internal"));
	}
}
