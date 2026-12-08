// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildBase;
using UnrealBuildTool;
using System;
using System.IO;

public class WasmTargetPlatformSettings : ModuleRules
{
	public WasmTargetPlatformSettings(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		BinariesSubFolder = "Wasm";
		SDKVersionRelevantPlatforms.Add(UnrealTargetPlatform.Wasm);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"TargetPlatform",
				"DesktopPlatform",
			}
		);

		if (Target.bCompileAgainstEngine)
		{
			PrivateDependencyModuleNames.Add("Engine");
		}

		// We need to include a header that is in Wasm platform folder
		PublicIncludePaths.Add(Path.Combine(Unreal.EngineDirectory.FullName, "Platforms", "Wasm", "Source", "Runtime", "Core", "Public"));
	}
}
