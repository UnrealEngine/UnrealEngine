// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class HTTP_Wasm : HTTP
{
	public HTTP_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("WasmJS");
	}
}
