// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EOSSharedTests : TestModuleRules
{
	static EOSSharedTests()
	{
		TestMetadata = new Metadata();
		TestMetadata.TestName = "EOSShared";
		TestMetadata.TestShortName = "EOS Shared";
	}

	public EOSSharedTests(ReadOnlyTargetRules Target) : base(Target)
	{
		OptimizeCode = CodeOptimization.Never;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"EOSShared"
			});
	}
}
