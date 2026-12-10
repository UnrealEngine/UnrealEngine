// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Modular worker meant for iteration during development.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class ShaderBuildWorkerTarget : ShaderBuildWorkerTargetBase
{
	public ShaderBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		BuildEnvironment = TargetBuildEnvironment.UniqueIfNeeded;
		SharedEnvironmentBaseTargetName = null;
		LinkType = TargetLinkType.Modular;

		bForceBuildShaderFormats = true;
	}
}
