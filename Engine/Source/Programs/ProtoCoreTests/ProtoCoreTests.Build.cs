// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ProtoCoreTests : TestModuleRules
{
	static ProtoCoreTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "ProtoCore";
			TestMetadata.TestShortName = "ProtoCore";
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

	public ProtoCoreTests(ReadOnlyTargetRules Target) : base(Target, InUsesCatch2: true)
	{
		// UE types (TArray/FString) appear inside demo::v1 generated namespaces.
		bAllowUETypesInNamespaces = true;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",

				// Depending on ProtoCore is the OPT-IN signal that makes UBT compile
				// this module's Proto/ directory with protoc-gen-ue (UE-native output)
				// instead of the stock grpc/cpp plugin. It also provides the runtime
				// FProtoWriter / FProtoReader / FProtoMessage the generated code uses.
				//
				// NOTE: this module deliberately does NOT depend on the stock "Protobuf"
				// ThirdParty module. Wire compatibility is validated against GOLDEN byte
				// vectors baked into WireCompatTests.cpp (generated offline with
				// `protoc --encode`), which avoids dragging libprotobuf/abseil headers
				// into a UE TU — exactly the macro/STL friction ProtoCore exists to remove.
				"ProtoCore",
			});
	}
}
