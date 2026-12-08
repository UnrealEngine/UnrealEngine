// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ApplicationCore_Wasm : ApplicationCore
{
	public ApplicationCore_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("WasmJS");
	//	PrivateDependencyModuleNames.Add("WasmMapPakDownloader");
	}
}
