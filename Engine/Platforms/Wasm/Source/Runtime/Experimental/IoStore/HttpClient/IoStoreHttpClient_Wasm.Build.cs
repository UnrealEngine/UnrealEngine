// Copyright Epic Games, Inc. All Rights Reserved.
// The IoStore HTTP client (IoStore on demand) on Wasm runs over the browser's fetch() (Private/CoreHttp/FetchClient.inl).

using UnrealBuildTool;

public class IoStoreHttpClient_Wasm : IoStoreHttpClient
{
	public IoStoreHttpClient_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// No OpenSSL in the browser build (and no TLS sockets to use it on)
		PrivateDependencyModuleNames.Remove("OpenSSL");
		PrivateDefinitions.Remove("IAS_HTTP_HAS_OPENSSL=1");
		PrivateDefinitions.Add("IAS_HTTP_HAS_OPENSSL=0");

		// The client runs over the browser's fetch() (Private/CoreHttp/FetchClient.inl): the browser owns connections, TLS and
		// HTTP/2, so neither the socket client nor nghttp2 is compiled
		PrivateDefinitions.Add("IAS_HTTP_FETCH=1");
		PrivateDependencyModuleNames.Remove("nghttp2");
	}
}
