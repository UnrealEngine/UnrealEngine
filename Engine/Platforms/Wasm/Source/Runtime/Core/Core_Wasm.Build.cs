// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
