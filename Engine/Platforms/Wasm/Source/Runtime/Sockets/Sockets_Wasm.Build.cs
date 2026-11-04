// Copyright Epic Games, Inc. All Rights Reserved.
// No socket subsystem in the browser (Private/SocketSubsystemWasm.cpp).

using UnrealBuildTool;

public class Sockets_Wasm : Sockets
{
	public Sockets_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
