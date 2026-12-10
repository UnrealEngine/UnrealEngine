// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class MainLoopTestsTarget : TestTargetRules
{
	public MainLoopTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileWithPluginSupport = false;
	}
}
