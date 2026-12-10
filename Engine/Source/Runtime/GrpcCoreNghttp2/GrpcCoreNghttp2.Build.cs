// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Concrete IGrpcTransport backend for GrpcCore over nghttp2 + OpenSSL(ALPN "h2") + FSocket.
// Single reused HTTP/2 connection per authority with full stream multiplexing (single-connection
// phase). Registers FNghttp2TransportFactory (priority 100 > loopback's 0) at module startup so a
// channel that names no backend selects nghttp2. The backend has NO proto dependency: it speaks raw
// de-framed HTTP/2 DATA bytes per the IGrpcTransport seam contract (the call layer owns gRPC framing).
public class GrpcCoreNghttp2 : ModuleRules
{
	public GrpcCoreNghttp2(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"GrpcCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Sockets",
				"nghttp2",
				"OpenSSL",
				"SSL",
			}
		);

		// protobuf/nghttp2/OpenSSL + Windows macros (GetObject/SendMessage) -> disable unity for safety,
		// matching stock proto/grpc code.
		bUseUnity = false;
	}
}
