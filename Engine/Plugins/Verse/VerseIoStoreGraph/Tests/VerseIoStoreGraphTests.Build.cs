// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseIoStoreGraphTests : TestModuleRules
{
	static VerseIoStoreGraphTests()
	{
		TestMetadata = new Metadata
		{
			TestName = "VerseIoStoreGraph",
			TestShortName = "VerseIoStoreGraph"
		};
	}

	public VerseIoStoreGraphTests(ReadOnlyTargetRules Target) : base(Target)
	{
		OptimizeCode = CodeOptimization.Never;

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"VerseIoStoreGraph"
		]);
	}
}
