// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class GrpcCore : ModuleRules
{
	public GrpcCore(ReadOnlyTargetRules Target) : base(Target)
	{
		// GrpcCore is a pure UE-native gRPC client foundation. It depends ONLY on Core
		// (for FString/TArray/TFuture/FTSTicker/etc.) and ProtoCore (RPC payloads are
		// FProtoMessage subclasses). It deliberately pulls in NO socket/HTTP2/TLS/nghttp2/
		// stock-grpc/OpenSSL dependencies - the real wire transport lives in GrpcCoreNghttp2 (or a
		// platform module), which registers its own IGrpcTransport backend without modifying this module.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ProtoCore",
			}
		);
	}
}
