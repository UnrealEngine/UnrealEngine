// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): no socket subsystem in the browser (Private/SocketSubsystemWasm.cpp).

using UnrealBuildTool;

public class Sockets_Wasm : Sockets
{
	public Sockets_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
