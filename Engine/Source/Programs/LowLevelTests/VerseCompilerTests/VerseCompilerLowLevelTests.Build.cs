// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;
using System.IO;

public class VerseCompilerLowLevelTests : TestModuleRules
{
	static VerseCompilerLowLevelTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "VerseMatcher";
			TestMetadata.TestShortName = "VerseMatcher";
		}
	}
	public VerseCompilerLowLevelTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;
		bDisableAutoRTFMInstrumentation = true;

		SetResourcesFolder("Resources");
		
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"VerseCompiler", 	
				"VerseAssist", 	
				"VerseProgramHostServices", 	

				// "SolarisBridge",
				// "Solaris",
			});

		// Allow tests to include VerseCompiler private headers.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("VerseCompiler"), "Private"));
	}
}
