// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class GrpcCoreTestsTarget : TestTargetRules
{
	public GrpcCoreTestsTarget(TargetInfo Target) : base(Target)
	{
		// GrpcCore (and ProtoCore beneath it) is a pure runtime foundation: no engine,
		// CoreUObject, ApplicationCore or Slate is needed. There is also no socket / TLS /
		// nghttp2 dependency this phase — every RPC in these tests runs through the in-memory
		// loopback transport, so the test binary stays self-contained.
		// Horde Mac build agents run macOS 14; the engine default minimum is 15.0, so test binaries built
		// with the default would fail to launch there (os_unfair_lock_lock_with_flags missing).
		MacPlatform.BuildTargetVersionOverride = "14.0";
		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// iOS: the LowLevelTestsRunner no-ApplicationCore stub (Platform/IOS/MissingModuleSymbols.cpp) does not
			// compile (NSObject undeclared), so iOS test targets need ApplicationCore, as FoundationTests/WebTests use.
			// ApplicationCore pulls in CoreUObject, so leave bCompileAgainstCoreUObject to UBT TestMode's dependency
			// scan: forcing it false here resets the flag on every re-analysis and TestMode recurses until it aborts.
			bCompileAgainstApplicationCore = true;
		}
		else
		{
			bCompileAgainstCoreUObject = false;
			bCompileAgainstApplicationCore = false;
		}

		// The Catch2 low-level test framework uses C++ exceptions for assertion flow.
		bForceEnableExceptions = true;

		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
	}
}
