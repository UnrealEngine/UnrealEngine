// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Codegen-validation target: its Proto/ directory holds synthetic .proto files (epicgames/codegentest/v1 + v2).
// Depending on ProtoCore + GrpcCore makes UBT run protoc-gen-ue over them, producing UE-native messages
// (<proto>.pb.h/.cc) and, for the files that declare a `service`, service stubs (<proto>.grpc.pb.h/.cc).
// Building this target compiles all of that generated code, which is the validation: it proves the plugin
// handles multi-file protos (cross-file imports, enums with `reserved`, nested messages, oneofs, maps,
// optional fields, server-streaming RPCs).
public class ProtoCodegenTests : TestModuleRules
{
	static ProtoCodegenTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "ProtoCodegen";
			TestMetadata.TestShortName = "ProtoCodegen";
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

	public ProtoCodegenTests(ReadOnlyTargetRules Target) : base(Target, InUsesCatch2: true)
	{
		// UE types (TArray/FString/...) appear inside the generated epicgames::codegentest:: namespaces.
		bAllowUETypesInNamespaces = true;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ProtoCore", // opt into UE-native message codegen for Proto/
				"GrpcCore",  // opt into UEGrpcCpp service-stub codegen for Proto/*.proto with a `service`
			});
	}
}
