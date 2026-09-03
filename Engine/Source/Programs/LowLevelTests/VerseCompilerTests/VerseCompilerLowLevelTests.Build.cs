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
			TestMetadata.TestName = "VerseCompiler";
			TestMetadata.TestShortName = "Verse Compiler";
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
				// VstLocusTests navigates to the nodes it asserts on with the AST matcher.
				"VerseRefactoringTools",
				"VerseAssist",
				"VerseProgramHostServices", 	

				// "SolarisBridge",
				// "Solaris",
			});

		// Allow tests to include VerseCompiler private headers.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("VerseCompiler"), "Private"));
	}
}
