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

		// VerseCollapsedReferences.h is header-only over VerseNative's IAssetUsageGraph, which VerseIoStoreGraph itself
		// only depends on in the editor.
		PrivateIncludePathModuleNames.Add("VerseNative");

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"uLangCore",
			"VerseIoStoreGraph"
		]);
	}
}
