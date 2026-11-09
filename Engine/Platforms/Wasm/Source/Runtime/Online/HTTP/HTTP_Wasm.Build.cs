// Copyright Epic Games, Inc. All Rights Reserved.
// HTTP for Wasm is the null implementation ([HTTP] bUseNullHttp=true in
// BaseWasmEngine.ini): no libcurl, no local server, no Unix sockets.
// bPlatformEventLoopEnabledByDefault keeps the base value (true): with null HTTP it only sets the default of
// http.CurlEventLoopEnableChance, which picks curl's event-loop thread, and HttpManager logs an error at every boot
// when that chance is below 100. The manager's own thread is the same either way.

using UnrealBuildTool;

public class HTTP_Wasm : HTTP
{
	protected override bool bPlatformSupportsLocalHttpServer { get { return false; } }
	protected override bool bPlatformSupportsUnixSockets { get { return false; } }

	public HTTP_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
