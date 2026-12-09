// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class Core_Wasm : Core
{
	public Core_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("WasmJS");
		if (Target.StaticAnalyzer == StaticAnalyzer.None)
		{
			PrivateDependencyModuleNames.Add("mimalloc332");
			PrivateDefinitions.Add("PLATFORM_BUILDS_MIMALLOC=1");
		}
//		PrivateDependencyModuleNames.Add("WasmMapPakDownloader");
	}
}
