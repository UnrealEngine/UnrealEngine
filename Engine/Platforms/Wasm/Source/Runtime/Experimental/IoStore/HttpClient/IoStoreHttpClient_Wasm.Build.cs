// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.1): the IoStore HTTP client compiles on Wasm with POSIX socket declarations
// (Private/CoreHttp/Http.inl). The game streams nothing on demand; Emscripten's sockets would need a proxy and stay unused.

using UnrealBuildTool;

public class IoStoreHttpClient_Wasm : IoStoreHttpClient
{
	public IoStoreHttpClient_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// No OpenSSL in the browser build (and no TLS sockets to use it on)
		PrivateDependencyModuleNames.Remove("OpenSSL");
		PrivateDefinitions.Remove("IAS_HTTP_HAS_OPENSSL=1");
		PrivateDefinitions.Add("IAS_HTTP_HAS_OPENSSL=0");
	}
}
