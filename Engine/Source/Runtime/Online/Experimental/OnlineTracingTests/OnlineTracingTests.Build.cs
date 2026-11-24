// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class OnlineTracingTests : TestModuleRules
{
	static OnlineTracingTests()
	{
		TestMetadata = new Metadata();
		TestMetadata.TestName = "OnlineTracing";
		TestMetadata.TestShortName = "OnlineTracing";
	}

	public OnlineTracingTests(ReadOnlyTargetRules Target) : base(Target)
	{
		OptimizeCode = CodeOptimization.Never;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"OnlineTracingInterface"
			});
	}
}
