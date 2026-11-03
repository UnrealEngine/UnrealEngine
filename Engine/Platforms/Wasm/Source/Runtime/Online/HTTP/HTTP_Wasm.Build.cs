// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): HTTP for Wasm is the null implementation ([HTTP] bUseNullHttp=true in
// BaseWasmEngine.ini): no libcurl, no event loop, no local server, no Unix sockets.

using UnrealBuildTool;

public class HTTP_Wasm : HTTP
{
	protected override bool bPlatformEventLoopEnabledByDefault { get { return false; } }
	protected override bool bPlatformSupportsLocalHttpServer { get { return false; } }
	protected override bool bPlatformSupportsUnixSockets { get { return false; } }

	public HTTP_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
