// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class GrpcCoreNghttp2TestsTarget : TestTargetRules
{
	public GrpcCoreNghttp2TestsTarget(TargetInfo Target) : base(Target)
	{
		// GrpcCore / ProtoCore / GrpcCoreNghttp2 are a pure runtime foundation: no engine,
		// CoreUObject, ApplicationCore or Slate is needed. Unlike GrpcCoreTests this target DOES
		// pull socket / nghttp2 / OpenSSL in transitively through GrpcCoreNghttp2 (the real
		// FSocketByteTransport links them), which is fine for a LowLevelTests binary — the tests
		// never touch a real socket or TLS: every RPC is driven through the in-memory byte pipe
		// injected via FNghttp2Transport::SetByteTransportFactory.
		// Horde Mac build agents run macOS 14; the engine default minimum is 15.0, so test binaries built
		// with the default would fail to launch there (os_unfair_lock_lock_with_flags missing).
		MacPlatform.BuildTargetVersionOverride = "14.0";

		// Embed the CA bundle in the SSL module (same as WebTests.Target.cs): LowLevelTests run in a sandbox
		// where loading cacert.pem from disk can fail. Needed by the hidden [Live] TLS tests on such platforms.
		GlobalDefinitions.Add("UE_SSL_EMBED_CACERT_PEM_ENABLED=1");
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
