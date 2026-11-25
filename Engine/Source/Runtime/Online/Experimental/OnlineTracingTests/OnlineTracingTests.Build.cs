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

		// TestModuleRules already turns unity and precompiled headers off; this keeps unity off, because
		// MacroCompiledOutTests.cpp sets UE_ONLINE_TRACING_ENABLED to 0 for itself and must never share a unity file
		// or a precompiled header with another file.
		bUseUnity = false;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"OnlineTracingInterface"
			});
	}
}
