// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;
using System.Collections.Generic;
using UnrealBuildBase;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class AutoRTFMEngineTestsWithEditorTarget : AutoRTFMEngineTestsTarget
{
	public AutoRTFMEngineTestsWithEditorTarget(TargetInfo Target) : base(Target)
	{
		// Editor code generally assumes editor-only data is present, so enable
		// WITH_EDITORONLY_DATA alongside WITH_EDITOR.
		bBuildWithEditorOnlyData = true;
		// Program targets are allowed to opt in to editor code; this is what
		// actually drives WITH_EDITOR=1.
		bCompileAgainstEditor = true;

		GlobalDefinitions.Add("ALLOW_OTHER_PLATFORM_CONFIG=1");

		// WITH_EDITOR defaults UE_CONFIG_ALLOW_ASYNC_LOADING on, which loads config branches in
		// parallel on task threads during PreInit. Those workers race each other (TraceLog block
		// pool relaxed 'atomics', thread startup bookkeeping) and race the main thread (e.g.
		// GIsInitialLoad), tripping TSan in ways unrelated to what this target exists to test.
		// Load configs synchronously instead.
		GlobalDefinitions.Add("UE_CONFIG_ALLOW_ASYNC_LOADING=0");

		// Needs to be enabled in order for a number of modules to actually compile.
		bUsesSlate = true;

		// Link the editor modules whose class default objects load VREditor and
		// landscape assets during construction. MockAssets resolves these classes by
		// path and pre-creates in-memory stand-ins for the assets they would load, so
		// the modules must be present in the binary for those classes to be found.
		ExtraModuleNames.AddRange(new string[]
		{
			"ViewportInteraction",
			"Landscape",
			"NavigationTestSuite",
		});

		// Enabling sanitizers blows the PDB size limits
		WindowsPlatform.PdbPageSize = 16384;
	}
}
