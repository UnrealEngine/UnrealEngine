// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class PCGTests : TestModuleRules
{
	static PCGTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "PCG";
			TestMetadata.TestShortName = "PCG";
		}
	}
	public PCGTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"PCG"
			});
	}
}