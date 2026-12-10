// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Test target, not a product. It draws a triangle, so it needs the cooked global shaders. It exits by itself when run with -benchmark -seconds=2 -fps=30, except in Shipping
// where those options are compiled out.
[SupportedPlatforms("Win64")]
public class MinimalLaunchTestTarget : TargetRules
{
	public MinimalLaunchTestTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		// UnrealGame stays the only answer to -TargetType=Game without a project.
		bExplicitTargetForType = true;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		BuildEnvironment = TargetBuildEnvironment.Unique;
		bCompileAgainstEngine = false;
		ExtraModuleNames.AddRange(["UnrealGame", "MinimalLaunchTest"]);
	}
}
