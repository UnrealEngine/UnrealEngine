// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

using System.IO;

// LowLevelTests for the nghttp2 gRPC backend. Modeled on GrpcCoreTests: Catch2 (InUsesCatch2),
// drives the REAL FNghttp2Transport/FNghttp2Connection/FNghttp2Stream + all nghttp2 callbacks +
// mem_send2/mem_recv2 framing + multiplexing, end to end through the generated grpc.test.v1
// FEchoServiceStub — but with NO sockets and NO TLS. Testability comes from the frozen byte-transport
// seam: an in-memory duplex pipe (FInMemoryByteTransport) is injected into the transport, wired to a
// minimal SERVER-side nghttp2 session (FTestGrpcServer) in the same process. Pumping the FTSTicker
// advances client->pipe->server->pipe->client each tick until the futures resolve.
public class GrpcCoreNghttp2Tests : TestModuleRules
{
	static GrpcCoreNghttp2Tests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "GrpcCoreNghttp2";
			TestMetadata.TestShortName = "GrpcCoreNghttp2";
			TestMetadata.ReportType = "testdata";
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Win64);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Mac);
			// Kept in line with Engine/Build/LowLevelTests/GrpcCore.xml, which is hand-maintained (see the comment there:
			// do not regenerate it with -GenerateMetadata). Android runs (arm64); IOS stays run-unsupported. Console
			// platforms are listed only in the Engine/Platforms/<Platform>/Build/LowLevelTests/GrpcCore.xml copies.
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Android);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.IOS);
			TestMetadata.PlatformsRunUnsupported.Remove(UnrealTargetPlatform.Android);
			TestMetadata.PlatformCompilationExtraArgs.Add(UnrealTargetPlatform.Win64, "-allmodules");
			TestMetadata.PlatformCompilationExtraArgs.Add(UnrealTargetPlatform.Linux, "-allmodules");
			TestMetadata.PlatformCompilationExtraArgs.Add(UnrealTargetPlatform.Mac, "-allmodules");
			TestMetadata.PlatformCompilationExtraArgs.Add(UnrealTargetPlatform.Android, "-allmodules  -architectures=arm64");
			TestMetadata.PlatformCompilationExtraArgs.Add(UnrealTargetPlatform.IOS, "-allmodules");
		}
	}

	public GrpcCoreNghttp2Tests(ReadOnlyTargetRules Target) : base(Target, InUsesCatch2: true)
	{
		// UE types (TArray/FString) appear inside the generated grpc::test::v1 namespaces produced by
		// protoc-gen-ue for this module's Proto/ directory.
		bAllowUETypesInNamespaces = true;

		// The harness substitutes the backend's Private byte-transport seam (IGrpcByteTransport) and uses
		// FNghttp2Transport / FNghttp2TransportFactory / the nghttp2 include guard (Nghttp2Common.h) — all
		// PRIVATE to GrpcCoreNghttp2. Add that module's Private directory so "ByteTransport/..." and
		// "Nghttp2/..." includes resolve (the backend is intentionally opaque to production code; only this
		// test module reaches into it via the frozen testability seam).
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Runtime", "GrpcCoreNghttp2", "Private"));

		// GrpcCore's Internal headers (game-thread execution context drain/shutdown/restart, used by the shutdown
		// tests). UBT puts a dependency's Internal directory on the include path of engine runtime modules, not of
		// test programs, so add it explicitly.
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Runtime", "GrpcCore", "Internal"));

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",

				// ProtoCore: opts this module's Proto/ directory into protoc-gen-ue (UE-native message
				// output) and supplies the FProtoMessage runtime the generated FEchoRequest/Response use.
				"ProtoCore",

				// GrpcCore: the abstract transport seam, FGrpcChannel, the call templates, framing /
				// status / header codecs, AND the UEGrpcCpp stub generator (every service proto also
				// emits F<Service>Stub). Provides FEchoServiceStub for the end-to-end path.
				"GrpcCore",

				// GrpcCoreNghttp2: the backend under test (FNghttp2Transport + the byte-transport seam
				// the harness substitutes).
				"GrpcCoreNghttp2",
				"Sockets",

				// nghttp2: the test harness runs its OWN server-side nghttp2 session
				// (nghttp2_session_server_new3) to play the gRPC server inside the in-memory pipe.
				"nghttp2",

				// OpenSSL + SSL: the TLS settings tests inspect the transport's SSL_CTX and drive its verify
				// callback (and the engine certificate delegates) on a store context they build.
				"OpenSSL",
				"SSL",
			});
	}
}
