// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IoStoreHttpClient_Wasm : IoStoreHttpClient
{
	public IoStoreHttpClient_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// No OpenSSL in the browser build: the browser owns TLS
		PrivateDependencyModuleNames.Remove("OpenSSL");
		PrivateDefinitions.Remove("IAS_HTTP_HAS_OPENSSL=1");
		PrivateDefinitions.Add("IAS_HTTP_HAS_OPENSSL=0");
	}
}
