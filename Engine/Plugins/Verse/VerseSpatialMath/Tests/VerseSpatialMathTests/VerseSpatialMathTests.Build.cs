// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
