// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class VerseRefactoringToolsTests : TestModuleRules
{
	static VerseRefactoringToolsTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "VerseRefactoringTools";
			TestMetadata.TestShortName = "Verse Refactoring Tools";
		}
	}
	public VerseRefactoringToolsTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;
		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;

		SetResourcesFolder("Resources");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"VerseCompiler",
				"VerseRefactoringTools",
				"VerseProgramHostServices",
			});
	}
}
