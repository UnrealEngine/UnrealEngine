// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Sockets_Wasm : Sockets
{
	public Sockets_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDefinitions.Add("PLATFORM_SOCKETSUBSYSTEM=FName(TEXT(\"Wasm\"))");
	}
}
