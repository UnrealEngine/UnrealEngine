// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildBase;
using UnrealBuildTool;
using System;
using System.IO;

public class WasmTargetPlatformControls : ModuleRules
{
	public WasmTargetPlatformControls(ReadOnlyTargetRules Target) : base(Target)
	{
		BinariesSubFolder = "Wasm";
		SDKVersionRelevantPlatforms.Add(UnrealTargetPlatform.Wasm);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"TargetPlatform",
				"DesktopPlatform",
				"AndroidTargetPlatformSettings"

			}
		);

		PrivateIncludePathModuleNames.Add("AndroidTargetPlatformSettings");

		if (Target.bCompileAgainstEngine)
		{
			PrivateDependencyModuleNames.Add("RenderAssets"); // GetDefaultTextureFormatNamePerLayer
			PrivateIncludePathModuleNames.Add("TextureCompressor");
		}

		// We need to include a header that is in Wasm platform folder
		PublicIncludePaths.Add(Path.Combine(Unreal.EngineDirectory.FullName, "Platforms", "Wasm", "Source", "Runtime", "Core", "Public"));
	}
}
