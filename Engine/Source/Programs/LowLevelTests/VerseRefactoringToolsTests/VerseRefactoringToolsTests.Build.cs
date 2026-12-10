// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;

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
