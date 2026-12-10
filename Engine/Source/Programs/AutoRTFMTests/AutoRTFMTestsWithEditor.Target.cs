// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;
using System.Collections.Generic;
using UnrealBuildBase;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class AutoRTFMTestsWithEditorTarget : AutoRTFMTestsTarget
{
	public AutoRTFMTestsWithEditorTarget(TargetInfo Target) : base(Target)
	{
		// Editor code generally assumes editor-only data is present, so enable
		// WITH_EDITORONLY_DATA alongside WITH_EDITOR.
		bBuildWithEditorOnlyData = true;

		// Program targets are allowed to opt in to editor code; this is what
		// actually drives WITH_EDITOR=1.
		bCompileAgainstEditor = true;

		// WITH_EDITOR && ALLOW_OTHER_PLATFORM_CONFIG makes FConfigCacheIni::AsyncInitializeConfigForPlatforms
		// spawn a thread-pool task per known platform during PreInit. Those workers keep loading inis (and
		// logging) while the test suite is already running, tripping TSan on races that have nothing to do
		// with AutoRTFM (TraceLog block pool, thread priority bookkeeping, GWarn swaps in test scaffolding).
		// We don't need other-platform CVar emulation in these tests, so disable it.
		GlobalDefinitions.Add("ALLOW_OTHER_PLATFORM_CONFIG=0");

		// WITH_EDITOR defaults UE_CONFIG_ALLOW_ASYNC_LOADING on, which loads config branches in
		// parallel on task threads during PreInit. Those workers race each other (TraceLog block
		// pool relaxed 'atomics', thread startup bookkeeping) and race the main thread (e.g.
		// GIsInitialLoad), tripping TSan in ways unrelated to what this target exists to test.
		// Load configs synchronously instead.
		GlobalDefinitions.Add("UE_CONFIG_ALLOW_ASYNC_LOADING=0");
	}
}
