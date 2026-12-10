// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

public class TraceServices : ModuleRules
{
	public TraceServices(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// The ZenLog analyzer uses libfmt to render fmt-style log messages.
		// ThirdParty/fmt ships headers only, so fmt must be used in
		// header-only mode. fmt auto-detects that exceptions are off (under
		// UnrealInsights) and routes format errors through FMT_ASSERT. We
		// rely on zen-emitted templates being well-formed.
		//
		// Expose the include path and FMT_HEADER_ONLY together: a dependent
		// module that saw the headers without FMT_HEADER_ONLY would emit
		// references to a compiled fmt library that doesn't exist and fail
		// to link. Public-system also gets us -isystem-style warning
		// suppression for fmt's C++20-deprecated whitespace UDL operators.
		PublicDefinitions.Add("FMT_HEADER_ONLY=1");
		PublicSystemIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "ThirdParty", "fmt", "8.1.1", "include"));

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Cbor",
				"Core",
				"CoreUObject",
				"SymsLib",
				"TraceAnalysis",
			}
		);

		// The thread group tests record a trace of the running process through the TraceLog API.
		PrivateDependencyModuleNames.Add("TraceLog");

		// UnrealInsights runs the tests in Tests/ as automation tests, and its build settings leave that folder out
		bForceIncludeTestsFolder = true;

		// The low level test build compiles this module without WITH_TESTS, and the tests call Private/Tests/TraceServicesTestCommon.h from another module
		if (Target.IsTestTarget)
		{
			PrivateDefinitions.Add("TRACESERVICES_WITH_TEST_COMMON=1");
		}
	}

	// The low level tests run in the process Tests/TraceServicesTestSetup.cpp starts
	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		TestModule.PrivateDependencyModuleNames.AddRange(new string[] { "ApplicationCore", "MainLoop" });
	}
}
