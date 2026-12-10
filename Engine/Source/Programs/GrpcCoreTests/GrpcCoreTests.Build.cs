// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

using System.IO;

public class GrpcCoreTests : TestModuleRules
{
	static GrpcCoreTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "GrpcCore";
			TestMetadata.TestShortName = "GrpcCore";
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

	public GrpcCoreTests(ReadOnlyTargetRules Target) : base(Target, InUsesCatch2: true)
	{
		// UE types (TArray/FString) appear inside the generated demo::* namespaces produced
		// by protoc-gen-ue for this module's Proto/ directory.
		bAllowUETypesInNamespaces = true;

		// GrpcCore's Internal headers (game-thread execution context drain/shutdown/restart, used by
		// ExecutionContextTests). UBT puts a dependency's Internal directory on the include path of engine runtime
		// modules, not of test programs, so add it explicitly.
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Runtime", "GrpcCore", "Internal"));

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",

				// Depending on ProtoCore is the OPT-IN signal that makes UBT compile this
				// module's Proto/ directory with protoc-gen-ue (UE-native message output)
				// instead of the stock grpc/cpp plugin, and provides the FProtoMessage /
				// FProtoWriter / FProtoReader runtime the generated messages use.
				"ProtoCore",

				// Depending on GrpcCore additionally opts this module into the UEGrpcCpp stub
				// generator: every Proto/*.proto that declares a `service` ALSO produces
				// <proto>.grpc.pb.h/.cc service stubs (F<Service>Stub) on top of the messages.
				// GrpcCore supplies FGrpcChannel, the call templates, the framing/status/header
				// codecs, the abstract transport interface + registry, and the in-memory
				// loopback backend these tests drive (no real socket/TLS/nghttp2 in scope).
				"GrpcCore",
			});
	}
}
